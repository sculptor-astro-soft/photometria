# Photometria — documento de diseño y lineamientos

*Sculptor Astro Soft · procesamiento y fotometría de imágenes astronómicas · GPL v3 o posterior*
*Versión del documento: 0.10 (3-dic-2026). Repo: github.com/sculptor-astro-soft/photometria*

---

## 1. Qué es y qué no es

Photometria es un programa de escritorio para Linux para **ver, medir, calibrar y procesar imágenes astronómicas**, en la línea de MaxIm DL pero libre, liviano y robusto. Atiende dos mundos:

- **Imagen de cielo profundo y fotometría**: calibración, apilado, fotometría de apertura, diferencial, extinción, curvas de luz y blink.
- **Imagen planetaria**: secuencias de cuadros, medición de calidad, alineado, selección y apilado, wavelets y color.

**No es** un programa de captura ni de control de cámara o montura. Tampoco hace astrometría ni reportes al MPC: eso es de Astrographia, con la que comparte el núcleo.

### Familia Sculptor Astro Soft de escritorio (probablemente cuatro programas)

| Programa | Función |
|---|---|
| **Uranographia** | Atlas clásico, mapas generados por región, fichas sincronizadas con la app Android |
| **Visor de campos** (nombre pendiente) | Tipo Aladin: imágenes de fondo DSS/survey, catálogos online superpuestos |
| **Astrometría** (nombre pendiente; propuesta Astrographia) | Astrometría tipo Astrometrica, reportes ADES al MPC |
| **Photometria** | Este programa: procesamiento y fotometría tipo MaxIm DL |

El nombre viene de *Photometria* (1760), de Johann Heinrich Lambert, obra fundadora de la fotometría, y acompaña a Uranographia en la serie de nombres latinos (la app de astrometría tiene como propuesta Astrographia). Se escribe *Photometria*; el binario y el repo van en minúsculas (`photometria`).

---

## 2. Principios de diseño

1. **Que se banque mucho palo.** Un archivo raro, una cabecera mal escrita o un lote de 5000 cuadros nunca deben colgar ni cerrar el programa. Si un dato es malo, se avisa en el registro y se sigue.
2. **Memoria mínima.** Lo que no se está mirando no está en RAM. La meta es trabajar cómodo con 4 GB y que los lotes grandes no dependan de la RAM.
3. **Los originales no se tocan nunca.** Toda operación escribe archivos nuevos. La edición de cabecera de un original pide confirmación y deja copia.
4. **Todo queda registrado.** Cada operación queda en el registro de sesión y como `HISTORY` en la cabecera FITS del resultado.
5. **Todo lo que hace la ventana se puede hacer con un comando.** Las operaciones tienen una forma textual, y el registro es a la vez un script que se puede volver a correr en lote.
6. **Agregar una operación es fácil.** Una función en C más una entrada en el registro de operaciones; el diálogo se arma solo a partir de la descripción de los parámetros (§9).
7. **Pocas dependencias.** GTK 2.24 (que ya trae GLib, GdkPixbuf, Cairo y Pango) y libm. Nada más es obligatorio.
8. **La interfaz es una cáscara fina.** El núcleo y las operaciones no conocen GTK, así que un frente Motif futuro o la línea de comandos usan exactamente el mismo código.
9. **Números confiables.** Datos en float32, acumulaciones en double, convenciones FITS estándar y validación contra programas conocidos (§12).

---

## 3. Técnica

- **Lenguaje:** C (gnu99). Interfaz con GTK 2.24 + Cairo + Pango, igual que Uranographia.
- **Plataforma objetivo:** Slackware 15.0; portable a cualquier Linux/BSD con GTK2.
- **Compilación:** `Makefile` simple con `pkg-config gtk+-2.0`, sin autotools, CMake ni Meson.
- **Hilos:** pthreads en el núcleo para operaciones largas y paralelas. La interfaz nunca se congela: barra de progreso y botón Cancelar en todo lo que dure más de medio segundo.
- **Dependencias opcionales** (se detectan al compilar):
  - cfitsio: solo para leer FITS comprimidos (fpack, `.fz`).
  - FFTW: solo si se quiere más velocidad; hay una FFT propia por defecto.
- **Configuración:** `~/.config/photometria/photometria.conf` (formato INI con GKeyFile). Datos y presets en `~/.local/share/photometria/`.

---

## 4. Formatos

### Entrada
- **FITS** (formato principal), con lector propio:
  - BITPIX 8, 16, 32, −32 y −64, con BZERO/BSCALE (así 16 bits sin signo se lee bien).
  - HDU primaria y extensiones IMAGE; cubos NAXIS3 = 3 se leen como color RGB.
  - Se conservan todas las tarjetas, incluidas las desconocidas, en su orden.
- **BMP** de 8 y 24 bits, con lector propio, para secuencias planetarias.
- **SER** (versión 0.9 en adelante): es el formato de video de SharpCap y FireCapture, y el lector es simple. Las secuencias se leen cuadro a cuadro, nunca enteras.
- **Más adelante:** PNG/TIFF de 16 bits y AVI sin comprimir.

### Salida
- **FITS**: siempre es el formato de trabajo. BITPIX −32 por defecto; 16 bits sin signo opcional.
- **PNG, JPG y BMP**: exportación de lo que se ve, con el estiramiento del histograma aplicado, usando GdkPixbuf. Son de 8 bits y sirven para mostrar, no para medir.
- **Gráficos**: PNG, PDF o SVG (Cairo lo da gratis), más los datos en CSV.

### Convenciones (importante para que los números coincidan con DS9, MaxIm o IRAF)
- Coordenadas de píxel según FITS: el centro del primer píxel es (1, 1).
- La fila 1 se dibuja abajo, como en DS9; hay opción de invertir la vista.
- Una imagen en color se guarda internamente como tres planos separados (R, G, B), no intercalados.

---

## 5. Uso de memoria

| Elemento | Estrategia |
|---|---|
| Imagen cargada | float32 (4 bytes por píxel). Un cuadro de 3264 × 2448 ocupa unos 32 MB |
| Vista | Solo un búfer de 8 bits RGB del área visible, más miniaturas chicas |
| Mesa (imágenes cargadas) | Límite por presupuesto en MB (por defecto 1 GB), no por cantidad. Al superarlo se sugiere el modo lote |
| Deshacer | Copias a disco temporal, no a RAM; niveles configurables |
| Lote | Streaming: se lee un cuadro, se procesa, se escribe y se libera |
| Mediana y sigma-clip de K cuadros | Por franjas: alto de franja = presupuesto ÷ (K × ancho × 4 bytes). Cada archivo se lee por filas con `fseek`, sin cargarlo entero |
| Planetaria | Primera pasada: calidad y posición de cada cuadro, guardando solo números. Segunda pasada: un único acumulador en double |

---

## 6. La ventana

Misma estética que Uranographia: sobria, tipo Sylpheed o "clásico Unix", con el tema del sistema y visión nocturna roja en toda la ventana (tecla N).

```
┌──────────────────────────────────────────────────────────────────────┐
│ Archivo  Editar  Ver  Imagen  Calibrar  Procesar  Filtros  Analizar   │
│ Fotometría  Planetaria  Lote  Ayuda                                  │
│ [barra de herramientas clásica]                                      │
├────────────┬─────────────────────────────────────┬───────────────────┤
│ SESIÓN     │  ┌─ M42_001 ──┐ ┌─ M42_002 ──┐     │ MIRILLA           │
│ ▸ Lights   │  │            │ │            │     │  lupa 15×15 px    │
│   M42_001  │  │  ventanas  │ │  internas  │     │  x, y, valor      │
│   M42_002  │  └────────────┘ └────────────┘     │  centroide, FWHM  │
│ ▸ Darks    │                                     │  fondo, σ, SNR    │
│ ▸ Flats    │                                     ├───────────────────┤
│ ▸ Bias     │                                     │ HISTOGRAMA        │
│ ▸ Masters  │                                     │  [zoom] presets   │
│ ─────────  │                                     │  ☐ aplicar a todas│
│ LOTES      │                                     ├───────────────────┤
│  noche_01  │                                     │ Cabecera│Fot│Reg  │
├────────────┴─────────────────────────────────────┴───────────────────┤
│ x 1024.0  y 768.0  valor 1532.4 ADU │ centro 1024.37, 768.12  FWHM 2.84 │
│ fondo 412.1 ± 11.3  flujo 48211 ADU  SNR 156.2  m_inst −11.72 ± 0.007 │
│ M42_L_001.fits  60 s  V  X = 1.183  2026-12-01 01:12:30 UTC (mitad)  │
└──────────────────────────────────────────────────────────────────────┘
```

- **Izquierda, Sesión:** imágenes cargadas agrupadas por `IMAGETYP` (Light, Dark, Flat, Bias, Master). Cada ficha muestra filtro, exposición, fecha, temperatura y marcas de estado (calibrada, alineada, modificada sin guardar). Doble clic abre o trae al frente su ventana. Debajo, los **lotes**: listas de archivos que no se cargan.
- **Centro, la mesa:** cada imagen es una **ventana interna** (§6.1), con su propio zoom, encuadre y ajuste de histograma.
- **Derecha, Mirilla:** lupa ampliada alrededor del cursor y números en tiempo real (§7).
- **Derecha, Histograma:** siempre visible (§8).
- **Derecha, pestañas:** Cabecera, Fotometría (tabla de mediciones), Registro y Gráficos.
- **Abajo:** información en tres renglones:
  1. Posición y valor del píxel.
  2. Medición de la estrella bajo la mirilla.
  3. Datos de la imagen: archivo, exposición, filtro, masa de aire y hora a mitad de exposición.
