# shellcheck shell=bash
# Sourced by scripts/port.sh: building a port.
#
#: build NAME OUT        run the port's scripts/build.sh on source/ as
#:                       it is, to put what it builds into OUT
#: all NAME OUT          fetch, patch, and build, each if needed
#: check [NAME...]       verify that these ports, or all, are well
#:                       formed, without their source

# The contract of a port's recipe, NAME/scripts/build.sh:
#
#   scripts/build.sh SOURCE OUT
#
# SOURCE is the patched source and OUT the directory to install into,
# both absolute: a program goes in OUT/bin. The current directory is
# PORT_BUILD_DIR, the port's build/ in the work directory, which is
# kept between builds and is the only place besides OUT that the recipe
# writes to. PORT_DIR is the port's directory and PORT_NAME its name.
# The recipe does not use the network and does not change SOURCE: the
# build fails if git sees a change there afterwards.

cmd_build() {
    [ $# = 2 ] || usage
    load_port "$1"
    require_fetched
    [ -n "$(sg rev-parse -q --verify refs/ports/applied 2> /dev/null)" ] ||
        die "the patches of $name are not applied: run scripts/port.sh patch $name"
    local recipe=$port_dir/scripts/build.sh out before
    if [ ! -e "$recipe" ]; then
        echo "$name: no scripts/build.sh, nothing to build"
        return
    fi
    if [ ! -f "$recipe" ] || [ ! -x "$recipe" ]; then
        die "$recipe is not an executable file"
    fi
    mkdir -p "$2" "$port_work/build"
    out=$(cd "$2" && pwd)
    before=$(sg status --porcelain --untracked-files=all)
    (
        cd "$port_work/build"
        PORT_NAME=$name PORT_DIR=$port_dir PORT_BUILD_DIR=$port_work/build "$recipe" "$source" "$out"
    ) || die "the build of $name failed"
    [ "$(sg status --porcelain --untracked-files=all)" = "$before" ] ||
        die "the build of $name changed its source: a recipe writes only to its build directory and to OUT"
}

cmd_all() {
    [ $# = 2 ] || usage
    load_port "$1"
    local unsaved applied
    if ! is_fetched; then
        cmd_fetch "$name"
    fi
    unsaved=$(unsaved_work)
    applied=$(sg rev-parse -q --verify refs/ports/applied 2> /dev/null || true)
    if [ -z "$applied" ] || [ "$(cat "$source/.git/ports-digest" 2> /dev/null)" != "$(series_digest)" ]; then
        [ -z "$unsaved" ] || die "the port $name has changed since it was applied to source/, which has work that is not saved:
$unsaved
Save it with scripts/port.sh save $name, or drop it with patch --force."
        cmd_patch "$name"
    elif [ -n "$unsaved" ]; then
        echo "$name: building source/ as it is, with work that is not saved" >&2
    fi
    cmd_build "$name" "$2"
}

cmd_check() {
    local names=("$@") each
    if [ $# = 0 ]; then
        mapfile -t names < <(port_names)
    fi
    for each in "${names[@]}"; do
        load_port "$each"
        [ -f "$port_dir/README.md" ] || die "$name has no README.md"
        patch_files "$port_dir/patches" || die "$name: $series_error"
        added_files "$port_dir/files" || die "$name: $series_error"
        if [ -e "$port_dir/scripts/build.sh" ] && [ ! -x "$port_dir/scripts/build.sh" ]; then
            die "$name: scripts/build.sh is not executable"
        fi
    done
}
