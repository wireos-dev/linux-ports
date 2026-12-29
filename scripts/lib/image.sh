# shellcheck shell=bash
# Sourced by scripts/port.sh: the container images of a port, and the
# root file system that is exported from them.
#
#: image NAME            build the base image and the port's build and
#:                       runtime images with podman, which uses the
#:                       network; with --force, without the cache

# A port with a Containerfile is built and run in images of its own:
#
#   base      base/Containerfile: Debian at the digest and the snapshot
#             that base/base.toml names, shared by every port
#   build     the stage "build" of NAME/Containerfile: the base and what
#             the port is compiled with
#   runtime   the stage "runtime": the base and what the port runs with
#
# podman only builds them. Nothing runs in a container when the system
# does: the runtime image is exported to a directory, which the
# launcher service gives the app's sandbox as its root.

# Every image is named for the content of its recipe, so that a recipe
# that changed is built anew: see load_base and port_images.
image_prefix=localhost/linux-ports

# podman, from a directory of its own: without a cgroup of systemd's,
# conmon leaves a file "oom" in the current directory.
podman_dir=""
pm() (
    cd "$podman_dir" || exit
    # Without a systemd session of the user, as over SSH with no
    # lingering, podman cannot ask systemd for a cgroup, and builds
    # fail: it makes the cgroup itself then.
    if [ -S "${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/bus" ]; then
        podman --log-level=error "$@"
    else
        podman --log-level=error --cgroup-manager=cgroupfs "$@"
    fi
)

# Stops unless there is a podman, and makes the directory it is run in.
use_podman() {
    [ -z "$podman_dir" ] || return 0
    command -v podman > /dev/null ||
        die "podman is not installed: the images of a port are built with it"
    podman_dir=$(mktemp -d "${TMPDIR:-/tmp}/linux-ports-podman.XXXXXX")
    cleanup_dirs+=("$podman_dir")
}

# Whether the port that load_port chose has images.
has_images() {
    [ -f "$port_dir/Containerfile" ]
}

# Reads base/base.toml and sets base_debian, base_snapshot, base_epoch,
# the snapshot in seconds, which every exported file carries as its
# time, and base_image, the name of the base image.
load_base() {
    local dir=$top_dir/base file pattern s tag
    use_podman
    for file in "$dir/base.toml" "$dir/Containerfile"; do
        if [ -L "$dir" ] || [ ! -f "$file" ] || [ -L "$file" ]; then
            die "there is no base image: $file is not a file"
        fi
    done
    base_debian="" base_snapshot=""
    read_toml "$dir/base.toml" base "debian snapshot"
    pattern='^[a-z0-9][a-z0-9./-]*(:[A-Za-z0-9_][A-Za-z0-9._-]*)?@sha256:[0-9a-f]{64}$'
    [[ $base_debian =~ $pattern ]] ||
        die "$dir/base.toml: debian is not an image pinned by its digest, NAME[:TAG]@sha256:DIGEST"
    pattern='^[0-9]{8}T[0-9]{6}Z$'
    [[ $base_snapshot =~ $pattern ]] ||
        die "$dir/base.toml: snapshot is not a time of the form YYYYMMDDTHHMMSSZ"
    s=$base_snapshot
    base_epoch=$(date --utc --date="${s:0:4}-${s:4:2}-${s:6:2}T${s:9:2}:${s:11:2}:${s:13:2}Z" +%s 2> /dev/null) ||
        die "$dir/base.toml: snapshot is not a time that exists"
    tag=$(cat "$dir/base.toml" "$dir/Containerfile" | sha256sum | cut -c 1-16)
    base_image=$image_prefix/base:$tag
}

