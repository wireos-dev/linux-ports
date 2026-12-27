#!/bin/sh
# Starts the program of an exported image as the launcher service is to
# start an app: in the sandbox of bubblewrap that
# crates/wireos-launcher/src/sandbox.rs of WireOS makes, with the
# image's root file system as "/" in place of the machine's /usr.
#
#   tests/run-image.sh DIR [ARGUMENT...]
#
# DIR is an image as scripts/port.sh build exports it, OUT/images/NAME.
# The program is the one its manifest names, or IMAGE_PROGRAM. See
# docs/images.md for what each argument is for.
set -eu

if [ $# -lt 1 ]; then
    echo "usage: $0 DIR [ARGUMENT...]" >&2
    exit 2
fi
dir=$(cd "$1" && pwd)
shift

value() {
    sed -n "s/^$1 = \"\\(.*\\)\"\$/\\1/p" "$dir/manifest.toml"
}
program=${IMAGE_PROGRAM:-$(value program)}

exec bwrap \
    --unshare-all --unshare-user \
    --uid "$(value uid)" --gid "$(value gid)" \
    --disable-userns \
    --cap-drop ALL \
    --die-with-parent \
    --new-session \
    --clearenv \
    --ro-bind "$dir/rootfs" / \
    --proc /proc --dev /dev \
    --remount-ro /dev \
    --chdir / -- "$program" "$@"
