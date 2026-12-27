# shellcheck shell=bash
# Sourced by scripts/port.sh: removing what is in the work directory.
#
#: clean NAME            remove build/ and install/ of the port
#: distclean NAME        remove the port's work directory, source/
#:                       included; refuses to drop work that is not
#:                       saved, unless --force

cmd_clean() {
    [ $# = 1 ] || usage
    use_name "$1"
    rm -rf "${port_work:?}/build" "${port_work:?}/install"
}

cmd_distclean() {
    [ $# = 1 ] || usage
    use_name "$1"
    local unsaved=""
    if has_source; then
        unsaved=$(unsaved_work)
    fi
    if [ -n "$unsaved" ] && ! $force; then
        die "source/ of $name has work that is not in the port:
$unsaved
Save it with scripts/port.sh save $name, or drop it with distclean --force."
    fi
    rm -rf "${port_work:?}"
}
