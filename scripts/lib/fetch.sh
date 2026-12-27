# shellcheck shell=bash
# Sourced by scripts/port.sh: fetching the upstream source and verifying
# it. Only what is here uses the network.
#
#: fetch NAME            fetch the commit that port.toml names into
#:                       source/, and verify it and its SHA-256
#: sha256 NAME [COMMIT]  print the SHA-256 of the source at COMMIT, or
#:                       at the commit that port.toml names

# Prints the SHA-256 of the source at commit $2 of the repository in
# directory $1. It is the SHA-256 of a manifest with one record for each
# file of the commit's tree, in the order of git ls-tree -r, which is
# the order of the paths as bytes:
#
#   MODE SP HASH SP PATH NUL
#
# MODE is git's: 100644, 100755, 120000 for a symbolic link, 160000 for
# a submodule. HASH is the SHA-256 of the file's content, of the link's
# target, or, for a submodule, its commit as git names it. PATH is the
# path from the root as bytes, unquoted.
#
# This depends on nothing but the content: not on the version of git, as
# the bytes of git archive do, not on .gitattributes, and not on SHA-1,
# as git's own tree hash does.
source_sha256() {
    local entries modes=() types=() oids=() paths=() entry meta path mode type oid
    mapfile -d '' -t entries < <(g -C "$1" ls-tree -r -z --full-tree "$2")
    for entry in "${entries[@]}"; do
        meta=${entry%%$'\t'*}
        path=${entry#*$'\t'}
        read -r mode type oid <<< "$meta"
        modes+=("$mode") types+=("$type") oids+=("$oid") paths+=("$path")
    done
    # One git process gives every blob, as a header line with the size,
    # the content, and a newline; head takes exactly the content.
    local index=0 size hash _
    for index in "${!oids[@]}"; do
        if [ "${types[index]}" = blob ]; then
            echo "${oids[index]}"
        fi
    done | g -C "$1" cat-file --batch | {
        for index in "${!oids[@]}"; do
            if [ "${types[index]}" = blob ]; then
                read -r oid type size
                if [ "$oid" != "${oids[index]}" ] || [ "$type" != blob ]; then
                    die "git cat-file gave '$oid $type' for ${paths[index]}"
                fi
                hash=$(head -c "$size" | sha256sum)
                hash=${hash%% *}
                read -r _
            else
                hash=${oids[index]}
            fi
            printf '%s %s %s\0' "${modes[index]}" "$hash" "${paths[index]}"
        done
    } | sha256sum | cut -d' ' -f1
}

# Fetches commit $3 from upstream $2 into the repository in directory
# $1: that commit alone where the server gives a commit by its hash, or
# else every branch and tag. With the user's configuration, for a proxy
# or credentials, but without hooks. Stops unless the repository then
# has exactly that commit.
fetch_commit() {
    local repository=$1 upstream=$2 commit=$3
    if ! git -C "$repository" -c core.hooksPath=/dev/null -c protocol.ext.allow=never \
        fetch --quiet --no-tags --depth=1 -- "$upstream" "$commit" 2> /dev/null; then
        git -C "$repository" -c core.hooksPath=/dev/null -c protocol.ext.allow=never \
            fetch --quiet --no-tags -- "$upstream" \
            '+refs/heads/*:refs/ports/remote/heads/*' '+refs/tags/*:refs/ports/remote/tags/*' ||
            die "cannot fetch from $upstream"
    fi
    [ "$(g -C "$repository" rev-parse -q --verify "$commit^{commit}" 2> /dev/null)" = "$commit" ] ||
        die "$upstream has no commit $commit"
}

# Fetches commit $2 of upstream $1 into a new source/, with HEAD at that
# commit, and sets fetched_sha256. If $3 is not empty, the SHA-256 must
# be that. source/ appears only when everything held.
fetch_new_source() {
    local upstream=$1 commit=$2 expected=$3 scratch head
    mkdir -p "$port_work"
    scratch=$(mktemp -d "$port_work/fetch.XXXXXX")
    cleanup_dirs+=("$scratch")
    g init --quiet "$scratch/source"
    fetch_commit "$scratch/source" "$upstream" "$commit"
    g -C "$scratch/source" checkout --quiet --detach "$commit"
    head=$(g -C "$scratch/source" rev-parse HEAD)
    [ "$head" = "$commit" ] || die "fetched $head, not $commit"
    fetched_sha256=$(source_sha256 "$scratch/source" "$commit")
    check_sha256 "$commit" "$expected" "$fetched_sha256"
    g -C "$scratch/source" update-ref refs/ports/upstream "$commit"
    mv "$scratch/source" "$source"
    rmdir "$scratch"
}

# Stops if expected SHA-256 $2 is given and is not $3, that of commit $1.
check_sha256() {
    if [ -n "$2" ] && [ "$2" != "$3" ]; then
        die "the SHA-256 of the source of $name at $1 is
  $3
but port.toml has
  $2
Nothing was fetched."
    fi
}

cmd_fetch() {
    [ $# = 1 ] || usage
    load_port "$1"
    if is_fetched; then
        echo "$name: already fetched at $port_commit"
        return
    fi
    if has_source; then
        # A source that is at another commit, perhaps with work in it:
        # only the objects are added, and nothing is checked out.
        fetch_commit "$source" "$port_upstream" "$port_commit"
        fetched_sha256=$(source_sha256 "$source" "$port_commit")
        check_sha256 "$port_commit" "$port_sha256" "$fetched_sha256"
        sg update-ref refs/ports/upstream "$port_commit"
    elif [ -e "$source" ]; then
        die "$source exists and is not a git repository"
    else
        fetch_new_source "$port_upstream" "$port_commit" "$port_sha256"
    fi
    echo "$name: fetched $port_commit"
}

cmd_sha256() {
    [ $# = 1 ] || [ $# = 2 ] || usage
    load_port "$1"
    has_source || die "$name is not fetched"
    local commit=${2:-$port_commit}
    check_commit "$commit"
    sg cat-file -e "$commit^{commit}" 2> /dev/null || die "source/ has no commit $commit"
    source_sha256 "$source" "$commit"
}
