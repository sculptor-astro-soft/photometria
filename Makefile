# Photometria — procesamiento y fotometría de imágenes astronómicas.
# GTK 2.24 + Cairo. Compila en Slackware 15.0 y en cualquier Linux con GTK 2.24.
#
#   make            programa
#   make test       pruebas del núcleo (no necesitan GTK)
#   make asan       pruebas con AddressSanitizer y UBSan
#   make install    PREFIX=/usr/local, DESTDIR para paquetes
#   make windows    el programa para Windows 7 en adelante, desde Linux (ver más abajo)

PREFIX  ?= /usr/local
LOCALEDIR ?= $(PREFIX)/share/locale
DESTDIR ?=
CC      ?= gcc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=gnu99 -Wall -Wextra -Wno-unused-parameter
LDLIBS  += -lm
# FreeBSD y los otros BSD: gettext está en los paquetes (LOCALBASE), no en el sistema
include tools/sas-bsd.mk
# Versión alfa: Afρ, speckle, cúmulos y mínimos/O−C quedan apagados. «make EXPERIMENTAL=1» los prende
# (o, sin recompilar, PHOTOMETRIA_EXPERIMENTAL=1 al abrir el programa).
EXPERIMENTAL ?= 0
ifeq ($(EXPERIMENTAL),1)
CFLAGS  += -DPM_EXPERIMENTAL=1
endif
CFLAGS  += $(SAS_CPPFLAGS)
LDLIBS  += $(SAS_LIBS)
# Archivos de más de 2 GB (videos SER, cubos) también en sistemas de 32 bits.
CPPFLAGS += -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE

# Sin los archivos de desarrollo de GTK 2, pkg-config no devuelve nada y el compilador se detiene en
# «glib.h: No such file or directory». Se avisa antes, solo si se compila el programa (las pruebas no usan GTK).
ifneq ($(if $(MAKECMDGOALS),$(filter all photometria install,$(MAKECMDGOALS)),si),)
ifneq ($(shell pkg-config --exists gtk+-2.0 2>/dev/null && echo si),si)
$(error Faltan pkg-config o los archivos de desarrollo de GTK 2 (gtk+-2.0). Debian/Ubuntu: sudo apt install build-essential pkg-config libgtk2.0-dev gettext ; Fedora: sudo dnf install gcc make pkgconf-pkg-config gtk2-devel gettext ; Slackware 15: vienen con gtk+2 ; FreeBSD: pkg install gtk2 pkgconf gettext-tools gmake)
endif
ifeq ($(shell command -v msgfmt 2>/dev/null),)
$(error Falta msgfmt para compilar las traducciones. Debian/Ubuntu: sudo apt install gettext ; Fedora: sudo dnf install gettext ; Slackware 15: paquete gettext-tools ; FreeBSD: pkg install gtk2 pkgconf gettext-tools gmake)
endif
endif

GTK_CFLAGS := $(shell pkg-config --cflags gtk+-2.0)
GTK_LIBS   := $(shell pkg-config --libs gtk+-2.0)

# Languages: the text in the sources is Spanish; po/<lang>.po translates it (see po/README)
LINGUAS = en fr pt
# es: el castellano es el idioma del código y po/es.po solo trae la cabecera. Hace falta igual: sin un
# photometria.mo en castellano, GLib tampoco traduce los textos de GTK (Cancelar, Abrir, el diálogo de
# archivos), porque g_dgettext supone que la app no está traducida a ese idioma.
MOLANGS = es $(LINGUAS)
MO      = $(MOLANGS:%=locale/%/LC_MESSAGES/photometria.mo)
I18N    = -DGETTEXT_PACKAGE='"photometria"' -DLOCALEDIR='"$(LOCALEDIR)"'