- **Teclado:** una tecla por control y F1 las lista. Las teclas de una letra nunca actúan mientras se escribe en un campo. Pantalla completa con F11; F9 oculta los paneles.

### 6.1 Ventanas internas (mesa)

- Cada ventana tiene barra de título (archivo y filtro), botones para **enrollar**, **maximizar** y **cerrar**, y una esquina para cambiar el tamaño. Doble clic en el título la enrolla, como en Window Maker.
- **Disposición:** cascada (C), mosaico en grilla (T), mosaico horizontal o vertical, maximizar en la mesa (X).
- **Cada ventana tiene su zoom, su encuadre y su histograma.** El panel de la derecha muestra el histograma de la ventana activa; la mirilla mide en la ventana que está bajo el cursor.
- Mientras no se toque el zoom, la imagen se mantiene ajustada a la ventana al cambiar su tamaño, en cascada o en mosaico.
- **Enlazar vistas** (L): mover o acercar una ventana mueve todas. Sirve para comparar el mismo campo (filtros, noches, antes y después).
- **Aplicar a todas** en el histograma (A), en modo absoluto o relativo (§8).
- **Blink a mano:** Espacio o Tab pasa a la ventana siguiente en el orden en que se abrieron.
- **Memoria:** los datos de una imagen se cargan una vez. Cada ventana solo guarda la imagen de 8 bits de lo que muestra. Al cerrar la última ventana de una imagen, la imagen se descarga (si tiene cambios sin guardar, se pregunta).
- Implementación: un `GtkEventBox` con ventana propia por imagen, sobre un `GtkLayout`. GTK2 no trae MDI; esta lógica es chica y se puede pasar a Motif.

---

## 7. La mirilla

Un cursor en cruz con tres círculos superpuestos: **apertura**, **anillo interior** y **anillo exterior**. Los radios se ajustan con teclas o en el panel, en píxeles o en segundos de arco si hay escala.

### En tiempo real, al mover el cursor
- x, y y valor del píxel (en color, R, G y B).
- Máximo, mínimo, media y mediana en la caja alrededor del cursor.
- **Centroide** por momentos con umbral sobre el fondo, iterado hasta converger.
- **FWHM** por segundos momentos (rápido).
- **Fondo** del anillo (mediana con sigma-clip, o modo ≈ 3·mediana − 2·media) y su desviación σ.
- **Flujo neto**, **SNR** y **magnitud instrumental** (fórmulas abajo).
- Aviso de **saturación** si algún píxel de la apertura supera el límite configurado de la cámara.

El cálculo se hace en un callback de inactividad, así que si el cursor se mueve rápido se descartan las mediciones intermedias. La caja es chica y el costo despreciable.

### Al hacer clic
Queda fijada una medición: se agrega a la tabla de Fotometría y se puede abrir el perfil radial con ajuste de Moffat (§11).

### Fórmulas estándar (Merline y Howell 1995; Howell, *Handbook of CCD Astronomy*)

Notación:
- *S* = suma de los valores (ADU) dentro de la apertura, con **fracción exacta de píxel** en el borde del círculo.
- *n*_pix = área de la apertura en píxeles; *n*_cielo = píxeles usados del anillo.
- *B* = fondo por píxel (ADU); *g* = ganancia (e⁻/ADU); *R* = ruido de lectura (e⁻); *D* = corriente oscura (e⁻/píxel/s); *t* = tiempo de exposición (s).

Fórmulas:

    N  = S − n_pix · B                                  (flujo neto, ADU)
    σ² = g·N + n_pix · (1 + n_pix/n_cielo) · (g·B + D·t + R²)   (en e⁻²)
    SNR = g·N / σ
    m_inst = −2.5 · log10(N / t) + ZP                   (ZP = 25 por defecto)
    σ_m ≈ 1.0857 / SNR

Si la imagen ya tiene restado el dark, el término *D·t* se pone en 0. Los parámetros *g*, *R* y *D* salen de la cabecera (`EGAIN`/`GAIN`, `RDNOISE`) o del perfil de cámara de la configuración.

---

## 8. Histograma

El histograma ajusta **solo la vista**; nunca cambia los datos.

- **Puntos negro y blanco** con manijas arrastrables, y **medios tonos** (gamma).
- **Funciones de transferencia:** lineal, raíz, logarítmica, asinh, ecualización, cuadrática, potencia (como DS9) y sinh.
- **Falso color** (solo imágenes de un canal): Grises, Calor, Arcoíris, Viridis, Cubehelix, Frío, Divergente (para restas y cocientes) y Bandas (escalones, como isofotas); e Invertir. La tabla de 8 bits elige la entrada de un mapa de 256 colores; la barra bajo el histograma muestra el resultado.
- **Zoom en el histograma:** rueda sobre el gráfico o arrastrar un rango. Eje Y lineal o logarítmico.
- **Presets:**

  | Preset | Rango |
  |---|---|
  | Mín/Máx | Todo el rango |
  | Auto | Fondo − 2σ a fondo + 10σ |
  | Débil | Fondo − 1σ a fondo + 3σ |
  | Brillante | Percentiles 0.5 % a 99.95 % |
  | Planetario | Percentiles 1 % a 99.9 % |
  | Luna | Percentiles 0.1 % a 99.99 % |
  | Usuario | Guardados por nombre |

- **Interruptor "Aplicar a todas"** en dos variantes:
  - **Absoluto:** los mismos ADU de negro y blanco en todas las imágenes.
  - **Relativo:** el mismo rango en unidades de fondo y σ de cada imagen. Es el modo recomendado para blink, porque cada imagen se ve igual aunque cambie el cielo.
- Doble clic en el histograma o tecla H vuelve a Auto.

---

## 9. Operaciones: el registro y el lenguaje de comandos

Toda transformación de imagen es una **operación** registrada en una tabla:

```c
typedef struct {
    const char  *name;      /* "filter.median"                     */
    const char  *label;     /* "Filtro de mediana"                 */
    const char  *menu;      /* "Filtros/Suavizado"                 */
    const Param *params;    /* nombre, tipo, rango, defecto, unidad */
    int (*run)(OpContext *ctx, Image *in, Image **out, const ParamValues *v);
} Operation;
```

A partir de esto se obtiene automáticamente:
- El **diálogo** con controles generados según los tipos de parámetro, más vista previa.
- La **línea de registro** y la tarjeta `HISTORY` en la cabecera.
- El **comando de texto** para scripts y para la línea de comandos.
- La aplicación a la imagen activa, a todas las de la Mesa o a un lote.

`OpContext` lleva el progreso, la bandera de cancelación y el presupuesto de memoria.

### Ejemplo de registro, que también funciona como script

```
# Photometria 0.3 — sesión 2026-12-01, El Pinar
2026-12-01T22:14:03  calib.apply  in=lights/M42_V_*.fits bias=MasterBias.fits dark=MasterDark_60s.fits flat=MasterFlat_V.fits scale_dark=auto out=calib/
2026-12-01T22:15:40  align.stars  in=calib/*.fits ref=calib/M42_V_007.fits method=triangles out=align/
2026-12-01T22:16:55  stack.combine in=align/*.fits method=sigmaclip kappa=3.0 iter=3 out=M42_V_stack.fits
```

Para ejecutarlo sin ventana:

```
photometria --run noche.log
photometria --batch calib.apply in=... out=...
```

### Pasos para agregar una operación
1. Escribir la función en `proc/`: C puro, sin GTK, que reciba float32, tolere NaN, consulte `ctx->cancel` y reporte progreso.
2. Describir sus parámetros (tipo, rango, valor por defecto, unidad).
3. Agregar la entrada a la tabla de operaciones.
4. Escribir una prueba con una imagen sintética de resultado conocido (§12).
5. Documentarla en `docs/operaciones.md`, con fórmula y referencia.
6. Si corresponde, asignarle tecla y menú.

---

## 10. Funciones (catálogo general)

### 10.1 Imagen y cabecera
- **Cabecera** en una tabla editable: agregar, editar y borrar tarjetas.
  - Se validan la palabra clave (hasta 8 caracteres, mayúsculas, dígitos, `-` y `_`), el tipo de valor y la longitud de 80 columnas.
  - Se conservan `COMMENT`, `HISTORY` y el orden de las tarjetas.
- Al guardar una imagen modificada se actualizan `BITPIX`, `NAXISn`, `BZERO`/`BSCALE`, `DATAMIN`/`DATAMAX` y `DATE` (fecha de escritura), y se agrega `HISTORY` por cada operación.
- **Palabras clave usadas**, compatibles con la convención de MaxIm DL y ACP:
  - `EXPTIME`/`EXPOSURE`, `DATE-OBS` (+ `TIME-OBS`), `FILTER`, `IMAGETYP`
  - `OBJECT`, `OBJCTRA`/`OBJCTDEC` o `RA`/`DEC`
  - `SITELAT`/`SITELONG`, `AIRMASS`
  - `EGAIN`/`GAIN`, `RDNOISE`, `CCD-TEMP`, `SET-TEMP`
  - `XBINNING`/`YBINNING`, `XPIXSZ`/`YPIXSZ`, `FOCALLEN`, `APTDIA`, `BAYERPAT`
  - WCS: `CTYPE`, `CRVAL`, `CRPIX`, `CD`
