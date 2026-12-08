# Referencias y métodos

Referencias básicas de cada operación de Photometria: los métodos que se usan, con su nombre, y dónde leer más. Primero van los libros generales y después los temas.

## Libros y guías generales

- Howell, S. B. 2006, *Handbook of CCD Astronomy*, 2.ª ed., Cambridge University Press. Ruido, ecuación CCD, calibración, fotometría.
- Massey, P. & Davis, L. E. 1992, *A User's Guide to Stellar CCD Photometry with IRAF*, NOAO.
- Massey, P. 1997, *A User's Guide to CCD Reductions with IRAF*, NOAO.
- Buil, C. 1991, *CCD Astronomy: Construction and Use of an Astronomical CCD Camera*, Willmann-Bell.
- Warner, B. D. 2006, *A Practical Guide to Lightcurve Photometry and Analysis*, Springer (2.ª ed. 2016).
- Starck, J.-L. & Murtagh, F. 2006, *Astronomical Image and Data Analysis*, 2.ª ed., Springer.
- Gonzalez, R. C. & Woods, R. E., *Digital Image Processing*, Pearson (cualquier edición reciente).
- Press, W. H. et al. 2007, *Numerical Recipes*, 3.ª ed., Cambridge University Press.
- Meeus, J. 1998, *Astronomical Algorithms*, 2.ª ed., Willmann-Bell.

## Formato FITS y coordenadas

- **FITS**: Wells, D. C., Greisen, E. W. & Harten, R. H. 1981, A&AS 44, 363. Norma 3.0: Pence, W. D. et al. 2010, A&A 524, A42.
- **BZERO/BSCALE, BLANK, convención de píxeles** (el centro del primer píxel es 1, 1): Pence et al. 2010.
- **WCS** (escala de placa desde CD/CDELT): Greisen, E. W. & Calabretta, M. R. 2002, A&A 395, 1061; Calabretta, M. R. & Greisen, E. W. 2002, A&A 395, 1077.
- Palabras clave de cámara y observatorio (EXPTIME, XPIXSZ, FOCALLEN, SITELAT…): convención de MaxIm DL y ACP, y las de IRAF (BIASSEC, TRIMSEC, ZEROCOR, DARKCOR, FLATCOR).

## Cúmulos estelares

- **Diagrama color-magnitud**: fotometría de apertura chica (1.5 FWHM) en cada filtro sobre las posiciones de la referencia, llevadas a cada imagen con la transformación de alineado (Stetson, P. B. 1987, PASP 99, 191, sobre fotometría en campos densos; en el centro de un globular haría falta fotometría por PSF).
- **Calibración con término de color**: m_inst − M = zp + k·(B−V)_catálogo, ajustado por filtro con arranque por mediana y MAD y rechazo a 2.5σ; el color de cada estrella se despeja de su color instrumental (Harris, W. E., Fitzgerald, M. P. & Reed, B. C. 1981, PASP 93, 507).
- **APASS DR9**: Henden, A. A. et al. 2016, VizieR II/336. **R de Cousins desde Sloan**: R − r = −0.153·(r − i) − 0.117 (Jordi, K., Grebel, E. K. & Ammon, K. 2006, A&A 460, 339).
- **Isocronas**: PARSEC (Bressan, A. et al. 2012, MNRAS 427, 127) o MIST (Choi, J. et al. 2016, ApJ 823, 102); se cargan como tabla. **Extinción**: A_V = 3.1·E(B−V) (Cardelli, J. A., Clayton, G. C. & Mathis, J. S. 1989, ApJ 345, 245).
- **Perfil de King**: King, I. 1962, AJ 67, 471: Σ(r) = k·[1/√(1 + (r/rc)²) − 1/√(1 + (rt/rc)²)]² + fondo, ajustado por χ² con Nelder-Mead; anillos con el área dentro de la imagen. Comparación: Harris, W. E. 1996 (edición 2010), catálogo de cúmulos globulares (Omega Centauri: rc = 2.37′).

## Cámara y óptica

- **Curva de transferencia de fotones**: Janesick, J. R. 2007, *Photon Transfer: DN → λ*, SPIE Press; Janesick, J. R. 2001, *Scientific Charge-Coupled Devices*, SPIE. Con dos imágenes iguales, la varianza de su diferencia dividida por 2 no tiene el patrón fijo del flat; varianza = señal / g + ruido de lectura². La ganancia es la inversa de la pendiente; el ruido de lectura, la de la diferencia de dos bias; la saturación, donde la varianza deja de crecer (los píxeles llenos ya no tienen ruido).
- Ganancia y ruido con flats y bias: Howell, S. B. 2006, *Handbook of CCD Astronomy*, 2.ª ed., Cambridge, cap. 4 (método de dos flats y dos bias).
- **Corriente oscura** y su duplicación con la temperatura (aproximadamente cada 5 a 7 °C en CCD de silicio): Janesick 2001.
- **Inclinación y curvatura de campo** a partir de cómo cambia el FWHM en la imagen; elipticidad y ángulo por momentos de segundo orden.
- **Viñeteo**: la iluminación relativa del flat (mediana por bloques), el centro óptico como máximo de un ajuste cuadrático, y la ley cos⁴ como referencia (Smith, W. J., *Modern Optical Engineering*).