# Sets build_image and runtime_image, the names of the port's images,
# which are for this recipe on this base image: a base that is built
# anew is another. The base must be loaded.
port_images() {
    local tag repository=$image_prefix/${name//+/-plus}
    tag=$({
        image_id "$base_image"
        cat "$port_dir/Containerfile"
    } | sha256sum | cut -c 1-16)
    build_image=$repository:build-$tag
    runtime_image=$repository:runtime-$tag
}

# Prints the ID of image $1, or nothing if there is none.
image_id() {
    pm image inspect --format '{{.Id}}' "$1" 2> /dev/null || true
}

# Builds image $1 from the Containerfile in directory $2; the other
# arguments are podman's. The image that had the name before is noted
# in replaced_images, to be removed once nothing is built on it.
build_image() {
    local image=$1 dir=$2 before after other
    shift 2
    before=$(image_id "$image")
    if [ -n "$before" ] && ! $force; then
        return
    fi
    if $force; then
        set -- --no-cache "$@"
    fi
    pm build --file "$dir/Containerfile" --tag "$image" "$@" "$dir" ||
        die "the image $image could not be built"
    after=$(image_id "$image")
    if [ -n "$before" ] && [ "$before" != "$after" ]; then
        replaced_images+=("$before")
    fi
}

# Removes the images named $1:TAG, of this repository's making, whose
# names are not among the other arguments: those of another recipe. An
# image with several names is listed under any of them, so only a name
# that starts with $1 is removed.
remove_stale_images() {
    local repository=$1 other keep
    shift
    for other in $(pm images --format '{{.Repository}}:{{.Tag}}' --filter "reference=$repository"); do
        case "$other" in
            "$repository":*) ;;
            *) continue ;;
        esac
        for keep in "$@"; do
            if [ "$other" = "$keep" ]; then
                continue 2
            fi
        done
        pm rmi "$other" > /dev/null 2>&1 || true
    done
}