- **Calculadas si faltan:** hora a mitad de exposición; altura y masa de aire a partir de AR/Dec, sitio y hora (fórmula de Kasten y Young 1989, o Hardie 1962 para X < 4). Se escriben en la cabecera con un comentario que indica que fueron calculadas.

### 10.2 Calibración
- Masters de bias, dark y flat: media, mediana, sigma-clip o winsorizado, con estadística del master en el registro.
- Escalado del dark por tiempo de exposición (bias aparte), con optimización opcional por mínimos cuadrados.
- Flat normalizado por media o mediana, con su flat-dark o bias.
- **Corrección por región de overscan**: la región se toma de `BIASSEC` y `TRIMSEC` o se define a mano. Se resta una constante, una mediana por fila o un ajuste polinómico, y después se recorta la región.
- Mapa de píxeles malos y corrección cosmética de píxeles calientes y fríos por σ.
- Asignación automática de masters por `IMAGETYP`, filtro, exposición, temperatura y binning, con tolerancias configurables.

- **Equipo (0.13, `core/camchar`, `ui/equipo.c`):** curva de transferencia de fotones con pares de flats emparejados por EXPTIME (el segundo se escala al nivel del primero antes de restar); varianza con recorte a 5σ; ganancia por mínimos cuadrados por el origen de σ² − σ²_lectura contra S, pesado 1/S², con los puntos bajo el 80 % de la meseta; la meseta es la señal más alta cuando la varianza cae más de 15 % después del pico. Corriente oscura por pendiente señal-tiempo en cada temperatura (grupos de 1 °C) y ln(tasa) contra T para la duplicación. Para no tener todo en memoria, la ventana lee cada archivo y se queda con el recuadro central (2L × 2L, L ≤ 512). Mapa de FWHM con el seeing (elipticidad hasta 0.7) más momentos para el ángulo; plano por mínimos cuadrados con rechazo a 3 MAD; curvatura como cociente de las medianas de las esquinas (r > 0.7) y del centro (r < 0.3). Viñeteo: medianas por bloques de ~200 por lado, cuadrática 2D para el centro óptico, normalizado al percentil 99.5.

### 10.3 Geometría y aritmética
- Recorte, binning, rotación de 90° y 180°, rotación arbitraria, espejo, desplazamiento subpíxel y remuestreo (bilineal, bicúbico, Lanczos-3).
- Operaciones con constantes o entre imágenes: + − × ÷, normalizar, pedestal, recorte de valores y combinación de pesos.
  **Hecho en la 0.13** (`core/pixmath`, `ui/pixmath.c`): una cuenta escrita con letras para las imágenes abiertas. Análisis descendente recursivo a un árbol; evaluación por tramos de 16384 píxeles (cada nodo tiene su búfer), así la memoria extra no depende del tamaño salvo en las funciones de toda la imagen que necesitan un plano (median, bg, noise). Las reducciones se calculan antes, de adentro hacia afuera y por canal. Dividir por cero da NaN. `--calc` por línea de comandos.

### 10.4 Alineado y apilado (cielo profundo)
- Alineado por estrellas: detección, emparejado por triángulos y transformación por semejanza o afín. Usa el núcleo común con Astrographia.
- Alineado por una estrella o por centroide manual.
- Combinación: media, mediana, sigma-clip, kappa-sigma, winsorizado, rechazo de mín/máx y promedio pesado por SNR o por FWHM.

### 10.5 Blink
- Recorre la Mesa o una selección, previamente alineadas, con intervalo ajustable.
- Teclas: espacio para el cuadro siguiente, B para reproducir o pausar.
- Modo diferencia (imagen − referencia) para resaltar objetos que se mueven o varían.
- Usa el histograma relativo para que todos los cuadros se vean igual.

### 10.6 Fotometría
- **Apertura:** radios fijos, o en múltiplos de la FWHM de cada imagen. Medición de una o varias estrellas en toda la serie. Tabla exportable.
- **Diferencial y curvas de luz:**
  - Una variable, un ensemble de comparaciones y una estrella de chequeo.
  - Δm y su error propagado.
  - Tiempos a mitad de exposición en JD_UTC, HJD y BJD_TDB.
  - Gráfico de la curva con el chequeo debajo como control.
  - Exportación a CSV y al formato extendido de AAVSO.
- **Extinción y transformación**, con imágenes con filtro:
  - Las magnitudes de catálogo de las estándares se ingresan a mano o se importan de CSV; más adelante, desde catálogos online por el núcleo común.
  - Modelo por filtro, con *x* el índice de color (por ejemplo B − V) y *X* la masa de aire:

        m_inst − M = Z + k′·X + k″·X·x + ε·x

  - Ajuste por mínimos cuadrados con rechazo de valores atípicos.
  - Gráfico de Bouguer (m_inst − M contra X), residuos y tabla de coeficientes con errores.
  - Modo simple: solo k′ y Z con una o varias estrellas a distintas masas de aire.
  - Los coeficientes de una noche se guardan y se aplican después para reducir la fotometría al sistema estándar.

### 10.7 Filtros
- **Paso bajo:** gaussiano (σ ajustable), caja y mediana (3×3 hasta 15×15).
- **Paso alto:** original − paso bajo, máscara de enfoque (radio, cantidad, umbral), laplaciano y Sobel/gradiente.
- **Morfológicos:** mínimo, máximo, apertura y cierre.
- **Kernels del usuario:** matriz de hasta 15×15 escrita en una grilla o pegada como texto, con normalización opcional por la suma. Se guardan con nombre en `~/.local/share/photometria/kernels/`.
- **Frecuencia (FFT):** paso bajo, paso alto y paso banda, ideal, Butterworth o gaussiano, con vista del espectro de potencia.
- **Wavelets à trous** (B3-spline, 6 capas o más) con un deslizador de ganancia y otro de umbral de ruido por capa, como RegiStax.
- **Otros:** Larson-Sekanina y gradiente rotacional (cometas), y deconvolución Richardson-Lucy con PSF gaussiana, de Moffat o medida de una estrella.

### 10.8 Análisis gráfico
- **Línea de corte:** se traza con el mouse y se grafica el perfil de intensidad, con ancho promediado ajustable. Exportable.
- **Perfil radial** de una estrella con ajuste de gaussiana y de **Moffat** (FWHM, β, elipticidad, ángulo y residuos).
- **Gráfico 3D** de un área: malla o superficie sombreada con Cairo, rotable con el mouse, con escala lineal o logarítmica.
- **Contornos** del área o de toda la imagen. **Mapa de isofotas (0.13, `ui/contourmap.c`):** gráfico de curvas de nivel con ejes, leyenda y exportación vectorial (Cairo PDF y SVG); la imagen se agrupa en bloques hasta 1200 px de lado antes de trazar. Niveles en σ sobre el fondo (con el primer nivel tomado del pico si el cielo no tiene ruido), entre dos valores o a mano.
- **Estadística de región:** rectángulo o círculo, con media, mediana, σ, mín, máx y fondo con sigma-clip.

Todos los gráficos usan un **único widget de gráficos propio** en Cairo: el mismo para histograma, perfiles, curvas de luz y Bouguer.

### 10.9 Color y planetaria
- **Color:** debayer (RGGB, BGGR, GRBG y GBRG, según `BAYERPAT` o configuración), bilineal primero y VNG después. Separar y unir canales, LRGB, balance de blanco y **alineado de canales R, G y B** para corregir la dispersión atmosférica en planetas.
  **Hecho en la 0.13** (`core/rgb`, `ui/rgb.c`): combinar R, G, B y L con corrimientos estimados por correlación de fase (recuadro de hasta 512² centrado en el brillo, ventana de Hann, pico refinado con parábola y luego dos vueltas corriendo la imagen y midiendo el resto, porque la parábola está sesgada hacia el píxel entero), por estrellas o por centro de brillo; fondo restado; balance con la mediana de los cocientes de flujo de las estrellas sin saturar; LRGB escalando L por mínimos cuadrados a la luminancia del RGB. Alinear los canales de una color y separar canales. El debayer queda para la etapa 1 de astrofotografía.
- **Ajustes que cambian los datos (0.13, `core/adjust`, `ui/adjust.c`):** escala (lineal, log, potencia, exponencial, asinh, MTF, ecualización, CLAHE de Zuiderveld con 256 casilleros e interpolación bilineal entre celdas), gamma, niveles de salida, curvas (Fritsch-Carlson o rectas) por canal, brillo, contraste, balance y saturación (mezcla con la luminancia Rec. 709). En color la escala puede ir sobre la luminancia multiplicando los tres canales por L′/L (como asinh de Lupton), bajando el factor si un canal se pasa de 1 para no cambiar el tono. La vista previa trabaja sobre una copia de hasta 420 px; CLAHE usa celdas por lado y no píxeles, así la vista previa y el resultado coinciden.
- **Secuencias planetarias (BMP, SER o FITS):**
  1. **Calidad de cada cuadro:** varianza del laplaciano, Brenner o energía de gradiente, sobre el disco o una región. Gráfico de calidad por cuadro.
  2. **Cuadro de referencia:** el mejor, o un promedio de los N mejores.
  3. **Alineado:** centro de brillo con umbral (planeta entero) o correlación de fase por FFT. Más adelante, alineado multipunto.
  4. **Selección:** mejor N % o mejores N cuadros.
  5. **Apilado** con pesos por calidad y después wavelets.

