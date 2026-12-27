#!/bin/sh
# The build recipe of the port st, run by scripts/port.sh build in the
# port's build image, with no network:
#
#   scripts/build.sh SOURCE OUT
#
# SOURCE is read-only, and st's Makefile compiles where the source is,
# so the source is copied into the build directory, the current
# directory, and compiled there. What is put in OUT is added to the
# runtime image: st, and the terminfo entries that it names itself by.
#
# This is upstream's st with its X11 front end, which proves that the
# image compiles C software with dependencies; it cannot open a display
# in WireOS.
set -eu

if [ $# != 2 ]; then
    echo "usage: $0 SOURCE OUT" >&2
    exit 2
fi
source=$1
out=$2

grep -q '^VERSION = .*-wireos$' "$source/config.mk" || {
    echo "st: config.mk does not carry the version of the port: the patches are not applied" >&2
    exit 1
}
[ -f "$source/README.wireos" ] || {
    echo "st: README.wireos is missing: files/ was not added" >&2
    exit 1
}

rm -rf src
mkdir src
tar --create --directory "$source" --exclude=./.git . | tar --extract --directory src
make -C src st

mkdir -p "$out/usr/bin" "$out/usr/share/terminfo"
cp src/st "$out/usr/bin/st"
# As upstream's "make install" does, but into OUT: st-256color, which
# st sets TERM to, and the other entries of st.info.
tic -sx -o "$out/usr/share/terminfo" src/st.info