cmd_image() {
    [ $# = 1 ] || usage
    load_port "$1"
    has_images || die "$name has no Containerfile"
    load_base
    local replaced_images=() image
    build_image "$base_image" "$top_dir/base" \
        --build-arg "DEBIAN=$base_debian" --build-arg "SNAPSHOT=$base_snapshot"
    port_images
    build_image "$build_image" "$port_dir" --pull=never --target build --build-arg "BASE=$base_image"
    build_image "$runtime_image" "$port_dir" --pull=never --target runtime --build-arg "BASE=$base_image"
    remove_stale_images "${base_image%:*}" "$base_image"
    remove_stale_images "${build_image%:*}" "$build_image" "$runtime_image"
    # What was replaced, now that nothing of this port is built on it:
    # twice, since an image cannot be removed before those built on it.
    # One that another port is still built on stays.
    for image in "${replaced_images[@]}" "${replaced_images[@]}"; do
        pm rmi "$image" > /dev/null 2>&1 || true
    done
    echo "$name: the images are $build_image and $runtime_image, on $base_image"
}

# Stops unless the images of the port are built.
require_images() {
    local image
    for image in "$base_image" "$build_image" "$runtime_image"; do
        [ -n "$(image_id "$image")" ] ||
            die "the image $image of $name is not built: run scripts/port.sh image $name"
    done
}

# Exports image $1 into the directory $2, as scripts/rootfs.sh lays it
# out, with the packages it holds in $2/packages. If $3 is given, the
# files of that directory are added to the image's first. It is done in
# a container, where a symbolic link of the image leads nowhere but
# into the image.
export_image() {
    local image=$1 dir=$2 install=${3-} container
    rm -rf "$dir"
    mkdir -p "$dir"
    if [ -n "$install" ]; then
        # cp is root in the container, and needs what lets root write
        # where the permissions do not, as in "/", and nothing else.
        container=$(pm create --network=none --pull=never \
            --cap-drop=all --cap-add=DAC_OVERRIDE,FOWNER,CHOWN \
            --volume "$install:/install:ro" "$image" cp --archive /install/. /)
        export_containers+=("$container")
        pm start --attach "$container" < /dev/null ||
            die "what was built could not be added to the image $image"
    else
        container=$(pm create --network=none --pull=never "$image" true)
        export_containers+=("$container")
    fi
    pm export --output "$dir/rootfs.tar" "$container"
    pm rm "$container" > /dev/null
    # shellcheck disable=SC2016 # dpkg-query expands it.
    pm run --rm --network=none --pull=never --read-only --cap-drop=all "$image" \
        dpkg-query --show --showformat '${binary:Package}\t${Version}\t${Architecture}\n' < /dev/null |
        "$scripts/rootfs.sh" packages > "$dir/packages"
    "$scripts/rootfs.sh" extract "$dir/rootfs.tar" "$dir"
    rm "$dir/rootfs.tar"
    # What podman made in the container to start it, and no image has.
    if [ -n "$install" ]; then
        rmdir "$dir/rootfs/install"
        rm -f "$dir/rootfs/run/.containerenv"
    fi
    "$scripts/rootfs.sh" finish "$dir" "$base_epoch"
}

# Prints the value of key $2 in the manifest $1, or nothing.
manifest_value() {
    sed -n "s/^$2 = \"\\(.*\\)\"\$/\\1/p" "$1" 2> /dev/null || true
}

# Writes $1/manifest.toml for the image $2 that was exported there: what
# the launcher service needs to start the app, and what the files came
# from. The other arguments are lines to add.
write_manifest() {
    local dir=$1 image=$2 user uid gid home rest
    shift 2
    # The entry of the user an app runs as, which the base image wrote.
    while IFS=: read -r user _ uid gid _ home rest; do
        [ "$user" = app ] && break
    done < "$dir/rootfs/etc/passwd"
    local pattern='^app [0-9]+ [0-9]+ (/[A-Za-z0-9._-]+)+$'
    [[ "$user $uid $gid $home" =~ $pattern ]] ||
        die "the image $image has no passwd entry for the user app"
    {
        printf '%s\n' "$@"
        echo "uid = \"$uid\""
        echo "gid = \"$gid\""
        echo "home = \"$home\""
        echo "image = \"$(image_id "$image")\""
        echo "base = \"$(image_id "$base_image")\""
        echo "debian = \"$base_debian\""
        echo "snapshot = \"$base_snapshot\""
        echo "files_sha256 = \"$(sha256sum < "$dir/files" | cut -d' ' -f1)\""
        echo "packages_sha256 = \"$(sha256sum < "$dir/packages" | cut -d' ' -f1)\""
    } > "$dir/manifest.toml"
}

# Exports the base image into $1/images/linux-ports/base, unless it is there.
export_base() {
    local dir=$1/images/$repository_name/base
    if [ "$(manifest_value "$dir/manifest.toml" base)" = "$(image_id "$base_image")" ]; then
        return
    fi
    export_image "$base_image" "$dir.new"
    write_manifest "$dir.new" "$base_image" 'name = "base"'
    rm -rf "$dir"
    mv "$dir.new" "$dir"
}

# Exports the runtime image of the port, with what its recipe installed,
# into $1/images/linux-ports/NAME: the root file system that the app is started in,
# with its manifest. Nothing is put in $1/bin: WireOS starts what is
# there on the machine's own file system.
export_port() {
    local dir=$1/images/$repository_name/$name
    export_containers=()
    export_base "$1"
    export_image "$runtime_image" "$dir.new" "$port_work/install"
    if [ -L "$dir.new/rootfs$port_program" ] || [ ! -f "$dir.new/rootfs$port_program" ] ||
        [ ! -x "$dir.new/rootfs$port_program" ]; then
        die "the image of $name has no program $port_program, which port.toml names"
    fi
    "$scripts/rootfs.sh" link "$1/images/$repository_name/base" "$dir.new" > /dev/null
    # The declaration of the port's settings, which WireOS reads beside
    # the manifest, and checks: a regular file of the port, copied as
    # it is.
    if [ -e "$port_dir/settings.json" ] || [ -L "$port_dir/settings.json" ]; then
        if [ -L "$port_dir/settings.json" ] || [ ! -f "$port_dir/settings.json" ] ||
            [ "$(stat -c %s "$port_dir/settings.json")" -gt 32768 ]; then
            die "$name: settings.json is not a regular file of at most 32 KiB"
        fi
        cp "$port_dir/settings.json" "$dir.new/settings.json"
        chmod 0644 "$dir.new/settings.json"
    fi
    write_manifest "$dir.new" "$runtime_image" "name = \"$name\"" "program = \"$port_program\"" \
        "commit = \"$port_commit\"" "source_sha256 = \"$port_sha256\"" \
        "inputs_sha256 = \"$(inputs_digest)\""
    # The new image takes the place of the old in one step: an app that
    # is started meanwhile finds one or the other, whole.
    rm -rf "$dir.old"
    if [ -e "$dir" ]; then
        mv "$dir" "$dir.old"
    fi
    mv "$dir.new" "$dir"
    rm -rf "$dir.old"
    echo "$name: exported to $dir"
}