---

## 11. Arquitectura del código

```
photometria/
├── core/        ← común con Astrographia (C99 + libm, sin GTK ni GLib)
│   ├── fits.c       lectura y escritura FITS defensiva
│   ├── header.c     tarjetas, validación, HISTORY
│   ├── image.c      Image { w, h, nchan, float *data, Header *hdr }
│   ├── stats.c      estadística con NaN, sigma-clip, percentiles
│   ├── detect.c     fondo por malla, detección y centroides
│   ├── psf.c        momentos, gaussiana 2D y Moffat
│   ├── wcs.c        TAN/TPV
│   ├── timeconv.c   JD, UTC, TT, TDB, HJD, BJD
│   └── site.c       altura, acimut y masa de aire
├── proc/        ← operaciones (C puro, sin GTK)
│   ├── calib.c  arith.c  geom.c  align.c  stack.c
│   ├── filter.c  kernel.c  fft.c  wavelet.c  deconv.c
│   ├── phot.c  diffphot.c  extinct.c
│   ├── color.c  quality.c  planetary.c
│   └── ops.c        tabla de operaciones y lenguaje de comandos
├── io/          bmp.c  ser.c  export.c (PNG/JPG/BMP con GdkPixbuf)
├── ui/          GTK2: ventana, lienzo, mirilla, histograma,
│                widget de gráficos, editor de cabecera, diálogos
├── cli/         main sin ventana: --run, --batch, --info, --export
├── tests/       imágenes sintéticas y pruebas por operación
└── docs/        DISEÑO.md, operaciones.md, teclas.md
```

- `core/` y `proc/` compilan y se prueban **sin GTK**. Eso deja abierta una interfaz en Motif y hace que la línea de comandos sea un binario chico.
- El núcleo común se comparte con Astrographia como **subárbol git** de un repo `sculptor-astro-core`, o se copia del primer programa que lo tenga. La decisión se toma cuando arranque el segundo programa.

---

## 12. Robustez y validación

- **Lector FITS defensivo:**
  - Se verifica que *ancho × alto × bytes* no desborde y coincida con el tamaño del archivo.
  - Se aceptan cabeceras con pequeñas violaciones del estándar (comillas, espacios o fin de bloque), con aviso en el registro.
  - Nunca se lee fuera del archivo.
- **Escritura atómica:** se escribe a un temporal y después se renombra, así una cancelación o un corte de luz no deja archivos a medio escribir.
- **Sesión con autoguardado** y recuperación al abrir después de un cierre inesperado.
- **NaN** como máscara: toda la estadística y todas las operaciones los respetan.
- **Pruebas con imágenes sintéticas:**
  - Estrellas gaussianas o de Moffat de flujo conocido con ruido de Poisson: se verifica que flujo, centroide, FWHM y SNR caigan dentro del error esperado.
  - Ida y vuelta de lectura y escritura FITS sin cambios.
- **Herramientas:** compilar las pruebas con `-fsanitize=address,undefined`, pasar valgrind, y hacer fuzzing del lector FITS y BMP con archivos corruptos.
- **Validación externa:** medir las mismas imágenes con MaxIm DL, AstroImageJ o IRAF (`phot`) y comparar flujos, SNR, masa de aire y BJD (contra el calculador en línea de Eastman et al.).

---

## 13. Hoja de ruta

| Versión | Contenido |
|---|---|
| **0.1 Visor** ✔ | Lectura y escritura FITS, lectura BMP, exportación PNG/JPG/BMP, lienzo con zoom y paneo, **histograma** completo (zoom, presets, aplicar a todas), **mirilla** en tiempo real, **editor de cabecera**, registro de sesión |
| **0.2 Fotometría de apertura** ✔ | Herramienta de aperturas, tabla de mediciones, perfil de cámara (ganancia, ruido de lectura, saturación), estadística de región |
| **0.3 Calibración y lote** | Masters, calibración, aritmética, geometría, **tabla de operaciones y scripts**, modo lote por streaming, deshacer |
| **0.4 Alineado, apilado y blink** | Detección y triángulos, combinación por franjas, blink normal y de diferencia |
| **0.5 Diferencial** | Ensembles, tiempos HJD y BJD, masa de aire, curvas de luz, AAVSO |
| **0.6 Extinción** | Estándares, Bouguer, k′, k″, ε y Z, aplicación de coeficientes |
| **0.7 Filtros** | Estándar, kernels del usuario, FFT, wavelets, deconvolución |
| **0.8 Análisis** | Líneas de corte, perfiles radiales con Moffat, 3D, contornos |
| **0.9 Color y planetaria** | Debayer, canales, SER, calidad, referencia, alineado, apilado, alineado de canales RGB |
| **1.0** | Estabilización, manual y validación completa |

---

### Estado de la 0.1 (30-nov-2026)

Hecho: lector y escritor FITS propios (−32, 16, 32; color NAXIS3 = 3; tolerante a archivos truncados), lector BMP 8/24/32 bits, exportación PNG/JPG/BMP, mesa con ventanas internas (cascada, mosaico, maximizar, enrollar, enlazar vistas), histograma con zoom, presets, curvas y "aplicar a todas" (absoluto o relativo), mirilla con lupa y medición en tiempo real (centroide, FWHM, elipticidad, fondo con sigma-clip por MAD, flujo, SNR por ecuación CCD o empírica, magnitud, saturación), tabla de mediciones con exportación CSV, editor de cabecera con validación, registro de sesión, visión nocturna, tema clásico, línea de comandos (`--info`, `--stats`, `--header`, `--phot`, `--export`, `--tofits`). Pruebas con imágenes sintéticas, AddressSanitizer y fuzzing de los lectores.

Quedó para más adelante: la estadística de región con rectángulo, el modo lote y los scripts (0.3), el deshacer.

### Estado de la 0.2 (1-dic-2026)

Además de lo previsto (aperturas, perfil de cámara), a pedido se adelantaron partes de la 0.4, la 0.7 y la 0.8:

- **Análisis (0.8):** corte de intensidad con el botón derecho (línea movible, ancho promediado), perfil radial con ajuste de Moffat y gauss (Levenberg-Marquardt), gráfico 3D rotable de un rectángulo.
- **Telescopio y cámara:** escala en ″/px desde la cabecera (FOCALLEN, XPIXSZ) o la configuración; todo en segundos de arco. Configuración en `~/.config/photometria/photometria.conf`.
- **Punto cero:** calibración con magnitudes de catálogo escritas en la tabla de Fotometría (sin extinción ni color todavía; eso es la 0.6).
- **Filtros (0.7, la parte clásica):** gaussiano, media, mediana, mín, máx, paso alto, máscara de enfoque, laplaciano, Sobel y kernel del usuario.
- **Alineado y combinación (0.4):** por estrellas (triángulos, semejanza), por punto marcado, objeto en movimiento (interpolado por DATE-OBS) y centro de brillo; combinación media, mediana, suma y sigma-clip. Por ahora en memoria (para series de 10 a 15 imágenes); la versión por franjas para lotes grandes sigue en la 0.4.
- **Interfaz:** lupa con zoom, imagen a pantalla completa (F8), panel derecho que se puede achicar.

Las operaciones de esta versión todavía no pasan por la tabla de operaciones (§9).

### Estado de la 0.3 (1-dic-2026): calibración

- Ventana **Calibración** (Ctrl+B) con pestañas Bias, Dark, Flat y Light (imágenes de la sesión o archivos del disco), overscan (BIASSEC o a mano; constante, por línea o polinomio con rechazo; recorte TRIMSEC/DATASEC), combinación (mediana, promedio, sigma-clip κ), escalado del dark, normalización del flat, flat mínimo.
- Secuencia según IRAF ccdproc y la guía de astropy ccdproc: overscan y recorte → master bias → master dark sin bias (escalable) → master flat (cada flat − B − D·t/t_D, normalizado por su mediana) → (L − B − D·t_L/t_D)/F. Sin bias ni overscan, el dark incluye el bias y no se escala.
- Masters por franjas con lector FITS por filas (`PmFitsReader`), presupuesto de 256 MB.
- Controles de tamaño (después del recorte), binning, filtro y exposición; palabras clave OVERSCAN, TRIM, ZEROCOR, DARKCOR, FLATCOR, DARKTERM.
- Un master ya armado (IMAGETYP «Master …») se usa tal cual.
- Pendiente para más adelante: mapa de píxeles malos, corrección cosmética, flat-darks separados, optimización del escalado del dark.
- Interfaz: el gráfico del corte se abre al soltar; la tabla de mediciones pasa a una ventana (F); panel derecho más angosto.

### Estado de la 0.4 (1-dic-2026): seeing

- **Medir seeing** (`core/seeing.c`): detección, descarte de saturadas (pico ≥ límite), SNR baja, borde, vecinas a menos de 4 FWHM, elipticidad alta, ajustes malos y atípicos (3 MAD); Moffat por estrella; perfil promedio normalizado en anillos de 0.25 px con ajuste de Moffat y gauss. Resultado principal: FWHM del perfil promedio. Por imagen o para todas las Light (FWHM en función de la hora). Marcas en la imagen, CSV, registro.
- **Escala de placa** (`pm_arcsec_per_px`): WCS (CD/CDELT) → FOCALLEN·XPIXSZ, PIXSCALE, SECPIX → escala directa de la configuración → focal y píxel de la configuración. La app de astrometría escribirá el WCS, que pasa a ser la fuente preferida.