## Calibración: bias, dark, flat y overscan

- Secuencia (L − B − D·t_L/t_D) / F y overscan por línea o polinomio: Massey 1997; tarea `ccdproc` de IRAF; Craig, M. et al., *ccdproc* (Astropy), y su guía *CCD Data Reduction Guide* (Astropy, 2020).
- Fuentes de ruido y combinación de masters: Gilliland, R. L. 1992, en *Astronomical CCD Observing and Reduction Techniques*, ASP Conf. Ser. 23, 68. Newberry, M. V. 1991, PASP 103, 122.
- **Combinación**: promedio, mediana y sigma-clipping (κσ), como `imcombine` de IRAF.
- **Mediana rápida**: algoritmo de selección de Wirth, N. 1976, *Algorithms + Data Structures = Programs*, Prentice-Hall.

## Rayos cósmicos

- **L.A.Cosmic**: van Dokkum, P. G. 2001, PASP 113, 1420 («Cosmic-Ray Rejection by Laplacian Edge Detection»): laplaciano de la imagen sobremuestreada 2×, dividido por el ruido esperado (Poisson y lectura, sobre la mediana de 5×5), menos su mediana de 5×5; rayo donde pasa σ_clip y el cociente con la estructura fina (mediana 3×3 − mediana 7×7 de esa) pasa f_lim; vecinos con σ_clip y con σ_frac·σ_clip; varias pasadas.
- Valores por omisión (σ_clip 4.5, σ_frac 0.3, f_lim 5) como en astroscrappy: McCully, C. et al. 2018, Zenodo, doi:10.5281/zenodo.1482019.
- Otros métodos, no implementados: Pych, W. 2004, PASP 116, 148 (histograma en una sola imagen); Rhoads, J. E. 2000, PASP 112, 703 (filtrado con la PSF).

## Fringing (franjas de interferencia)

- **El fenómeno y los patrones de franjas** en CCD adelgazados con las líneas de OH del cielo nocturno: Howell, S. B. 2012, PASP 124, 263 («Fringe Science: Creating CCD Fringe Frames with Neon Emission Lines»; también las alternativas con lámpara de neón).
- **Patrón como mediana de imágenes de la noche con distintas posiciones**: Gullixson, C. A. 1992, en *Astronomical CCD Observing and Reduction Techniques*, ed. S. B. Howell, ASP Conf. Ser. 23, 130; la receta de ESO para EFOSC2 (combinar imágenes con distintos apuntados, calibradas con bias y flat, rechazando los valores altos).
- **Escala por pares de control** (máximos y mínimos vecinos del patrón): Snodgrass, C. & Carry, B. 2013, *The Messenger* 152, 14 («Automatic Removal of Fringes from EFOSC Images»).
- Otros métodos, no implementados: patrones que varían durante la noche (Prunet, S. et al. 2022, «A low-rank approach to image defringing», arXiv:2109.02562) y wavelets para flats (Rojo, P. & Harrington, J. 2006, ApJ 649, 553).

## Estadística robusta

- **Desviación absoluta mediana (MAD)** y el factor 1.4826 para pasarla a σ gaussiana: Rousseeuw, P. J. & Croux, C. 1993, J. Am. Stat. Assoc. 88, 1273.
- **Moda del fondo** ≈ 3·mediana − 2·media (relación empírica de Pearson), usada para el cielo en DAOPHOT: Stetson, P. B. 1987, PASP 99, 191.

## Fotometría de apertura y ruido

- **Ecuación CCD** (SNR con Poisson de la fuente, cielo, oscura y lectura, y el término n_pix/n_cielo): Merline, W. J. & Howell, S. B. 1995, Experimental Astronomy 6, 163; Howell 2006.
- **Aperturas con fracción exacta de píxel** en el borde: como en `phot` de IRAF/DAOPHOT (Stetson 1987).
- **Centroide** por primeros momentos sobre el fondo, y **FWHM por segundos momentos**: Howell 2006, cap. 5.
- **Curva de crecimiento, radio de SNR máxima y corrección de apertura**: Howell, S. B. 1989, PASP 101, 616; Stetson, P. B. 1990, PASP 102, 932. Tarea `mkapfile` de IRAF.
- **Punto cero** con estrellas del campo: promedio pesado por 1/σ² con rechazo; Massey & Davis 1992.

## Perfiles de estrellas y seeing

- **Perfil de Moffat**: Moffat, A. F. J. 1969, A&A 3, 455. Relación entre β, FWHM y turbulencia: Trujillo, I. et al. 2001, MNRAS 328, 977.
- **Ajuste no lineal de Levenberg-Marquardt**: Levenberg, K. 1944, Q. Appl. Math. 2, 164; Marquardt, D. W. 1963, J. SIAM 11, 431; Press et al. 2007.
- **Perfil promedio de muchas estrellas** normalizadas (perfil apilado) para el seeing.
- **Seeing y límite de difracción** (FWHM ≈ 1.03 λ/D del disco de Airy): Born, M. & Wolf, E., *Principles of Optics*; seeing y turbulencia: Fried, D. L. 1966, J. Opt. Soc. Am. 56, 1372; Sarazin, M. & Roddier, F. 1990, A&A 227, 294 (DIMM).

