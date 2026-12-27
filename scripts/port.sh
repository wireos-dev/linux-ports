#!/bin/bash
# Works on one port: fetches its upstream source, applies its patches,
# saves what was changed back into the port, and builds it.
#
#   scripts/port.sh SUBCOMMAND [--force] [ARGUMENT...]
#
# Each subcommand is in a file of scripts/lib, with its usage in the
# lines there that start with "#:"; run this script with no argument to
# see them all.
#
# A port is the directory ports/NAME of this repository, or NAME of
# PORTS_DIR, another directory of ports. Its
# upstream source is never there: it is in the work directory, under
# the port's name. The work directory is PORTS_WORK_DIR; or else, when
# this repository is checked out in a WireOS tree, out/linux-ports of
# that tree; or else work/ in this repository. `status` prints it.
#
#   source/   the upstream source, a git repository, with the port's
#             patches and files on the branch "port"
#   build/    what the port's build recipe keeps between builds
#   install/  what the recipe of a port with container images installed
#
# The source is not trusted. Nothing from it is run by any subcommand
# but build and all, which run the port's own recipe. Git is run without
# the user's configuration and without hooks, except to fetch, so that
# what is made does not depend on the machine.
set -euo pipefail

export LC_ALL=C
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_OBJECT_DIRECTORY \
    GIT_COMMON_DIR GIT_NAMESPACE GIT_ALTERNATE_OBJECT_DIRECTORIES

scripts=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ports_dir=$(cd "${PORTS_DIR:-$scripts/../ports}" && pwd)
# What is beside the directory of ports: base/, the base image, and
# lib/, what ports share.
top_dir=$(dirname "$ports_dir")

# What this repository is known by from outside: WireOS names a port
# here as linux-ports/NAME, and that is where a port is under a
# directory that other repositories of ports share: its image is
# OUT/images/linux-ports/NAME, and its work directory in a WireOS tree
# out/linux-ports/NAME. Inside the repository a port is its plain NAME.
repository_name=linux-ports

# Prints the work directory that is used when PORTS_WORK_DIR is not set.
# WireOS keeps this repository two directories below its own top, as
# world/linux-ports, and everything generated in its out/: a tree that
# has world.lock and scripts/make-world.sh there is one, and the work
# directory is its out/linux-ports, which is what WireOS itself sets, so
# a port that is worked on by hand and one that WireOS builds are the
# same files. Anywhere else, and for another directory of ports, it is
# work/ beside the directory of ports.
default_work_dir() {
    local tree
    if [ -z "${PORTS_DIR:-}" ] && tree=$(cd "$scripts/../../.." 2> /dev/null && pwd) &&
        [ -f "$tree/world.lock" ] && [ -f "$tree/scripts/make-world.sh" ]; then
        echo "$tree/out/$repository_name"
    else
        echo "$top_dir/work"
    fi
}