### Estado de la 0.5 (1-dic-2026): series y curva de crecimiento

- **Serie de imágenes** (`core/series.c`, `ui/series.c`, Procesar → Serie, Ctrl+R; o `photometria --serie *.fits`): al agregar se leen solo las cabeceras y se ordena por hora. «Analizar» lee cada cuadro una vez (calibrado al vuelo con los masters de la ventana de calibración, si se marca) y guarda: miniatura de 8 bits reducida a ≤ 400 px (120 KB; 200 cuadros ≈ 25 MB), transformación a la referencia por triángulos (sin remuestrear), estrellas emparejadas y rms, FWHM (Moffat de las 15 más brillantes), fondo y transparencia relativa (mediana del cociente de flujos de las 20 estrellas más brillantes de la referencia, por segundo de exposición). La imagen completa se libera antes de pasar a la siguiente.
- Tabla con exclusión por cuadro (casilla o tecla X), «Excluir malos» por transparencia, FWHM relativo a la mediana o falla de alineado; película de miniaturas (alineadas solo para la vista, vecino más cercano), gráfico de FWHM, transparencia, fondo, masa de aire o rms en función de la hora UT; abrir un cuadro completo (doble clic) o uno de cada N (hasta 24 ventanas); guardar y abrir la lista (`.pmseries`, texto); exportar la tabla con las transformaciones a CSV.
- Velocidad: unos 0,3 s por cuadro de 800×600 (120 cuadros en 37 s en la máquina de prueba). Lo que más pesa es el ajuste de Moffat por estrella para el FWHM.
- **Curva de crecimiento** (`core/growth.c`, `ui/growth.c`, Procesar → Curva de crecimiento, Ctrl+U): con las estrellas que pasan los filtros del seeing y además están aisladas (ninguna detección a menos de 9 FWHM), fracción del flujo encerrada en radios de 0,25 a 5 FWHM, normalizada a la apertura de 5 FWHM con fondo en el anillo de 6 a 9 FWHM. Mediana y 1,4826·MAD entre estrellas; tabla a 1, 1,5, 2, 2,5, 3 y 4 FWHM con fracción, pérdida y corrección Δm = 2,5·log₁₀ f; SNR en función del radio para la estrella típica y para una 10 veces más débil (ecuación CCD, o σ del anillo si no hay ganancia) y el radio que la maximiza (Howell 1989). El radio elegido pasa a la mirilla, que muestra la corrección de apertura mientras se mide sobre esa imagen.

### Estado de la 0.6 (1-dic-2026): magnitud límite

- **Análisis de magnitud límite** (`core/limmag.c`, `ui/limmag.c`, Procesar → Magnitud límite, Ctrl+M). Detección por filtro adaptado (gaussiana de σ = FWHM/2.355; umbral en σ de la imagen filtrada, por defecto 4) con máximos locales, posición subpíxel por parábola y fusión a menos de 0,8 FWHM; segunda pasada sobre el residuo de restar gaussianas de las fuentes medidas (estilo DAOPHOT). Fotometría de apertura k·FWHM (1,5) sobre la imagen original; las de la segunda pasada, sobre el residuo. Saturación de la configuración o, si falta, 0,98 del máximo cuando se repite.
- **ZP:** estrellas de la tabla de mediciones de esa imagen con magnitud de catálogo, y/o un CSV importado (x, y FITS, magnitud). Emparejado a menos de máx(1,5 px, 0,5 FWHM); se usan las de SNR ≥ 50 si hay tres, si no las de SNR ≥ 20, si no todas; rechazo previo por mediana y 5·MAD (mínimo 0,15 mag) y promedio pesado por 1/(σ² + 0,02²) con recorte a 3σ. Sin estrellas: ZP de la mirilla trasladado a esta apertura con la diferencia medida en las brillantes aisladas; sin nada, ZP nominal 25.
- **Límites:** recta log₁₀ n = a + b·m pesada por n en los intervalos brillantes hasta 0,75 mag antes del codo (pendiente fija 0,35 si no alcanza); 50 % de completitud donde cuentas/modelo (suavizado en 3 intervalos) baja de 0,5; codo = máximo de la distribución diferencial; m(SNR = k) por la mediana de log SNR por intervalo y por la ecuación CCD con la σ del cielo medida; completitud directa con el catálogo (intervalos de 0,5 mag) si hay ocho o más estrellas; SNR mediana de las detecciones justo sobre el umbral; brillo del cielo μ = −2,5 log(B/t/s²) + ZP + pérdida de la apertura frente a 5 FWHM.
- **Comparar umbrales** (umbral ± 1 σ, contando todas las detecciones con SNR ≥ 1), con las acumuladas superpuestas.
- Origen: práctica de determinación de la magnitud límite con SExtractor en el 35 cm del OALM (calibración por el offset ⟨V_cat − M_sex⟩ con una decena de estrellas, acumulada para tres umbrales). Correcciones respecto de esa práctica: la acumulada se grafica como log N contra m (no log–log contra log m); la relación SNR = THRESH·√MINAREA solo vale para una fuente plana sobre el área mínima, acá se mide la SNR real de lo que pasa el umbral; el límite se define con un criterio cuantitativo (50 % de completitud y SNR = 5) en lugar de leer «dónde empieza a achatarse» la acumulada, que cae más allá del 50 %.

### Estado de la 0.7 (1-dic-2026): calibración fotométrica estándar

- `core/stdcal.c`, `core/airmass.c`, `ui/stdcal.c` (Calibración → Calibración fotométrica estándar). Ecuación por banda m_inst − M = Z + k′·X + ε·c + k″·X·c, mínimos cuadrados pesados por 1/(σ² + 0.01²) con rechazo por MAD (κ = 2.5 por defecto) y errores escalados por √χ²_red. Avisos cuando el rango de X (< 0.1) o de color (< 0.2) no alcanza para ajustar k′ o ε.
- Métodos: un campo a varias alturas, o varios campos (hasta 8) a distintas alturas. Sin catálogo y con un solo campo: Bouguer diferencial (m_ij = a_i + k′·X_j, se ajusta la pendiente común).
- Catálogo CSV por campo (id, x, y FITS de la primera imagen, magnitudes y colores; los colores completan magnitudes). Alineado de las demás imágenes por triángulos sin remuestrear; apertura k·FWHM de cada imagen (2.5 por defecto), con recentrado; se descartan saturadas y las que se van a una vecina.
- Banda desde FILTER («Johnson V» → V, «Rc» → R, «I_c» → I), corregible. Masa de aire de AIRMASS o con Hardie (1962) y el tiempo sidéreo, desde OBJCTRA/OBJCTDEC, SITELAT/SITELONG o el sitio de la configuración (`[sitio]`, longitud este positiva).
- Inversión (como `invertfit`): por estrella, sistema lineal M_b + (ε_b + k″_b·X̄_b)(M_A − M_B) = ⟨m − Z − k′X⟩ en todas las bandas; si falta una banda del color, el color del catálogo.
- Exportación de coeficientes y de todas las mediciones. Pendiente: aplicar los coeficientes a la tabla de mediciones y a las series; catálogos de estándares precargados (Landolt 2009, Stetson) e identificación por coordenadas cuando haya WCS.
- **Ayuda → Referencias y métodos**: `docs/REFERENCIAS.md` se incluye en el binario al compilar (`ui/refs.inc`, generado con sed).

### Estado de la 0.8 (1-dic-2026): WCS y región con estadística

- **Resolver placa** (`core/platesolve.c`, `ui/solve.c`, Analizar → Resolver placa, Ctrl+P). Usa el núcleo común Sculptor Astro Core, subárbol en `core/sac/` (catalog, plate, photband, wcs, match, hdrfix): `core/sac_host.h` le da el PmHeader de Photometria como su `Header` (`-DSAC_HOST_HEADER`) y la estructura Star viene de `core/sac/star.h`. Detección de Photometria (300 más brillantes, coordenadas −0.5 para la convención de Astrographia), catálogo Gaia DR3 por VizieR, paquetes `.uast` de Uranographia o CSV; propagación a la época de la imagen; `plate_solve` + `plate_to_sip` + `wcs_to_header`. Antes de escribir se borran CDELT/CROTA/PC/PV y SIP anteriores. Configuración en `~/.config/photometria/astrometria.conf`.
- Con WCS la mirilla muestra α y δ (`pm_pix2sky`).
- **Región con estadística** (`ui/region.c`): botón izquierdo arrastrado = rectángulo fijo con estadística en el panel Región; clic = borrarlo (si no hay región, el clic sigue fijando la medición). Paneo solo con el botón del medio o las flechas.
- Núcleo común: desde el 7-dic-2026 es el repo `sculptor-astro-core`, como subárbol en `core/sac/` (`git subtree pull --prefix=core/sac … main --squash`). Los arreglos se hacen ahí, no en la copia.

### Estado de la 0.9 (1-dic-2026): isofotas, cometas y deconvolución

