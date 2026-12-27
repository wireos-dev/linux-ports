# shellcheck shell=bash
# Sourced by scripts/port.sh: what state a port's source is in.
#
#: status [NAME...]      say where the work directory is and, for
#:                       these ports or for all, whether the source is
#:                       fetched, whether the patches are applied, and
#:                       what in source/ is not saved
#: unsaved [NAME...]     list the ports, of these or of all in the work
#:                       directory, whose source/ has work that is not
#:                       saved, and fail if there is one
#: list                  print the name of every port

# Prints the state of the port that load_port chose.
port_status() {
    local fetched applied line unsaved
    echo "$name"
    if ! has_source; then
        echo "  upstream: not fetched"
        echo "  patches:  not applied"
        echo "  work:     nothing"
        return
    fi
    fetched=$(sg rev-parse -q --verify refs/ports/upstream 2> /dev/null || true)
    if [ "$fetched" = "$port_commit" ]; then
        echo "  upstream: fetched at $port_commit"
    else
        echo "  upstream: fetched at ${fetched:-no commit}, but port.toml names $port_commit: run fetch"
    fi

    applied=$(sg rev-parse -q --verify refs/ports/applied 2> /dev/null || true)
    if [ -f "$source/.git/ports-failed" ]; then
        echo "  patches:  not applied: $(cat "$source/.git/ports-failed")"
    elif [ -z "$applied" ]; then
        echo "  patches:  not applied"
    elif [ "$(cat "$source/.git/ports-digest" 2> /dev/null)" != "$(series_digest)" ]; then
        echo "  patches:  applied, but the port has changed since: run patch"
    else
        echo "  patches:  applied"
    fi

    unsaved=$(unsaved_work)
    if [ -z "$unsaved" ]; then
        echo "  work:     nothing unsaved"
    else
        while IFS= read -r line; do
            echo "  work:     $line"
        done <<< "$unsaved"
    fi
    if [ -n "$applied" ] && [ "$(sg symbolic-ref -q --short HEAD || true)" != port ]; then
        echo "  work:     HEAD is not on the branch port"
    fi
}

cmd_status() {
    local names=("$@") each
    if [ $# = 0 ]; then
        mapfile -t names < <(port_names)
    fi
    # Where the sources are is never a surprise.
    echo "work directory: $work_dir"
    for each in "${names[@]}"; do
        load_port "$each"
        port_status
    done
}

# Looks at the work directory and not at the ports, so that the work on
# a port that this checkout does not have is found too.
cmd_unsaved() {
    local names=("$@") each dir unsaved line found=false
    if [ $# = 0 ]; then
        for dir in "$work_dir"/*/; do
            [ -d "$dir/source/.git" ] || continue
            names+=("$(basename "$dir")")
        done
    fi
    for each in "${names[@]}"; do
        use_name "$each"
        has_source || continue
        unsaved=$(unsaved_work)
        [ -n "$unsaved" ] || continue
        found=true
        while IFS= read -r line; do
            echo "$name: $line"
        done <<< "$unsaved"
    done
    if $found; then
        return 1
    fi
}

cmd_list() {
    [ $# = 0 ] || usage
    port_names
}
