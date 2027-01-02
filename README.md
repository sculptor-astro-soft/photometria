# Photometria

<img src="docs/banner.png" alt="Photometria: la pantalla con la que arranca" width="600">

*CCD image processing, photometry, light curves and digital filters*

**Photometria** procesa y mide imágenes astronómicas FITS en el escritorio (GNU/Linux, BSD y Windows), en la línea de
MaxIm DL pero libre y liviana: calibración, alineado, apilado, fotometría, magnitud límite y extinción. El nombre
recuerda la *Photometria* de J. H. Lambert (1760).

Es parte de la suite [Sculptor Observatorium](https://github.com/sculptor-astro-soft/observatorium) de Sculptor Astro
Soft, que reúne los programas de escritorio. Está escrita en C con GTK2 y Cairo, sin otras dependencias. El núcleo
(lectura FITS, estadística, fotometría) no depende de GTK.

**Página oficial:** [sculptor-astro.net/escritorio/photometria.html](https://sculptor-astro.net/escritorio/photometria.html)

![Photometria 0.1](docs/captura.png)

## Qué hace (versión 0.13)

### Funciones experimentales

La versión alfa trae solo lo básico, ya probado. Cuatro funciones están en el código pero **apagadas** hasta
probarlas mejor:

- **Afρ** en la ventana de actividad (queda la comparación de perfiles: ¿tiene coma?) y la producción de polvo de la
  ventana del cometa, que sale de Afρ.
- **Estrellas dobles: speckle** (la ventana entera, también la medición directa).
- **Cúmulo: diagrama color-magnitud**.
- **Variables: mínimos y O−C** (tiempos de mínimo de eclipsantes y tránsitos).

Para probarlas, sin recompilar: abrir Photometria con la variable `PHOTOMETRIA_EXPERIMENTAL=1`

```sh
PHOTOMETRIA_EXPERIMENTAL=1 photometria
```

En Windows, en una consola abierta en la carpeta `bin` del programa: `set PHOTOMETRIA_EXPERIMENTAL=1` y después
`photometria.exe`. O compilar con `make EXPERIMENTAL=1`, que las deja prendidas siempre;
`PHOTOMETRIA_EXPERIMENTAL=0` las vuelve a apagar.

- **Abre FITS** de cualquier BITPIX (8, 16, 32, 64, −32, −64), con BZERO, BSCALE y BLANK. También abre FITS en color
  (NAXIS3 = 3) y **BMP** de 8, 24 y 32 bits, para secuencias planetarias. Un archivo truncado se lee igual: lo que
  falta queda en NaN y se avisa.
- **Mesa con ventanas internas.** Cada imagen va en su propia ventana, con su zoom, su encuadre y su histograma.
  - Las ventanas se ponen en cascada (C), en mosaico (T), maximizadas (X) o enrolladas (doble clic en el título).
  - **Enlazar vistas** (L) mueve y acerca todas juntas.
  - Espacio o Tab pasa a la ventana siguiente, como un blink a mano.
  - **Blink automático** (B, o el botón de la barra) a 1×, 2×, 5× o 10×, como en Astrometria: las imágenes a la
    vista se apilan en el lugar y con el encuadre de la activa y se recorren en el orden en que se abrieron; las
    minimizadas no entran. Esc o B lo paran y cada ventana vuelve a su lugar. El intervalo a 1× (500 ms) está en
    Ventana → Intervalo del blink.
- **Histograma** de la ventana activa:
  - manijas de negro y blanco arrastrables, y zoom con la rueda;
  - curvas lineal, raíz, logarítmica, asinh, ecualización, cuadrática, potencia y sinh, con gamma;
  - **falso color** para imágenes de un canal (Grises, Calor, Arcoíris, Viridis, Cubehelix, Frío, Divergente y
    Bandas) e **Invertir** (negativo), con una barra que muestra cómo queda cada valor; solo cambia la vista;
  - presets: Mín/Máx, Auto, Débil, Brillante, Planetario y Luna;
  - **Aplicar a todas**, en ADU o en unidades de fondo y σ de cada imagen.
- **Mirilla:** un cursor en cruz con la apertura y el anillo de cielo dibujados, más una lupa de 15×15 píxeles. Mide
  en tiempo real:
  - valor del píxel y estadística de la caja;
  - centroide, FWHM y elipticidad;
  - fondo con sigma-clip;
  - flujo, **SNR** y magnitud instrumental con su error;
  - aviso de saturación.

  El ruido se calcula con la ecuación CCD (Merline y Howell 1995), usando ganancia, ruido de lectura y exposición de
  la cabecera. Si la cabecera no trae la ganancia, se usa la σ medida en el anillo.
- **Clic sobre una estrella:** fija la medición y la anota en la pestaña **Fotometría**, que se exporta a CSV.
- **Editor de cabecera:** agregar, editar y borrar tarjetas. Valida las palabras clave y las tarjetas de 80 columnas,
  y pasa a ASCII las letras con tilde.
- **Guarda** como FITS de 32 bits flotante, 16 bits sin signo o 32 bits entero. Agrega un `HISTORY` por cada guardado
  y nunca reemplaza un original sin preguntar.
- **Exporta** a PNG, JPG o BMP tal como se ve (8 bits, con el estiramiento aplicado).
- **Registro de sesión:** cada operación queda anotada en la pestaña Registro y en
  `~/.local/share/photometria/logs/AAAA-MM-DD.log`.
- **Visión nocturna** (N o F12): rojo sobre negro en toda la ventana, incluida la imagen.
- **Guía de uso** en el menú Ayuda, en los cuatro idiomas. El texto está en `docs/ayuda/` y entra en el programa al compilar (`tools/make_help.sh`).
- **Tema clásico Unix**, opcional.

### Escala, curvas y color de los datos (desde la 0.13)

Menú **Imagen**: a diferencia del histograma, que solo cambia cómo se ve, estos ajustes **cambian los datos** y dan
una imagen nueva (para ver, publicar o seguir procesando; no para medir flujos). Una sola ventana con vista previa en
vivo y la casilla **Ver el original** para comparar:

- **Transformación de escala** (Ctrl+Mayús+A): entre un negro y un blanco (o **Como la vista**, que deja los datos
  tal como se ven), escala **lineal, logarítmica, potencia** (p = 2 es la raíz), **exponencial, asinh, tonos medios**,
  **ecualización** y **ecualización adaptativa (CLAHE)**, que realza el contraste por zonas (Luna, planetas,
  nebulosas). Cada una con su parámetro y el gráfico de la curva sobre el histograma. En color, la escala puede
  **conservar el color**: se aplica al brillo y el tono no cambia.
- **Curvas:** se agregan puntos con clic, se arrastran y se quitan con doble clic; **suaves** (cúbica que no oscila)
  o **a trazos** (rectas: una escala por tramos). Una curva para los tres canales y una para cada uno, sobre el
  histograma de lo que entra. Botones Curva en S y Recta.
- **Color y tono:** gamma, brillo, contraste, **saturación**, balance R, G, B, **Fondo neutro** (el cielo gris) y
  niveles de salida.
- El resultado puede quedar entre el negro y el blanco de entrada, en 0 … 1 o en 0 … 65535.

### Operaciones entre imágenes (desde la 0.13)

**Imagen → Operaciones entre imágenes** (Ctrl+I). Cada imagen abierta tiene una letra (A, B, C…) y se escribe la
cuenta, por ejemplo `(A - B) / median(A - B)` o `iif(A > bg(A) + 5*noise(A), A, 0)`.

- Operadores `+ - * / ^`, paréntesis y comparaciones (`< > <= >= == !=`, que dan 1 o 0, para máscaras).
- Funciones de cada píxel: `sqrt log log10 exp abs pow min(a,b) max(a,b) clip(v,lo,hi) iif(cond,sí,no) round` y las
  trigonométricas; `x`, `y`, `w`, `h` son la posición y el tamaño.
- Funciones de toda la imagen: `mean median std sum min(X) max(X) bg` (fondo del cielo), `noise` (σ del fondo) y
  `norm(X)` (lleva a 0 … 1).
- **Operación rápida:** dos imágenes (o una imagen y un número) y la operación, y las normalizaciones de una imagen
  (a 0 … 1, a 0 … 65535, dividir por la mediana, restar el fondo, en σ sobre el fondo…).
- Las imágenes tienen que ser del mismo tamaño; una de un canal se usa igual en los tres de una color. Dividir por
  cero deja el píxel sin dato. Las cuentas usadas quedan en la lista para la próxima vez y la cabecera del resultado
  anota la cuenta y qué imagen era cada letra.

### Color RGB (desde la 0.13)

**Imagen → Combinar RGB / LRGB** (Ctrl+Mayús+R):

- Las imágenes de cada filtro se reconocen por el `FILTER` de la cabecera, o se eligen a mano. La referencia es G.
- **Estimar corrimientos** por **correlación de fase**, por **estrellas** o por **centro de brillo**, con fracciones de
  píxel. Los valores quedan a la vista y se pueden retocar. Cómo funciona cada método: Ayuda → Referencias y métodos.
- **Cielo negro:** resta el brillo del cielo de cada filtro, así el fondo no queda teñido.
- **Equilibrar los colores:** calcula los pesos de R y B para que las estrellas del campo salgan blancas en promedio
  (cada filtro deja pasar distinta cantidad de luz).
- Con una imagen **L** hace **LRGB**: el detalle sale de L y el color de R, G y B.

**Alinear los canales RGB** corrige la dispersión atmosférica de una imagen color (planetas bajos con un borde rojo y
otro azul): estima y corre R y B para que coincidan con G. **Separar canales** da tres imágenes R, G y B.

### Mapa de isofotas (desde la 0.13)

**Ver → Mapa de isofotas** (Ctrl+Mayús+O, o Mapa… desde las isofotas sobre la imagen): la imagen dibujada como
**curvas de nivel**, al estilo de las figuras de galaxias y cometas. De entrada, curvas negras finas sobre blanco,
niveles logarítmicos desde 3σ sobre el cielo y suavizado de 1.5 px.

- Niveles sobre el fondo en σ, **entre dos valores** (de la vista) o **escritos a mano**; espaciado lineal,
  logarítmico o raíz.
- Toda la imagen, lo que se ve en la ventana o el rectángulo marcado; las imágenes grandes se agrupan en bloques.
- Fondo blanco, la imagen como se ve o atenuada; curvas negras, blancas o de un color por nivel; ejes en píxeles o en
  segundos de arco, o **sin ejes ni leyenda**.
- Se guarda en **PNG, SVG o PDF** (vectorial, para publicar).

Las isofotas ya no fallan con planetas y la Luna sobre cielo negro sin ruido: el primer nivel se toma del objeto.

### Cúmulos: diagrama color-magnitud (desde la 0.13)

> **Experimental: apagada en la versión alfa.** Ver [Funciones experimentales](#funciones-experimentales).

**Analizar → Cúmulo: diagrama color-magnitud**, con imágenes del mismo campo en dos o más filtros:

- Las imágenes se asignan solas por el `FILTER`: B, V, R, I, L (sin filtro); los filtros Blue, Green y Red de las
  ruedas SBIG cuentan como B, V y R.
- Detecta todas las estrellas en la referencia (V si hay), alinea las demás imágenes por estrellas y mide con una
  apertura en FWHM de cada imagen. Marca las que tienen **vecinas** que les aportan luz (en el centro de un globular
  son casi todas) y las saturadas.
- **Calibración** con **APASS** en línea (necesita el WCS de la placa) o con una **tabla CSV** (x, y o ra, dec, y las
  magnitudes B, V, R, I): punto cero y **término de color** por filtro, para llevar filtros que no son exactamente los
  estándar (como los RGB) al sistema de Johnson-Cousins.
- **Diagrama color-magnitud** interactivo (clic en una estrella: se muestra en la imagen) e **isocrona** cargada de
  un archivo, que se corre con el módulo de distancia y el enrojecimiento; con B−V y V da la distancia.
- **Perfil de densidad** con ajuste de **King**: centro del cúmulo, radio del núcleo y, si el campo alcanza, radio de
  marea. Usa las estrellas brillantes, porque las débiles faltan en el centro.
- **Función de luminosidad** y la tabla completa en CSV.

### Curva de fase de asteroides (desde la 0.13)

**Analizar → Curva de fase de asteroides**, con una magnitud del asteroide por noche:

- Las noches se toman de las **curvas `.pmcurve`** que guarda la Fotometría diferencial (una por noche, con la
  geometría r, Δ, α del móvil) o de una **tabla** (noche, r, Δ, α, magnitud, error); también se escriben a mano.
- La magnitud de la noche es la **mediana** de los puntos, que promedia la rotación; el error es √(Σσ²)/N y la
  **amplitud** (percentil 90 menos 10) muestra cuánto varía en la noche. La **magnitud reducida** es m − 5 log(rΔ).
- **Ajuste** por mínimos cuadrados no lineales con **intervalos del 95 %** (t de Student): **H, G** (Bowell et al.
  1989), **H, G12\*** (Penttilä et al. 2016, un solo parámetro de pendiente) o **H, G1, G2** (Muinonen et al. 2010),
  sin pesos o pesado con los errores. Con los datos de la Tabla I de Tancredi et al. (2012) da H = 12.36
  [12.29, 12.43] y G = 0.06 [−0.04, 0.16], como el artículo.
- Gráfico de la magnitud reducida contra el ángulo de fase con la curva ajustada, noches que se pueden quitar del
  ajuste y la tabla con los residuos en CSV.
- **Período con la fase corregida**: cada observación se lleva a r = Δ = 1 UA y α = 0 con la curva ajustada, se le
  resta el tiempo de luz y se abre el periodograma con todas las noches juntas. Al elegir el período se ajusta una
  serie de Fourier y se toma la **amplitud**. Las observaciones corregidas también se guardan en CSV.
- **Tamaño y forma**: el **diámetro** a partir de H y el albedo (con el rango del tipo taxonómico y el intervalo de
  H; H se lleva a V con el color V − R) y la **elongación mínima** a/b ≥ 10^(0.4·A), con la amplitud llevada a
  fase 0 según el tipo.

### Variables: mínimos y O−C (desde la 0.13)

> **Experimental: apagada en la versión alfa.** Ver [Funciones experimentales](#funciones-experimentales).

**Analizar → Variables: mínimos y O−C**, con las curvas `.pmcurve` de cada noche:

- **Tiempos de mínimo** por **Kwee y van Woerden** (1956), con su error. Sin efeméride se mide el mínimo más profundo
  de cada noche; con T0 y período se buscan todos los mínimos primarios y secundarios que caen en cada curva. La
  ventana alrededor del mínimo se elige sola o se fija en horas, y se ve en el gráfico del mínimo elegido.
- **Mínimos publicados** desde una tabla (HJD, error, p o s) para extender el diagrama hacia atrás.
- **Diagrama O−C** con efeméride **lineal** o **cuadrática**: T0 y P con sus errores y, con la cuadrática, el cambio
  del período dP/dt en segundos por año. La nueva efeméride se puede tomar como referencia y los mínimos se guardan
  en CSV.
- **Estimaciones físicas**: temperatura efectiva por el color B−V (Ballesteros 2012) y magnitud absoluta y distancia
  por la relación período-luminosidad de Cefeidas clásicas, RR Lyrae o δ Scuti, con el enrojecimiento.

### Cometas: coma, cola y estallidos (desde la 0.13)

**Analizar → Cometa: coma, cola y estallidos**, además de la ventana de actividad y Afρ:

- **Perfil de la coma**: pendiente del brillo superficial contra ρ en escala log-log, con un resto de cielo libre en
  el ajuste (una coma 1/ρ llena la imagen y el anillo de cielo queda dentro). −1 es una coma estacionaria (Afρ vale);
  −1.5, una coma barrida por la presión de radiación.
- **Producción de polvo** en kg/s desde Afρ, con el radio, la densidad, el albedo y la velocidad de los granos.
  *Experimental: apagada en la versión alfa.*
- **Cola y chorros**: perfil azimutal en un anillo alrededor del núcleo, con el ángulo de posición del máximo (con el
  WCS de la placa), la dirección **antisolar** calculada con el Sol de la fecha y −v (de JPL Horizons).
- **Período por chorros**: el ángulo del máximo en todas las imágenes abiertas; el giro en grados por hora da el
  período, y el periodograma del seno del ángulo sirve también si el chorro oscila.
- **Estallidos** en las curvas `.pmcurve` del cometa: puntos más brillantes que la mediana de los días anteriores en
  más de un umbral en magnitudes y en σ, con el intervalo en que empezó cada uno.

### Galaxias: isofotas y perfil (desde la 0.13)

**Analizar → Galaxia: isofotas y perfil**:

- **Isofotas elípticas** por el método de **Jedrzejewski** (1987), desde un semieje inicial hacia afuera y hacia
  adentro: centro, elipticidad y ángulo de cada una, con los armónicos de orden 3 y 4 (a4 > 0 disco, < 0 caja). Las
  estrellas del contorno se descartan con un recorte a 3σ, y cuando el gradiente se pierde en el ruido la geometría
  queda fija. Las elipses se dibujan sobre la imagen.
- **Perfil de brillo superficial** en mag/″² (con el punto cero, la exposición y la escala del WCS), contra a o a^(1/4),
  y elipticidad, ángulo de posición en el cielo y a4 contra el radio.
- **Ajuste de Sérsic** o de **bulbo + disco** (de Vaucouleurs o Sérsic más exponencial) con n, r_e, μ_e, h, μ_0 y B/T.
- **Fotometría integrada**: curva de crecimiento, magnitud total, radio efectivo, radio de Petrosian y concentración
  C = 5 log(r80/r20).
- **Modelo y residuo** como imágenes nuevas: la imagen menos el modelo deja a la vista barras, brazos, anillos y
  polvo.

### Estrellas dobles: speckle (desde la 0.13)

> **Experimental: apagada en la versión alfa.** Ver [Funciones experimentales](#funciones-experimentales).

**Analizar → Estrellas dobles: speckle**, con un video de cuadros de pocos milisegundos (SER, AVI sin comprimir o
una serie de FITS o BMP):

- **Interferometría speckle** (Labeyrie 1970): espectro de potencia promedio de todos los cuadros y su
  autocorrelación, con una **estrella de referencia** opcional para quitar la turbulencia y el telescopio. La
  separación, el ángulo y la diferencia de brillo salen del ajuste de las franjas del espectro, que funciona también
  sin referencia si la turbulencia es pareja en todas las direcciones.
- **Cuadrante**: la autocorrelación no distingue la compañera de su reflejo a 180°; lo decide la **imagen
  afortunada**, el apilado de los cuadros más nítidos centrados en su píxel más brillante.
- **ρ, θ y Δm** con el error de cinco subconjuntos de cuadros, la época en años besselianos y una tabla CSV a la que
  se van agregando las mediciones. Para pares abiertos, además, la **medición directa** en la imagen afortunada.
- **Escala y orientación** con la focal y el píxel, o con un video de **deriva** (una estrella cruzando el campo con
  el motor apagado), que da la escala y la dirección del oeste; una casilla para la imagen espejada por una diagonal.

### Cámara y óptica (desde la 0.13)

**Analizar → Equipo**, para conocer el instrumento con imágenes de calibración:

- **Caracterizar la cámara:** con pares de flats de varias exposiciones, dos o más bias y, si hay, darks. Se mide un
  recuadro central de la imagen y se arma la **curva de transferencia de fotones** (varianza de la diferencia de cada
  par contra la señal), que da la **ganancia** (e⁻/ADU), el **ruido de lectura**, la **saturación** (donde la curva
  se achata), el **rango dinámico** y la **linealidad** (señal contra tiempo). Con darks: **corriente oscura**, cada
  cuántos grados se duplica (con darks a dos temperaturas) y píxeles calientes. **Usar en la configuración** pasa
  ganancia, ruido y saturación a Telescopio, cámara y escala, que usa toda la fotometría.
- **Mapa de FWHM en el campo:** con una imagen llena de estrellas, el FWHM por zonas y la elipticidad y dirección de
  cada estrella. Dice si el foco cambia de un lado al otro (**sensor inclinado o colimación**) y si las esquinas
  están peor que el centro (**curvatura de campo**).
- **Mapa de viñeteo:** con un flat, cuánta luz llega a cada parte, en % y en magnitudes en las esquinas, dónde baja
  al 90 % y al 80 %, y si el centro óptico está corrido del centro de la imagen.

### Rayos cósmicos (desde la 0.12)

**Calibración → Rayos cósmicos** (Ctrl+Mayús+C) busca los rayos cósmicos de la imagen activa, uno por uno. Los rayos
caen al azar, así que se trabaja **imagen por imagen**.

- **Detección** con L.A.Cosmic (van Dokkum 2001): el laplaciano de la imagen sobremuestreada dividido por el ruido
  esperado en cada píxel (con la ganancia y el ruido de lectura de la cabecera o de la configuración; sin ellos, con
  el cielo). Un rayo tiene bordes mucho más abruptos que una estrella, que pasó por la atmósfera y el telescopio; los
  píxeles que pasan el **umbral** y además son bastante más abruptos que la estructura fina de la imagen (**rechazo
  de estrellas**) son rayos, junto con sus vecinos algo menos marcados. Se hacen dos pasadas, y cada rayo es un grupo
  de píxeles conexos. En imágenes en color, cada canal por separado.
- **Revisión:** cada rayo se marca con un círculo en la imagen (naranja sin revisar, verde confirmado, gris
  descartado) y queda en una lista ordenada por intensidad. Al elegir uno, la imagen se centra en él y la ventana
  muestra un zoom de 25×25 píxeles con el contorno del rayo, el píxel máximo y dónde está, el fondo local y su σ,
  cuánto sobresale (en ADU y en σ), los píxeles que ocupa y su caja, el flujo y la nitidez (laplaciano / estructura
  fina). **Confirmar** (C o Enter) y **Descartar** (D o Supr) pasan al siguiente; Re Pág y Av Pág recorren la lista.
- **Quitar los rayos cósmicos** reemplaza los píxeles de todos los no descartados, y uno alrededor, por la mediana de
  los vecinos que no son rayos. Se puede deshacer, y la cabecera queda con `CRCLEAN` y un `HISTORY`.
- **Las estrellas saturadas** no se marcan: su meseta y sus bordes son tan abruptos como un rayo, así que se tapan
  (con 4 px de margen) usando el nivel de saturación de la configuración o, si no está, la meseta de la imagen. Lo
  que apenas sobresale del fondo (menos de 5σ) tampoco: suele ser ruido o un píxel tibio.
- **El umbral** (deslizador, en σ) y **el rechazo de estrellas** se ajustan para afinar si se escapa alguno o si marca
  de más, y se **recuerdan** para la próxima vez.

### Corrección de fringing (desde la 0.12)

Las cámaras de iluminación trasera (CCD adelgazados) muestran en R, I y z **franjas de interferencia** curvas sobre el
cielo: la luz roja se refleja entre las dos caras del silicio y las líneas de emisión del cielo nocturno (OH) dibujan
el patrón. Es aditivo y su intensidad cambia durante la noche, así que el flat no lo corrige. Photometria lo resta con
un **patrón de franjas** escalado en cada imagen (Gullixson 1992; Snodgrass y Carry 2013).

- **Pestaña Fringing** en Calibración, junto a Bias, Dark y Flat. Se llena con imágenes de la noche del mismo filtro
  (**Copiar de Light** usa las mismas de la pestaña Light), mejor con *dithering*.
- **El patrón** se arma con bias, dark y flat aplicados. A cada imagen se le tapan las estrellas detectadas (un
  círculo de **Máscara de estrellas** FWHM, más grande para las brillantes), se la pasa a fracción de su cielo y se
  toma la mediana de cada píxel. Después se quita la variación de gran escala (**Fondo de gran escala**, en px) y lo
  que quedó sin dato se rellena con los vecinos.
- **Corrimiento mínimo** (en FWHM): solo entran imágenes cuyas estrellas estén corridas al menos eso respecto de las ya
  elegidas (por el emparejado de estrellas entre imágenes), así ningún lugar queda tapado por la misma estrella en
  todas. Con 0 entran todas; si quedan menos de tres, también, y se avisa.
- **Al calibrar** se resta s·R después del flat. La escala s de cada imagen sale de pares de puntos en máximos y
  mínimos vecinos del patrón: la mediana de (I_máx − I_mín) / (R_máx − R_mín), sin los pares que caen en una estrella.
  La cabecera queda con `FRINGCOR` (la escala) y `FRINGERR` (su error), y la escala sigue el brillo del OH durante la
  noche.
- **Master Fringe:** el patrón se guarda («Ver masters») y sirve para otras noches con la misma cámara y filtro; al
  cargarlo, los pares se vuelven a calcular. También se aplica al calibrar al vuelo en la serie y en la fotometría
  diferencial.

### Saneamiento de las cabeceras FITS (desde la 0.11)

**Analizar → Sanear las cabeceras FITS…** revisa las cabeceras de las imágenes abiertas (las que vienen de un
archivo) y de los cuadros de la serie, y propone qué agregar, qué corregir y qué revisar a mano. Es el mismo núcleo
que Astrometria (`core/sac/hdrfix.c`, del núcleo común):

- **Fecha y hora**: DATE-OBS en la forma de la norma (desde `DD/MM/AA`, la fecha sola más TIME-OBS o UT, DATE-BEG,
  DATE-AVG, MJD-OBS o JD), y UT, JD, MJD-OBS, DATE-AVG y TIMESYS a partir de ella; EXPTIME desde EXPOSURE o ITIME.
- **Sitio** (SITELAT, SITELONG, SITEELEV) desde OBSGEO, LAT-OBS/LONG-OBS o la configuración; si MaxIm lo dejó en 0,
  se corrige también AIRMASS.
- **Coordenadas**: OBJCTRA/OBJCTDEC y RA/DEC en grados, una desde la otra o desde el centro del WCS.
- Con hora, sitio y coordenadas: **AIRMASS**, OBJCTALT, OBJCTAZ, OBJCTHA, LST y **JD-HELIO**, a mitad de la
  exposición (comparados con astropy: 0.01° en altura, 0.05 s en el JD heliocéntrico). Para las curvas de luz esto
  deja la masa de aire y la hora heliocéntrica en cada cuadro, para cualquier otro programa.
- **Cámara y telescopio**: XBINNING, XPIXSZ, EGAIN, CCD-TEMP, FOCALLEN, APTDIA, INSTRUME, FILTER, IMAGETYP desde sus
  otros nombres o desde Telescopio, cámara y escala; OBSERVER desde la configuración.
- **Avisos** que no se arreglan solos: campo bajo el horizonte (hora local en vez de UT), AIRMASS que no coincide,
  GAIN que es un ajuste de la cámara y no e⁻/ADU, palabras repetidas, fechas imposibles, OBJECT vacío.

Los cambios se tildan por palabra clave (todas las imágenes juntas) o imagen por imagen. **Solo se reescribe la
cabecera del archivo** (los píxeles, BITPIX y BZERO quedan iguales byte por byte, por un temporal); cada palabra lleva
`[Photometria]` al final del comentario y una línea `HISTORY Photometria 0.11 <fecha>: AIRMASS added from …`.
Opcionalmente guarda una copia `.bak`; los archivos de solo lectura no se tocan. La imagen abierta y la serie quedan
al día. También por línea de comandos: `photometria --fix-header [--apply] [--backup] *.fits`.

### Fotometría diferencial por lote (desde la 0.10)

**Procesar → Fotometría diferencial** (Ctrl+D), o `photometria --diferencial *.fits`. Pensada para cientos de
cuadros: en memoria hay **un solo cuadro completo a la vez**.

1. **Imágenes…**: se agregan los FITS (solo se leen las cabeceras; es la misma lista de la ventana Serie).
   *Calibrar al vuelo* aplica los masters de Calibración al leer cada cuadro, sin escribir nada a disco.
2. **Alinear**: cada cuadro se lee una vez y se calcula su transformación a la referencia, sin remuestrear.
3. **Revisar**: un solo marco muestra el cuadro elegido llevado a la referencia, con ← →, el deslizador o el
   **blink** automático (1×, 2×, 5×, 10×); así se ve si quedaron alineados. X excluye el cuadro mostrado.
4. **Marcar** con clics sobre la imagen la variable (V), las comparaciones (C) y la estrella de chequeo (K); cada
   clic va al centroide. Nombre y magnitud de catálogo se editan en la lista.
5. **Medir todo**: cada cuadro se lee otra vez y se miden todas las estrellas, recentradas en su posición prevista.
   Las que se pierden, saturan o caen en el borde quedan marcadas (cuadro en naranja, cruz roja en la imagen);
   con **Corregir a mano (M)** un clic las pone donde van, solo en ese cuadro.
6. **Curva de luz** (botón «5. Curva de luz…» o G; se abre sola al terminar de medir): una ventana aparte, que se
   puede agrandar, con la curva de cada variable arriba y debajo, a elección, el **chequeo**, **cada comparación
   contra las demás** (apiladas y unidas con una línea, con su nombre y su rms: la más dispersa es la sospechosa de variable), la masa de aire, el
   FWHM, el fondo o la transparencia. Eje en hora UT, HJD, JD o número de cuadro; barras de error; los cuadros con
   estrellas perdidas o saturadas, en cruces naranjas. Al pasar el mouse muestra cuadro, hora y Δm ± error; un clic
   en un punto lleva a ese cuadro en la ventana principal; arrastrar hace zoom de caja (los dos gráficos comparten
   el eje x) y doble clic o 0 vuelve a ajustar. Se guarda en PNG (los dos gráficos), CSV o AAVSO.

7. **Período y fase**: en la ventana de la curva, **Periodograma…** (o P) abre otra ventana con **Lomb-Scargle**
   generalizado (con probabilidad de falsa alarma), **PDM** de Stellingwerf o el **barrido de series de Fourier**
   de Harris, en frecuencia o en período, con los 12 mejores picos afinados y la fase con el período elegido.
   **Clic derecho** sobre un pico (en el gráfico o en la lista) lo lleva a la curva de luz como P, 2P o P/2. La
   curva pasa a **fase** (uno o dos ciclos) con el ajuste de Fourier del orden elegido, su amplitud y rms, y abajo
   se pueden ver los **residuos del ajuste**. El período y la época T0 (HJD) también se escriben a mano.

8. **Varias noches**: «Guardar esta noche…» escribe la curva de la serie (variables y chequeo, en HJD) en un archivo
   `.pmcurve`; en otra noche del mismo campo, «Agregar noches…» las suma a la curva, **cada noche con su color**
   (casilla para mostrarla u ocultarla). Con un período y un orden de Fourier, **«Ajustar los ceros»** ajusta un
   cero por noche junto con la curva (como Harris et al. 1989), para que noches sin catálogo cierren en fase; los
   ceros también se escriben a mano. El periodograma usa todas las noches a la vista (Fourier con un cero por noche;
   Lomb-Scargle y PDM con cada noche centrada). Por línea de comandos, los `.pmcurve` se agregan a la lista:
   `photometria --diferencial --estrellas campo.pmdiff --medir *.fits noches/*.pmcurve`.

9. **Asteroides y cometas (objeto móvil)**: con **Móvil (A)** se marca el objeto en un cuadro y otra vez en un cuadro
   lejano (End: el último); en los demás su posición se interpola por la hora (la traza se ve punteada sobre la
   imagen). Cuando pasa por la apertura o el anillo de una estrella marcada, o junto a una estrella del campo
   detectada en la referencia, esas mediciones se marcan **mezcladas** y no se usan. En la ventana de la curva, la
   fila **Asteroide** recibe r, Δ y el ángulo de fase de la noche (de una efeméride): **tiempo de luz** (los tiempos
   del móvil van en JD, sin corrección heliocéntrica) y **magnitudes reducidas** 5·log10(r·Δ), cada noche con su
   geometría, que se guarda en el `.pmcurve`. Cada noche puede tener un campo y comparaciones distintas: con
   «Ajustar los ceros», cada una queda con su cero. **ALCDEF…** exporta un bloque por noche al formato estándar de
   curvas de luz de asteroides (v2.3); los datos del observador quedan guardados en la configuración.

10. **Fotometría PSF** (Medición → Método → PSF): en cada cuadro se mide la forma de las estrellas (Moffat elíptico,
    con las comparaciones) y cada estrella se ajusta con flujo, posición y fondo local; las cercanas se ajustan
    juntas, y un móvil que pasa junto a una estrella del campo se ajusta con ella en lugar de descartar el cuadro.
    Los píxeles saturados no entran al ajuste. En la ventana de la curva, abajo: **PSF: FWHM y elongación** de cada
    cuadro y **PSF: ¿extendido? (qfit)**, cuánto se aparta el objeto de la forma estelar comparado con las
    comparaciones. Con estrellas brillantes, aisladas y chicas (FWHM ~2 px) la apertura sigue siendo un poco mejor.
11. **Borrar estrellas con la PSF** (Marcar → «Borrar (E)»): un clic sobre una estrella que molesta (junto a la traza de un
    asteroide, pegada a una comparación) la agrega a la lista «Estrellas a borrar», con su posición en la referencia y,
    si la referencia tiene WCS, en el cielo. En cada cuadro se ubica con el alineado o con el WCS, se ajusta con la PSF
    del cuadro (junto con las estrellas marcadas cercanas, que no se restan) y se resta antes de medir, con apertura o
    con PSF. Si un móvil le pasa por encima, la estrella queda en su posición y con el flujo que tiene en los cuadros
    donde está aislada (corregido por la transparencia), así que el asteroide se mide bien aun encima de una estrella
    más brillante. «Ver sin ellas» muestra el cuadro restado y «Guardar cuadros…» escribe todos sin esas estrellas
    («nombre_limpio.fits»). La lista se guarda en el .pmdiff y también vale para «Actividad y Afρ».
12. **Actividad y Afρ** (fila Asteroide → «Actividad y Afρ…»): se apilan los cuadros siguiendo al objeto y, aparte, las
    comparaciones normalizadas a su flujo; el perfil radial del objeto (en log) se compara con el estelar y se mide
    la luz de más entre 1.5 y 3 FWHM (Luu 1992; Martino 2022) y la que no explica la PSF, con un veredicto (puntual,
    dudoso, extendido) y la imagen objeto − estrella. Con magnitudes de catálogo en las comparaciones, r, Δ y la
    escala, **Afρ(ρ)** (A'Hearn et al. 1984) en función del radio en km, con corrección de apertura de las
    comparaciones y, si se quiere, un coeficiente de fase lineal; exportación a CSV. *Afρ es experimental: en la versión
    alfa la ventana se llama «Actividad» y solo compara los perfiles.*

- Apertura en múltiplos del FWHM de cada cuadro (sigue al seeing) o fija en píxeles; gap, anillo, radio de búsqueda
  y saturación.
- **Pesos de las comparaciones**: por el error de cada punto, o por la dispersión de cada una contra las demás en toda la
  serie (Broeg et al. 2005: una comparación que varía casi no cuenta; recomendado para tránsitos). Con «Pesos» en
  Broeg, abajo en «comparaciones contra las demás» se ven los pesos.
- **Centelleo**: con el diámetro del telescopio (y la altura del sitio), los errores suman el ruido de centelleo de
  Young × 1.5 (Osborn et al. 2015) según la exposición y la masa de aire de cada cuadro.
- **Ruido rojo**: en el panel de abajo, el chequeo y cada comparación muestran su rms y el factor β (Winn et al.
  2008) en escalas de 10 a 30 min: β ≈ 1 es ruido blanco; más, ruido correlacionado que el error de cada punto no ve.
- **BJD_TDB** (Eastman et al. 2010) en la exportación CSV, junto con JD y HJD, a 0.1 s.
- Δm respecto del ensamble (promedio pesado de las comparaciones usables en cada cuadro); con magnitud de catálogo
  en todas las comparaciones, la curva queda en esa escala.
- **Sitio** para la masa de aire cuando la cabecera no sirve (MaxIm DL sin sitio escribe SITELAT = SITELONG = 0).
- **Exportar** a CSV (JD, HJD, X, Δm y errores, posiciones, flujos, cielo, picos y avisos por estrella) y al
  **formato extendido de la AAVSO** (STD con catálogo, o DIF con una sola comparación); la curva en PNG o CSV.
- **Guardar / Abrir** las estrellas (`.pmdiff`) para medir otra noche del mismo campo, y por línea de comandos:
  `photometria --diferencial --estrellas campo.pmdiff --medir *.fits`.

Prueba con BQ Ind (100 cuadros de 15 s, 2014-08-18): alinea y mide los 100 en unos 70 s; rms del chequeo 0,0042 mag.

### Menú de la sesión (desde la 0.9.1)

- **Clic derecho en un grupo de la sesión** (Light, Dark, Flat, Bias, Master) o en varias imágenes elegidas con
  Ctrl o Mayús:
  - **Mostrar**, **Minimizar** y **Dejar solo estas a la vista**.
  - **Combinar en master bias / dark / flat**: arma el master con exactamente esas imágenes, con los parámetros de
    la ventana de calibración, y lo abre como imagen nueva. Para el dark usa el master bias; para el flat, el bias y
    el dark (los arma antes con lo que haya en la sesión).
  - En las Light: **Calibrar…**, **Alinear…** y **Combinar (apilar)…**, con esas imágenes ya marcadas.
  - **Guardar las modificadas en una carpeta…** (masters y calibradas sin guardar, en FITS de 32 bits flotante).
  - **Cerrar** el grupo entero: pregunta una sola vez si hay cambios sin guardar.
- **La región reemplaza a la apertura:** por defecto la mirilla muestra la medición de la apertura que sigue al
  cursor; al arrastrar con el botón izquierdo, ese lugar pasa a la estadística del rectángulo, con **Copiar** y
  **Exportar a texto…** (.txt con imagen, sección FITS, tamaño en ″, media, mediana, σ, mín, máx, fondo y
  suma sobre el fondo). Un clic en la imagen o ✕ vuelve a la apertura.
- **Apertura, gap y anillo:** la mirilla pide el radio de la apertura, el gap (separación entre el borde de la
  apertura y el anillo de cielo) y el espesor del anillo, en lugar de los dos radios del anillo. Al cambiar la
  apertura, el gap y el espesor se mantienen.
- La casilla «centroide» (medir centrado en la estrella; antes «Centrar») pasó debajo de la lupa y libera una fila.
- Panel derecho unos 50 px más angosto: lupa, histograma y casillas más chicos.

### Isofotas, filtros para cometas y deconvolución (desde la 0.9)

- **Isofotas alrededor del cursor** (tecla O, o clic derecho → Isofotas): curvas de nivel de una caja alrededor de la
  estrella, núcleo o galaxia, con niveles logarítmicos (igual paso en magnitudes) o lineales desde k·σ del fondo,
  suavizado opcional y bandas de color. Para cada isofota: nivel sobre el fondo, área, radio equivalente,
  elipticidad y ángulo de posición. Se exporta a PNG.
- **Isofotas sobre la imagen** (Mayús+O, o Ver → Isofotas sobre la imagen): curvas de color sobre toda la imagen,
  con suavizado gaussiano para que las débiles queden limpias.
- **Filtros → Isofotas en bandas**: la imagen en escalones de brillo.
- **Filtros → Larson-Sekanina** (gradiente rotacional y radial alrededor del núcleo), **Normalización 1/ρ** y
  **División por el perfil azimutal**: para chorros, colas y asimetrías de cometas. El núcleo sale de la medición
  fijada con clic o del centro de brillo.
- **Filtros → Deconvolución de Richardson-Lucy** con FFT: PSF gaussiana, de Moffat o tomada de la estrella fijada
  con clic. Sirve para ver detalle (planetas, Luna, dobles, núcleos); no para medir.

### WCS con la placa de Astrometria, y región con estadística (desde la 0.8)

**Analizar → Resolver placa (WCS)** (Ctrl+P) agrega el WCS a la cabecera con la reducción de placa de Astrometria
(la del núcleo común, `core/sac/`):

- Centro de la cabecera (WCS anterior, OBJCTRA/OBJCTDEC o RA/DEC) o escrito a mano, y escala aproximada de la
  configuración, con un 5 % de tolerancia.
- Catálogo: **Gaia DR3 por VizieR** (con curl o wget; queda guardado en `~/.cache/photometria/vizier`), los
  **paquetes Gaia de Uranographia** o una **tabla CSV** con ra, dec y mag.
- Placa de orden 1 (TAN) o 2 y 3 (TAN-SIP, que absorbe la distorsión). Marca en la imagen las estrellas de
  referencia usadas y deja una línea HISTORY. Se puede resolver la imagen activa o todas las abiertas.
- Con WCS, la mirilla muestra también α y δ, y la escala de placa sale del WCS.

**Región con estadística:** arrastrar con el botón izquierdo dibuja un rectángulo, que queda fijo, y la mirilla
muestra (desde la 0.9.1, en lugar de los valores de la apertura) su tamaño (en píxeles y en segundos o minutos de arco), media, mediana, σ, mínimo y
máximo, fondo con sigma-clip, la suma por encima del fondo y, en color, la media de R, G y B. Un clic lo borra. La
imagen ya no se mueve al arrastrar con el izquierdo: se mueve con el botón del medio o con las flechas.

### Calibración fotométrica estándar y referencias (desde la 0.7)

**Calibración → Calibración fotométrica estándar** determina, por filtro, el punto cero Z, la extinción k′ (y k″ si
se quiere) y el término de color ε de la ecuación m_inst − M = Z + k′·X + ε·c + k″·X·c (reducción conjunta, como
`photcal` de IRAF):

- **Un campo a varias alturas** (Bouguer clásico) o **varios campos a distintas alturas** (2 a 8; por ejemplo tres
  zonas de Landolt a la vez). Cada campo tiene sus imágenes de todos los filtros y su catálogo.
- **Catálogo** en CSV: id, x, y (píxeles FITS de la primera imagen del campo) y magnitudes o colores (V, B-V, V-R…);
  las magnitudes que faltan se completan con los colores. Las demás imágenes del campo se alinean por triángulos,
  sin remuestrear.
- **Masa de aire** de AIRMASS o calculada (Hardie 1962) con OBJCTRA/OBJCTDEC, la hora a mitad de exposición y el
  sitio (de la cabecera o escrito en la ventana); se puede corregir a mano.
- Por cada banda se elige el índice de color y qué coeficientes se ajustan o se fijan. Rechazo iterativo en σ.
- **Sin catálogo**, con un solo campo, mide k′ por Bouguer diferencial (cada estrella con su constante).
- Resultados: tabla de coeficientes con errores, residuos contra X, color, magnitud o campo, gráfico de Bouguer,
  k′ en función de λ, y las estándares transformadas de vuelta (como `invertfit`) contra el catálogo.

**Ayuda → Referencias y métodos** (Mayús+F1): libros, artículos y nombres de los métodos de cada operación
(también en `docs/REFERENCIAS.md`).

### Análisis de magnitud límite (desde la 0.6)

**Procesar → Análisis de magnitud límite** (Ctrl+M), sobre la imagen activa (mejor calibrada, o un apilado):

- Detecta todas las fuentes en la imagen filtrada con una gaussiana del tamaño de la PSF (filtro adaptado, el
  equivalente al `FILTER` + `DETECT_THRESH` + `DETECT_MINAREA` de SExtractor), con una segunda pasada sobre el residuo
  después de restar las brillantes, para no perder las débiles pegadas a una vecina. Las mide con apertura de
  k·FWHM sobre la imagen original. La saturación se toma de la configuración o, si falta, del máximo repetido.
- **Calibración** con una o varias estrellas del campo: las medidas con la mirilla en esa imagen con su magnitud en la
  columna «Cat.» de la tabla, o un **catálogo importado** (CSV con x, y FITS y magnitud). El ZP se calcula con la
  misma apertura (no hace falta corrección de apertura), pesado por SNR, con las de buena SNR y descartando las mal
  emparejadas. Sin estrellas, usa el ZP de la mirilla llevado a esta apertura; sin nada, magnitudes relativas.
- **Tres estimaciones del límite:** el 50 % de completitud (las cuentas log N(m) se ajustan con una recta en la parte
  brillante y se ve dónde caen a la mitad), el codo de la distribución, y la magnitud con SNR = 5 (medida en las
  estrellas y por la ecuación CCD con el fondo medido). Con muchas estrellas de catálogo, además, la completitud
  directa (qué fracción se detecta según la magnitud).
- Gráficos de cuentas por magnitud, acumulada N(< m) y SNR según la magnitud; **comparar umbrales** (el elegido y
  ±1 σ, superpuestos, como variando `DETECT_THRESH`); la SNR real de lo que apenas pasa el umbral; brillo del cielo
  en mag/″² si hay escala; marcas en la imagen; CSV con intervalos, estrellas de calibración y todas las fuentes.

### Series largas y curva de crecimiento (desde la 0.5)

**Procesar → Serie de imágenes** (Ctrl+R), o `photometria --serie *.fits`:

- Maneja 100 o 200 cuadros sin cargarlos: al agregarlos se leen solo las cabeceras y se ordenan por hora.
- **Analizar** lee cada cuadro una vez (calibrado al vuelo con los masters de la ventana de calibración, si se
  marca) y anota: estrellas emparejadas con la referencia y rms del alineado, FWHM, fondo y **transparencia
  relativa** (para ver nubes). La transformación a la referencia se guarda, pero **no se remuestrea**: la fotometría
  se va a hacer sobre los píxeles originales de cada cuadro.
- Película de miniaturas (alineadas solo para mirar), gráficos de FWHM, transparencia, fondo y masa de aire en el
  tiempo, exclusión de cuadros (casilla, tecla X o «Excluir malos»), abrir un cuadro completo o uno de cada N.
- La serie se guarda en un archivo `.pmseries` y la tabla se exporta a CSV.
- **Giro de campo** (monturas altacimutales con seguimiento en dos ejes): el alineado por estrellas mide corrimiento,
  giro y escala de cada cuadro, sin límite de ángulo. La fotometría diferencial lleva las aperturas a cada cuadro
  girando las posiciones, sin remuestrear la imagen. Desde la 0.13 la tabla muestra el **giro** de cada cuadro
  respecto de la referencia y se puede graficar en el tiempo.

**Procesar → Curva de crecimiento** (Ctrl+U): con las estrellas aisladas de la imagen activa calcula qué fracción
del flujo entra en cada radio de apertura, la pérdida y la **corrección de apertura** Δm a 1, 1,5, 2, 2,5, 3 y
4 FWHM, y el radio que maximiza la SNR para estrellas típicas y débiles. El radio elegido pasa a la mirilla, que
muestra la corrección mientras se mide sobre esa imagen.

### Seeing y escala de placa (desde la 0.4)

**Procesar → Medir seeing** (Ctrl+G):

- Detecta todas las estrellas y descarta:
  - las saturadas o no lineales (pico mayor que el límite, 42 000 ADU por defecto);
  - las de SNR baja (50 por defecto);
  - las del borde;
  - las que tienen vecinas cerca;
  - las alargadas (dobles, galaxias, estrellas movidas).
- Ajusta una Moffat a cada estrella que queda, promedia sus perfiles radiales normalizados en anillos de 0,25 px y
  ajusta una Moffat (y una gaussiana) al **perfil promedio**.
- Informa el **FWHM del perfil promedio** en segundos de arco, la mediana y la dispersión de las estrellas, y β.
- Se mide en la imagen activa o en todas las Light abiertas, con un gráfico de **FWHM en el tiempo**.
- Las estrellas usadas se marcan en verde y las descartadas en rojo. Los resultados se exportan a CSV.
- Con la abertura configurada, muestra el FWHM de difracción y el seeing descontándolo en cuadratura (aproximado).
- Avisa si la imagen está submuestreada (FWHM menor que 2 px).

**Escala de placa:** está en *Analizar → Telescopio, cámara y escala*. Se busca en este orden:

1. WCS de la cabecera (CD o CDELT, de una astrometría).
2. FOCALLEN y XPIXSZ, PIXSCALE o SECPIX de la cabecera.
3. Una **escala directa en ″/px** escrita a mano.
4. Focal × píxel × binning de la configuración.

El diálogo de seeing muestra qué escala se va a usar y de dónde sale.

### Calibración (desde la 0.3)

**Calibración → Calibrar imágenes** (Ctrl+B) abre una ventana con:

- Una pestaña para cada tipo: **Bias, Dark, Flat, Fringing y Light** (los nombres van siempre en inglés, en todos los
  idiomas). Se llenan con las imágenes abiertas según IMAGETYP o con
  archivos del disco. Los archivos no se cargan enteros: los masters se combinan por franjas de filas, con 256 MB como
  máximo.
- **Overscan**, para cámaras sin bias:
  - región tomada de `BIASSEC` o escrita a mano en formato `[x1:x2,y1:y2]`;
  - nivel constante, línea por línea o un polinomio ajustado a lo largo de las filas con rechazo a 3σ;
  - recorte a `TRIMSEC` o `DATASEC`. Si no están, se saca la franja de overscan pegada al borde.
- **Masters:** mediana, promedio o promedio con sigma-clip (κ). El dark se escala por el tiempo de exposición y cada
  flat se normaliza por su mediana (o media) antes de combinarlos.
- **Calibrar la imagen activa** o **todas las Light**, abriéndolas en ventanas o guardándolas en una carpeta (prefijo
  `c_`).
- **Controles:** antes de calcular se verifica que todas las imágenes tengan el mismo tamaño después del recorte. Hay
  avisos si no coinciden el filtro del flat, el binning o la exposición del dark.

La cuenta es la estándar: **calibrada = (L − B − D·t_L/t_D) / F**, menos **s·R** si hay patrón de franjas (ver
Corrección de fringing). B es el master bias, D el master dark ya sin bias
(solo corriente oscura, por eso se puede escalar) y F el master flat normalizado a 1. Sin bias ni overscan, el dark
incluye el bias y se usa **(L − D) / F** con un dark de la misma exposición. La cabecera queda con `OVERSCAN`, `TRIM`,
`ZEROCOR`, `DARKCOR` y `FLATCOR`, como en IRAF.

Otros cambios de la 0.3:

- El gráfico del corte se abre al soltar el botón, no mientras se traza, y lejos del cursor.
- La tabla de mediciones pasa a una ventana propia (F).
- El panel derecho es más angosto.

### Cortes, perfiles, filtros, alineado y combinación (desde la 0.2)

- **Botón derecho sobre la imagen:**
  - **Arrastrar** traza un **corte de intensidad**. El gráfico se actualiza en vivo y la línea se mueve o se estira
    arrastrando la línea o sus extremos con el botón izquierdo. Se puede promediar un ancho perpendicular y exportar
    a PNG o CSV.
  - **Mayús + arrastrar** dibuja un **gráfico 3D** del rectángulo, de cualquier tamaño. Se gira con el mouse y tiene
    escala vertical, modo logarítmico, superficie o malla, y exportación a PNG.
  - **Un clic** abre un menú: perfil radial, medir, 3D alrededor del cursor o de lo visible, ver o borrar el corte.
- **Perfil radial** de la estrella bajo el cursor (P), con ajuste de **Moffat** (FWHM y β) y de gauss.
- **Lupa con zoom:** la rueda sobre la lupa cambia de 5×5 a 91×91 píxeles.
- **Telescopio y cámara** (Analizar): focal, abertura, píxel, binning, ganancia, ruido de lectura y saturación.
  - FWHM, radios, cortes y perfiles se muestran en **segundos de arco**.
  - Por defecto se usan FOCALLEN y XPIXSZ de la cabecera cuando están.
  - El diálogo muestra la escala, f/, Dawes, Rayleigh y el muestreo.
- **Calibración fotométrica:** se miden estrellas de magnitud conocida, se escribe su magnitud en la columna «Cat.»
  de la tabla y **Calibrar ZP** calcula el punto cero (con rechazo a 3σ y residuos por estrella). Desde ahí la
  mirilla muestra magnitudes calibradas.
- **Filtros** (cada uno abre una ventana nueva y el original no cambia):
  - gaussiano, media móvil, mediana, mínimo y máximo;
  - paso alto y máscara de enfoque;
  - laplaciano y Sobel;
  - **kernel del usuario** de hasta 31×31, con ejemplos.
- **Alinear imágenes** (Ctrl+L): se eligen las imágenes, la referencia y el método:
  - **estrellas**, automático, por triángulos: traslación y rotación con rms por imagen;
  - **un punto marcado** con clic en cada imagen;
  - **objeto en movimiento**: estrellas más una marca en la primera y la última; se interpola por DATE-OBS, así el
    cometa o asteroide queda quieto y las estrellas movidas;
  - **centro de brillo**, para planetas y la Luna.
- **Combinar** (Ctrl+K): media, mediana, suma o sigma-clip.
- **Imagen a pantalla completa** (F8, Esc para volver). Además, el panel derecho ahora se puede achicar, así que la
  ventana principal ya no exige una altura mínima mayor que la pantalla.

El plan completo (calibración, apilado, fotometría diferencial, extinción, filtros, wavelets, planetaria) está en
[docs/DISENO.md](docs/DISENO.md).

## Instalar

| Sistema | Cómo |
|---|---|
| **Windows** 7, 8, 8.1, 10 y 11 | [**Bajar el instalador**](https://sculptor-astro.net/escritorio/photometria.html) y abrirlo ([más abajo](#windows-7-8-81-10-y-11)) |
| **GNU/Linux**: Slackware, Debian, Ubuntu, Fedora… | [con la suite](#con-la-suite) (`./install.sh photometria`) o [compilando](#gnulinux) |
| **BSD**: FreeBSD (y GhostBSD), NetBSD | [con la suite](#con-la-suite) o [compilando con `gmake`](#bsd) |

### Windows 7, 8, 8.1, 10 y 11

El instalador y la versión portable para **Windows 7 en adelante** (7, 8, 8.1, 10 y 11, de 32 bits; anda también en
los de 64) se consiguen en la [página de Photometria](https://sculptor-astro.net/escritorio/photometria.html), junto
con el instalador de toda la suite. Instala en `Archivos de programa\Sculptor Observatorium\Photometria`, con acceso
en el menú Inicio (carpeta «Sculptor Observatorium»), y se desinstala desde **Agregar o quitar programas**. Como no
está firmado, Windows puede avisar al abrir el instalador: «Más información» → «Ejecutar de todas formas».

- **`photometria-win7-setup.exe`**, el instalador. Instala en
  «Archivos de programa\Sculptor Observatorium\Photometria», con un acceso en la carpeta «Sculptor Observatorium»
  del menú Inicio y otro en el escritorio (opcional). Pide permiso de administrador.
- **`photometria-win7-i686.zip`**, sin instalar: se descomprime en cualquier lugar y se abre
  `bin\photometria.exe`. `pruebas.cmd` corre las pruebas del núcleo.

Trae todo lo que necesita (GTK 2, las fuentes, las traducciones y un `curl.exe` propio para VizieR, porque
Windows 7 no lo trae). Tus preferencias, el registro y la caché quedan en `%LOCALAPPDATA%\photometria`.

Se compila en Linux con MinGW-w64 y la pila GTK2 de
[observatorium/windows](https://github.com/sculptor-astro-soft/observatorium/tree/main/windows):

```sh
sudo apt install gcc-mingw-w64-i686 g++-mingw-w64-i686 mingw-w64-tools autoconf automake libtool \
                 gettext autopoint pkg-config zip nsis libglib2.0-dev-bin libgtk2.0-dev
pip install --user --break-system-packages meson ninja
git clone https://github.com/sculptor-astro-soft/observatorium.git ../observatorium
sh packaging/windows/make-installer.sh ../observatorium     # deja los dos en build-win/dist/
```

La primera vez compila la pila (unos 10 minutos). `ARCH=x86_64` arma los de 64 bits.

### Con la suite

Photometria se puede instalar sola o junto con las demás apps con el instalador de
[Sculptor Observatorium](https://github.com/sculptor-astro-soft/observatorium):

```sh
git clone https://github.com/sculptor-astro-soft/observatorium.git
cd observatorium
./install.sh photometria          # solo Photometria; sin nombres, todas las apps
```

### Compilar desde el código

```sh
make            # el programa
make test       # las pruebas del núcleo con imágenes sintéticas, sin GTK
make asan       # las mismas con AddressSanitizer y UBSan
make fuzz       # archivos FITS y BMP corruptos: ninguno debe romper el lector
make install    # en /usr/local; PREFIX=/usr para /usr, DESTDIR para armar paquetes
```

Hace falta GTK 2.24 (con Cairo y Pango), gettext (`msgfmt`) y un compilador de C99.
`curl` solo se usa para consultar VizieR: Gaia DR3 al resolver placas (o `wget`, si no hay `curl`) y APASS en el
diagrama color-magnitud de un cúmulo. El resto anda sin red.

**Si falta algo**, `make` lo avisa antes de compilar y dice qué paquete instalar. Para comprobarlo a mano:

```sh
pkg-config --modversion gtk+-2.0      # tiene que decir 2.24.x
msgfmt --version                      # viene con gettext
```

Las pruebas (`make test`) no necesitan GTK: alcanza con un compilador de C.

#### GNU/Linux

**Slackware 15.0** (también de 32 bits): en una instalación completa está todo.

**Debian y Ubuntu:** GTK 2 sigue en los repositorios (Debian 12 y 13, Ubuntu 22.04 y 24.04).

```sh
sudo apt install build-essential pkg-config libgtk2.0-dev gettext git curl
git clone https://github.com/sculptor-astro-soft/photometria.git
cd photometria
make
make test
sudo make install          # o ./photometria sin instalar
```

**Fedora:** `sudo dnf install gcc make pkgconf-pkg-config gtk2-devel gettext git curl`

**32 bits (Slackware 15.0 x86):** mismo `make`. Se compila con `_FILE_OFFSET_BITS=64`, así que los archivos de
más de 2 GB (videos SER, cubos) se leen igual. El límite real es la memoria del proceso (unos 3 GB): la mesa y los
masters usan presupuestos de 1 GB y 256 MB, y la deconvolución de una imagen muy grande avisa si no le alcanza.

#### BSD

**FreeBSD** (y GhostBSD), con GNU make:

```sh
pkg install gtk2 pkgconf gettext-tools gmake git curl
git clone https://github.com/sculptor-astro-soft/photometria.git
cd photometria
gmake
gmake test
gmake install              # en /usr/local
```

**NetBSD**, con los paquetes de pkgsrc (`pkgin`) y GNU make. GTK y gettext quedan en `/usr/pkg`, y el
Makefile los busca ahí solo:

```sh
pkgin install gtk2+ pkg-config gettext-tools gmake git curl
git clone https://github.com/sculptor-astro-soft/photometria.git
cd photometria
gmake
gmake test
gmake install              # en /usr/local, como root (su, sudo o doas)
```

`gmake PREFIX=/usr/pkg install` la deja junto a los paquetes. Compila con gcc o clang (`gmake CC=cc`).

Nada depende de Linux: el lector FITS es independiente del orden de bytes (sirve en máquinas big-endian como sparc64
o macppc) y la carpeta de datos se busca por `/proc/self/exe`, `/proc/curproc/exe`, `PHOTOMETRIA_DATA` o
`PREFIX/share/photometria`.

**OpenBSD y DragonFly:** lo mismo, con GTK 2 de sus paquetes (en OpenBSD, `pkg_add gtk+2 gettext-tools gmake git`) y
`gmake`.

### Pruebas

```sh
make test     # pruebas del núcleo con imágenes sintéticas (FITS, fotometría, BMP)
make asan     # las mismas con AddressSanitizer
make fuzz     # 4000 archivos FITS y BMP corruptos: ninguno debe romper el lector
```

La prueba de fotometría genera una estrella gaussiana de flujo conocido, con ruido de Poisson y de lectura, y verifica
lo siguiente:

- el centroide, con error menor a 0.05 px;
- el flujo, con error menor al 1 %;
- la SNR, con error menor al 2 % respecto de la ecuación CCD;
- la FWHM.

También se prueban:

- los filtros, por conservación del flujo y con resultados conocidos;
- el saneamiento de cabeceras: una fecha vieja con TIME-OBS y EXPOSURE entre comillas se corrige, la masa de aire
  sale bien, la cabecera reescrita deja los píxeles y BITPIX iguales, y una segunda pasada no propone nada;
- el ajuste de Moffat, con error de FWHM menor al 2 % y β recuperado;
- el alineado por triángulos sobre un campo girado 1,7° y desplazado, con error menor a 0,05 px;
- la combinación;
- la calibración con cuadros sintéticos: overscan que deriva entre cuadros, patrón fijo de bias, corriente oscura
  con un píxel caliente y viñeteo. Se recupera la señal con un error relativo menor a 10⁻⁴, línea por línea o con
  polinomio. También se prueban el caso sin bias (dark con bias incluido) y el rechazo de tamaños distintos;
- el seeing, sobre un campo de estrellas Moffat con una saturada y una doble cerrada: FWHM del perfil promedio con
  error menor al 3 %;
- la curva de crecimiento, contra la fracción encerrada analítica de una gaussiana integrada en el píxel (error
  menor a 0,02), y el radio de SNR máxima;
- la serie: ocho cuadros con deriva, rotación, seeing que empeora y uno con nubes; transformaciones con error menor
  a 0,1 px, transparencia 0,5 ± 0,05 en el nublado, orden por hora y guardar/abrir la lista.

- la magnitud límite, sobre un campo de 3000 estrellas con función de luminosidad conocida (log N ∝ 0,35 m), ZP
  conocido y dos saturadas: ZP con tres estrellas (error < 0,03), pendiente (± 0,06), 50 % de completitud contra la
  fracción verdadera de estrellas recuperadas (± 0,3 mag), SNR = 5 medida contra la ecuación CCD, saturación
  detectada sola, y completitud directa con un «catálogo» de 70 estrellas débiles.

- la calibración estándar: tres campos sintéticos a X = 1.08, 1.45 y 1.95 en B, V y R con Z, k′ y ε conocidos
  (recuperados con error < 0,02, 0,015 y 0,03), las estándares transformadas de vuelta al centésimo, Bouguer sin
  catálogo con cinco alturas (k′ ± 0,01), la fórmula de Hardie y el cálculo de la altura.

- la solución de placa: campo sintético con 400 estrellas de un catálogo CSV, girado 12°, con el centro de la
  cabecera corrido 3′; el centro sale a menos de 0,3″ y la escala a 0,002″/px.

- isofotas de una gaussiana (radio con error < 0,15 px), niveles logarítmicos, bandas; filtros de cometa sobre una coma
  1/ρ con un chorro (perfil azimutal ≈ 1 fuera del chorro, 1/ρ parejo, Larson-Sekanina realza el chorro y anula lo
  redondo); FFT de ida y vuelta; Richardson-Lucy separa una doble de 4 px borroneada con σ = 2 y conserva su flujo.

`tests/mkseries DIR [N]` genera una serie larga (120 cuadros por defecto, uno cada 2 minutos) con deriva, rotación
lenta, seeing variable, una nube que pasa, extinción, una variable y un asteroide que cruza el campo.

`tests/mkfield DIR` genera imágenes de prueba:

- tres campos con un asteroide que se mueve; el tercero, girado y desplazado;
- un dark;
- un flat;
- un BMP planetario.

### Desinstalar

```sh
./uninstall.sh                                   # desde el código fuente
/usr/local/share/photometria/uninstall.sh    # sin el código: make install deja una copia
```

Borra **solo Photometria**: el programa, sus datos, las traducciones, la entrada del menú, el ícono y la documentación.
Después **pregunta si se borran también tus archivos de Photometria** (`~/.local/share/photometria`, `~/.config/photometria`,
`~/.cache/photometria`); por omisión se conservan. Si hace falta, pide `sudo` solo; los archivos que borra son los del
usuario que lo llamó. En los BSD también sirve `doas`.

**Nunca toca lo que comparten todas las apps** (`~/.config/sculptor-astro-soft`: el idioma y el perfil del
observador). Eso se ofrece borrar solo al desinstalar la suite entera, con `observatorium/uninstall.sh`.

Busca solo dónde está instalada (si no, en `/usr/local`); para otro lugar, `--prefix`. Sin preguntas: `--purge` borra
también tus archivos y `--keep-data` los conserva; `--dry-run` muestra lo que borraría. `make uninstall` borra solo
lo instalado.

**En Windows**, desde «Agregar o quitar programas» (o `uninstall.exe` en la carpeta del programa). Pregunta si
borra también `%LOCALAPPDATA%\photometria`; por omisión, y en silencio (`/S`), los conserva. Nunca toca
`%LOCALAPPDATA%\sculptor-astro-soft`. La versión sin instalar se borra borrando su carpeta.

## Uso

### Línea de comandos

```sh
photometria --info *.fits                         # tamaño, tipo, exposición, filtro, fecha y JD a mitad de exposición
photometria --stats imagen.fits                   # mín, máx, media, mediana, fondo y σ
photometria --header imagen.fits                  # la cabecera FITS
photometria --phot imagen.fits 512.3 400.8 --ap 6 --in 10 --out 16
photometria --export imagen.fits vista.png --preset auto --curve asinh
photometria --export imagen.fits falso.png --cmap viridis   # con falso color
photometria --calc "(A-B)/median(A-B)" cociente.fits a.fits b.fits   # operación entre imágenes (A, B… en orden)
photometria --tofits jupiter_0001.bmp jupiter_0001.fits
photometria --phase noches.csv --model hg         # curva de fase: H y G con el intervalo del 95 % (hg, hg12, hg1g2)
photometria --minimum noche*.pmcurve              # tiempo del mínimo de cada noche (Kwee y van Woerden)
photometria --diferencial --estrellas campo.pmdiff --medir *.fits   # fotometría diferencial por lote
photometria --fix-header *.fits                   # lo que se puede completar o corregir en las cabeceras
photometria --fix-header --apply --backup *.fits  # y lo escribe (solo la cabecera), con copia .bak
```

Las coordenadas siguen la convención FITS: el centro del primer píxel es (1, 1), igual que en DS9, IRAF y MaxIm.

### Teclas

F1 muestra la lista completa. Las teclas de una letra no actúan mientras se escribe en un campo.

| Tecla | Acción | Tecla | Acción |
|---|---|---|---|
| Ctrl+O / S / E | Abrir, guardar FITS, exportar | `+` `−` `0` `1` | Zoom, ajustar, 1:1 |
| Clic / M | Fijar la medición | `[` `]` `{` `}` | Apertura (el anillo la acompaña) y gap |
| H | Histograma automático | A | Histograma en todas |
| C / T / X | Cascada, mosaico, maximizar | L | Enlazar vistas |
| Espacio / Tab | Ventana siguiente | S | Estadística |
| B | Blink automático (Esc para parar) | | |
| N / F12 | Visión nocturna | F9 / F11 | Paneles, pantalla completa |
| Botón derecho | Menú; arrastrar: corte | Mayús + derecho | Gráfico 3D |
| P | Perfil radial | F8 | Imagen a pantalla completa |
| Ctrl+L / Ctrl+K | Alinear, combinar | Rueda en la lupa | Zoom de la lupa |
| Ctrl+B | Calibración | F | Tabla de mediciones |
| Ctrl+Mayús+C | Rayos cósmicos | C / D (en ella) | Confirmar o descartar el rayo elegido |
| Ctrl+G | Medir seeing | Ctrl+U | Curva de crecimiento |
| Ctrl+R | Serie de imágenes | X (en la serie) | Excluir el cuadro mostrado |
| Ctrl+M | Magnitud límite | Mayús+F1 | Referencias y métodos |
| Ctrl+P | Resolver placa (WCS) | Arrastrar (izq.) | Región con estadística; clic la borra |
| Arrastrar (medio) | Mover la imagen | O / Mayús+O | Isofotas aquí / en toda la imagen |
| Ctrl+D | Fotometría diferencial | V / C / K / M (en ella) | Marcar variable, comparación, chequeo; corregir a mano |
| Ctrl+I | Operaciones entre imágenes | Ctrl+Mayús+A | Escala, curvas y color |
| Ctrl+Mayús+R | Combinar RGB / LRGB | Ctrl+Mayús+O | Mapa de isofotas |

## Núcleo común

La reducción de placa, los catálogos (Gaia DR3 por VizieR, paquetes de Uranographia, CSV), el emparejado por
triángulos, el WCS y el saneamiento de cabeceras vienen de
[**Sculptor Astro Core**](https://github.com/sculptor-astro-soft/sculptor-astro-core), el núcleo que Photometria
comparte con Astrometria. Está en `core/sac/` como subárbol de git: viene con el código y no hace falta bajarlo aparte.

- **Cabecera**: Photometria compila solo los archivos que usa, con su propio `PmHeader`, a través de
  `core/sac_host.h` y `-DSAC_HOST_HEADER`. No hay copias ni adaptadores por archivo.
- **Arreglos**: se hacen en el repositorio del núcleo y se traen con:

```
git subtree pull --prefix=core/sac https://github.com/sculptor-astro-soft/sculptor-astro-core main --squash
```

## Créditos

- Fuentes de la presentación: Marcellus SC y EB Garamond (SIL Open Font License, en `data/fonts`).
- Módulos comunes de la familia (iguales en todas las apps): `splash` (la presentación), `i18n` (los idiomas),
  `app_icon` (el ícono) y `sculptor_icons` (la barra de herramientas).
- El núcleo de astrometría y de saneamiento de cabeceras (`core/sac`) es
  [Sculptor Astro Core](https://github.com/sculptor-astro-soft/sculptor-astro-core), compartido con Astrometria; la
  ventana del saneamiento (`ui/hdrfixui.c`) viene de Astrometria. El saneamiento usa la precesión y el Sol de Meeus (*Astronomical
  Algorithms*), la masa de aire de Hardie (1962) y de Kasten y Young (1989), y las palabras clave de la norma FITS 4.0,
  de la convención SBFITSEXT (SBIG, MaxIm DL) y de NOAO/IRAF.
- Rayos cósmicos: L.A.Cosmic de van Dokkum (2001, PASP 113, 1420), escrito desde el artículo; los valores por omisión
  (umbral 4.5σ, fracción 0.3 para los vecinos, rechazo de estrellas 5) son los de la implementación de referencia
  y de astroscrappy (McCully et al. 2018).
- Corrección de fringing: el patrón como mediana de imágenes de la noche (Gullixson 1992, IRAF; la receta de ESO para
  EFOSC2) y la escala por pares de control de Snodgrass y Carry (2013, *The Messenger* 152, 14). Sobre el fenómeno:
  Howell (2012, PASP 124, 263).
- Escala, curvas y color: asinh de Lupton, Gunn y Szalay (1999, AJ 118, 1406) y Lupton et al. (2004, PASP 116, 133);
  la función de tonos medios de la transformación de histograma de PixInsight; cúbica monótona de Fritsch y Carlson
  (1980, SIAM J. Numer. Anal. 17, 238); CLAHE de Zuiderveld (1994, *Graphics Gems IV*); escala de potencia como la
  de DS9.
- Falso color: Viridis de van der Walt y Smith (2015, matplotlib) y Cubehelix de Green (2011, Bull. Astr. Soc. India
  39, 289).
- Color RGB: correlación de fase de Kuglin y Hines (1975), con la FFT de la deconvolución; el emparejado de estrellas
  de Alinear.
- Cúmulos: King (1962, AJ 67, 471); APASS DR9 (Henden et al. 2016, VizieR II/336); R de Cousins desde r′ e i′ de
  Jordi, Grebel y Ammon (2006, A&A 460, 339); extinción A_V = 3.1·E(B−V) (Cardelli, Clayton y Mathis 1989, ApJ 345,
  245).
- Curva de fase: H, G de Bowell et al. (1989, *Asteroids II*, 524); H, G1, G2 de Muinonen et al. (2010, Icarus 209,
  542); H, G12\* de Penttilä et al. (2016, Planet. Space Sci. 123, 117). Método y datos de prueba de Tancredi et al.
  (2012, Minor Planet Bull. 39, 14). Diámetro: Fowler y Chillemi (1992) y Harris y Lagerros (2002); albedos por tipo
  de Mainzer et al. (2011) y DeMeo y Carry (2013); amplitud y fase: Zappalà et al. (1990, A&A 231, 548).
- Variables: tiempos de mínimo de Kwee y van Woerden (1956, BAN 12, 327); temperatura por B−V de Ballesteros (2012,
  EPL 97, 34008); relaciones período-luminosidad de Benedict et al. (2007, AJ 133, 1810) para Cefeidas, Catelan y
  Cortés (2008, ApJ 676, L135) para RR Lyrae y McNamara et al. (2004) para δ Scuti.
- Cometas: pendiente del perfil de Jewitt y Meech (1987, ApJ 317, 992); producción de polvo de Jorda (1995) según
  Lorin y Rousselot (2007, MNRAS 376, 881), con la velocidad de Rousselot (2008, A&A 480, 543); Sol de Meeus
  (*Astronomical Algorithms*, cap. 25).
- Galaxias: isofotas elípticas de Jedrzejewski (1987, MNRAS 226, 747) como en IRAF/STSDAS `ellipse` y photutils
  `isophote`; perfil de Sérsic (1963) con b_n de Ciotti y Bertin (1999, A&A 352, 447); radio de Petrosian (1976,
  ApJ 209, L1) con η = 0.2 como en el SDSS; concentración de Bershady, Jangren y Conselice (2000, AJ 119, 2645).
- Estrellas dobles: interferometría speckle de Labeyrie (1970, A&A 6, 85); lectura de SER y AVI tomada de
  Planetographia.
- Cámara: curva de transferencia de fotones de Janesick (2007, *Photon Transfer*, SPIE) y Howell (2006,
  *Handbook of CCD Astronomy*).
- Los métodos y las fuentes de cada parte, con sus referencias, están en [`docs/REFERENCIAS.md`](docs/REFERENCIAS.md)
  (también en Ayuda → Referencias y métodos, Mayús+F1).

## Autor

**MSc. Santiago Roland**, astrónomo, [Sculptor Astro Soft](https://sculptor-astro.net).

Para el desarrollo de esta aplicación se utilizó la asistencia de herramientas de inteligencia artificial.

## Licencia

GNU General Public License, versión 3 o posterior (ver [`LICENSE`](LICENSE)). © 2026 Santiago Roland, Sculptor Astro Soft.