- `core/contour.c`: cuadrados marchantes con resolución de puntos de silla por el promedio de la celda; niveles logarítmicos o lineales desde k·σ hasta el 95 % del pico; imagen en bandas. `ui/isophote.c`: ventana de isofotas (caja alrededor del centroide, fondo del anillo, forma de cada isofota por segundos momentos de los píxeles por encima del nivel: área, radio equivalente, e = 1 − b/a, ángulo desde +y hacia +x) y curvas sobre toda la imagen con suavizado gaussiano opcional.
- `core/comet.c`: Larson-Sekanina simétrico B = 2A(r,θ) − A(r−Δr, θ−Δθ) − A(r−Δr, θ+Δθ) con interpolación bilineal; (A − fondo)·ρ; (A − fondo) / mediana por anillos de 0.5 px; centro de brillo (máximo suavizado 3×3 + centroide 5×5).
- `core/deconv.c`: FFT 2D radix 2 propia (float, márgenes de al menos el radio de la PSF con el borde repetido); Richardson-Lucy con fondo, u ← u·Pᵀ⊛[d/(P⊛u + b)], positividad con piso 10⁻³σ. PSF gaussiana, Moffat o una estrella (caja con fondo restado por la mediana del borde). Memoria: unas 20 veces la imagen rellenada a potencia de 2.
- Advertencias en los diálogos: Larson-Sekanina y RL generan artefactos y no sirven para medir.

### Estado de la 0.9.1 (1-dic-2026): menú de la sesión

- Lista de la sesión con selección múltiple y menú contextual (`ui/app.c`, `on_session_button`): sobre un grupo actúa en todos sus hijos; sobre filas elegidas, en esas. Cerrar usa `pm_doc_close(doc, force)` (`ui/mdi.c`) con una sola pregunta por los cambios sin guardar; minimizar con `pm_win_set_shaded`.
- Master desde la sesión: `pm_calib_make_master(k, docs)` (`ui/calibui.c`) reemplaza la lista k de la ventana de calibración por esas imágenes, arma antes los masters anteriores (`build_one`) y abre el resultado. Alinear y Combinar reciben la selección con `pm_process_preselect`.
- La estadística de la región vive en la mirilla (un GtkNotebook sin pestañas: página 0 apertura, página 1 región; `pm_mirilla_show_region`). Exportación a .txt y copia al portapapeles en `ui/region.c`.
- Mirilla: apertura, gap y espesor del anillo en la ventana (por dentro siguen r_ap, r_in = r_ap + gap, r_out = r_in + espesor; la configuración y la línea de comandos usan los radios). `[` `]` mueven la apertura conservando gap y espesor; `{` `}` cambian el gap. La casilla del centroide va debajo de la lupa.
- Panel derecho: sin ancho mínimo fijo; los spin buttons de GTK 2 piden ancho según el rango, así que se fija con `gtk_widget_set_size_request`. Queda en unos 240 px.

### Estado de la 0.9.2 (1-dic-2026): portabilidad

- Objetivo: compilar en Slackware 15.0 de 32 bits y en los BSD (NetBSD en particular), con gcc o clang.
- `CPPFLAGS += -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE` (off_t de 64 bits en 32 bits); offsets de archivo siempre en off_t o uint64_t, nunca en long ni size_t.
- FITS con BITPIX 64 y BLANK en int64_t (long es de 32 bits en i386). Lectura byte a byte en big-endian: independiente del orden de bytes de la máquina.
- `install` sin `-D` (GNU); el Makefile necesita GNU make en los BSD. Carpeta de datos: /proc/self/exe, /proc/curproc/exe, PHOTOMETRIA_DATA o DATADIR.
- Revisión con clang -Wall -Wextra: sin avisos. Falta probar en una máquina i386 y en NetBSD reales.

### Estado de la 0.10 (3-dic-2026): fotometría diferencial por lote