work_dir=${PORTS_WORK_DIR:-$(default_work_dir)}
case "$work_dir" in
    /*) ;;
    *) work_dir=$PWD/$work_dir ;;
esac

# Who commits what the scripts commit in source/, so that the commits
# are the same on every machine.
identity_name="linux-ports"
identity_email="linux-ports@wireos.invalid"

die() {
    echo "port.sh: $*" >&2
    exit 1
}

usage() {
    echo "usage: scripts/port.sh SUBCOMMAND [--force] [ARGUMENT...]" >&2
    sed -n 's/^#: \{0,1\}/  /p' "$scripts"/lib/*.sh >&2
    exit 2
}

# Directories to remove when the script exits, however it does.
cleanup_dirs=()
# Containers that an export made, to remove likewise.
export_containers=()
cleanup() {
    for dir in "${cleanup_dirs[@]}"; do
        rm -rf "$dir"
    done
    for container in "${export_containers[@]}"; do
        podman --log-level=error rm --force "$container" > /dev/null 2>&1 || true
    done
}
trap cleanup EXIT

# Git without the user's and the system's configuration, without hooks,
# and without the transport that runs a command. It never looks for a
# repository above the work directory, which may be inside another
# repository's checkout.
g() {
    GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0 \
        GIT_CEILING_DIRECTORIES="$work_dir" \
        git -c core.hooksPath=/dev/null -c protocol.ext.allow=never \
        -c core.fsmonitor=false -c advice.detachedHead=false \
        -c init.defaultBranch=port -c gc.auto=0 "$@"
}

# The same in the source of the port that load_port or use_name chose.
sg() {
    g -C "$source" "$@"
}

# The same, committing as the fixed identity.
g_as_ports() {
    GIT_COMMITTER_NAME=$identity_name GIT_COMMITTER_EMAIL=$identity_email \
        GIT_AUTHOR_NAME=$identity_name GIT_AUTHOR_EMAIL=$identity_email g "$@"
}

# Stops unless $1 can name a port: a name is one path component that
# cannot be mistaken for an option or for a directory of this repository.
check_name() {
    local pattern='^[a-z0-9][a-z0-9+._-]*$'
    if ! [[ $1 =~ $pattern ]]; then
        die "invalid port name '$1': a name is lower-case letters, digits, and + . _ -, and starts with a letter or a digit"
    fi
    # The ports have a directory to themselves, so only one name is
    # taken: the base image is exported beside the images of the ports.
    case "$1" in
        base) die "'$1' cannot name a port: it is the name of the base image, which is exported beside the ports' images" ;;
    esac
}

check_commit() {
    local pattern='^[0-9a-f]{40}$'
    [[ $1 =~ $pattern ]] || die "'$1' is not a full commit hash of 40 hexadecimal digits"
}

# Only transports that run nothing on this machine, and no option.
check_upstream() {
    local pattern='^(https://|git://|ssh://|file:///|/)[^[:space:][:cntrl:]]+$'
    [[ $1 =~ $pattern ]] || die "upstream '$1' is not an https, git, ssh, or file URL or an absolute path"
}

# Sets the paths of port $1 in the work directory, which need not exist.
use_name() {
    check_name "$1"
    name=$1
    port_dir=$ports_dir/$name
    port_work=$work_dir/$name
    source=$port_work/source
    if [ -L "$port_work" ] || [ -L "$source" ] || [ -L "$source/.git" ]; then
        die "$port_work, or its source, is a symbolic link"
    fi
}

# Reads the file $1 into variables named $2_KEY: one for each key of $3,
# all required, and of $4, all optional, the keys separated by spaces. A
# key that is not given is left as the empty string. The file is a
# subset of TOML that any TOML parser reads the same way: comments,
# blank lines, and lines of the form key = "value" with no escapes, each
# key once.
read_toml() {
    local file=$1 prefix=$2 required=" $3 " optional=" ${4-} "
    local line key value number=0 seen=" "
    local pattern='^([a-z][a-z0-9_]*) = "([^"\\]*)"$'
    for key in $required $optional; do
        printf -v "${prefix}_$key" %s ""
    done
    while IFS= read -r line || [ -n "$line" ]; do
        number=$((number + 1))
        case "$line" in
            "" | "#"*) continue ;;
        esac
        if ! [[ $line =~ $pattern ]]; then
            die "$file:$number: expected a line of the form key = \"value\", without escapes"
        fi
        key=${BASH_REMATCH[1]}
        value=${BASH_REMATCH[2]}
        if [[ $value =~ [[:cntrl:]] ]]; then
            die "$file:$number: control character in the value of $key"
        fi
        case "$required$optional" in
            *" $key "*) ;;
            *) die "$file:$number: unknown key '$key'" ;;
        esac
        case "$seen" in
            *" $key "*) die "$file:$number: '$key' is given twice" ;;
        esac
        seen="$seen$key "
        printf -v "${prefix}_$key" %s "$value"
    done < "$file"
    for key in $required; do
        case "$seen" in
            *" $key "*) ;;
            *) die "$file: '$key' is missing" ;;
        esac
    done
}

# Reads port.toml of port $1 into port_name, port_upstream, port_commit,
# port_sha256, port_license, port_summary, and port_program, which is
# empty when the port does not give it.
load_port() {
    use_name "$1"
    local file=$port_dir/port.toml pattern
    if [ -L "$port_dir" ] || [ ! -f "$file" ] || [ -L "$file" ]; then
        die "there is no port '$name': $file is not a file"
    fi
    port_name="" port_upstream="" port_commit="" port_sha256="" port_license="" port_summary="" port_program=""
    read_toml "$file" port "name upstream commit sha256 license summary" "program"
    [ "$port_name" = "$name" ] || die "$file: name is '$port_name', but the directory is '$name'"
    check_upstream "$port_upstream"
    check_commit "$port_commit"
    pattern='^[0-9a-f]{64}$'
    [[ $port_sha256 =~ $pattern ]] || die "$file: sha256 is not 64 hexadecimal digits"
    pattern='^[A-Za-z0-9.+() -]+$'
    [[ $port_license =~ $pattern ]] || die "$file: license is not an SPDX expression"
    [ -n "$port_summary" ] || die "$file: summary is empty"
    # The program is a path in the image, which the launcher service
    # starts: absolute, and with no component that leads elsewhere.
    pattern='^(/[A-Za-z0-9_+-][A-Za-z0-9._+-]*)+$'
    if [ -n "$port_program" ] && ! [[ $port_program =~ $pattern ]]; then
        die "$file: program is not an absolute path of letters, digits, and + . _ -, with no component that starts with a dot"
    fi
    if [ -e "$port_dir/Containerfile" ] && [ -z "$port_program" ]; then
        die "$file: 'program' is missing, and the port has a Containerfile: it names the program in the image"
    fi
    if [ ! -e "$port_dir/Containerfile" ] && [ -n "$port_program" ]; then
        die "$file: 'program' names a program in an image, and the port has no Containerfile"
    fi
}

# Prints the name of every port, in order.
port_names() {
    local file
    for file in "$ports_dir"/*/port.toml; do
        [ -f "$file" ] || continue
        basename "$(dirname "$file")"
    done
}

# Whether source/ is a git repository of its own.
has_source() {
    [ -d "$source/.git" ]
}

# Whether source/ has the commit that port.toml names, verified.
is_fetched() {
    has_source && [ "$(sg rev-parse -q --verify refs/ports/upstream 2> /dev/null)" = "$port_commit" ]
}

require_fetched() {
    is_fetched || die "$name is not fetched at $port_commit: run scripts/port.sh fetch $name"
}

for lib in "$scripts"/lib/*.sh; do
    # shellcheck source=/dev/null
    . "$lib"
done

# The arguments, with --force taken out wherever it is.
force=false
arguments=()
for argument in "$@"; do
    # shellcheck disable=SC2034 # The files of scripts/lib use force.
    case "$argument" in
        --force) force=true ;;
        -*) usage ;;
        *) arguments+=("$argument") ;;
    esac
done
[ ${#arguments[@]} -gt 0 ] || usage
subcommand=${arguments[0]}
pattern='^[a-z][a-z0-9]*$'
if ! [[ $subcommand =~ $pattern ]] || ! declare -F "cmd_$subcommand" > /dev/null; then
    usage
fi
"cmd_$subcommand" "${arguments[@]:1}"