APP  = photometria
# core/sac: Sculptor Astro Core (github.com/sculptor-astro-soft/sculptor-astro-core), the core shared with
# Astrometria, as a git subtree. Only what Photometria uses; its header is our PmHeader (core/sac_host.h).
SAC     = core/sac/catalog.o core/sac/plate.o core/sac/photband.o core/sac/wcs.o core/sac/match.o core/sac/hdrfix.o
SACFLAGS = -Icore -DSAC_HOST_HEADER='"sac_host.h"'
CORE = core/header.o core/image.o core/fits.o core/stats.o core/stretch.o \
       core/phot.o core/bmp.o core/load.o core/filter.o core/profile.o core/align.o core/calib.o core/seeing.o core/growth.o core/series.o core/diffphot.o core/period.o core/cosmic.o core/timescale.o core/psfphot.o core/activity.o core/limmag.o core/airmass.o core/stdcal.o core/platesolve.o core/contour.o core/pixmath.o core/adjust.o core/rgb.o core/camchar.o core/cmd.o core/phase.o core/minima.o core/cometphys.o core/galaxy.o core/doubles.o core/video.o core/comet.o core/deconv.o $(SAC) core/sas_compat.o
UI   = ui/main.o ui/sculptor_icons.o ui/icons.o ui/blink.o ui/splash.o ui/i18n.o ui/app_icon.o ui/about.o ui/guide.o ui/app.o ui/mdi.o ui/view.o ui/histo.o ui/mirilla.o \
       ui/headedit.o ui/export.o ui/cli.o ui/config.o ui/plot.o ui/plots.o ui/process.o ui/calibui.o ui/cosmic.o ui/seeing.o ui/growth.o ui/series.o ui/diffphot.o ui/period.o ui/activity.o ui/limmag.o ui/stdcal.o ui/help.o ui/region.o ui/solve.o ui/isophote.o ui/contourmap.o ui/pixmath.o ui/adjust.o ui/rgb.o ui/equipo.o ui/cumulo.o ui/fase.o ui/minimos.o ui/cometa.o ui/galaxia.o ui/dobles.o ui/filters2.o ui/hdrfixui.o

all: $(APP) $(MO)

$(APP): $(CORE) $(UI)
	$(CC) $(CFLAGS) -o $@ $^ $(GTK_LIBS) $(LDLIBS)