- `core/diffphot.c`, `ui/diffphot.c` (Procesar → Fotometría diferencial, Ctrl+D). Usa la serie compartida con la ventana Serie (`pm_series_shared()`): cabeceras, transformaciones a la referencia, FWHM, fondo y masa de aire. Escala a cientos de cuadros: la ventana tiene un solo `PmImage` cargado (el mostrado) y medir lee cada cuadro una vez y lo libera.
- Estrellas (hasta 32) en coordenadas de la referencia; la posición en cada cuadro es la transformación inversa, recentrada con `pm_centroid` dentro de máx(r_ap, búsqueda). Si falla o se va más lejos que la búsqueda: PERDIDA y se mide en la posición prevista. Correcciones manuales por cuadro y estrella (`ovx`, `ovy`). Banderas OK, SAT, LOST, EDGE, MANUAL.
- Mediciones en una tabla cuadros × 32 de `PmDpMeas` (posición, flujo, error, cielo, pico: 25 bytes; 1000 cuadros ≈ 0,8 MB). Agregar una estrella deja pendiente solo esa columna: las curvas de las otras siguen; cambiar aperturas o realinear borra todo.
- Curva: zp por cuadro = promedio pesado (1/σ²) de m_inst,c − m_ref,c sobre las comparaciones usables; m_ref,c = catálogo si todas lo tienen, si no la mediana de la serie, y entonces Δm = m_v − zp − M_ens con M_ens = −2,5 log Σ 10^(−0,4·m_ref,c). Así una comparación que falta en un cuadro no mueve la curva.
- HJD con el Sol de baja precisión de Meeus (cap. 25), Δ = −(r/c)·(Ŝ·n̂); coincide con astropy en < 1 s. Coordenadas del campo de OBJCTRA/OBJCTDEC o RA/DEC de la referencia.
- Vista: el cuadro se dibuja con la matriz de Cairo superficie → cuadro → referencia → pantalla (no se remuestrea a memoria), con estiramiento sqrt entre fondo − 2σ y fondo + Nσ. Aperturas medidas en trazo lleno, previstas en trazo cortado; problema = cruz roja.
- Blink a 1×, 2×, 5× y 10× del intervalo de la ventana principal, solo por cuadros alineados y no excluidos.
- La curva va en una **ventana aparte** («5. Curva de luz…», G; se abre al terminar de medir): la ventana principal queda para la imagen, las listas y mensajes cortos. Arriba la variable (estadística en el título: puntos, duración, amplitud entre los percentiles 2 y 98, error típico); abajo, a elección, chequeo, comparaciones (cada una con `pm_dp_curve`, que la saca de su propio ensamble, apiladas con un paso de máx(0,02, 6·rms mediano)), masa de aire, FWHM, fondo o transparencia. El `PmPlot` ganó modo interactivo (opcional, los demás gráficos no cambian): lectura del punto bajo el cursor, clic que elige el punto (identificador = cuadro), zoom de caja con ejes x enlazados, doble clic para ajustar, barras de error, cruces, punto destacado, título y nota, y `pm_plot_render` para componer el PNG de los dos gráficos.
- **Períodos** (`core/period.c`, `ui/period.c`): Lomb-Scargle generalizado con media flotante y pesos 1/σ² (Zechmeister y Kürster 2009), FAP = 1 − [1 − (1 − p)^((N−3)/2)]^M con M ≈ (f_max − f_min)·T; PDM de Stellingwerf (1978) con 10 intervalos y 2 cubiertas; barrido de series de Fourier de orden m por mínimos cuadrados pesados (Harris et al. 1989), 1 − χ²/χ²₀. Grilla en frecuencia con paso 1/(N·T) (sobremuestreo N = 10, hasta 200 000 frecuencias, en tramos de 2000 con barra de progreso y Cancelar); P mín. por defecto máx(2·cadencia, 0,02 d), P máx. la duración (≤ 30 d). Los 12 mejores extremos locales se afinan con 400 pasos en ±1 paso de grilla. Clic en el gráfico: sube por la curva hasta el pico. Clic derecho (gráfico o lista): P, 2P o P/2 a la curva de luz, con T0 = máximo de brillo del ajuste de Fourier. Prueba sintética: 3 noches, P = 0,3127 d; LS, PDM (P o 2P) y Fourier al 0,5 %, afinado al 0,05 %, amplitudes del ajuste.
- Curva en **fase**: x = frac((HJD − T0)/P), uno o dos ciclos; ajuste de Fourier (orden 0–8) superpuesto en fase o en tiempo, con amplitud pico a pico y rms; panel inferior «Residuos del ajuste». Comparaciones apiladas unidas con línea (en fase, puntos) y con el nombre a la derecha (`PmPlotSeries.tag`).
- **Varias noches**: curva por noche en `.pmcurve` (texto: `night`, `comps`, `scale catalog|ensemble`, `pt NOMBRE HJD Δm σ X`; `pm_dp_save_curve`, `pm_curve_load`), con la fecha de la noche = día civil de UT − 12 h (`pm_night_label`). Hasta 16 noches; panel «Noches» en la ventana de la curva con color, casilla, N y cero. Con otras noches a la vista el eje x pasa a HJD (o JD) desde el día de la primera. Ceros: `pm_fourier_fit_nights` agrega una columna indicadora por noche (la primera a la vista es la referencia) al ajuste de Fourier; `pm_fourier_scan_nights` hace el barrido con los ceros libres (χ²₀ = solo los ceros). Lomb-Scargle y PDM: cada noche centrada en su promedio pesado. Prueba: tres noches con ceros +0,05 y −0,08 → recuperados a 0,004; la noche de la fecha.
- **Objeto móvil** (`PmDpStar.moving`, `t1`, `x2`, `y2`, `t2`): dos puntos en la referencia con su JD; en cada cuadro, interpolación lineal por la hora (`pm_dp_moving_pos`) y después la transformación inversa del cuadro, con recentrado como cualquier estrella. Se guarda en el `.pmdiff` (`move NOMBRE t1 x2 y2 t2`). Mezclas (`PM_DPF_BLEND`, no usables): el móvil a menos de r_out + r_ap de otra estrella marcada (las dos), y, antes de medir, se detectan estrellas en la referencia (5σ) a menos de 40 px de la traza, con al menos el 2 % del flujo del móvil; cuando el móvil está a menos de r_ap + 2·FWHM de una, ese cuadro queda mezclado (una lectura extra de la referencia). Interfaz: rol «Móvil (A)»: primer clic crea A1 en t1; un clic en un cuadro a más de 2 min con A1 elegida pone el segundo punto; traza punteada; medir avisa si falta el segundo punto.
- Curva de un móvil: tiempos en JD (no HJD); tiempo de luz Δ·0,0057755 d y magnitud reducida −5·log10(r·Δ), con r, Δ, α por noche (fila «Asteroide» para esta serie; `geom r Δ α` y `moving NOMBRE` en el `.pmcurve`, que ahora lleva también el JD de cada punto). La variación con el ángulo de fase entre noches queda absorbida por el cero de cada noche. ALCDEF v2.3 (`pm_alcdef_block`): un bloque por noche, JD a mitad de exposición sin tiempo de luz, magnitudes sin reducir, DIFFERMAGS sin catálogo, PHASE, sitio y exposición; observador en `[observador]` de la configuración.
- **Fotometría PSF** (`core/psfphot.c`, método en `PmDpParams.method`): Moffat elíptico integrado en el píxel (5×5 submuestras), con derivadas analíticas. Forma por cuadro: ajuste individual de 8 parámetros (F, x, y, B, ln FWHM_a, ln FWHM_b, θ, γ = 1/β ∈ [0.01, 0.9]) a las comparaciones y el chequeo usables (o a estrellas brillantes aisladas detectadas si hay menos de tres) y mediana de la forma (el ángulo como mediana vectorial de 2θ). Con FWHM y γ la gaussiana es un borde suave y el FWHM no se pierde si β toca 100 (con β y α libres, el ajuste de una gaussiana se iba a FWHM 20 % más grandes). Grupos: estrellas marcadas y estrellas del campo junto a los móviles, unión simple a menos de 2R + 1; LM con flujo, posición (corrimiento ≤ 1.5 px) y fondo común, pesos σ²_cielo + (d − B)/g, píxeles saturados afuera; error del flujo de la covarianza por √χ²_red; qfit = Σ|residuo|/flujo en el disco de cada estrella. Radio de ajuste 3 FWHM (mínimo 4 px). Pruebas: forma (FWHM a 3 %, β, elipticidad, ángulo), par a 1.2 FWHM a 2–3 %, saturada a 5 % con las alas, serie diferencial (0.0012 mag contra 0.006 con apertura), móvil que cruza una estrella. BQ Ind (FWHM 2.1 px, estrellas brillantes aisladas): chequeo 0.0053–0.0059 contra 0.0041 con apertura; el modelo analítico no alcanza la PSF real de una imagen submuestreada. Siguiente paso posible: PSF empírica (ePSF) o tabla de residuos como DAOPHOT. Con PSF, las mezclas solo se marcan a menos de 1 FWHM.
- **Rayos cósmicos** (`core/cosmic.c`, `ui/cosmic.c`): L.A.Cosmic sin armar la imagen sobremuestreada: el laplaciano positivo de cada subpíxel de 2×2 es 2v − (vecino vertical) − (vecino horizontal), y L⁺ es el promedio de los cuatro. Ruido N = √(g·M5 + rn²)/g con la ganancia de la cabecera o la configuración; sin ella, √(σ_cielo² + (M5 − cielo)/g_ef) con g_ef = cielo/σ² (cielo y σ robustos de una muestra). S = L⁺/(2N), S′ = S − M5(S); estructura fina F = (M3 − M7(M3))/N con piso 0.01; rayo donde S′ > σ_clip y S′/F > f_lim; los píxeles saturados con al menos dos vecinos saturados no cuentan (centros de estrellas). Vecinos: una vuelta con S′ > σ_clip y otra con S′ > σ_frac·σ_clip. Dos pasadas, limpiando con la mediana de 5×5 entre una y otra. Grupos conexos de 8 vecinos; por rayo: caja, píxel máximo, fondo y σ (mediana y MAD de un anillo de 3 px alrededor de la caja, sin rayos), S/N del pico, flujo, centroide y nitidez máxima; ordenados por S/N, con un mapa de etiquetas por canal. Limpieza: los píxeles de los no descartados y un píxel alrededor pasan a la mediana de los vecinos que no son rayos (ventana de 5×5 que crece hasta 15×15 si hay menos de 5). Interfaz: una sola imagen por vez (la activa al detectar); círculos dibujados por `pm_cosmic_draw` en las ventanas de esa imagen mientras la ventana está abierta; `pm_cosmic_forget` al cerrarla; deshacer con una copia; umbral y f_lim en `[rayos_cosmicos]` de la configuración. Prueba: 300×300, cielo 500 ADU con Poisson (ganancia 1.5), 40 estrellas de FWHM 2.8 px y 40 rayos de 1 a 8 píxeles: 40 de 40 encontrados, ninguna estrella marcada, 41 candidatos; después de limpiar, la diferencia máxima con la imagen sin rayos es 71 ADU (ruido 18) y el flujo de las estrellas no cambia. Velocidad: ~2 s para 1024×1024.
- **Fringing** (`core/calib.c`, `PM_MASTER_FRINGE`, pestaña Fringing): patrón R en fracción del cielo, media 0. Se arma en dos pasadas: (1) cada imagen entera, con bias, dark y flat, da cielo y σ (`pm_stats_image`), FWHM (`pm_seeing_measure`) y estrellas a 5σ (`pm_detect_stars`); los corrimientos entre imágenes salen de `pm_match_stars` con las 60 más brillantes, y se eligen en orden las que están a ≥ `fringe_shift`·FWHM de todas las ya elegidas (si quedan < 3, todas); (2) por franjas de filas (256 MB), cada imagen elegida con las estrellas tapadas (radio `fringe_mask`·FWHM·(1 + ½ log₁₀(pico/10σ)), y lo que pasa de cielo + 8σ), pasada a (I − cielo)/cielo y combinada por mediana con ≥ 3 valores (≥ 2 si hay menos de 6). Después: fondo de gran escala (mediana de celdas de `fringe_bg` px, automático = ¼ del lado menor, mínimo 64, interpolada bilinealmente) restado, agujeros rellenados de afuera hacia adentro y media 0. Pares de control (Snodgrass y Carry 2013): en celdas de ~1/20 del lado menor, el máximo y el mínimo del patrón suavizado 3×3; quedan los de contraste ≥ ½ de la mediana. Escala en cada imagen calibrada: mediana de (I_a − I_b)/(R_a − R_b) con promedios 3×3, sin los pares con algún punto sobre cielo + 5σ; error 1.4826·MAD·1.2533/√n. Se resta s·R por canal. Cabecera `FRINGCOR`, `FRINGERR`; el master se guarda con `IMAGETYP = 'Master Fringe'` y al cargarlo se recalculan los pares. Prueba: 12 imágenes de 400×300 con un patrón curvo de 5 a 55 ADU sobre 1000 de cielo, ruido 8 y 25 estrellas con *dithering*: el patrón correlaciona 0.96 con el modelo y el rms del cielo queda en 8.0 ADU (antes, hasta 18.7); sin *dithering* se usan todas y se avisa. Los nombres Bias, Dark, Flat, Fringing y Light van siempre en inglés (decidido el 6-dic-2026).
- **Base para tránsitos** (`core/timescale.c`): BJD_TDB = JD_UTC + (TT − UTC) + (TDB − TT) + r·n̂/c, con r la Tierra baricéntrica (elementos medios J2000 de Standish para el baricentro Tierra-Luna, Júpiter, Saturno, Urano y Neptuno; el Sol se corre del baricentro por −Σmᵢrᵢ/(1+Σmᵢ)); sin el término del observatorio (≤ 21 ms). Contra ERFA (astropy, efemérides «builtin»), 300 fechas y direcciones al azar entre 1979 y 2047: 0.089 s como máximo, 0.03 s rms. Centelleo σ = 1.5 · 0.09 D^(−2/3) X^1.75 e^(−h/8000) (2t)^(−1/2) (D en cm) sumado en la curva (no en la medición, así cambiar el diámetro no obliga a medir de nuevo) al error de la variable y de cada comparación. Pesos de Broeg: w_q = 1/s_q², s_q la dispersión de la comparación q contra el promedio pesado de las demás, iterado hasta que los pesos cambian menos de 1e-4 (8 vueltas como máximo); el error del punto cero es 1/Σw de las usadas en el cuadro. β: mediana de σ_N/(σ₁/√N·√(M/(M−1))) para los N con N·cadencia entre 10 y 30 min. Pruebas: TT − UTC, BJD contra ERFA, centelleo a mano, β de ruido blanco 1.02 y con una ondulación de 40 min 1.52, y una comparación que varía 10 mmag con un error declarado de 1 mmag: pesa 3 % con Broeg y el rms fuera del tránsito baja de 4.3 a 2.5 mmag.
- **Borrar estrellas con la PSF** (`pm_dp_clean_image`, lista `PmDiffPhot.er`, hasta 64): cada estrella guarda su posición en la referencia y, si la referencia tiene WCS, AR y Dec; en un cuadro con WCS se ubica por el cielo (sirve aunque el cuadro no esté alineado) y si no, con la inversa del alineado. Al medir un cuadro: primero apertura sobre el original (posiciones y flujos de las comparaciones), después la PSF del cuadro con esas comparaciones, ajuste por grupos de las estrellas a borrar junto con las marcadas a menos de 2R + 2 FWHM (las marcadas no se restan), resta del modelo hasta max(8 FWHM, R + 2 FWHM) sobre una copia, y otra vez apertura (y PSF si es el método) sobre la copia. Si una estrella marcada queda a menos de 1.5 FWHM de una a borrar (un móvil encima), la posición de la estrella queda fija y su flujo también: eref · T_i, con T_i la mediana del cociente de flujos de las comparaciones contra la referencia y eref la mediana de flujo/T en los cuadros donde está aislada. Por eso la referencia se mide primero, y los cuadros tapados que se midieron antes de conocer eref se vuelven a leer al final (son pocos). Pruebas: asteroide encima (a 0.5 px) de una estrella tres veces más brillante: +0.0015 mag en ese cuadro, 12 de 12 cuadros en la curva (sin borrar, ese cuadro se descarta); posición por WCS a 0.02 px; el cuadro escrito deja < 1 % del flujo.
- **Actividad y Afρ** (`core/activity.c`, `ui/activity.c`): recortes interpolados (bilineal) centrados en la posición medida del objeto en cada cuadro, cielo restado y escalados por la transparencia relativa (mediana del cociente de flujos de las comparaciones contra el primer cuadro); recortes de comparaciones y chequeo normalizados a su flujo. Perfil con la mediana de cada anillo (las estrellas vecinas y las trazas no lo mueven) y modelo estelar simétrico hecho con ese perfil. Exceso = (F[1.5–3 FWHM]/F[<1 FWHM])_objeto − (…)_estrellas, con error del ruido del cielo del apilado y un piso de 0.5 %; extendido si > 3σ y > 3 %, dudoso si > 2σ y > 1.5 %. ZP del apilado = mediana de (cat + 2.5 log F + 2.5 log escala) y corrección de apertura de las comparaciones con el flujo total del apilado de estrellas a 5 FWHM. Afρ = (2 r Δ)²/ρ · 10^{0.4(m☉ − m)} con ρ en cm desde la escala de placa y Δ; m☉: V −26.74, R −27.15, B −26.09 (editable); Afρ(0°) con β·α. Pruebas: Afρ a mano, constancia con ρ para una coma 1/ρ ideal, objeto puntual (sin exceso, magnitud calibrada a 0.02) y con coma (exceso y fracción extendida).
- Pendiente: posiciones del móvil desde una efeméride (Horizons o elementos del MPC) en lugar de dos clics; r, Δ y α calculados; corrección de fase H-G; la curva de otras noches sin abrir imágenes de esta.
- Sitio (latitud, longitud este) en la ventana: recalcula X de todos los cuadros con Hardie (1962) y se guarda en `[sitio]`.
- Exportación CSV y AAVSO extendido (STD con catálogo en todas las comparaciones, ENSEMBLE; DIF con una sola comparación). Guardar y abrir `.pmdiff` (texto: `param`, `star V|C|K x y nombre`, `cat nombre mag`). Línea de comandos `--diferencial [--estrellas f.pmdiff] [--medir]`.
- Validación: prueba sintética de 12 cuadros con nubes (error de la curva < 0,006 mag, chequeo plano, comparación que falta, escala de catálogo, HJD contra astropy, CSV, AAVSO, guardar y abrir); BQ Ind real (100 cuadros): 100/100 alineados, rms del chequeo 0,0042, el mismo Δm que el análisis independiente en Python.