## Detección de fuentes y magnitud límite

- **Detección por filtro adaptado** (convolución con la PSF y umbral en σ): Stetson 1987 (DAOFIND); Bertin, E. & Arnouts, S. 1996, A&AS 117, 393 (SExtractor: FILTER, DETECT_THRESH, DETECT_MINAREA).
- **Segunda pasada sobre el residuo** (restar las estrellas medidas y volver a buscar): Stetson 1987 (DAOPHOT, `allstar`).
- **Cuentas de estrellas** log N(m), pendiente típica de 0.3 a 0.5 por magnitud: Bahcall, J. N. & Soneira, R. M. 1980, ApJS 44, 73.
- **Completitud al 50 %** comparando con la extrapolación de la ley de potencias, y **magnitud con SNR = 5**: criterios usuales en catálogos (por ejemplo Bertin & Arnouts 1996).
- **Brillo del cielo** en mag/″²: μ = −2.5·log₁₀(B / t / s²) + ZP.

## Alineado y combinación

- **Emparejado por triángulos** invariante a escala y rotación: Groth, E. J. 1986, AJ 91, 1244; Valdes, F. G. et al. 1995, PASP 107, 1119.
- **Transformación de semejanza** por mínimos cuadrados con rechazo.
- **Interpolación bicúbica de Keys**: Keys, R. G. 1981, IEEE Trans. ASSP 29, 1153. Para fotometría no se remuestrea: se llevan las posiciones a cada cuadro y se mide sobre los píxeles originales.
- **Objeto en movimiento** (cometas y asteroides): las posiciones se interpolan con la hora a mitad de exposición.

## Filtros de imagen

- Gaussiano, media, mediana, mínimo y máximo, paso alto, máscara de enfoque (*unsharp mask*), laplaciano y Sobel: Gonzalez & Woods.
- **Kernels del usuario**: convolución directa 2D.
- **Isofotas**: curvas de nivel por cuadrados marchantes (algoritmo bidimensional de Lorensen, W. E. & Cline, H. E. 1987, *Computer Graphics* 21, 163, «marching cubes»); forma de cada isofota por momentos de segundo orden, como en Bertin & Arnouts 1996.
- **Filtros para cometas**: Larson, S. M. & Sekanina, Z. 1984, AJ 89, 571 (filtro de gradiente rotacional y radial); Samarasinha, N. H. & Larson, S. M. 2014, Icarus 239, 168 (técnicas de realce de imágenes de cometas: 1/ρ, división por el promedio azimutal y sus artefactos).
- **Deconvolución de Richardson-Lucy**: Richardson, W. H. 1972, J. Opt. Soc. Am. 62, 55; Lucy, L. B. 1974, AJ 79, 745. Sobre sus límites (ruido, anillos, no conservación local del flujo): Starck & Murtagh 2006; Starck, J.-L., Pantin, E. & Murtagh, F. 2002, PASP 114, 1051.
- **FFT** radix 2 (Cooley, J. W. & Tukey, J. W. 1965, Math. Comp. 19, 297).
- **Wavelets à trous** (B3-spline), previstas: Starck & Murtagh 2006.

## Escalas, falso color y ajustes de los datos

- **Escala asinh** que conserva el color: Lupton, R., Gunn, J. E. & Szalay, A. 1999, AJ 118, 1406; Lupton, R. et al. 2004, PASP 116, 133.
- **Escalas logarítmica, potencia, cuadrática y sinh** de la vista: como las de SAOImage DS9 (Joye, W. A. & Mandel, E. 2003, ASP Conf. Ser. 295, 489).
- **Función de tonos medios** (MTF): la de la transformación de histograma de PixInsight (Pleiades Astrophoto); lleva el gris m al 0.5.
- **Ecualización adaptativa limitada (CLAHE)**: Zuiderveld, K. 1994, «Contrast Limited Adaptive Histogram Equalization», *Graphics Gems IV*, 474; Pizer, S. M. et al. 1987, *Computer Vision, Graphics and Image Processing* 39, 355.
- **Curvas suaves que no oscilan** (cúbica de Hermite monótona): Fritsch, F. N. & Carlson, R. E. 1980, SIAM J. Numer. Anal. 17, 238.
- **Mapas de color**: Viridis (van der Walt, S. & Smith, N. 2015, matplotlib); Cubehelix (Green, D. A. 2011, Bull. Astr. Soc. India 39, 289), con brillo creciente que también se lee impreso en gris. Divergente de ColorBrewer (Brewer, C. A., RdBu).
- **Luminancia y saturación**: coeficientes de Rec. ITU-R BT.709.

## Operaciones entre imágenes

- **Lenguaje de la cuenta**: análisis descendente recursivo (Aho, A. V., Lam, M. S., Sethi, R. & Ullman, J. D., *Compilers: Principles, Techniques, and Tools*, 2.ª ed., 2006); la idea de operar con imágenes por letras, como `imexpr` de IRAF y PixelMath de PixInsight.

## Cómo funcionan los métodos de alineado

Los tres buscan cuánto hay que correr (y, con estrellas, también girar y escalar) cada imagen para que coincida con la de referencia. Después la imagen se remuestrea con interpolación bicúbica, así los corrimientos pueden ser fracciones de píxel.

