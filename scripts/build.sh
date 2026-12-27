#!/bin/sh
# Builds ports of this repository into DIR: the root file system of a
# port with container images goes in DIR/images/linux-ports/NAME, and
# the program of a port without them in DIR/bin.
#
#   scripts/build.sh [--force] DIR [NAME...]
#   scripts/build.sh --list DIR      say for every port whether its
#                                    image in DIR is up to date
#
# The ports are those named, or every port when none is: WireOS names
# the ports its registry has. A port whose image in DIR was built from
# the same inputs is left as it is, unless --force; see scripts/port.sh
# all.
#
# For each port that is built, the upstream source is fetched and its
# images are built, which uses the network the first time, the patches
# are applied, and the port's own recipe is run, in the work directory:
# PORTS_WORK_DIR, or else out/linux-ports of the WireOS tree this
# repository is checked out in, or else work/ here. A port with images
# needs podman. See scripts/port.sh.
set -eu

force=""
list=false
case "${1:-}" in
    --force) force=--force; shift ;;
    --list) list=true; shift ;;
esac
if [ $# -lt 1 ] || { $list && [ $# != 1 ]; }; then
    echo "usage: $0 [--force] DIR [NAME...] | --list DIR" >&2
    exit 2
fi
if $list; then
    exec "$(dirname "$0")/port.sh" built "$1"
fi
mkdir -p "$1"
dir=$(cd "$1" && pwd)
shift

cd "$(dirname "$0")/.."
if [ $# = 0 ]; then
    # shellcheck disable=SC2046 # A name has no space.
    set -- $(scripts/port.sh list)
fi
built=""
for port in "$@"; do
    # shellcheck disable=SC2086 # One option or none.
    scripts/port.sh all $force "$port" "$dir"
    built="$built $port"
done
echo "Built${built:- no port} into $dir"
