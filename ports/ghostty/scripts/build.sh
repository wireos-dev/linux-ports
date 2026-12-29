#!/bin/sh
# The build recipe of the port ghostty, run by scripts/port.sh build in
# the port's build image, with no network:
#
#   scripts/build.sh SOURCE OUT
#
# Two things are built. libghostty-vt, the terminal core of Ghostty, is
# compiled by Zig from SOURCE, which is read-only, with the build's
# caches in the build directory, the current directory, and the Zig
# packages it needs from the build image (/opt/libghostty-vt-deps), so
# that nothing is fetched. Ghostty's app, its GTK front end, and its
# renderer are not built. Then the port's own front end, wireos/ of the
# source, which files/ adds, is compiled in C against the static
# library, with the ViewWire protocol in C beside it: lib/viewwire-c of
# this repository, generated from the .proto file of the ViewWire that
# the system is built with; and lib/wireos-c, WireOS's system channel,
# which the terminal's menu is set over.
#
# The front end is compiled a second time with AddressSanitizer and
# UBSan, into asan/ of the build directory; nothing of that is
# installed. What is put in OUT is added to the runtime image: the
# terminal, /usr/bin/ghostty-vw, and Ghostty's themes, which the build
# image downloaded, in /usr/share/ghostty/themes, with their license.
# It also checks that the declaration of the settings is that of the
# themes, below.
set -eu

if [ $# != 2 ]; then
    echo "usage: $0 SOURCE OUT" >&2
    exit 2
fi
source=$1
out=$2
build=$(pwd)

[ -f "$source/wireos/main.c" ] || {
    echo "ghostty: wireos/main.c is missing: files/ was not added" >&2
    exit 1
}
[ -f "${PORTS_LIB_DIR:-}/viewwire-c/viewwire.c" ] || {
    echo "ghostty: PORTS_LIB_DIR does not hold viewwire-c, the ViewWire protocol in C" >&2
    exit 1
}
[ -f "${PORTS_LIB_DIR:-}/wireos-c/wireos.c" ] || {
    echo "ghostty: PORTS_LIB_DIR does not hold wireos-c, WireOS's system channel in C" >&2
    exit 1
}
[ -f "${VIEWWIRE_PROTO_DIR:-}/viewwire/v1/viewwire.proto" ] || {
    echo "ghostty: ViewWire's .proto file was not found: set VIEWWIRE_DIR to a checkout of ViewWire" >&2
    exit 1
}

# libghostty-vt, from the Git tree, which has no LIB_VERSION file: the
# versions are given, so that the build does not ask Git for them. The
# global cache of Zig holds nothing but what this build put there, as
# Ghostty's PACKAGING-LIBGHOSTTY.md asks of a build with --system.
rm -rf "$build/vt"
(
    cd "$source"
    ZIG_GLOBAL_CACHE_DIR=$build/zig-global zig build \
        --cache-dir "$build/zig-local" --prefix "$build/vt" \
        --system /opt/libghostty-vt-deps \
        -Demit-lib-vt -Doptimize=ReleaseFast -Dcpu=baseline -Dstrip=true \
        -Dlib-version-string=1.1.0 -Dversion-string=1.4.1
)

# Copies the libraries and the front end into the directory $1,
# and compiles them there with the flags $2 for the compiler and $3 for
# the linker. The tests of both are run.
compile() {
    rm -rf "$1"
    mkdir -p "$1/viewwire-c" "$1/wireos-c" "$1/wireos"
    cp "$PORTS_LIB_DIR"/viewwire-c/* "$1/viewwire-c"
    cp "$PORTS_LIB_DIR"/wireos-c/* "$1/wireos-c"
    cp "$source"/wireos/* "$1/wireos"
    make -C "$1/viewwire-c" PROTO="$VIEWWIRE_PROTO_DIR" CFLAGS="$2" LDFLAGS="$3" check
    make -C "$1/wireos-c" CFLAGS="$2" LDFLAGS="$3" check
    make -C "$1/wireos" VT="$build/vt" VIEWWIRE=../viewwire-c WIREOS=../wireos-c \
        CFLAGS="$2" LDFLAGS="$3" check
}

# As Debian compiles: the terminal reads what any program writes to it.
compile release "-O2 -fstack-protector-strong -D_FORTIFY_SOURCE=2 -fPIE" \
    "-pie -Wl,-z,relro -Wl,-z,now"
# The runtime of the sanitizers is linked in: the image the terminal
# runs in has no library of the compiler's.
sanitize="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
compile asan "-O1 -g $sanitize" "$sanitize -static-libasan -static-libubsan"

mkdir -p "$out/usr/bin"
cp release/wireos/ghostty-vw "$out/usr/bin/ghostty-vw"
strip "$out/usr/bin/ghostty-vw"
rm -rf "$out/usr/share/ghostty" "$out/usr/share/doc/ghostty-themes"
mkdir -p "$out/usr/share/ghostty" "$out/usr/share/doc/ghostty-themes"
cp -R /opt/ghostty-themes/themes "$out/usr/share/ghostty/themes"
cp /opt/ghostty-themes/LICENSE "$out/usr/share/doc/ghostty-themes/LICENSE"
chmod -R u=rwX,go=rX "$out/usr/share/ghostty" "$out/usr/share/doc/ghostty-themes"

# The declaration of the settings, settings.json of the port, draws a
# preview of each theme it lists from the theme's colors, and
# scripts/make-settings.sh writes it. It must be what that makes of these
# themes, so that every preview is of the theme the image has.
"$PORT_DIR/scripts/make-settings.sh" /opt/ghostty-themes/themes > "$build/settings.json"
cmp -s "$build/settings.json" "$PORT_DIR/settings.json" || {
    echo "ghostty: settings.json is not what scripts/make-settings.sh makes of the themes:" \
        "run ports/ghostty/scripts/make-settings.sh on them, as it says" >&2
    exit 1
}