- **Correlación de fase.** Se toma un recuadro de la referencia y el mismo de la otra imagen (hasta 512×512 píxeles, centrado en lo más brillante), se les suaviza el borde con una ventana de Hann y se pasan al espacio de frecuencias con la FFT. Una imagen corrida tiene las mismas frecuencias que la original, solo cambia su fase; dividiendo una transformada por la otra queda solo esa diferencia de fase, y al volver al espacio de la imagen aparece un pico agudo justo en el corrimiento. La posición del pico se afina con una parábola; como la parábola tiende a quedarse cerca del píxel entero, se corre la imagen con lo estimado y se mide de nuevo lo que falta, dos o tres veces, hasta llegar a centésimas de píxel. Usa toda la estructura de la imagen (bandas de un planeta, cráteres, nebulosas, estrellas), no necesita estrellas sueltas y no se confunde con cambios de brillo entre filtros. Solo mide traslación. La altura del pico (0 a 1) indica qué tan clara fue la coincidencia.
- **Estrellas.** Se detectan las estrellas de las dos imágenes y se arman triángulos con las más brillantes. La forma de un triángulo (la relación entre sus lados) no cambia si la imagen se corre, se gira o cambia de escala, así que los triángulos de igual forma emparejan las estrellas aunque la imagen esté rotada. Con las parejas se calcula, por mínimos cuadrados y descartando las que no ajustan, la traslación, el giro y la escala (Groth 1986; Valdes et al. 1995). Necesita al menos tres estrellas en común; es el método para campos estelares y para imágenes tomadas con giro de campo.
- **Centro de brillo.** Se toma el promedio de las posiciones de los píxeles que superan un umbral sobre el fondo, pesado por su brillo: el centro del objeto. Es el más simple y rápido; sirve para un planeta o la Luna enteros sobre cielo negro, pero cualquier cambio de forma o de brillo entre filtros lo corre un poco.

## Color RGB

- **Correlación de fase** para el corrimiento entre canales: Kuglin, C. D. & Hines, D. C. 1975, Proc. IEEE Int. Conf. on Cybernetics and Society, 163; refinamiento subpíxel iterando el corrimiento (ver Guizar-Sicairos, M., Thurman, S. T. & Fienup, J. R. 2008, Opt. Lett. 33, 156, sobre el sesgo del ajuste del pico).
- **Ventana de Hann** para evitar el efecto de los bordes en la FFT.
- **LRGB**: luminancia de alta resolución con color de menor señal (técnica de Kunihiko Okano, 1990s; ver Wodaski, R. 2002, *The New CCD Astronomy*).
- **Balance de blanco con las estrellas**: las estrellas del campo blancas en promedio (mediana de los cocientes de flujo de apertura). La calibración con el color de catálogo (Gaia) queda para la etapa de astrofotografía.
- **Dispersión atmosférica** en planetaria: la refracción depende de la longitud de onda y separa los colores cerca del horizonte (Filippenko, A. V. 1982, PASP 94, 715).

## Series, fotometría diferencial y curvas de luz

- **Fotometría diferencial con ensamble** de comparaciones: Gilliland, R. L. & Brown, T. M. 1988, PASP 100, 754; Honeycutt, R. K. 1992, PASP 104, 435.
- **Transparencia relativa** por cuadro: mediana de los cocientes de flujo de las estrellas de la referencia.
- **Tiempos**: hora a mitad de exposición en JD; HJD y BJD_TDB según Eastman, J., Siverd, R. & Gaudi, B. S. 2010, PASP 122, 935. TT − UTC con los segundos intercalares del IERS (Bulletin C) y TDB − TT con el término principal; la Tierra respecto del baricentro con los elementos medios de Standish, E. M., *Keplerian Elements for Approximate Positions of the Major Planets* (JPL), corriendo el Sol por Júpiter, Saturno, Urano y Neptuno. Contrastado con ERFA (`epv00`, vía astropy): 0.09 s como máximo entre 1979 y 2047.
- **Comparación artificial óptima**: Broeg, C., Fernández, M. & Neuhäuser, R. 2005, Astron. Nachr. 326, 134 (cada comparación pesa por su dispersión contra las demás, iterando).
- **Formatos de salida**: AAVSO Extended File Format; ALCDEF (Asteroid Lightcurve Data Exchange Format; Warner, B. D. et al., Minor Planet Bulletin).

## Períodos

- **Lomb-Scargle**: Lomb, N. R. 1976, Ap&SS 39, 447; Scargle, J. D. 1982, ApJ 263, 835. Generalizado: Zechmeister, M. & Kürster, M. 2009, A&A 496, 577.
- **Dispersión de fase (PDM)**: Stellingwerf, R. F. 1978, ApJ 224, 953.
- **Series de Fourier para asteroides** (curvas bimodales, P y 2P, corrimientos de punto cero entre noches): Harris, A. W. et al. 1989, Icarus 77, 171.

## Fotometría PSF

