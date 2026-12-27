#!/bin/sh
# Sets the version of this repository to $1, such as 0.4.0, without
# committing. WireOS's scripts/release-world.sh calls it in every
# repository, so that all of them carry the version of the system. It is
# not the version of any port: that is the upstream commit.
set -eu

cd "$(dirname "$0")/.."

if [ $# -ne 1 ]; then
    echo "usage: scripts/set-version.sh VERSION" >&2
    exit 2
fi
case "$1" in
    *[!0-9A-Za-z.+-]* | "") echo "'$1' is not a version" >&2; exit 2 ;;
esac

echo "$1" > VERSION
