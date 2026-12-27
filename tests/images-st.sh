# shellcheck shell=bash
# Sourced by tests/run.sh, and run by tests/run.sh --images: the images
# of a port, with podman, the network, and bubblewrap.

# The tests use the images of the user, which podman keeps in the
# user's home, and build what is not there.
use_podman() {
    export HOME=$real_home
    command -v podman > /dev/null || fail "podman is not installed"
    command -v bwrap > /dev/null || fail "bubblewrap is not installed"
}

# Uses the ports of this repository, with a work directory of the test.
use_repository() {
    use_podman
    export PORTS_DIR=$repository/ports
}

# Runs program $2 of the exported image $1 in the sandbox.
run_in() {
    local image=$1 program=$2
    shift 2
    IMAGE_PROGRAM=$program "$repository/tests/run-image.sh" "$image" "$@"
}

images_st_is_compiled_exported_and_run() {
    use_repository
    local out=$case_dir/out image=$case_dir/out/images/linux-ports/st base=$case_dir/out/images/linux-ports/base
    port all st "$out"

    # st runs in its own root file system, in the sandbox. It exits
    # with 1 after -v, and with 0 when there is no display to speak to.
    must_equal "$("$repository/tests/run-image.sh" "$image" -v 2>&1 || true)" "/usr/bin/st 0.9.3-wireos"
    must_equal "$("$repository/tests/run-image.sh" "$image" < /dev/null 2>&1)" ""
    # Every library it links is in the image, and none is X11's or the
    # compiler's: the C library is all.
    local linked
    linked=$(run_in "$image" /usr/bin/ldd /usr/bin/st)
    must_equal "$(grep -c 'not found' <<< "$linked")" 0
    must_equal "$(grep -c -E 'libX|libxcb|libfontconfig|libfreetype|libasan|libubsan|libprotobuf' <<< "$linked")" 0

    # What a terminal needs: who it is, a home, its terminfo, a shell.
    must_equal "$(run_in "$image" /usr/bin/id -un)" app
    must_equal "$(run_in "$image" /usr/bin/id -u):$(run_in "$image" /usr/bin/id -g)" 1000:1000
    must_equal "$(run_in "$image" /bin/sh -c 'cd ~app && pwd')" /home/app
    must_contain ":/home/app:/bin/bash" "$(grep '^app:' "$image/rootfs/etc/passwd")"
    must_contain "enable-keypad on" "$(cat "$image/rootfs/etc/inputrc")"
    must_contain "st-256color" "$(run_in "$image" /usr/bin/infocmp st-256color)"
    run_in "$image" /bin/bash -c 'test -c /dev/ptmx && test -d /dev/pts'
    # And what the sandbox still keeps from an app.
    must_equal "$(run_in "$image" /usr/bin/env)" "PWD=/"
    must_equal "$(run_in "$image" /bin/sh -c 'wc -l < /proc/net/dev')" 3
    local place
    for place in /x /tmp/x /usr/bin/st /dev/x /dev/shm/x /home/x; do
        ! run_in "$image" /bin/sh -c "echo data 2> /dev/null > $place" || fail "$place was written"
    done
    # But for its home, which is in memory, empty at each start, and
    # has a limit.
    must_equal "$(run_in "$image" /bin/sh -c 'echo data > /home/app/x && cat /home/app/x')" data
    must_equal "$(run_in "$image" /bin/ls -A /home/app)" ""
    ! IMAGE_HOME_BYTES=1048576 run_in "$image" /bin/sh -c 'head -c 2097152 /dev/zero 2> /dev/null > /home/app/x' ||
        fail "the home took more than its limit"
    # The name of the machine is not the sandbox's.
    must_equal "$(run_in "$image" /bin/hostname)" wireos
    ! run_in "$image" /bin/sh -c "test -e '$real_home'" || fail "the home of the user is in the sandbox"

    # No file asks for a privilege, and none is a device.
    must_equal "$(find "$out/images" -perm /6000)" ""
    must_equal "$(find "$out/images" ! -type f ! -type d ! -type l)" ""
    must_contain usr/bin/su "$(cat "$image/setuid")"
    # The files are the user's, and none can be written.
    must_equal "$(find "$out" "$PORTS_WORK_DIR" ! -user "$(id -u)")" ""
    must_equal "$(find "$out/images" -type f -path '*/rootfs/*' -perm /222)" ""
    # Nothing of apt's, and nothing of the machine that built it.
    must_equal "$(find "$image/rootfs/var/lib/apt/lists" "$image/rootfs/var/cache" -mindepth 1)" ""
    [ ! -e "$image/rootfs/etc/resolv.conf" ] || fail "resolv.conf is in the image"

    # The manifest says which binary packages the app runs on.
    must_contain 'program = "/usr/bin/st"' "$(cat "$image/manifest.toml")"
    must_contain "libc6:" "$(cat "$image/packages")"
    must_contain "htop" "$(cat "$image/packages")"
    ! grep -q "htop" "$base/packages" || fail "the base has what the port installs"
    ! grep -q -E '^(libx11|libxft|libfontconfig|libfreetype)' "$image/packages" || fail "X11 is in the runtime image"
    ! grep -q -E '^(gcc|make|nanopb|libnanopb-dev|protobuf-compiler)(:[a-z0-9]+)?	' "$image/packages" ||
        fail "the compiler is in the runtime image"
    # They are the versions of the snapshot, whenever this is run.
    must_equal "$(sha256sum < "$image/packages" | cut -d' ' -f1)" \
        "$(sed -n 's/^packages_sha256 = "\(.*\)"$/\1/p' "$image/manifest.toml")"

    # What the base has is one file on disk, and st is not in bin, where
    # WireOS would take it for a program of the machine's file system.
    must_equal "$(stat -c %i "$image/rootfs/usr/bin/dash")" "$(stat -c %i "$base/rootfs/usr/bin/dash")"
    [ ! -e "$out/bin" ] || fail "something was put in bin"

    # The work directory can be removed.
    port distclean st
    [ ! -e "$PORTS_WORK_DIR/st" ] || fail "the work directory is still there"
}