- **Ajuste de PSF y grupos de estrellas** (DAOPHOT): Stetson, P. B. 1987, PASP 99, 191.
- **Perfil de Moffat**: Moffat, A. F. J. 1969, A&A 3, 455.
- **Restar estrellas con la PSF** (borrar estrellas que molestan antes de medir, y la imagen de residuos): tareas SUBSTAR y ALLSTAR de DAOPHOT (Stetson 1987; Stetson, P. B. 1992, en *Astronomical Data Analysis Software and Systems I*, ASP Conf. Ser. 25, 297); `make_residual_image` de photutils.
- **Fotometría forzada** (posición fija conocida, solo el flujo libre; o el flujo fijo de otros cuadros cuando un objeto móvil tapa la estrella): misma idea que la fotometría forzada de los relevamientos (p. ej. Lang, D., Hogg, D. W. & Mykytyn, D. 2016, *The Tractor*, ascl:1604.008).
- **Diseño de referencia** (PSF integrada en el píxel, fondo local, agrupamiento, imagen de residuos): photutils.psf, Astropy Project, https://photutils.readthedocs.io/.

## Objetos móviles, actividad y polvo cometario

- **Perfil del objeto contra el estelar** para buscar comas débiles: Luu, J. X. 1992 (NEAs); Martino, S. 2022, *Análisis de actividad en objetos transicionales*, tesis de maestría, PEDECIBA Física, Universidad de la República (dir. G. Tancredi), §4.1 (exceso entre 1.5 y 3 FWHM).
- **Magnitud reducida** m(1, 1, α) = m − 5 log(rΔ): Jewitt, D. & Luu, J. 1989; uso en ACOs y asteroides activados: Tancredi, G. 2014; Martino et al. 2019.
- **Afρ**: A'Hearn, M. F., Schleicher, D. G., Millis, R. L., Feldman, P. D. & Thompson, D. T. 1984, AJ 89, 579. Afρ = (2 r Δ)² / ρ · 10^(0.4 (m☉ − m)), con r en UA y Δ, ρ en cm; constante con ρ para una coma estacionaria. Corrección de fase compuesta: Schleicher, D. G. & Bair, A. N. 2011, AJ 141, 177 (prevista; por ahora un coeficiente lineal).
- **Tiempo de luz**: Δ / c = 0.0057755 d por UA.

## Curva de fase de asteroides

- **Sistema H, G**: Bowell, E., Hapke, B., Domingue, D., Lumme, K., Peltoniemi, J. & Harris, A. W. 1989, en *Asteroids II* (Binzel, Gehrels y Matthews, eds.), Univ. of Arizona Press, p. 524. Forma de dos exponenciales: Φ1 = exp(−3.33 tan^0.63(α/2)), Φ2 = exp(−1.87 tan^1.22(α/2)); H(α) = H − 2.5 log[(1−G)Φ1 + GΦ2].
- **Sistema H, G1, G2**: Muinonen, K., Belskaya, I. N., Cellino, A., Delbò, M., Levasseur-Regourd, A.-C., Penttilä, A. & Tedesco, E. F. 2010, Icarus 209, 542. Funciones base lineales hasta 7.5° y splines cúbicos sujetos con los nodos y derivadas de la tabla del artículo; adoptado por la UAI en 2012.
- **Sistema H, G12\***: Penttilä, A., Shevchenko, V. G., Wilkman, O. & Muinonen, K. 2016, Planet. Space Sci. 123, 117. G1 = 0.84293649 G12\*, G2 = 0.53513350 (1 − G12\*).
- **Ajuste e intervalos**: Levenberg-Marquardt sobre la magnitud reducida; covarianza (JᵀWJ)⁻¹ escalada con χ²/(n − p) y intervalo del 95 % con la t de Student, como `nlinfit` y `nlparci` de Matlab. La t se obtiene invirtiendo la beta incompleta (fracción continua de Lentz, *Numerical Recipes*).
- **Corrección de fase y período**: cada observación se lleva a m(1, 1, 0) = m − 5 log(rΔ) − [Φ(α) − H] con la curva ajustada y se le resta el tiempo de luz Δ/c antes del periodograma (como en Tancredi et al. 2012, que corrigieron con su G antes de FALC; Harris et al. 1989, Icarus 77, 171). La amplitud es la pico a pico de la serie de Fourier ajustada al período elegido.
- **Diámetro**: D = 1329 km / √p_V · 10^(−H_V/5) (Fowler, J. W. & Chillemi, J. R. 1992, *IRAS Minor Planet Survey*, PL-TR-92-2049; Harris, A. W. & Lagerros, J. S. V. 2002, *Asteroids III*, 205). H se lleva a V con el color V − R del tipo (Dandy, C. L., Fitzsimmons, A. & Collander-Brown, S. J. 2003, Icarus 163, 363). Albedos típicos por tipo: Mainzer, A. et al. 2011, ApJ 741, 90 (NEOWISE); DeMeo, F. E. & Carry, B. 2013, Icarus 226, 723.
- **Elongación**: a/b ≥ 10^(0.4·A(0)) para un elipsoide visto desde el ecuador; la amplitud crece con la fase como A(α) = A(0)(1 + s·α), con s ≈ 0.030 mag/° para tipo S, 0.015 para C y 0.013 para M (Zappalà, V., Cellanetti, A., Barucci, M. A., Fulchignoni, M. & Lupishko, D. F. 1990, A&A 231, 548).
- **Magnitud de la noche y prueba**: Tancredi, G., Bruzzone, S., Roland, S., Salvo, R. & Martínez, M. 2012, *5088 Tancredi: rotation period and phase coefficients*, Minor Planet Bull. 39, 14. Mediana de la noche, error √(Σσ²)/N y amplitud entre los percentiles 10 y 90. Con su Tabla I (la columna R(1,1,α) es la mediana aparente; la reducida es m − 5 log(rΔ)) el ajuste da H = 12.36 [12.29, 12.43], G = 0.064 [−0.038, 0.165]; el artículo da 12.36 [12.30, 12.43] y 0.058 [−0.036, 0.153]. Está en las pruebas.

