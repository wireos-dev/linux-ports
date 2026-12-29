# shellcheck shell=bash
# Sourced by tests/run.sh: the images of a port, without podman. A
# script of the name stands in for it, which records how it was called,
# runs the recipe on the spot, and gives the archive of a small tree as
# every image's. What podman itself does is tested by tests/images-*.sh.

# Puts the stand-in first on PATH. It keeps the images that were
# "built" as files in $case_dir/podman, and its calls in
# $case_dir/podman.log.
fake_podman() {
    make_archive
    mkdir -p "$case_dir/bin" "$case_dir/podman"
    cat > "$case_dir/bin/podman" << 'END'
#!/bin/bash
set -eu
state=$CASE_DIR/podman
while [[ $1 == --* ]]; do
    shift
done
echo "$*" >> "$CASE_DIR/podman.log"
# The directory that is mounted at $1, among the arguments that follow.
mounted() {
    local at=$1 argument
    shift
    for argument in "$@"; do
        case "$argument" in
            *":$at" | *":$at:ro") echo "${argument%%:/*}" ;;
        esac
    done
}
key() {
    echo "$1" | tr '/:' '__'
}
command=$1
shift
case "$command" in
    image)
        cat "$state/$(key "${!#}")" 2> /dev/null || exit 125
        ;;
    build)
        while [ $# -gt 0 ]; do
            if [ "$1" = --tag ]; then
                echo "id-of-$2" > "$state/$(key "$2")"
            fi
            shift
        done
        ;;
    run)
        case "$*" in
            *dpkg-query*) printf 'libc6:amd64\t2.41-12\tamd64\ndash\t0.5.12-12\tamd64\n' ;;
            *)
                cd "$(mounted /build "$@")"
                PORT_NAME=demo PORT_DIR=$(mounted /port "$@") PORT_BUILD_DIR=$PWD \
                    "$(mounted /port "$@")/scripts/build.sh" "$(mounted /source "$@")" "$(mounted /out "$@")"
                ;;
        esac
        ;;
    create)
        mounted /install "$@" > "$state/install"
        echo container
        ;;
    export)
        rm -rf "$state/tree"
        cp -a "$CASE_DIR/tree" "$state/tree"
        install=$(cat "$state/install")
        if [ -n "$install" ]; then
            cp -a "$install/." "$state/tree/"
            mkdir "$state/tree/install"
        fi
        tar --create --file "$2" --directory "$state/tree" .
        ;;
esac
END
    chmod +x "$case_dir/bin/podman"
    export CASE_DIR=$case_dir PATH=$case_dir/bin:$PATH
}

# Gives the port images: the base of this repository, a Containerfile,
# and a recipe that installs lines.txt as the program.
write_image_port() {
    cp -R "$repository/base" "$PORTS_DIR/../base"
    mkdir -p "$PORTS_DIR/demo/scripts"
    # shellcheck disable=SC2016 # podman expands it.
    printf 'ARG BASE\nFROM ${BASE} AS build\nFROM ${BASE} AS runtime\n' > "$PORTS_DIR/demo/Containerfile"
    echo 'program = "/usr/bin/demo"' >> "$PORTS_DIR/demo/port.toml"
    cat > "$PORTS_DIR/demo/scripts/build.sh" << 'END'
#!/bin/sh
set -eu
mkdir -p "$2/usr/bin"
cp "$1/lines.txt" "$2/usr/bin/demo"
chmod 755 "$2/usr/bin/demo"
END
    chmod +x "$PORTS_DIR/demo/scripts/build.sh"
}

test_program_is_validated() {
    make_upstream
    write_port
    echo 'program = "/usr/bin/demo"' >> "$PORTS_DIR/demo/port.toml"
    must_fail port check
    must_contain "the port has no Containerfile"
    : > "$PORTS_DIR/demo/Containerfile"
    port check
    local bad
    for bad in usr/bin/demo /usr/../demo /usr/bin/ "/usr/bin/a b" /usr//demo /.hidden; do
        set_field program "$bad"
        must_fail port check
        must_contain "program is not an absolute path"
    done
    sed -i '/^program/d' "$PORTS_DIR/demo/port.toml"
    must_fail port check
    must_contain "'program' is missing"
}

test_base_cannot_name_a_port() {
    must_fail port new base /nowhere 0123456789012345678901234567890123456789
    must_contain "cannot name a port"
    # No other name is taken: the ports have a directory to themselves.
    make_upstream
    port new scripts "$upstream" "$second_commit"
    [ -f "$PORTS_DIR/scripts/port.toml" ] || fail "no port was written"
}

