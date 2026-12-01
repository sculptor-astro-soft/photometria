# Photometria

**Photometria** procesa y mide imágenes astronómicas FITS en el escritorio Unix, en la línea de MaxIm DL pero libre
(GPL v3) y liviana. Es parte de [Sculptor Astro Soft](https://github.com/sculptor-astro-soft), junto con
[Uranographia](https://github.com/sculptor-astro-soft/uranographia). El nombre recuerda la *Photometria* de
J. H. Lambert (1760).

Está escrita en C con GTK2 y Cairo, sin otras dependencias. Compila en Slackware 15.0 (GTK 2.24) y en cualquier Linux
o BSD que tenga GTK 2.24. El núcleo (lectura FITS, estadística, fotometría) no depende de GTK.

![Photometria 0.1](docs/captura.png)

## Qué hace (versión 0.1)

- **Abre FITS** de cualquier BITPIX (8, 16, 32, 64, −32, −64), con BZERO, BSCALE y BLANK. También abre FITS en color
  (NAXIS3 = 3) y **BMP** de 8, 24 y 32 bits, para secuencias planetarias. Un archivo truncado se lee igual: lo que
  falta queda en NaN y se avisa.
- **Mesa con ventanas internas.** Cada imagen va en su propia ventana, con su zoom, su encuadre y su histograma.
  - Las ventanas se ponen en cascada (C), en mosaico (T), maximizadas (X) o enrolladas (doble clic en el título).
  - **Enlazar vistas** (L) mueve y acerca todas juntas.
  - Espacio o Tab pasa a la ventana siguiente, como un blink a mano.
- **Histograma** de la ventana activa:
  - manijas de negro y blanco arrastrables, y zoom con la rueda;
  - curvas lineal, raíz, logarítmica, asinh y ecualización, con gamma;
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
- **Tema clásico Unix**, opcional.

El plan completo (calibración, apilado, fotometría diferencial, extinción, filtros, wavelets, planetaria) está en
[docs/DISENO.md](docs/DISENO.md).

## Compilar

En Slackware 15.0 alcanza con lo que trae la instalación completa:

```sh
make
./photometria imagen1.fits imagen2.fits
```

Para instalar (por defecto en `/usr/local`):

```sh
make install                        # o: make PREFIX=/usr DESTDIR=/tmp/paquete install
```

En otras distribuciones hace falta el paquete de desarrollo de GTK 2 (`libgtk2.0-dev`, `gtk2-devel`, `gtk2`).

## Línea de comandos

```sh
photometria --info *.fits                         # tamaño, tipo, exposición, filtro, fecha y JD a mitad de exposición
photometria --stats imagen.fits                   # mín, máx, media, mediana, fondo y σ
photometria --header imagen.fits                  # la cabecera FITS
photometria --phot imagen.fits 512.3 400.8 --ap 6 --in 10 --out 16
photometria --export imagen.fits vista.png --preset auto --curve asinh
photometria --tofits jupiter_0001.bmp jupiter_0001.fits
```

Las coordenadas siguen la convención FITS: el centro del primer píxel es (1, 1), igual que en DS9, IRAF y MaxIm.

## Teclas

F1 muestra la lista completa. Las teclas de una letra no actúan mientras se escribe en un campo.

| Tecla | Acción | Tecla | Acción |
|---|---|---|---|
| Ctrl+O / S / E | Abrir, guardar FITS, exportar | `+` `−` `0` `1` | Zoom, ajustar, 1:1 |
| Clic / M | Fijar la medición | `[` `]` `{` `}` | Apertura y anillo |
| H | Histograma automático | A | Histograma en todas |
| C / T / X | Cascada, mosaico, maximizar | L | Enlazar vistas |
| Espacio / Tab | Ventana siguiente | S | Estadística |
| N / F12 | Visión nocturna | F9 / F11 | Paneles, pantalla completa |

## Pruebas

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

`tests/mkfield DIR` genera imágenes de prueba: dos campos con un asteroide que se mueve, un dark, un flat y un BMP
planetario.

## Licencia

GNU General Public License, versión 3 o posterior. Ver [LICENSE](LICENSE).
