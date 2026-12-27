# shellcheck shell=bash
# Sourced by scripts/port.sh: applying a port's patches and files to its
# source, and telling what in the source is not saved in the port.
#
#: patch NAME            put the branch "port" of source/ at the commit,
#:                       apply patches/ and add files/; refuses to drop
#:                       work that is not saved, unless --force

# What is kept in source/.git about the port:
#
#   refs/ports/upstream  the commit that was fetched and verified
#   refs/ports/applied   the tip of "port" when patches/ and files/ were
#                        last applied or saved: commits beyond it are
#                        not saved
#   ports-digest         series_digest when that happened
#   ports-failed         the patch that did not apply, if the last
#                        attempt failed

# Whether a git am or a git rebase has stopped in source/.
in_progress() {
    [ -d "$source/.git/rebase-apply" ] || [ -d "$source/.git/rebase-merge" ]
}

# Prints, one per line, what in source/ would be lost if it were
# removed; nothing if all of it is in the port or upstream.
unsaved_work() {
    local count
    if in_progress; then
        echo "a git am or git rebase is in progress"
    fi
    count=$(sg status --porcelain --untracked-files=all | wc -l)
    if [ "$count" != 0 ]; then
        echo "$count file(s) with uncommitted changes"
    fi
    count=$(sg rev-list --count HEAD --branches --not --glob='refs/ports/*')
    if [ "$count" != 0 ]; then
        echo "$count commit(s) not saved to patches/"
    fi
}

# Prints a hash of the commit, patches/, and files/ of the port, to tell
# whether what was applied is still what the port holds.
series_digest() {
    (
        cd "$port_dir" || exit
        echo "$port_commit"
        for dir in patches files; do
            if [ -d "$dir" ]; then
                find "$dir" -type f -print0 | sort -z | xargs -0 -r sha256sum
                find "$dir" -type f -perm -u+x -print0 | sort -z | tr '\0' '\n'
            fi
        done
    ) | sha256sum | cut -d' ' -f1
}

