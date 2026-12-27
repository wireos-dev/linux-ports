#!/bin/sh
# Starts the program of an exported image as the launcher service is to
# start an app: in the sandbox of bubblewrap that
# crates/wireos-launcher/src/sandbox.rs of WireOS makes, with the
# image's root file system as "/" in place of the machine's /usr.
#
#   tests/run-image.sh DIR [ARGUMENT...]
#
# DIR is an image as scripts/port.sh build exports it, OUT/images/linux-ports/NAME.
# The program is the one its manifest names, or IMAGE_PROGRAM. Its
# standard input is this script's: for an app, the socket to the
# display. See docs/images.md for what each argument is for.
#
# IMAGE_HOME_BYTES is the size of the home directory, which is in
# memory and is all that the app can write: 32 MiB unless it is set.
#
# IMAGE_REPLACE_PROGRAM is a file to start in the place of the program,
# at the program's path: a build of it that is not in the image, such
# as one with a sanitizer. The launcher service has no such thing.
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
home=$(value home)

replace() {
    if [ -n "${IMAGE_REPLACE_PROGRAM:-}" ]; then
        printf '%s\n' --ro-bind "$IMAGE_REPLACE_PROGRAM" "$program"
    fi
}

# shellcheck disable=SC2046 # Two arguments or none: the paths have no space.
exec bwrap \
    --unshare-all --unshare-user \
    --hostname wireos \
    --uid "$(value uid)" --gid "$(value gid)" \
    --disable-userns \
    --cap-drop ALL \
    --die-with-parent \
    --new-session \
    --clearenv \
    --ro-bind "$dir/rootfs" / \
    $(replace) \
    --proc /proc --dev /dev \
    --remount-ro /dev \
    --size "${IMAGE_HOME_BYTES:-33554432}" --tmpfs "$home" \
    --chdir / -- "$program" "$@"
