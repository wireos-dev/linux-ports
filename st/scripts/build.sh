#!/bin/sh
# The build recipe of the port st, run by scripts/port.sh build in the
# port's build image, with no network:
#
#   scripts/build.sh SOURCE OUT
#
# SOURCE is read-only, and st's Makefile compiles where the source is,
# so the source is copied into the build directory, the current
# directory, and compiled there, with the ViewWire protocol in C beside
# it: lib/viewwire-c of this repository, generated from the .proto file
# of the ViewWire that the system is built with. What is put in OUT is
# added to the runtime image: st, and the terminfo entries that it
# names itself by.
#
# Everything is compiled a second time with AddressSanitizer and UBSan,
# into asan/ of the build directory. Nothing of that is installed: the
# tests start asan/src/st in the image.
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
[ -f "$source/vw.c" ] || {
    echo "st: vw.c is missing: files/ was not added" >&2
    exit 1
}
[ -f "${PORTS_LIB_DIR:-}/viewwire-c/viewwire.c" ] || {
    echo "st: PORTS_LIB_DIR does not hold viewwire-c, the ViewWire protocol in C" >&2
    exit 1
}
[ -f "${VIEWWIRE_PROTO_DIR:-}/viewwire/v1/viewwire.proto" ] || {
    echo "st: ViewWire's .proto file was not found: set VIEWWIRE_DIR to a checkout of ViewWire" >&2
    exit 1
}

# Copies the library and the source into the directory $1, and compiles
# them there with the flags $2 for the compiler and $3 for the linker.
# The library's tests are run.
compile() {
    rm -rf "$1"
    mkdir -p "$1/src" "$1/viewwire-c"
    cp "$PORTS_LIB_DIR"/viewwire-c/* "$1/viewwire-c"
    tar --create --directory "$source" --exclude=./.git . | tar --extract --directory "$1/src"
    make -C "$1/viewwire-c" PROTO="$VIEWWIRE_PROTO_DIR" CFLAGS="$2" LDFLAGS="$3" check
    make -C "$1/src" VIEWWIRE=../viewwire-c CFLAGS="$2" LDFLAGS="$3" st
}

# As Debian compiles: the terminal reads what any program writes to it.
compile release "-O2 -fstack-protector-strong -D_FORTIFY_SOURCE=2 -fPIE" \
    "-pie -Wl,-z,relro -Wl,-z,now"
# The runtime of the sanitizers is linked in: the image st runs in has
# no library of the compiler's.
sanitize="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
compile asan "-O1 -g $sanitize" "$sanitize -static-libasan -static-libubsan"

mkdir -p "$out/usr/bin" "$out/usr/share/terminfo"
cp release/src/st "$out/usr/bin/st"
# As upstream's "make install" does, but into OUT: st-256color, which
# st sets TERM to, and the other entries of st.info.
tic -sx -o "$out/usr/share/terminfo" release/src/st.info