## Estrellas variables: mínimos, O−C y estimaciones físicas

- **Tiempos de mínimo**: Kwee, K. K. & van Woerden, H. 1956, BAN 12, 327. La rama de la curva se interpola a pasos iguales (tantos como observaciones) y se refleja alrededor de un T de prueba; la suma S(T) de los cuadrados de las diferencias se ajusta con una parábola por tres puntos separados un paso; el mínimo de la parábola es el tiempo y σ² = (4AC − B²) / (4A²(Z − 1)), con Z = N/4 pares independientes. Con datos simulados el error resulta un poco mayor que la dispersión real (15 s contra 11 s en las pruebas), como se conoce del método.
- **Ventana**: el tramo alrededor del mínimo más débil que la mitad de la profundidad (curva suavizada con mediana de 5), o 0.08 del período con efeméride, o la que se fije a mano.
- **Diagrama O−C**: Sterken, C. (ed.) 2005, *The Light-Time Effect in Astrophysics*, ASP Conf. Ser. 335 (Sterken, «The O−C diagram: basic procedures»). Efeméride T = T0 + P·E (+ Q·E²) por mínimos cuadrados con pesos 1/σ² si todos los mínimos tienen error; errores escalados por χ²/(n − p). dP/dt = 2Q/P. Los secundarios tienen época semientera.
- **Temperatura efectiva**: Ballesteros, F. J. 2012, EPL 97, 34008: T = 4600 K · [1/(0.92 (B−V)₀ + 1.7) + 1/(0.92 (B−V)₀ + 0.62)].
- **Relaciones período-luminosidad**: Cefeidas clásicas, M_V = −2.43 (log P − 1) − 4.05 (Benedict, G. F. et al. 2007, AJ 133, 1810, con paralajes del HST); RR Lyrae, ⟨M_V⟩ = 0.23 [Fe/H] + 0.984 en la escala de Zinn y West (Catelan, M. & Cortés, C. 2008, ApJ 676, L135); δ Scuti en el modo fundamental, M_V = −2.90 log P − 0.190 [Fe/H] − 1.27 (McNamara et al. 2004, citada en McNamara, D. H. 2007, arXiv:astro-ph/0702107). Distancia con A_V = 3.1 E(B−V).

## Cometas: coma, cola, chorros y estallidos

- **Pendiente del perfil**: Jewitt, D. C. & Meech, K. J. 1987, ApJ 317, 992. Brillo superficial ∝ ρ^k: k = −1 para una coma estacionaria con velocidad constante y k ≈ −1.5 con presión de radiación. El perfil es la mediana de anillos de 1 px; el ajuste en log-log va con pesos y, si se pide, con un resto de cielo libre (A ρ^k + c por Levenberg-Marquardt), porque el cielo medido en un anillo dentro de la coma empina la pendiente.
- **Producción de polvo**: Q = (2/3) a ρ_d v Afρ / p con granos de un solo tamaño (Jorda 1995, en Lorin, O. & Rousselot, P. 2007, MNRAS 376, 881). Velocidad por omisión v = 465 r^−0.5 m/s y valores de a = 0.5 µm, 1000 kg/m³ como en Rousselot, P. 2008, A&A 480, 543 (174P/Echeclus, Afρ = 100 m a 13 UA da unos 86 kg/s; está en las pruebas). Es un orden de magnitud: depende sobre todo del tamaño y la velocidad supuestos.
- **Dirección antisolar**: el Sol de baja precisión de Meeus (*Astronomical Algorithms*, 2.ª ed., cap. 25), llevado al equinoccio J2000 del WCS; el ángulo de posición antisolar es el del Sol más 180°, como PsAng de JPL Horizons. Verificado con astropy (get_sun) a 0.01°. −v se toma de Horizons (PsAMV).
- **Chorros y rotación**: ángulo del máximo del perfil azimutal (sectores de 5°, máximo refinado con una parábola) en cada imagen; el período sale del giro lineal 360°/(dPA/dt) o del periodograma del seno del ángulo (Lomb-Scargle generalizado de la ventana de períodos); el seno es periódico tanto si el chorro gira como si oscila.
- **Estallidos**: la base es la mediana de los puntos normales de los días anteriores (los ya marcados no entran), con σ de su dispersión robusta y el error del punto; un estallido son dos o más puntos seguidos más brillantes que la base en más del umbral en magnitudes y en σ (o uno solo con el doble de σ).

## Galaxias