core/%.o: core/%.c core/*.h core/sac/*.h
	$(CC) $(CPPFLAGS) $(SACFLAGS) $(CFLAGS) $(I18N) -c -o $@ $<

ui/%.o: ui/%.c ui/*.h core/*.h core/sac/*.h
	$(CC) $(CPPFLAGS) $(SACFLAGS) $(CFLAGS) -Wno-deprecated-declarations -DDATADIR='"$(PREFIX)/share/photometria"' $(I18N) $(GTK_CFLAGS) -c -o $@ $<

locale/%/LC_MESSAGES/photometria.mo: po/%.po
	@mkdir -p $(dir $@)
	msgfmt -c -o $@ $<

# po/photometria.pot from the sources, and the translations brought up to date with it
pot:
	xgettext --from-code=UTF-8 -k_ -kN_ -kC_:1c,2 --add-comments=TRANSLATORS: --package-name=Photometria \
	  --msgid-bugs-address=https://github.com/sculptor-astro-soft/photometria/issues -o po/photometria.pot core/*.c $(SAC:.o=.c) ui/*.c
update-po: pot
	for l in $(LINGUAS); do msgmerge -q --backup=none -U po/$$l.po po/photometria.pot; msgattrib --no-obsolete -o po/$$l.po po/$$l.po; done

tests/test_core: tests/test_core.c $(CORE:.o=.c) core/*.h core/sac/*.h
	$(CC) $(CPPFLAGS) $(SACFLAGS) $(CFLAGS) -o $@ tests/test_core.c $(CORE:.o=.c) $(LDLIBS)

test: tests/test_core
	./tests/test_core

asan:
	$(CC) $(SACFLAGS) $(SAS_CPPFLAGS) -std=gnu99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
	    -o tests/test_core_asan tests/test_core.c $(CORE:.o=.c) -lm $(SAS_LIBS)
	./tests/test_core_asan

# Sin «install -D» (GNU): así también anda con el install de los BSD.
SHARE = $(DESTDIR)$(PREFIX)/share
install: $(APP) $(MO)
	mkdir -p $(DESTDIR)$(PREFIX)/bin $(SHARE)/photometria/themes $(SHARE)/photometria/fonts $(SHARE)/applications $(SHARE)/doc/photometria
	install -m 755 $(APP) $(DESTDIR)$(PREFIX)/bin/$(APP)
	install -m 644 data/themes/classic.gtkrc data/themes/night.gtkrc $(SHARE)/photometria/themes/
	install -m 644 data/fonts/* $(SHARE)/photometria/fonts/
	for l in $(MOLANGS); do mkdir -p $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES; \
	  install -m 644 locale/$$l/LC_MESSAGES/photometria.mo $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/; done
	install -m 644 photometria.desktop $(SHARE)/applications/
	install -m 644 docs/DISENO.md README.md $(SHARE)/doc/photometria/
	$(MAKE) install-icon
	install -m 755 uninstall.sh $(SHARE)/photometria/uninstall.sh

# Lo instalado, sin preguntar y sin tocar los archivos del usuario (para eso, ./uninstall.sh).
# Con un PREFIX en la carpeta personal, deja la carpeta de datos si también tiene archivos del usuario.
uninstall:
	sh uninstall.sh --prefix $(DESTDIR)$(PREFIX) --keep-data --yes

# The icon of Photometria: the drawing of its splash medallion (art/icon, made by `make icon`)
ICON_SIZES = 16 22 24 32 48 64 128 256
install-icon:
	for s in $(ICON_SIZES); do install -d $(DESTDIR)$(PREFIX)/share/icons/hicolor/$${s}x$${s}/apps; \
	  install -m 644 art/icon/photometria-$$s.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/$${s}x$${s}/apps/photometria.png; done
	install -d $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps
	install -m 644 art/icon/photometria.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/
# si ya hay una caché de íconos en este PREFIX, se rehace: con una caché vieja el menú no ve el ícono nuevo
	if [ -z "$(DESTDIR)" ] && { [ -f $(PREFIX)/share/icons/hicolor/index.theme ] || \
	     [ -f $(PREFIX)/share/icons/hicolor/icon-theme.cache ]; }; then \
	  gtk-update-icon-cache -q -f -t $(PREFIX)/share/icons/hicolor || true; fi

# Redraws art/icon and ui/app_icon_img.h (needs rsvg-convert)
icon:
	python3 tools/app_icon.py art/splash/photometria-perfil.svg photometria art/icon && mv art/icon/app_icon_img.h ui/

# ---------------------------------------------------------------- Windows
# Desde Linux, con MinGW-w64 y la pila de GTK2 para Windows 7 que arma observatorium/windows/build-deps.sh:
#   make windows WINROOT=…/observatorium/windows/build/i686/root
# Deja en build-win/ photometria.exe, las pruebas (build-win/tests/) y las traducciones. El zip con todo lo
# que hace falta para abrirlo (DLL, tema, fuentes, curl) lo arma observatorium/windows/make-app.sh.
# core/sas_compat.h entra en todos los archivos con -include: lo de Windows no ensucia el código común.
# -Wno-format: GCC revisa los formatos con las reglas de msvcrt (sin %zu), pero GLib y libintl usan su propio
# printf, que sí los entiende; los formatos ya los revisa la compilación de Linux.
WINHOST ?= i686-w64-mingw32
WINROOT ?=
WB      := build-win
WPKG     = PKG_CONFIG_LIBDIR=$(WINROOT)/lib/pkgconfig PKG_CONFIG_PATH= PKG_CONFIG_SYSROOT_DIR= pkg-config
WCC      = $(WINHOST)-gcc
WCFLAGS  = -O2 -g -fno-omit-frame-pointer -std=gnu99 -D_FILE_OFFSET_BITS=64 -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 \
           -D__USE_MINGW_ANSI_STDIO=1 -mms-bitfields $(if $(filter i686%,$(WINHOST)),-march=i686 -msse2 -mfpmath=sse) \
           -Wall -Wextra -Wno-unused-parameter -Wno-format $(I18N) \
           -Icore/winstub $(SACFLAGS) -I$(WINROOT)/include -include core/sas_compat.h \
           $(if $(filter 1,$(EXPERIMENTAL)),-DPM_EXPERIMENTAL=1)
WLIBS    = -L$(WINROOT)/lib -lintl -lz -lgdi32 -lshell32 -lm
WCORE    = $(CORE:%.o=$(WB)/%.o)
WUI      = $(UI:%.o=$(WB)/%.o) $(WB)/ui/photometria-rc.o

windows:
	@[ -n "$(WINROOT)" ] && [ -f "$(WINROOT)/lib/pkgconfig/gtk+-2.0.pc" ] || { echo "Falta WINROOT: la pila de \
	observatorium/windows (sh windows/build-deps.sh), por ejemplo WINROOT=…/windows/build/i686/root"; exit 1; }
	@command -v $(WCC) >/dev/null || { echo "Falta $(WCC) (Debian/Ubuntu: apt install gcc-mingw-w64-i686)"; exit 1; }
	$(MAKE) $(WB)/$(APP).exe $(WB)/tests/test_core.exe $(MOLANGS:%=$(WB)/locale/%/LC_MESSAGES/photometria.mo)

$(WB)/$(APP).exe: $(WCORE) $(WUI)
	$(WCC) -mwindows -static-libgcc -o $@ $^ $$($(WPKG) --libs gtk+-2.0) $(WLIBS)

$(WB)/tests/test_core.exe: tests/test_core.c $(WCORE)
	@mkdir -p $(dir $@)
	$(WCC) $(WCFLAGS) -static-libgcc -o $@ $^ $(WLIBS)

$(WB)/core/%.o: core/%.c core/*.h core/sac/*.h
	@mkdir -p $(dir $@)
	$(WCC) $(WCFLAGS) -c -o $@ $<

$(WB)/ui/%.o: ui/%.c ui/*.h core/*.h core/sac/*.h
	@mkdir -p $(dir $@)
	$(WCC) $(WCFLAGS) -Wno-deprecated-declarations $$($(WPKG) --cflags gtk+-2.0) -c -o $@ $<

$(WB)/ui/photometria-rc.o: ui/photometria.rc art/icon/photometria.ico
	@mkdir -p $(dir $@)
	$(WINHOST)-windres -I. -o $@ $<

$(WB)/locale/%/LC_MESSAGES/photometria.mo: po/%.po
	@mkdir -p $(dir $@)
	msgfmt -c -o $@ $<

clean:
	rm -rf locale $(WB)
	rm -f $(APP) core/*.o core/sac/*.o ui/*.o tests/test_core tests/test_core_asan tests/fuzz tests/mkfield tests/mkseries


fuzz:
	$(CC) $(SACFLAGS) $(SAS_CPPFLAGS) -std=gnu99 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
	    -fno-omit-frame-pointer -o tests/fuzz tests/fuzz.c $(CORE:.o=.c) -lm $(SAS_LIBS)
	./tests/fuzz 4000

.PHONY: icon install-icon all test asan fuzz install clean uninstall windows

tests/mkfield: tests/mkfield.c $(CORE:.o=.c) core/*.h
	$(CC) $(CPPFLAGS) $(SACFLAGS) $(CFLAGS) -o $@ tests/mkfield.c $(CORE:.o=.c) $(LDLIBS)

tests/mkseries: tests/mkseries.c $(CORE:.o=.c) core/*.h
	$(CC) $(CPPFLAGS) $(SACFLAGS) $(CFLAGS) -o $@ tests/mkseries.c $(CORE:.o=.c) $(LDLIBS)

# Las referencias se incluyen como texto en el programa.
ui/refs.inc: docs/REFERENCIAS.md
	sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $< > $@

ui/help.o $(WB)/ui/help.o: ui/refs.inc

# La guía de uso (docs/ayuda/*.txt) va dentro del programa: ver ui/help.h.
ui/help_text.h: docs/ayuda/*.txt tools/make_help.sh
	sh tools/make_help.sh ui/help_text.h

ui/app.o $(WB)/ui/app.o: ui/help_text.h