## 14. Decisiones pendientes

- Nombre del visor de campos tipo Aladin y de la app de astrometría (Astrographia es propuesta, no definitiva).
- Dónde vive el núcleo común: repo propio o subárbol.
- Formato del perfil de cámara: compartido con Astrographia o propio.
- Si el registro de sesión se guarda junto a las imágenes o en `~/.local/share`.

## 15. Plan: series, fotometría diferencial y períodos (0.5 a 0.7)

### 0.5 · Series de 100 a 200 imágenes sin cargarlas
- **Serie:** lista de archivos con solo las cabeceras leídas (hora a mitad de exposición, exposición, filtro, masa de aire). Se guarda en un archivo de texto para reabrirla.
- **Película en baja resolución:** cada cuadro se lee una vez y se guarda reducido en 8 bits (unos 120 KB; 200 cuadros ≈ 25 MB) para hacer blink de toda la noche. Los cuadros a resolución completa se cargan a pedido (primero, último, uno de cada N o los elegidos en la película).
- **Calibración al vuelo:** si la serie tiene masters asociados se aplican al leer cada cuadro; si no, se trabaja sobre los `c_` ya calibrados.
- **Alineado sin remuestrear:** por cada cuadro se guarda la transformación a la referencia (6 números); las posiciones definidas en la referencia se llevan a cada cuadro y se mide sobre los píxeles originales.
- **Tabla de calidad por cuadro:** estrellas emparejadas, rms del alineado, FWHM (seeing a lo largo de la noche sin correr nada aparte), fondo, transparencia relativa y marcas para excluir los cuadros malos.

### 0.6 · Fotometría diferencial por lote

*Hecho en la 0.10 (ver «Estado de la 0.10»), con una diferencia: en lugar de guardar recortes, cada cuadro se vuelve a leer al medir (un cuadro en memoria a la vez); cambiar aperturas obliga a medir de nuevo. Quedan pendientes los asteroides interpolados, la corrección de apertura, BJD_TDB y ALCDEF. La búsqueda de períodos (0.6 · Períodos y curvas de fase) ya está, con los desplazamientos de punto cero entre noches.*

- **Objetos** definidos una vez sobre la referencia: variables o asteroides, estrellas de comparación (ensamble) y de chequeo. Un asteroide se marca en el primero y el último y se interpola por la hora (después, por efeméride).
- **Recortes:** en la pasada de medición se guarda un recorte de unos 64×64 px de cada objeto en cada cuadro (200 × 10 × 16 KB ≈ 33 MB). Cambiar aperturas o comparaciones se recalcula al instante, sin releer los archivos.
- **Apertura por cuadro:** k·FWHM del cuadro, con opciones 1.5, 2 y 3 FWHM o un valor fijo en píxeles. Las aperturas chicas dan mejor SNR en campos poblados.
- **Corrección de apertura** con la curva de crecimiento de estrellas brillantes aisladas: se mide con apertura chica y se corrige a una grande (Howell 1989; Stetson 1990). En la diferencial se cancela si todas las estrellas tienen la misma PSF; para la absoluta hace falta.
- **Ensamble:** m_ens = −2.5·log10(Σ F_comp); Δm = m_var − m_ens; m_var = Δm + m_ens,cat con m_ens,cat = −2.5·log10(Σ 10^(−0.4·m_cat,i)). Errores por la ecuación CCD de la variable y del ensamble; la estrella de chequeo es el control de calidad, y se puede sacar del ensamble una comparación variable.
- **Tiempos:** JD, HJD y BJD_TDB; para asteroides, corrección por tiempo de luz.
- **Salidas:** gráficos de la variable, el chequeo y las comparaciones; exportación a AAVSO Extended, ALCDEF (curvas de luz de asteroides) y CSV con masa de aire y FWHM.

### 0.6 · Períodos y curvas de fase
- **Periodogramas:**
  - **Lomb-Scargle** generalizado, rápido, para una primera mirada.
  - **PDM** (Stellingwerf 1978), que no supone forma sinusoidal.
  - **Barrido de series de Fourier** (Harris et al. 1989): para cada período de prueba se ajusta una serie de Fourier de orden m (4 a 6) por mínimos cuadrados y se grafica el χ² o el rms contra el período. Es el método estándar para asteroides.
- **Sugerencias:** los mejores mínimos, con sus alias. En asteroides la curva suele ser bimodal (dos máximos y dos mínimos por rotación), así que el período real suele ser el doble del pico más fuerte de Lomb-Scargle; se ofrecen siempre P y 2P.
- **Curva de fase** con el período elegido, el ajuste de Fourier superpuesto y la **amplitud pico a pico** con su error. Se puede refinar el período con el ajuste no lineal y obtener su incertidumbre.
- **Varias noches:** desplazamientos de punto cero por sesión, ajustables o ajustados junto con la serie de Fourier (los «zero point shifts» de Harris).

### 0.7 · Catálogos y extinción
- **Fuentes:** secuencias de comparación de AAVSO (VSP) para variables, y APASS o Gaia DR3 (con sus transformaciones) para campos genéricos, según el filtro de las imágenes. Para identificar las estrellas hace falta el WCS, que escribe la app de astrometría; mientras tanto, a mano o desde un CSV.
- **Fotometría absoluta:** extinción k′ y k″ y transformación al sistema estándar (§10.6).
