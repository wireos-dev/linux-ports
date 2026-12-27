# shellcheck shell=bash
# Sourced by scripts/port.sh: building a port.
#
#: build NAME OUT        run the port's scripts/build.sh on source/ as
#:                       it is, to put what it builds into OUT
#: all NAME OUT          fetch, patch, build the images, and build,
#:                       each if needed; a port whose image in OUT was
#:                       built from the same inputs is left as it is,
#:                       unless --force
#: built OUT [NAME...]   say, for these ports or for all, whether the
#:                       image in OUT is up to date
#: check [NAME...]       verify that these ports, or all, are well
#:                       formed, without their source

# The contract of a port's recipe, NAME/scripts/build.sh:
#
#   scripts/build.sh SOURCE OUT
#
# SOURCE is the patched source and OUT the directory to install into,
# both absolute. The current directory is PORT_BUILD_DIR, the port's
# build/ in the work directory, which is kept between builds and is the
# only place besides OUT that the recipe writes to. PORT_DIR is the
# port's directory and PORT_NAME its name. The recipe does not use the
# network and does not change SOURCE: the build fails if git sees a
# change there afterwards.
#
# Two more directories are the recipe's to read, each if it exists.
# PORTS_LIB_DIR is lib/ of the ports' directory: what ports share, such
# as the ViewWire protocol in C. VIEWWIRE_PROTO_DIR is proto/ of the
# checkout of ViewWire that VIEWWIRE_DIR names, or else of viewwire/
# beside the ports' directory: the .proto files of the protocol the
# system is built with, which a port generates its code from.
#
# A port with a Containerfile is compiled in its build image, where the
# recipe is all that has been said, and more: SOURCE and PORT_DIR are
# read-only, there is no network, and nothing of the machine but the
# two directories it writes to. OUT is the root of the runtime image: a
# program goes in OUT/usr/bin. SOURCE_DATE_EPOCH is the time of the
# base's snapshot.
#
# A port without one is built on the machine, with what the machine
# has, and a program goes in OUT/bin.

# Sets shared_lib and viewwire_proto: the two directories that a
# recipe may read besides its source and its port, or nothing for one
# that is not there.
shared_dirs() {
    shared_lib="" viewwire_proto=""
    if [ -d "$top_dir/lib" ] && [ ! -L "$top_dir/lib" ]; then
        shared_lib=$top_dir/lib
    fi
    local viewwire=${VIEWWIRE_DIR:-$top_dir/../viewwire}
    if [ -d "$viewwire/proto" ]; then
        viewwire_proto=$(cd "$viewwire/proto" && pwd)
    fi
}

# Runs the recipe in the build image. What it installs is in install/
# of the port's work directory afterwards, which is emptied first.
build_in_image() {
    local recipe=$1 path shared=()
    shared_dirs
    for path in "$source" "$port_dir" "$port_work" "$shared_lib" "$viewwire_proto"; do
        case "$path" in
            *[:,]*) die "'$path' has a colon or a comma in it, which podman cannot mount" ;;
        esac
    done
    if [ -n "$shared_lib" ]; then
        shared+=(--volume "$shared_lib:/ports-lib:ro" --env PORTS_LIB_DIR=/ports-lib)
    fi
    if [ -n "$viewwire_proto" ]; then
        shared+=(--volume "$viewwire_proto:/viewwire-proto:ro" --env VIEWWIRE_PROTO_DIR=/viewwire-proto)
    fi
    rm -rf "$port_work/install"
    mkdir -p "$port_work/build" "$port_work/install"
    [ -e "$recipe" ] || return 0
    # The user is root inside, which is the user who runs this outside:
    # what the recipe writes is that user's, and it holds no capability.
    pm run --rm --network=none --pull=never --read-only \
        --cap-drop=all --security-opt=no-new-privileges \
        --volume "$source:/source:ro" --volume "$port_dir:/port:ro" \
        --volume "$port_work/build:/build" --volume "$port_work/install:/out" \
        --workdir /build --env HOME=/build --env "SOURCE_DATE_EPOCH=$base_epoch" \
        --env "PORT_NAME=$name" --env PORT_DIR=/port --env PORT_BUILD_DIR=/build \
        "${shared[@]}" \
        "$build_image" /port/scripts/build.sh /source /out < /dev/null
}

