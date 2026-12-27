# shellcheck shell=bash
# Sourced by scripts/port.sh: moving a port to another upstream commit.
#
#: rebase NAME COMMIT    fetch COMMIT, rebase the branch "port" onto it,
#:                       and write commit, sha256, patches/, and files/
#:                       anew; after a conflict, the same again finishes

# While a rebase that stopped is not finished, source/.git/ports-rebase
# holds the commit rebased onto and the tip of "port" before: if the tip
# is still that, the rebase was aborted, and it starts again.

# Writes commit $1 and SHA-256 $2 into port.toml.
write_commit() {
    local file=$port_dir/port.toml
    sed -e "s/^commit = \".*\"\$/commit = \"$1\"/" -e "s/^sha256 = \".*\"\$/sha256 = \"$2\"/" \
        "$file" > "$file.new"
    mv "$file.new" "$file"
}

cmd_rebase() {
    [ $# = 2 ] || usage
    load_port "$1"
    local new=$2 state=$source/.git/ports-rebase tip unsaved output sha256
    check_commit "$new"
    require_fetched
    [ "$new" != "$port_commit" ] || die "$name is at $new already"
    [ -n "$(sg rev-parse -q --verify refs/ports/applied 2> /dev/null)" ] ||
        die "the patches of $name were never applied: run scripts/port.sh patch $name"
    if in_progress; then
        die "a git rebase is in progress in $source.
Resolve the conflicts there, git add the files, and run git rebase --continue
until it finishes, or give up with git rebase --abort. Then run this again."
    fi
    tip=$(sg rev-parse --verify refs/heads/port)

    if [ -f "$state" ] && [ "$(cat "$state")" != "$new $tip" ] &&
        [ "$(cut -d' ' -f1 "$state")" = "$new" ]; then
        echo "$name: the rebase onto $new was finished by hand"
    else
        rm -f "$state"
        unsaved=$(unsaved_work)
        [ -z "$unsaved" ] || die "source/ of $name has work that is not in the port:
$unsaved
Save it with scripts/port.sh save $name first."
        [ "$(sg symbolic-ref -q --short HEAD)" = port ] || die "$source is not on the branch port"
        fetch_commit "$source" "$port_upstream" "$new"
        echo "$new $tip" > "$state"
        if ! output=$(g_as_ports -C "$source" rebase --committer-date-is-author-date \
            --onto "$new" "$port_commit" port 2>&1); then
            die "the patches of $name do not apply to $new:
$output
The rebase has stopped in $source.
Resolve the conflicts there, git add the files, and run git rebase --continue
until it finishes, or give up with git rebase --abort. Then run this again:
  scripts/port.sh rebase $name $new"
        fi
    fi

    require_committed
    sha256=$(source_sha256 "$source" "$new")
    save_series "$new"
    write_commit "$new" "$sha256"
    port_commit=$new
    sg update-ref refs/ports/upstream "$new"
    mark_applied
    rm -f "$state"
    echo "$name: now at $new"
}
