#!/bin/sh
# The build recipe of the port st, run by scripts/port.sh build:
#
#   scripts/build.sh SOURCE OUT
#
# A placeholder: it does not compile st, which needs the headers of
# X11 until the port has a ViewWire front end, and it installs nothing
# into OUT. It verifies that SOURCE is the patched tree and writes it as
# a tar archive in the build directory, the current directory, so that
# every step of a port, the build included, is exercised.
set -eu

if [ $# != 2 ]; then
    echo "usage: $0 SOURCE OUT" >&2
    exit 2
fi
source=$1

grep -q '^VERSION = .*-wireos$' "$source/config.mk" || {
    echo "st: config.mk does not carry the version of the port: the patches are not applied" >&2
    exit 1
}
[ -f "$source/README.wireos" ] || {
    echo "st: README.wireos is missing: files/ was not added" >&2
    exit 1
}

# The same bytes for the same tree: the files in order, with no owner,
# no time, and no permission that depends on the umask.
tar --create --file st-source.tar --directory "$source" --exclude=./.git \
    --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode=a+rX,u+w,go-w .
echo "st: verified the patched source and archived it in $PWD/st-source.tar; nothing is compiled or installed yet"
