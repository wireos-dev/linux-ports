# shellcheck shell=bash
# Sourced by scripts/port.sh: turning the commits on the branch "port"
# of source/ back into the port's patches/ and files/.
#
#: save NAME             write the commits of branch "port" of source/
#:                       to patches/ and files/; refuses to replace a
#:                       port that changed since it was applied, unless
#:                       --force

# How the commits are divided: a path that upstream does not have at the
# commit is a file of files/, as it is at the tip of the branch; what the
# commits change in the paths upstream has is the patches, one for each
# commit that changes any. So a commit never needs to be marked as
# holding the files, and applying the patches and then adding the files
# gives the tree of the tip again, which save verifies before it
# replaces anything.

# The options that make a patch the same bytes whatever the version of
# git, its configuration, and the number of objects in the repository:
# no commit hash, no version of git, full blob hashes, no numbering in
# the subject, and the defaults stated.
format_patch_options=(
    --quiet --keep-subject --zero-commit --no-signature --full-index
    --binary --no-renames --diff-algorithm=myers --indent-heuristic
    --unified=3 --src-prefix=a/ --dst-prefix=b/ --no-ext-diff --no-textconv
    --no-color --no-notes --no-signoff --no-thread --no-attach
    --no-cover-letter --no-encode-email-headers --start-number=1
    --filename-max-length=64
)

# Writes the commits from upstream commit $1 to the tip of "port" into
# $2/patches and $2/files, and verifies that they give the tip's tree.
generate_series() {
    local base=$1 out=$2 tip commit entry meta path mode type oid
    tip=$(sg rev-parse --verify refs/heads/port)
    sg merge-base --is-ancestor "$base" "$tip" ||
        die "branch port of $name is not based on $base"
    [ "$(sg rev-list --count --merges "$base..$tip")" = 0 ] ||
        die "branch port of $name has a merge commit: a patch series is linear"

    # Every path that any commit of the branch has and upstream has not.
    mkdir -p "$out/patches" "$out/files"
    sg ls-tree -r -z --name-only --full-tree "$base" | sort -z > "$out/upstream"
    for commit in $(sg rev-list "$base..$tip"); do
        sg ls-tree -r -z --name-only --full-tree "$commit"
    done | sort -z -u | comm -z -23 - "$out/upstream" > "$out/added"
    local added=() pathspec=()
    mapfile -d '' -t added < "$out/added"
    if [ ${#added[@]} -gt 0 ]; then
        pathspec=(-- .)
        for path in "${added[@]}"; do
            pathspec+=(":(exclude,literal)$path")
        done
    fi
    sg format-patch "${format_patch_options[@]}" -o "$out/patches" "$base..$tip" "${pathspec[@]}"

    # The files, as they are at the tip.
    local entries=()
    local -A is_added=()
    for path in "${added[@]}"; do
        is_added[$path]=1
    done
    mapfile -d '' -t entries < <(sg ls-tree -r -z --full-tree "$tip")
    for entry in "${entries[@]}"; do
        meta=${entry%%$'\t'*}
        path=${entry#*$'\t'}
        [ -n "${is_added[$path]:-}" ] || continue
        read -r mode type oid <<< "$meta"
        case "$mode" in
            100644) mode=644 ;;
            100755) mode=755 ;;
            *) die "$path, which the port adds, is a $type of mode $mode: files/ holds only regular files" ;;
        esac
        [[ $path != *$'\n'* ]] || die "the port adds a file with a newline in its name"
        mkdir -p "$(dirname "$out/files/$path")"
        sg cat-file blob "$oid" > "$out/files/$path"
        chmod "$mode" "$out/files/$path"
    done
    rm "$out/upstream" "$out/added"

    # Apply what was written to the upstream commit, in a work tree of
    # its own, and compare.
    local verify=$port_work/verify
    sg worktree remove --force "$verify" > /dev/null 2>&1 || true
    rm -rf "$verify"
    sg worktree prune
    cleanup_dirs+=("$verify")
    sg worktree add --quiet --detach "$verify" "$base"
    apply_series "$verify" "$out/patches" "$out/files" "$base" ||
        die "what was saved from $name cannot be applied again: $series_error"
    [ "$(g -C "$verify" rev-parse 'HEAD^{tree}')" = "$(sg rev-parse "$tip^{tree}")" ] ||
        die "what was saved from $name does not give the tree of branch port again"
    sg worktree remove --force "$verify"
}

# Replaces patches/ and files/ of the port with those in directory $1.
install_series() {
    local part
    for part in patches files; do
        rm -rf "${port_dir:?}/$part"
        if [ -n "$(find "$1/$part" -type f -print -quit)" ]; then
            mv "$1/$part" "$port_dir/$part"
        fi
    done
}

# Stops unless source/ is on the branch "port" with everything committed
# and nothing in progress.
require_committed() {
    local changes
    [ -n "$(sg rev-parse -q --verify refs/ports/applied 2> /dev/null)" ] ||
        die "the patches of $name were never applied: run scripts/port.sh patch $name"
    if in_progress; then
        die "a git am or git rebase is in progress in $source: finish or abort it first"
    fi
    [ "$(sg symbolic-ref -q --short HEAD)" = port ] ||
        die "$source is not on the branch port"
    changes=$(sg status --porcelain --untracked-files=all)
    [ -z "$changes" ] || die "$source has uncommitted changes; commit or remove them first:
$changes"
}

# Saves the branch from upstream commit $1 and prints what was saved.
save_series() {
    local scratch
    scratch=$(mktemp -d "$port_work/save.XXXXXX")
    cleanup_dirs+=("$scratch")
    generate_series "$1" "$scratch"
    echo "$name: saved $(find "$scratch/patches" -type f | wc -l) patch(es) and $(find "$scratch/files" -type f | wc -l) file(s)"
    install_series "$scratch"
    rm -rf "$scratch"
}

cmd_save() {
    [ $# = 1 ] || usage
    load_port "$1"
    require_fetched
    require_committed
    if [ "$(cat "$source/.git/ports-digest" 2> /dev/null)" != "$(series_digest)" ] && ! $force; then
        die "the port $name has changed since it was applied to source/: saving would replace
patches/ and files/ with what source/ has. Commit what is new in the port to
source/ by hand and use save --force, or drop the work in source/ with patch --force."
    fi
    save_series "$port_commit"
    mark_applied
}