cmd_build() {
    [ $# = 2 ] || usage
    load_port "$1"
    require_fetched
    [ -n "$(sg rev-parse -q --verify refs/ports/applied 2> /dev/null)" ] ||
        die "the patches of $name are not applied: run scripts/port.sh patch $name"
    local recipe=$port_dir/scripts/build.sh out before
    if [ -e "$recipe" ] && { [ ! -f "$recipe" ] || [ ! -x "$recipe" ]; }; then
        die "$recipe is not an executable file"
    fi
    if has_images; then
        load_base
        port_images
        require_images
    elif [ ! -e "$recipe" ]; then
        echo "$name: no scripts/build.sh, nothing to build"
        return
    fi
    mkdir -p "$2" "$port_work/build"
    out=$(cd "$2" && pwd)
    before=$(sg status --porcelain --untracked-files=all)
    if has_images; then
        build_in_image "$recipe" || die "the build of $name failed"
    else
        shared_dirs
        (
            cd "$port_work/build"
            if [ -n "$shared_lib" ]; then
                export PORTS_LIB_DIR=$shared_lib
            fi
            if [ -n "$viewwire_proto" ]; then
                export VIEWWIRE_PROTO_DIR=$viewwire_proto
            fi
            PORT_NAME=$name PORT_DIR=$port_dir PORT_BUILD_DIR=$port_work/build "$recipe" "$source" "$out"
        ) || die "the build of $name failed"
    fi
    [ "$(sg status --porcelain --untracked-files=all)" = "$before" ] ||
        die "the build of $name changed its source: a recipe writes only to its build directory and to OUT"
    if has_images; then
        export_port "$out"
    fi
}

# Prints the lines that stand for the files under directory $1: the
# permissions, the SHA-256, and the path of each file, and the target
# of each symbolic link. A README.md is passed over: it changes nothing
# that is built.
tree_lines() {
    [ -d "$1" ] || return 0
    (
        cd "$1" || exit 1
        find . -type f ! -name README.md -print0 | sort -z | xargs -0 -r stat --format '%a %n'
        find . -type f ! -name README.md -print0 | sort -z | xargs -0 -r sha256sum
        find . -type l -printf '%p -> %l\n' | sort
    )
}

# Prints the tree of source/ as it is, files that are not committed
# included, without changing its index.
source_tree() {
    local index
    index=$(mktemp "$port_work/index.XXXXXX")
    cleanup_dirs+=("$index")
    cp "$source/.git/index" "$index" 2> /dev/null || rm -f "$index"
    GIT_INDEX_FILE=$index sg add --all > /dev/null
    GIT_INDEX_FILE=$index sg write-tree
    rm -f "$index"
}

# Prints the digest of everything the image of the port that load_port
# chose is built from:
#
#   the port     its directory: port.toml, patches/, files/, the
#                Containerfile, and scripts/
#   the base     base/, which pins Debian and its packages
#   lib/         what ports share, such as the ViewWire protocol in C
#   the protocol proto/ of ViewWire, as shared_dirs finds it
#   the scripts  scripts/ here, which build and export
#   the source   only while source/ has work that is not saved: its
#                tree as it is. Saved, it is what the port says.
#
# The first line is raised when what the digest covers changes. No
# image, no network, and no source is needed to know it, so a port that
# is up to date costs nothing but this.
inputs_digest() {
    shared_dirs
    {
        echo "linux-ports inputs 1"
        echo "port"
        tree_lines "$port_dir"
        echo "base"
        tree_lines "$top_dir/base"
        echo "lib"
        tree_lines "$shared_lib"
        echo "proto"
        tree_lines "$viewwire_proto"
        echo "scripts"
        tree_lines "$scripts"
        if has_source && [ -n "$(unsaved_work)" ]; then
            echo "source $(source_tree)"
        fi
    } | sha256sum | cut -d' ' -f1
}

# Whether the image of the port in $1/images was built from the inputs
# as they are now.
is_up_to_date() {
    local manifest=$1/images/$repository_name/$name/manifest.toml
    [ -f "$manifest" ] && [ "$(manifest_value "$manifest" inputs_sha256)" = "$(inputs_digest)" ]
}

cmd_built() {
    [ $# -ge 1 ] || usage
    local out=$1 names each
    shift
    names=("$@")
    if [ $# = 0 ]; then
        mapfile -t names < <(port_names)
    fi
    for each in "${names[@]}"; do
        load_port "$each"
        if ! has_images; then
            echo "$name: has no image"
        elif [ ! -e "$out/images/$repository_name/$name/manifest.toml" ]; then
            echo "$name: not built"
        elif is_up_to_date "$out"; then
            echo "$name: up to date"
        else
            echo "$name: out of date"
        fi
    done
}

cmd_all() {
    [ $# = 2 ] || usage
    load_port "$1"
    local unsaved applied
    # Here --force is to build what is up to date. It is not passed on
    # to patch, where it drops work, or to image, where it builds
    # without the cache.
    if has_images && ! $force && is_up_to_date "$2"; then
        echo "$name: up to date in $2/images/$repository_name/$name"
        return
    fi
    force=false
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
    if has_images; then
        cmd_image "$name"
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
