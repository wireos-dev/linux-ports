#!/bin/bash
# Turns the file system of a container image, as a tar archive, into a
# root file system in a directory that a sandbox can use as "/". It
# knows nothing of ports or of podman; scripts/port.sh calls it.
#
#   scripts/rootfs.sh extract TAR DIR
#   scripts/rootfs.sh finish DIR EPOCH
#   scripts/rootfs.sh link BASE DIR
#   scripts/rootfs.sh packages
#
# DIR holds what is known of one image:
#
#   rootfs/   the file system
#   files     one line for each directory, symbolic link, and file in
#             it, in the order of the paths as bytes:
#               TYPE TAB MODE TAB WHAT TAB PATH
#             TYPE is d, l, or f; MODE the permissions in octal; WHAT
#             "-" for a directory, the target of a link, and the SHA-256
#             of a file's content
#   setuid    the paths that had the setuid or the setgid bit, which
#             finish took away
#
# The archive is not trusted. Nothing in it is run, no path in it is
# followed out of DIR, and the names it may hold are limited so that
# the lists above can be read line by line.
set -euo pipefail

export LC_ALL=C

die() {
    echo "rootfs.sh: $*" >&2
    exit 1
}

usage() {
    sed -n '5,8s/^#  */usage: /p' "${BASH_SOURCE[0]}" >&2
    exit 2
}

