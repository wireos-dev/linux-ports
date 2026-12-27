#!/bin/sh
# Builds every port of this repository into DIR: the root file system
# of a port with container images goes in DIR/images, and the program
# of a port without them in DIR/bin.
#
#   scripts/build.sh DIR
#
# For each port, the upstream source is fetched and its images are
# built, which uses the network the first time, the patches are
# applied, and the port's own recipe is run, in the work directory:
# PORTS_WORK_DIR, or else work/ here. A port with images needs podman.
# See scripts/port.sh.
set -eu

if [ $# != 1 ]; then
    echo "usage: $0 DIR" >&2
    exit 2
fi
mkdir -p "$1/bin"
dir=$(cd "$1" && pwd)

cd "$(dirname "$0")/.."
built=""
for port in $(scripts/port.sh list); do
    scripts/port.sh all "$port" "$dir"
    built="$built $port"
done
echo "Built${built:- no port} into $dir"
