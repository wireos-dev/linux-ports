# shellcheck shell=bash
# Sourced by tests/run.sh: what the tests are written with.

repository=$(cd "$tests/.." && pwd)

# Starts a test in the new directory $1: an empty directory of ports, an
# empty work directory, and a git that reads no configuration and
# commits as a fixed author at a fixed time.
start_case() {
    case_dir=$1
    upstream=$case_dir/upstream
    mkdir -p "$case_dir/repository/ports" "$case_dir/home"
    cd "$case_dir" || exit
    export PORTS_DIR=$case_dir/repository/ports PORTS_WORK_DIR=$case_dir/work
    # WireOS checks this repository with the ViewWire it is built with
    # in VIEWWIRE_DIR, which a test must not find: each says for itself
    # where ViewWire is.
    unset VIEWWIRE_DIR
    export HOME=$case_dir/home GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
    export GIT_AUTHOR_NAME="A Developer" GIT_AUTHOR_EMAIL=developer@example.org
    export GIT_COMMITTER_NAME="A Developer" GIT_COMMITTER_EMAIL=developer@example.org
    export GIT_AUTHOR_DATE="2026-01-02T03:04:05+00:00" GIT_COMMITTER_DATE="2026-01-02T03:04:05+00:00"
    source=$PORTS_WORK_DIR/demo/source
}

port() {
    "$repository/scripts/port.sh" "$@"
}

# What `status` says of the ports, without the line that names the work
# directory, which is another in every test.
port_states() {
    port status "$@" | sed 1d
}

fail() {
    echo "$*" >&2
    exit 1
}

# Runs a command that must fail, and keeps what it printed in $output.
must_fail() {
    if output=$("$@" 2>&1); then
        echo "$output"
        fail "succeeded, but must fail: $*"
    fi
    echo "$output"
}

# Whether $output, or else $2, contains $1.
must_contain() {
    case "${2-$output}" in
        *"$1"*) ;;
        *) fail "expected '$1' in: ${2-$output}" ;;
    esac
}

must_equal() {
    [ "$1" = "$2" ] || fail "expected '$2', got '$1'"
}

# Commits everything in the git repository in directory $1, with message
# $2, and prints the commit.
commit_all() {
    git -C "$1" add --all
    git -C "$1" commit --quiet --allow-empty -m "$2"
    git -C "$1" rev-parse HEAD
}

# Makes the upstream repository, with two commits, and sets first_commit
# and second_commit.
make_upstream() {
    git init --quiet --initial-branch=main "$upstream"
    printf 'one\ntwo\nthree\nfour\nfive\n' > "$upstream/lines.txt"
    printf '#!/bin/sh\necho hello\n' > "$upstream/hello.sh"
    chmod +x "$upstream/hello.sh"
    mkdir "$upstream/sub"
    : > "$upstream/sub/empty"
    printf 'a\0b\n\377' > "$upstream/sub/binary"
    ln -s lines.txt "$upstream/link"
    first_commit=$(commit_all "$upstream" "First")
    printf 'more\n' > "$upstream/more.txt"
    second_commit=$(commit_all "$upstream" "Second")
}

# Prints the SHA-256 of the source at commit $2 of the repository in
# directory $1, computed as the README defines it but one file at a
# time, apart from scripts/port.sh.
reference_sha256() {
    git -C "$1" ls-tree -r -z --full-tree "$2" | while IFS= read -r -d '' entry; do
        meta=${entry%%$'\t'*}
        read -r mode type oid <<< "$meta"
        if [ "$type" = blob ]; then
            oid=$(git -C "$1" cat-file blob "$oid" | sha256sum | cut -d' ' -f1)
        fi
        printf '%s %s %s\0' "$mode" "$oid" "${entry#*$'\t'}"
    done | sha256sum | cut -d' ' -f1
}

# Writes the port "demo" of the upstream at commit $1, or else at the
# second commit, with the right SHA-256.
write_port() {
    local commit=${1:-$second_commit}
    mkdir -p "$PORTS_DIR/demo"
    cat > "$PORTS_DIR/demo/port.toml" << END
# A port for the tests.
name = "demo"
upstream = "$upstream"
commit = "$commit"
sha256 = "$(reference_sha256 "$upstream" "$commit")"
license = "MIT"
summary = "A port for the tests"
END
    echo "# demo" > "$PORTS_DIR/demo/README.md"
}

# Makes the upstream and the port, fetches, and applies.
start_port() {
    make_upstream
    write_port "$second_commit"
    port fetch demo
    port patch demo
}

# Replaces text $2 by $3 in file $1 of the source and commits as $4.
change_source() {
    sed -i "s/$2/$3/" "$source/$1"
    commit_all "$source" "$4" > /dev/null
}

# Sets one line of the port's port.toml: key $1 to value $2.
set_field() {
    sed -i "s|^$1 = .*|$1 = \"$2\"|" "$PORTS_DIR/demo/port.toml"
}