# extract TAR DIR: unpacks the archive into the new directory
# DIR/rootfs, with the permissions it records, whatever the umask is,
# and every file owned by the user. Extended attributes, and so file
# capabilities, are not unpacked. A device node cannot be made by a
# user, so an archive that holds one fails here.
cmd_extract() {
    [ $# = 2 ] || usage
    [ -f "$1" ] || die "$1 is not a file"
    mkdir -p "$2"
    mkdir "$2/rootfs" || die "$2/rootfs exists already"
    tar --extract --file "$1" --directory "$2/rootfs" \
        --same-permissions --no-same-owner --no-xattrs --no-acls --no-selinux ||
        die "$1 could not be unpacked"
}

# Whether $2, a path below the directory $1, is a directory that is
# reached through no symbolic link.
real_directory() {
    local path=$1 part rest=$2
    while [ -n "$rest" ]; do
        part=${rest%%/*}
        case "$rest" in
            */*) rest=${rest#*/} ;;
            *) rest="" ;;
        esac
        path=$path/$part
        if [ -L "$path" ] || [ ! -d "$path" ]; then
            return 1
        fi
    done
}

# What is no part of the system an app runs on: the package lists and
# the caches of apt, the logs of the installation, and what a running
# system keeps. Their contents are removed, and the directories stay.
emptied="var/lib/apt/lists var/cache var/log run tmp var/tmp"

# What the machine that built the image left in it, and differs from
# one build to the next: its host name and its name servers.
removed="etc/hostname etc/hosts etc/resolv.conf etc/mtab"

# Prints the lines of the list for DIR/rootfs.
list() {
    local root=$1/rootfs names
    names=$(mktemp)
    (
        cd "$root"
        find . -mindepth 1 -type d -printf 'd\t%m\t-\t%P\n'
        find . -mindepth 1 -type l -printf 'l\t%m\t%l\t%P\n'
        find . -type f -printf '%P\0' | sort -z > "$names"
        paste \
            <(xargs -0 -r stat --printf 'f\t%a\n' -- < "$names") \
            <(xargs -0 -r sha256sum -- < "$names" | cut -d' ' -f1) \
            <(tr '\0' '\n' < "$names")
    ) | sort -t $'\t' -k 4
    rm -f "$names"
}

# finish DIR EPOCH: makes DIR/rootfs fit to be the root of a sandbox and
# the same for the same image, and writes DIR/files and DIR/setuid.
cmd_finish() {
    [ $# = 2 ] || usage
    local dir=$1 epoch=$2 root=$1/rootfs found each
    local pattern='^[0-9]+$'
    [[ $epoch =~ $pattern ]] || die "'$epoch' is not a time in seconds"
    if [ ! -d "$root" ] || [ -L "$root" ]; then
        die "$root is not a directory"
    fi

    # A directory the user cannot enter would hide what is in it.
    find "$root" -type d ! -perm -700 -exec chmod u+rwx {} \;

    found=$(find "$root" ! -type f ! -type d ! -type l -print -quit)
    [ -z "$found" ] || die "$found is not a file, a directory, or a symbolic link"
    found=$(find "$root" \( -name $'*[\t\n\\\\]*' -o -lname $'*[\t\n]*' \) -print -quit)
    [ -z "$found" ] || die "'$found' has a tab, a newline, or a backslash in its name or its target"

    # The sandbox gives no privilege, so none may be asked for: the bits
    # are taken away, and what had them is recorded.
    find "$root" -perm /6000 -printf '%P\n' | sort > "$dir/setuid"
    find "$root" -perm /6000 -exec chmod u-s,g-s {} +

    for each in $emptied; do
        if real_directory "$root" "$each"; then
            find "$root/$each" -mindepth 1 -delete
        fi
    done

    for each in $removed; do
        if real_directory "$root" "$(dirname "$each")"; then
            rm -f "$root/$each"
        fi
    done

    # A file that cannot be written cannot be changed through one of its
    # hard links. The directories stay writable, so that the tree can be
    # removed.
    find "$root" -type f -exec chmod u+r,a-w {} +
    find "$root" -exec touch --no-dereference --date="@$epoch" {} +
    list "$dir" > "$dir/files"
}

# link BASE DIR: replaces every file of DIR/rootfs that BASE/rootfs has
# at the same path with the same content and the same permissions by a
# hard link to that one, so that the two are one file on disk and in
# the page cache. Both must have been finished, on one file system.
cmd_link() {
    [ $# = 2 ] || usage
    local base=$1 dir count shared
    dir=$(cd "$2" && pwd)
    if [ ! -f "$base/files" ] || [ ! -f "$dir/files" ]; then
        die "$base or $dir has no list of files: run finish first"
    fi
    # A path that is a file in both lists is reached through no symbolic
    # link in either tree: find does not follow them.
    shared=$(mktemp)
    comm -12 <(sort "$base/files") <(sort "$dir/files") |
        sed -n 's/^f\t[0-7]*\t[0-9a-f]*\t//p' > "$shared"
    count=$(wc -l < "$shared")
    tr '\n' '\0' < "$shared" | (cd "$base/rootfs" &&
        xargs -0 -r cp --link --force --parents --target-directory="$dir/rootfs" --)
    rm -f "$shared"
    # A link that is made changes the time of its directory.
    find "$dir/rootfs" -type d -exec touch --reference="$base/rootfs" {} +
    echo "$count file(s) shared with $base"
}

# packages: reads the installed packages, as lines of
#   NAME TAB VERSION TAB ARCHITECTURE
# and prints them in order, or fails if a line is anything else: the
# lines come from an image.
cmd_packages() {
    [ $# = 0 ] || usage
    local line lines=()
    local pattern=$'^[a-z0-9][a-z0-9+.-]*(:[a-z0-9-]+)?\t[A-Za-z0-9.+~:-]+\t[a-z0-9-]+$'
    while IFS= read -r line || [ -n "$line" ]; do
        [[ $line =~ $pattern ]] || die "'$line' does not name a package, its version, and its architecture"
        lines+=("$line")
    done
    [ ${#lines[@]} != 0 ] || die "no package is installed"
    printf '%s\n' "${lines[@]}" | sort
}

[ $# -gt 0 ] || usage
subcommand=$1
shift
case "$subcommand" in
    extract | finish | link | packages) "cmd_$subcommand" "$@" ;;
    *) usage ;;
esac