- **Isofotas elípticas**: Jedrzejewski, R. I. 1987, MNRAS 226, 747. La intensidad sobre cada elipse se ajusta con I(E) = I₀ + A₁ sen E + B₁ cos E + A₂ sen 2E + B₂ cos 2E (E: anomalía excéntrica) y el armónico más grande corrige la geometría: centro sobre el eje mayor −B₁/(dI/da), sobre el menor −A₁(1−ε)/(dI/da), elipticidad −2B₂(1−ε)/(a dI/da) y ángulo 2A₂(1−ε)/(a dI/da ((1−ε)²−1)). Los pasos se limitan (0.1 a en el centro, 0.1 en ε, 10° en el ángulo) porque la corrección es lineal y desde lejos se pasa de largo. Converge cuando el armónico mayor queda por debajo de 0.04 veces el rms. El gradiente sale de una elipse 10 % mayor; si su error relativo supera 0.5, la geometría queda fija (como `maxgerr` de photutils). Armónicos 3 y 4 normalizados como −A_n/(a dI/da): a4 > 0 isofotas de disco, < 0 de caja (Bender, R. & Möllenhoff, C. 1987, A&A 177, 71). Implementaciones de referencia: IRAF/STSDAS `ellipse` (Busko 1996) y photutils `isophote` (Bradley et al., Astropy).
- **Modelo**: cada píxel toma la intensidad interpolada entre las isofotas que lo encierran, buscando su radio elíptico con la geometría de la isofota más cercana (como `bmodel` de IRAF).
- **Perfil de Sérsic**: Sérsic, J. L. 1963, Bol. Asoc. Argentina Astron. 6, 41. I(r) = I_e exp(−b_n ((r/r_e)^(1/n) − 1)), b_n de Ciotti, L. & Bertin, G. 1999, A&A 352, 447. Luminosidad total 2π n r_e² I_e e^(b_n) b_n^(−2n) Γ(2n) q (Graham, A. W. & Driver, S. P. 2005, PASA 22, 118). De Vaucouleurs (1948) es n = 4; un disco exponencial (Freeman, K. C. 1970, ApJ 160, 811), I₀ e^(−r/h), con luminosidad 2π h² I₀ q. El ajuste es en magnitudes, con Levenberg-Marquardt.
- **Petrosian**: Petrosian, V. 1976, ApJ 209, L1; η(a) = I(a)/⟨I⟩(<a) = 0.2 como en el SDSS (Blanton, M. R. et al. 2001, AJ 121, 2358); flujo total dentro de 2 r_P.
- **Concentración**: C = 5 log(r80/r20) (Bershady, M. A., Jangren, A. & Conselice, C. J. 2000, AJ 119, 2645; Conselice, C. J. 2003, ApJS 147, 1). Elípticas C ≈ 4–5, discos ≈ 3.

## Estrellas dobles

- **Interferometría speckle**: Labeyrie, A. 1970, A&A 6, 85. Con cuadros más cortos que el tiempo de coherencia de la atmósfera, el espectro de potencia promedio ⟨|I(f)|²⟩ = |O(f)|² ⟨|T(f)|²⟩ conserva la información hasta la frecuencia de corte D/λ; para una doble |O(f)|² ∝ 1 + q² + 2q cos(2π f·ρ).
- **Recorte y espectro**: cada cuadro se recorta n×n alrededor del máximo (suma 3×3), con el fondo (mediana del borde) restado y el octavo exterior suavizado con un coseno; el sesgo de ruido es la mediana del espectro más allá de 1.3 D/λ.
- **Ajuste de las franjas**: P(f) = E(|f|) (1 + b cos(2π f·v)) con E libre en cada anillo y b = 2q/(1 + q²), por Nelder-Mead desde el pico de la autocorrelación. Sin referencia vale si ⟨|T|²⟩ es isótropa (turbulencia pareja, sin dispersión atmosférica ni vibración en una dirección); con referencia, P es el cociente con el espectro de la estrella simple. En simulaciones con pantallas de Kolmogorov (λ/D = 5–6 px, separaciones de 1.4 y 2 λ/D) el ajuste da θ dentro de 0.5°, Δm dentro de 0.1 mag y ρ alrededor de 1 % larga; el error de los subconjuntos no incluye ese sesgo.
- **Autocorrelación**: transformada inversa del espectro (o del cociente) con una ventana de Hann hasta el corte; sin referencia se le resta la mediana de cada anillo (el halo del seeing), para mostrarla y para el arranque del ajuste.
- **Cuadrante**: la imagen afortunada (desplazar y sumar, Bates, R. H. T. & Cady, F. M. 1980, Opt. Commun. 32, 365) sobre el porcentaje de cuadros más nítidos (pico/flujo): la compañera está del lado con más luz.
- **Errores**: cinco subconjuntos de cuadros intercalados; error de la media de los cinco.
- **Calibración por deriva**: con el motor apagado una estrella recorre 15.0411 cos δ ″ por segundo de tiempo; la recta de su centroide contra el tiempo da la escala y la dirección del oeste. El ángulo de posición se cuenta desde el norte hacia el este; una diagonal invierte el sentido (casilla «espejada»), que conviene verificar con una doble de órbita conocida (por ejemplo del Sixth Catalog of Orbits del USNO).
- **Época**: año besseliano B = 1900 + (JD − 2415020.31352)/365.242198781, como en el WDS.

## Fotometría de tránsitos exoplanetarios

