#!/bin/sh
# Removes what building generated: the build directory of every port in
# the work directory. The sources there stay, since they may hold work
# that is not saved; scripts/port.sh distclean removes one.
set -eu

cd "$(dirname "$0")/.."
for port in $(scripts/port.sh list); do
    scripts/port.sh clean "$port"
done
