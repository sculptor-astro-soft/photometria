# Photometria — procesamiento y fotometría de imágenes astronómicas.
# GTK 2.24 + Cairo. Compila en Slackware 15.0 y en cualquier Linux con GTK 2.24.
#
#   make            programa
#   make test       pruebas del núcleo (no necesitan GTK)
#   make asan       pruebas con AddressSanitizer y UBSan
#   make install    PREFIX=/usr/local, DESTDIR para paquetes

PREFIX  ?= /usr/local
DESTDIR ?=
CC      ?= gcc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=gnu99 -Wall -Wextra -Wno-unused-parameter
LDLIBS  += -lm
# Archivos de más de 2 GB (videos SER, cubos) también en sistemas de 32 bits.
CPPFLAGS += -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE

GTK_CFLAGS := $(shell pkg-config --cflags gtk+-2.0)
GTK_LIBS   := $(shell pkg-config --libs gtk+-2.0)

APP  = photometria
CORE = core/header.o core/image.o core/fits.o core/stats.o core/stretch.o \
       core/phot.o core/bmp.o core/load.o core/filter.o core/profile.o core/align.o core/calib.o core/seeing.o core/growth.o core/series.o core/limmag.o core/airmass.o core/stdcal.o core/platesolve.o core/contour.o core/comet.o core/deconv.o core/ag/catalog.o core/ag/plate.o core/ag/wcs.o core/ag/match.o
UI   = ui/main.o ui/splash.o ui/app.o ui/mdi.o ui/view.o ui/histo.o ui/mirilla.o \
       ui/headedit.o ui/export.o ui/cli.o ui/config.o ui/plot.o ui/plots.o ui/process.o ui/calibui.o ui/seeing.o ui/growth.o ui/series.o ui/limmag.o ui/stdcal.o ui/help.o ui/region.o ui/solve.o ui/isophote.o ui/filters2.o

all: $(APP)

$(APP): $(CORE) $(UI)
	$(CC) $(CFLAGS) -o $@ $^ $(GTK_LIBS) $(LDLIBS)

core/%.o: core/%.c core/*.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

ui/%.o: ui/%.c ui/*.h core/*.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -Wno-deprecated-declarations -DDATADIR='"$(PREFIX)/share/photometria"' $(GTK_CFLAGS) -c -o $@ $<

tests/test_core: tests/test_core.c $(CORE:.o=.c) core/*.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tests/test_core.c $(CORE:.o=.c) $(LDLIBS)

test: tests/test_core
	./tests/test_core

asan:
	$(CC) -std=gnu99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
	    -o tests/test_core_asan tests/test_core.c $(CORE:.o=.c) -lm
	./tests/test_core_asan

# Sin «install -D» (GNU): así también anda con el install de los BSD.
SHARE = $(DESTDIR)$(PREFIX)/share
install: $(APP)
	mkdir -p $(DESTDIR)$(PREFIX)/bin $(SHARE)/photometria/themes $(SHARE)/photometria/fonts $(SHARE)/applications $(SHARE)/doc/photometria
	install -m 755 $(APP) $(DESTDIR)$(PREFIX)/bin/$(APP)
	install -m 644 data/themes/classic.gtkrc data/themes/night.gtkrc $(SHARE)/photometria/themes/
	install -m 644 data/fonts/* $(SHARE)/photometria/fonts/
	install -m 644 photometria.desktop $(SHARE)/applications/
	install -m 644 docs/DISENO.md README.md $(SHARE)/doc/photometria/

clean:
	rm -f $(APP) core/*.o ui/*.o tests/test_core tests/test_core_asan tests/fuzz tests/mkfield tests/mkseries


fuzz:
	$(CC) -std=gnu99 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
	    -fno-omit-frame-pointer -o tests/fuzz tests/fuzz.c $(CORE:.o=.c) -lm
	./tests/fuzz 4000

.PHONY: all test asan fuzz install clean

tests/mkfield: tests/mkfield.c $(CORE:.o=.c) core/*.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tests/mkfield.c $(CORE:.o=.c) $(LDLIBS)

tests/mkseries: tests/mkseries.c $(CORE:.o=.c) core/*.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tests/mkseries.c $(CORE:.o=.c) $(LDLIBS)

# Las referencias se incluyen como texto en el programa.
ui/refs.inc: docs/REFERENCIAS.md
	sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $< > $@

ui/help.o: ui/refs.inc