test_base_is_validated() {
    make_upstream
    write_port
    fake_podman
    : > "$PORTS_DIR/demo/Containerfile"
    echo 'program = "/usr/bin/demo"' >> "$PORTS_DIR/demo/port.toml"
    must_fail port image demo
    must_contain "there is no base image"
    cp -R "$repository/base" "$PORTS_DIR/../base"
    local pinned
    pinned=$(sed -n 's/^debian = "\(.*\)"$/\1/p' "$PORTS_DIR/../base/base.toml")

    set_base() {
        sed -i "s|^$1 = .*|$1 = \"$2\"|" "$PORTS_DIR/../base/base.toml"
    }
    set_base debian "${pinned%@*}"
    must_fail port image demo
    must_contain "not an image pinned by its digest"
    set_base debian "$pinned"
    set_base snapshot 2026-12-18
    must_fail port image demo
    must_contain "snapshot is not a time of the form"
    set_base snapshot 20261340T000000Z
    must_fail port image demo
    must_contain "not a time that exists"
    echo 'mirror = "http://example.org"' >> "$PORTS_DIR/../base/base.toml"
    must_fail port image demo
    must_contain "unknown key 'mirror'"
    [ ! -e "$case_dir/podman.log" ] || fail "podman was run"
}

test_image_builds_the_base_and_both_stages() {
    start_port
    fake_podman
    write_image_port
    must_fail port build demo "$case_dir/out"
    must_contain "is not built: run scripts/port.sh image demo"

    port image demo
    local log
    log=$(grep '^build' "$case_dir/podman.log")
    must_equal "$(echo "$log" | wc -l)" 3
    must_contain "--build-arg DEBIAN=docker.io/library/debian:" "$log"
    must_contain "--build-arg SNAPSHOT=2" "$log"
    must_contain "--pull=never --target build --build-arg BASE=localhost/linux-ports/base:" "$log"
    must_contain "--pull=never --target runtime --build-arg BASE=localhost/linux-ports/base:" "$log"
    # Built once: a second time does nothing, and --force builds anew.
    port image demo
    must_equal "$(grep -c '^build' "$case_dir/podman.log")" 3
    port image --force demo
    must_equal "$(grep -c -- ' --no-cache ' "$case_dir/podman.log")" 3

    # Another recipe is another image.
    local before after
    before=$(ls "$case_dir/podman")
    echo "# changed" >> "$PORTS_DIR/demo/Containerfile"
    must_fail port build demo "$case_dir/out"
    must_contain "is not built"
    port image demo
    after=$(ls "$case_dir/podman")
    [ "$before" != "$after" ] || fail "the image has the same name for another recipe"
    must_fail port image
}