# The checkout of ViewWire that the port was built with.
viewwire_proto() {
    echo "${VIEWWIRE_DIR:-$repository/../viewwire}/proto"
}

# Runs tests/st/test_terminal.py on the image $1, with the arguments
# that follow. Python and its packages are uv's, which may download
# them: this is an image test.
terminal_tests() {
    local image=$1
    shift
    command -v uv > /dev/null || fail "uv is not installed: the tests of the terminal are in Python"
    HOME=$real_home uv run --quiet --with protobuf --with grpcio-tools \
        "$repository/tests/st/test_terminal.py" --image "$image" --proto "$(viewwire_proto)" "$@"
}

images_st_is_a_terminal() {
    use_repository
    local out=$case_dir/out
    port all st "$out"
    terminal_tests "$out/images/linux-ports/st" --scratch "$case_dir/release" ||
        fail "the tests of the terminal failed: see above"
    # Again with the build that has AddressSanitizer and UBSan, which
    # the recipe leaves in the build directory: a report fails a test.
    terminal_tests "$out/images/linux-ports/st" --scratch "$case_dir/sanitized" \
        --program "$PORTS_WORK_DIR/st/build/asan/src/st" ||
        fail "the tests of the terminal failed with the sanitizers: see above"
}

images_the_recipe_has_no_network_and_cannot_write_the_source() {
    use_podman
    make_upstream
    write_port
    write_image_port
    # The recipe records what it could do, in the image.
    cat > "$PORTS_DIR/demo/scripts/build.sh" << 'END'
#!/bin/bash
set -u
mkdir -p "$2/usr/bin" "$2/probe"
cp "$1/lines.txt" "$2/usr/bin/demo"
chmod 755 "$2/usr/bin/demo"
ls /sys/class/net > "$2/probe/interfaces"
if (exec 3<> /dev/tcp/1.1.1.1/53) 2> /dev/null; then
    echo reached > "$2/probe/network"
fi
if echo litter 2> /dev/null > "$1/litter" || echo litter 2> /dev/null > "$PORT_DIR/litter" ||
    echo litter 2> /dev/null > /usr/litter; then
    echo written > "$2/probe/written"
fi
id -u > "$2/probe/uid"
command -v cc > "$2/probe/cc"
exit 0
END
    port all demo "$case_dir/out"
    local image=$case_dir/out/images/linux-ports/demo
    must_equal "$(cat "$image/rootfs/probe/interfaces")" lo
    [ ! -e "$image/rootfs/probe/network" ] || fail "the recipe reached the network"
    [ ! -e "$image/rootfs/probe/written" ] || fail "the recipe wrote outside its build directory and OUT"
    if [ -e "$source/litter" ] || [ -e "$PORTS_DIR/demo/litter" ]; then
        fail "the recipe left a file"
    fi
    must_contain two "$(run_in "$image" /usr/bin/cat /usr/bin/demo)"
    must_equal "$(find "$case_dir/out" "$PORTS_WORK_DIR" ! -user "$(id -u)")" ""
    # A port that installs no package adds only its own files to the base.
    must_equal "$(find "$image/rootfs" -type f -links 1 | wc -l)" 4
    # The images of the test's port are removed, by their own names: they
    # are the base under two more names, and the base stays.
    local each
    for each in $(podman --log-level=error images --format '{{range .Names}}{{println .}}{{end}}' |
        grep '^localhost/linux-ports/demo:' | sort -u); do
        podman --log-level=error untag "$each" "$each"
    done
}

images_two_builds_export_the_same_tree() {
    use_repository
    port fetch st
    port patch st
    port image st
    port build st "$case_dir/one"
    # Everything again: the packages are downloaded and installed anew.
    port clean st
    port image --force st
    port build st "$case_dir/two"
    local each
    for each in base st; do
        diff "$case_dir/one/images/linux-ports/$each/files" "$case_dir/two/images/linux-ports/$each/files" ||
            fail "the files of $each differ between two builds"
        diff "$case_dir/one/images/linux-ports/$each/packages" "$case_dir/two/images/linux-ports/$each/packages" ||
            fail "the packages of $each differ between two builds"
        diff "$case_dir/one/images/linux-ports/$each/setuid" "$case_dir/two/images/linux-ports/$each/setuid"
        must_equal "$(cd "$case_dir/one/images/linux-ports/$each/rootfs" && find . -printf '%p %m %T@ %l\n' | sort | sha256sum)" \
            "$(cd "$case_dir/two/images/linux-ports/$each/rootfs" && find . -printf '%p %m %T@ %l\n' | sort | sha256sum)"
    done
}
