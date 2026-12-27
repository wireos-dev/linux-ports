# shellcheck shell=bash
# Sourced by scripts/port.sh: starting a port.
#
#: new NAME UPSTREAM COMMIT
#:                       fetch COMMIT of the git repository UPSTREAM and
#:                       write a port.toml and a README.md for it

cmd_new() {
    [ $# = 3 ] || usage
    use_name "$1"
    check_upstream "$2"
    check_commit "$3"
    [ ! -e "$port_dir" ] || die "$port_dir exists already"
    [ ! -e "$source" ] || die "$source exists already: remove it with scripts/port.sh distclean $name"
    fetch_new_source "$2" "$3" ""
    mkdir "$port_dir"
    cat > "$port_dir/port.toml" << END
name = "$name"
upstream = "$2"
commit = "$3"
sha256 = "$fetched_sha256"
license = "NOASSERTION"
summary = "TODO"
END
    cat > "$port_dir/README.md" << END
# $name

TODO: what this port changes in the upstream source, and why.
END
    echo "$name: fetched $3 and wrote $port_dir/port.toml"
    echo "Set license, to the SPDX expression of the upstream's license, and summary there."
}