test_build_compiles_without_network_and_exports() {
    start_port
    fake_podman
    write_image_port
    port image demo
    port build demo "$case_dir/out"

    # The recipe ran with no network, the source and the port read-only.
    local run
    run=$(grep '^run' "$case_dir/podman.log" | grep -v dpkg-query)
    must_contain "--network=none" "$run"
    must_contain "--cap-drop=all" "$run"
    must_contain "$source:/source:ro" "$run"
    must_contain "$PORTS_DIR/demo:/port:ro" "$run"
    # No shared library and no ViewWire are there, and none is mounted.
    ! grep -q -e ports-lib -e viewwire-proto <<< "$run" || fail "a directory that is not there was mounted"
    mkdir -p "$PORTS_DIR/../lib" "$case_dir/viewwire/proto"
    port build demo "$case_dir/out"
    run=$(grep '^run' "$case_dir/podman.log" | grep -v dpkg-query | tail -n 1)
    must_contain "$case_dir/repository/lib:/ports-lib:ro --env PORTS_LIB_DIR=/ports-lib" "$run"
    must_contain "$case_dir/viewwire/proto:/viewwire-proto:ro --env VIEWWIRE_PROTO_DIR=/viewwire-proto" "$run"
    must_equal "$(grep -c -v -- --network=none <<< "$(grep -E '^(run|create)' "$case_dir/podman.log")")" 0

    # The image is a directory, with the program in it and not in bin.
    local image=$case_dir/out/images/linux-ports/demo
    must_contain two "$(cat "$image/rootfs/usr/bin/demo")"
    [ ! -e "$case_dir/out/bin" ] || fail "something was put in bin"
    [ ! -e "$image/rootfs/install" ] || fail "podman's mount point is in the image"
    must_equal "$(ls "$case_dir/out/images/linux-ports")" "base
demo"
    must_equal "$(ls "$image")" "files
manifest.toml
packages
rootfs
setuid"
    must_contain "libc6:amd64	2.41-12	amd64" "$(cat "$image/packages")"

    local manifest
    manifest=$(cat "$image/manifest.toml")
    must_contain 'name = "demo"' "$manifest"
    must_contain 'program = "/usr/bin/demo"' "$manifest"
    must_contain "commit = \"$second_commit\"" "$manifest"
    must_contain 'uid = "1000"' "$manifest"
    must_contain 'gid = "1000"' "$manifest"
    must_contain 'home = "/home/app"' "$manifest"
    must_contain "image = \"id-of-localhost/linux-ports/demo:runtime-" "$manifest"
    must_contain "base = \"id-of-localhost/linux-ports/base:" "$manifest"
    must_contain "snapshot = \"$(sed -n 's/^snapshot = "\(.*\)"$/\1/p' "$PORTS_DIR/../base/base.toml")\"" "$manifest"
    must_contain "files_sha256 = \"$(sha256sum < "$image/files" | cut -d' ' -f1)\"" "$manifest"
    must_equal "$(grep -c -v '^[a-z0-9_]* = "[^"\\]*"$' "$image/manifest.toml")" 0

    # What the base has is one file, in both.
    must_equal "$(stat -c %i "$image/rootfs/usr/bin/hello")" "$(stat -c %i "$case_dir/out/images/linux-ports/base/rootfs/usr/bin/hello")"
    must_equal "$(stat -c %h "$image/rootfs/usr/bin/demo")" 1
    must_contain 'name = "base"' "$(cat "$case_dir/out/images/linux-ports/base/manifest.toml")"

    # Built again, it is the same, and the base is not exported again.
    local files exports
    files=$(cat "$image/files")
    exports=$(grep -c '^export' "$case_dir/podman.log")
    port build demo "$case_dir/out"
    must_equal "$(cat "$image/files")" "$files"
    must_equal "$(grep -c '^export' "$case_dir/podman.log")" $((exports + 1))

    port clean demo
    [ ! -e "$PORTS_WORK_DIR/demo/install" ] || fail "install/ is still there"
}

test_build_exports_the_declaration_of_the_settings() {
    start_port
    fake_podman
    write_image_port
    port image demo
    local image=$case_dir/out/images/linux-ports/demo
    printf '{"app": "linux-ports/demo", "settings": []}\n' > "$PORTS_DIR/demo/settings.json"
    port build demo "$case_dir/out"
    must_equal "$(cat "$image/settings.json")" '{"app": "linux-ports/demo", "settings": []}'
    must_equal "$(stat -c %a "$image/settings.json")" 644

    # Not through a link, and not one too large for WireOS to read.
    rm "$PORTS_DIR/demo/settings.json"
    ln -s /etc/passwd "$PORTS_DIR/demo/settings.json"
    must_fail port build demo "$case_dir/out"
    must_contain "settings.json is not a regular file"
    rm "$PORTS_DIR/demo/settings.json"
    head -c 32769 /dev/zero > "$PORTS_DIR/demo/settings.json"
    must_fail port build demo "$case_dir/out"
    must_contain "settings.json is not a regular file of at most 32 KiB"
    rm "$PORTS_DIR/demo/settings.json"
    port build demo "$case_dir/out"
    [ ! -e "$image/settings.json" ] || fail "a declaration that is gone is still exported"
}

test_build_fails_without_the_program() {
    start_port
    fake_podman
    write_image_port
    set_field program /usr/bin/other
    port image demo
    must_fail port build demo "$case_dir/out"
    must_contain "has no program /usr/bin/other"
    [ ! -e "$case_dir/out/images/linux-ports/demo" ] || fail "an image without its program was exported"
}

test_all_builds_the_images_too() {
    make_upstream
    write_port
    fake_podman
    write_image_port
    port all demo "$case_dir/out"
    must_contain two "$(cat "$case_dir/out/images/linux-ports/demo/rootfs/usr/bin/demo")"
    must_equal "$(grep -c '^build' "$case_dir/podman.log")" 3
}

# How many times the stand-in podman was asked to export an image.
exports() {
    grep -c '^export' "$case_dir/podman.log" || true
}

test_all_leaves_an_image_that_is_up_to_date() {
    make_upstream
    write_port
    fake_podman
    write_image_port
    local out=$case_dir/out manifest
    must_equal "$(port built "$out")" "demo: not built"
    port all demo "$out"
    manifest=$out/images/linux-ports/demo/manifest.toml
    must_equal "$(grep -c '^inputs_sha256 = "[0-9a-f]\{64\}"$' "$manifest")" 1
    must_equal "$(port built "$out")" "demo: up to date"

    # Nothing is asked of podman, and nothing is fetched or patched:
    # neither the images nor the source is needed to know it.
    local calls before
    calls=$(wc -l < "$case_dir/podman.log")
    before=$(stat -c %i "$out/images/linux-ports/demo")
    rm -rf "$PORTS_WORK_DIR" "$case_dir/podman"/*
    must_contain "demo: up to date" "$(port all demo "$out")"
    must_equal "$(wc -l < "$case_dir/podman.log")" "$calls"
    must_equal "$(stat -c %i "$out/images/linux-ports/demo")" "$before"
    [ ! -e "$PORTS_WORK_DIR/demo" ] || fail "the source was fetched"

    # With --force it is built all the same, with the cache of podman
    # and without dropping anything.
    port all --force demo "$out"
    [ "$(stat -c %i "$out/images/linux-ports/demo")" != "$before" ] || fail "it was not built again"
    ! grep -q -- --no-cache "$case_dir/podman.log" || fail "the images were built without the cache"
    must_equal "$(port built "$out")" "demo: up to date"
}

test_an_image_is_out_of_date_when_one_of_its_inputs_changes() {
    make_upstream
    write_port
    fake_podman
    write_image_port
    mkdir -p "$PORTS_DIR/../lib/shared" "$case_dir/viewwire/proto"
    echo one > "$PORTS_DIR/../lib/shared/code.c"
    echo one > "$case_dir/viewwire/proto/viewwire.proto"
    export VIEWWIRE_DIR=$case_dir/viewwire
    local out=$case_dir/out count
    port all demo "$out"
    count=$(exports)

    # Each of these is an input: the image is built again, once.
    changed() {
        must_equal "$(port built "$out")" "demo: out of date"
        port all demo "$out" > /dev/null
        count=$((count + 1))
        must_equal "$(exports)" "$count"
        must_equal "$(port built "$out")" "demo: up to date"
    }
    echo "# changed" >> "$PORTS_DIR/demo/scripts/build.sh"
    changed
    echo "# changed" >> "$PORTS_DIR/demo/Containerfile"
    changed
    chmod 700 "$PORTS_DIR/demo/scripts/build.sh"
    changed
    echo two > "$PORTS_DIR/../lib/shared/code.c"
    changed
    echo two > "$case_dir/viewwire/proto/viewwire.proto"
    changed
    # A new base is exported too.
    echo "# changed" >> "$PORTS_DIR/../base/Containerfile"
    count=$((count + 1))
    changed
    # Work in source/ that is not saved is built, and is an input.
    echo six >> "$source/lines.txt"
    changed 2> /dev/null
    must_contain six "$(cat "$out/images/linux-ports/demo/rootfs/usr/bin/demo")"
    echo untracked > "$source/new.txt"
    changed 2> /dev/null
    # Saved, the port has changed, and the source is as the port says.
    git -C "$source" add --all
    git -C "$source" commit --quiet --message "Add a line"
    port save demo
    changed

    # These are not: a README, and the time of a file.
    echo "More." >> "$PORTS_DIR/demo/README.md"
    touch "$PORTS_DIR/demo/port.toml"
    must_equal "$(port built "$out")" "demo: up to date"
}

test_the_repository_builds_the_ports_that_are_named() {
    make_upstream
    write_port
    fake_podman
    write_image_port
    cp -R "$PORTS_DIR/demo" "$PORTS_DIR/other"
    sed -i 's/^name = "demo"/name = "other"/' "$PORTS_DIR/other/port.toml"
    local out=$case_dir/out
    must_contain "Built demo into $out" "$("$repository/scripts/build.sh" "$out" demo)"
    must_equal "$("$repository/scripts/build.sh" --list "$out")" "demo: up to date
other: not built"
    [ ! -e "$PORTS_WORK_DIR/other" ] || fail "a port that was not named was fetched"
    # Named again, it is not built again; with --force it is.
    local count
    count=$(exports)
    "$repository/scripts/build.sh" "$out" demo
    must_equal "$(exports)" "$count"
    "$repository/scripts/build.sh" --force "$out" demo
    must_equal "$(exports)" $((count + 1))
    # Without a name, every port is built.
    "$repository/scripts/build.sh" "$out"
    must_equal "$("$repository/scripts/build.sh" --list "$out")" "demo: up to date
other: up to date"
    must_fail "$repository/scripts/build.sh" "$out" none
    must_fail "$repository/scripts/build.sh" --list
}