- **Ruido rojo** en curvas de tránsito: Pont, F., Zucker, S. & Queloz, D. 2006, MNRAS 373, 231. **Factor β** por promedios en el tiempo: Winn, J. N. et al. 2008, ApJ 683, 1076 (y Gillon, M. et al. 2006); otros métodos: Carter, J. A. & Winn, J. N. 2009, ApJ 704, 51.
- **Centelleo**: Young, A. T. 1967, AJ 72, 747; con el factor 1.5 de Osborn, J., Föhring, D., Dhillon, V. S. & Wilson, R. W. 2015, MNRAS 452, 1707 (la fórmula de Young subestima la mediana en los grandes observatorios).
- **Desenfoque** para fotometría de milimagnitudes: Southworth, J. et al. 2009, MNRAS 396, 1023 (WASP-5) y 399, 287 (WASP-4).
- **Programas de referencia**: AstroImageJ (Collins, K. A., Kielkopf, J. F., Stassun, K. G. & Hessman, F. V. 2017, AJ 153, 77); EXOTIC (Exoplanet Watch, NASA/JPL, Zellem, R. T. et al.).
- **Modelo del tránsito** (previsto): Mandel, K. & Agol, E. 2002, ApJ 580, L171 (oscurecimiento al limbo cuadrático).
- **Tiempos y efemérides con aficionados**: ExoClock (Kokori, A. et al. 2021, Exp. Astron. 53, 547; 2022, ApJS 258, 40; 2023, ApJS 265, 4); Exoplanet Transit Database (Poddaný, S., Brát, L. & Pejcha, O. 2010, New Astron. 15, 297).
- **Variaciones en los tiempos de tránsito (TTV)** (previsto, con Mechanica): Miralda-Escudé, J. 2002, ApJ 564, 1019; Agol, E., Steffen, J., Sari, R. & Clarkson, W. 2005, MNRAS 359, 567; Holman, M. J. & Murray, N. W. 2005, Science 307, 1288. Decaimiento orbital de WASP-12b: Yee, S. W. et al. 2020, ApJL 888, L5; con datos de aficionados, Nediyedath, A. S. et al. 2023, JAAVSO 51 (2).
- **Búsqueda de tránsitos** (prevista): Kovács, G., Zucker, S. & Mazeh, T. 2002, A&A 391, 369 (BLS).

## Masa de aire, extinción y transformación al sistema estándar

- **Masa de aire**: Hardie, R. H. 1962, en *Astronomical Techniques*, ed. W. A. Hiltner, Univ. of Chicago Press, cap. 8 (fórmula con sec z). Otras: Young, A. T. 1994, Applied Optics 33, 1108; Kasten, F. & Young, A. T. 1989, Applied Optics 28, 4735.
- **Tiempo sidéreo** (GMST): Aoki, S. et al. 1982, A&A 105, 359; Meeus 1998.
- **Ley de Bouguer** y extinción de primer y segundo orden (k′, k″), **reducción conjunta** con término de color: Hardie 1962; Harris, W. E., FitzGerald, M. P. & Reed, B. C. 1981, PASP 93, 507; Massey & Davis 1992 (tareas `photcal`: `mkimsets`, `mknobsfile`, `mkcatalog`, `mkconfig`, `fitparams`, `invertfit`).
- **Sistemas fotométricos**: Johnson, H. L. & Morgan, W. W. 1953, ApJ 117, 313 (UBV); Cousins, A. W. J. 1976, MmRAS 81, 25 (RI); Bessell, M. S. 1990, PASP 102, 1181 (bandas UBVRI y longitudes de onda efectivas); Fukugita, M. et al. 1996, AJ 111, 1748 (ugriz de SDSS).
- **Estrellas estándar**:
  - Landolt, A. U. 1992, AJ 104, 340: zonas ecuatoriales, el conjunto que define en la práctica el sistema UBVRI de Johnson-Kron-Cousins.
  - Landolt, A. U. 2009, AJ 137, 4186: actualización y estrellas nuevas (8.9 < V < 16.3).
  - Clem, J. L. & Landolt, A. U. 2013, AJ 146, 88: campos de estándares más débiles.
  - Stetson, P. B. 2000, PASP 112, 925, y la colección de estándares secundarias de Stetson, que llega a V ≈ 20.
  - Henden, A. A. et al., APASS (AAVSO Photometric All-Sky Survey), DR9/DR10: B, V, g′, r′, i′ en todo el cielo, hasta V ≈ 16.
  - Gaia Collaboration, Montegriffo, P. et al. 2023, A&A 674, A33: Gaia Synthetic Photometry Catalogue (GSPC), con UBVRI de Johnson-Kron-Cousins y ugriz estandarizados para unos 220 millones de estrellas, a partir de los espectros XP de Gaia DR3. Con ella cualquier campo puede servir de campo de estándares.
  - Pancino, E. et al. 2022, A&A 664, A109: las colecciones de Landolt y Stetson revisadas con Gaia EDR3.

## Catálogos para comparación y calibración (previstos)

- AAVSO Variable Star Plotter (VSP): secuencias de comparación para variables.
- APASS y Gaia DR3 (incluida la GSPC), por VizieR (CDS, Estrasburgo).
