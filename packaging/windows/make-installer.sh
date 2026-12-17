#!/bin/sh
# packaging/windows/make-installer.sh — el instalador de Photometria para Windows 7 en adelante, desde Linux.
#
#   sh packaging/windows/make-installer.sh ../observatorium
#
# Usa la pila GTK2 de observatorium/windows (si no está, la compila con build-deps.sh: unos 10 minutos la
# primera vez), arma el zip portable con make-app.sh y después el instalador con makensis:
#   build-win/dist/photometria-win7-setup.exe   (el instalador)
#   build-win/dist/photometria-win7-i686.zip    (sin instalar)
# Los nombres no llevan la versión, como en las otras apps: así el enlace a la release «windows» no cambia.
# ARCH=x86_64 arma los de 64 bits (photometria-win7-x86_64-setup.exe y …-x86_64.zip). Hace falta (Debian/Ubuntu): gcc-mingw-w64-i686 g++-mingw-w64-i686
# mingw-w64-tools autoconf automake libtool gettext autopoint pkg-config zip nsis, y meson y ninja.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../.." && pwd)
OBS=$(cd "${1:?Uso: sh packaging/windows/make-installer.sh CARPETA_DE_OBSERVATORIUM}" && pwd)
ARCH=${ARCH:-i686}
export ARCH

command -v makensis >/dev/null || { echo "Falta makensis (Debian/Ubuntu: apt install nsis)"; exit 1; }
[ -f "$OBS/windows/make-app.sh" ] || { echo "$OBS no parece observatorium (falta windows/make-app.sh)"; exit 1; }

VERSION=$(sed -n 's/^#define PM_VERSION "\(.*\)"/\1/p' "$TOP/ui/app.h")
[ -n "$VERSION" ] || { echo "No encontré PM_VERSION en ui/app.h"; exit 1; }

ROOT=$OBS/windows/build/$ARCH/root
[ -f "$ROOT/lib/pkgconfig/gtk+-2.0.pc" ] || sh "$OBS/windows/build-deps.sh"

sh "$OBS/windows/make-app.sh" photometria "$TOP"

PORT=$OBS/windows/build/$ARCH/photometria-win7-$ARCH
DIST=$TOP/build-win/dist
mkdir -p "$DIST"
cp "$PORT.zip" "$DIST/photometria-win7-$ARCH.zip"
makensis -V2 -DVERSION="$VERSION" -DARCH="$ARCH" -DSRC="$PORT" -DICON="$TOP/art/icon/photometria.ico" \
    -DOUT="$DIST" "$HERE/photometria.nsi"
SETUP=photometria-win7-setup.exe
[ "$ARCH" = i686 ] || SETUP=photometria-win7-$ARCH-setup.exe
(cd "$DIST" && sha256sum "photometria-win7-$ARCH.zip" "$SETUP" > "SHA256SUMS-$ARCH")
echo "Photometria $VERSION para Windows ($ARCH):"
ls -l "$DIST"