# Sets series_list to the patches in directory $1, in order, or fails
# with series_error set: only regular files named *.patch may be there.
patch_files() {
    local file
    series_list=()
    [ -d "$1" ] || [ -L "$1" ] || return 0
    if [ -L "$1" ]; then
        series_error="$1 is a symbolic link"
        return 1
    fi
    for file in "$1"/* "$1"/.[!.]*; do
        [ -e "$file" ] || [ -L "$file" ] || continue
        if [ -L "$file" ] || [ ! -f "$file" ] || [[ $file != *.patch ]] || [[ $(basename "$file") == .* ]]; then
            series_error="patches/$(basename "$file") is not a patch: patches/ holds only regular files named *.patch"
            return 1
        fi
        series_list+=("$file")
    done
    return 0
}

# Sets series_list to the path of every file in directory $1, a files/,
# relative to it, in order, or fails with series_error set. Only
# directories and regular files may be there, and nothing named .git, so
# that copying them cannot write outside the source or into its
# repository.
added_files() {
    local path relative
    series_list=()
    [ -d "$1" ] || [ -L "$1" ] || return 0
    if [ -L "$1" ]; then
        series_error="$1 is a symbolic link"
        return 1
    fi
    while IFS= read -r -d '' path; do
        relative=${path#"$1"/}
        if [[ $relative == *$'\n'* ]]; then
            series_error="files/ has a name with a newline in it"
            return 1
        elif [ -L "$path" ]; then
            series_error="files/$relative is a symbolic link"
            return 1
        elif [[ "/${relative,,}/" == */.git/* ]]; then
            series_error="files/$relative is inside a .git"
            return 1
        elif [ -d "$path" ]; then
            continue
        elif [ ! -f "$path" ]; then
            series_error="files/$relative is not a regular file"
            return 1
        fi
        series_list+=("$relative")
    done < <(find "$1" -mindepth 1 -print0 | sort -z)
    return 0
}

# Applies the patches of directory $2 and then adds the files of
# directory $3 as one commit, in the work tree $1, whose HEAD is at the
# upstream commit $4. On failure, sets series_error and returns 1.
#
# The committer is fixed and each patch's date is its author's, and the
# commit of the files has the date of the upstream commit, so the
# commits are the same wherever this runs. A patch is applied by git am,
# which refuses a path that leaves the work tree, goes through a
# symbolic link, or is inside .git.
apply_series() {
    local tree=$1 patches=$2 files=$3 file output relative parent date
    series_error=""

    patch_files "$patches" || return 1
    for file in "${series_list[@]}"; do
        if ! output=$(g_as_ports -C "$tree" am --quiet --keep --keep-cr --no-3way \
            --committer-date-is-author-date --whitespace=nowarn -- "$file" 2>&1); then
            g -C "$tree" am --abort > /dev/null 2>&1 || true
            series_error="patches/$(basename "$file") does not apply:
$output"
            return 1
        fi
    done

    added_files "$files" || return 1
    [ ${#series_list[@]} -gt 0 ] || return 0
    # A file must be new, and no directory on the way to it may be a
    # symbolic link of the source, which could lead out of it.
    for relative in "${series_list[@]}"; do
        parent=$relative
        while [[ $parent == */* ]]; do
            parent=${parent%/*}
            if [ -L "$tree/$parent" ] || { [ -e "$tree/$parent" ] && [ ! -d "$tree/$parent" ]; }; then
                series_error="files/$relative: $parent is not a directory in the source"
                return 1
            fi
        done
        if [ -e "$tree/$relative" ] || [ -L "$tree/$relative" ]; then
            series_error="files/$relative is already in the source: change it with a patch"
            return 1
        fi
    done
    date=$(g -C "$tree" show --no-patch --format=%ct "$4") || return 1
    for relative in "${series_list[@]}"; do
        if [ -x "$files/$relative" ]; then
            file=755
        else
            file=644
        fi
        if ! { mkdir -p "$(dirname "$tree/$relative")" &&
            install -m "$file" "$files/$relative" "$tree/$relative"; }; then
            series_error="cannot copy files/$relative"
            return 1
        fi
    done
    if ! output=$(g -C "$tree" --literal-pathspecs add --force -- "${series_list[@]}" 2>&1 &&
        GIT_AUTHOR_DATE="@$date +0000" GIT_COMMITTER_DATE="@$date +0000" \
            g_as_ports -C "$tree" commit --quiet --no-gpg-sign -m "Add the files of the port" 2>&1); then
        series_error="cannot commit files/:
$output"
        return 1
    fi
}

# Records that the tip of "port" is what the port holds now.
mark_applied() {
    sg update-ref refs/ports/applied refs/heads/port
    series_digest > "$source/.git/ports-digest"
    rm -f "$source/.git/ports-failed"
}

cmd_patch() {
    [ $# = 1 ] || usage
    load_port "$1"
    require_fetched
    local unsaved
    unsaved=$(unsaved_work)
    if [ -n "$unsaved" ]; then
        if ! $force; then
            die "source/ of $name has work that is not in the port:
$unsaved
Save it with scripts/port.sh save $name, or drop it with patch --force."
        fi
        sg am --abort > /dev/null 2>&1 || true
        sg rebase --abort > /dev/null 2>&1 || true
    fi
    sg update-ref -d refs/ports/applied
    rm -f "$source/.git/ports-digest" "$source/.git/ports-failed" "$source/.git/ports-rebase"
    if $force; then
        sg checkout --quiet --force -B port "$port_commit"
        sg clean --quiet --force -d
    else
        sg checkout --quiet -B port "$port_commit"
    fi
    if ! apply_series "$source" "$port_dir/patches" "$port_dir/files" "$port_commit"; then
        # All or nothing: a source with half the patches would look like
        # work that is not saved.
        sg checkout --quiet --force -B port "$port_commit"
        sg clean --quiet --force -d
        echo "${series_error%%$'\n'*}" > "$source/.git/ports-failed"
        die "$name: $series_error
source/ is at the upstream commit, with no patch applied."
    fi
    mark_applied
    echo "$name: applied patches/ and files/ on branch port of $source"
}
