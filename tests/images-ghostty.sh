# shellcheck shell=bash
# Sourced by tests/run.sh, and run by tests/run.sh --images: the image
# of the port ghostty, with podman, the network, and bubblewrap. The
# helpers are those of images-st.sh. One test, since libghostty-vt
# takes minutes to compile.

images_ghostty_is_compiled_exported_and_run_as_a_terminal() {
    use_repository
    local out=$case_dir/out image=$case_dir/out/images/linux-ports/ghostty base=$case_dir/out/images/linux-ports/base
    port all ghostty "$out"

    # The terminal runs in its own root file system, in the sandbox. It
    # exits with 1 after -v, and with 0 when there is no display.
    must_equal "$("$repository/tests/run-image.sh" "$image" -v 2>&1 || true)" "ghostty-vw (libghostty-vt 1.1.0)"
    must_equal "$("$repository/tests/run-image.sh" "$image" < /dev/null 2>&1)" ""
    # libghostty-vt is linked in, and nothing else but the C library:
    # no Zig, no GTK, no OpenGL, no compiler's runtime.
    local linked
    linked=$(run_in "$image" /usr/bin/ldd /usr/bin/ghostty-vw)
    must_equal "$(grep -c 'not found' <<< "$linked")" 0
    must_equal "$(grep -c -E 'ghostty|libgtk|libGL|libEGL|libX|libstdc|libc\+\+|libasan|libubsan|libprotobuf' <<< "$linked")" 0
    [ ! -e "$image/rootfs/opt/zig" ] || fail "Zig is in the runtime image"
    [ -z "$(find "$image/rootfs" -name 'libghostty-vt*')" ] || fail "the library is in the runtime image"

    # What a terminal needs: who it is, a home, its terminfo, a shell.
    must_equal "$(run_in "$image" /usr/bin/id -un)" app
    must_contain ":/home/app:/bin/bash" "$(grep '^app:' "$image/rootfs/etc/passwd")"
    must_contain "xterm-256color" "$(run_in "$image" /usr/bin/infocmp xterm-256color)"
    must_contain 'program = "/usr/bin/ghostty-vw"' "$(cat "$image/manifest.toml")"
    must_contain "htop" "$(cat "$image/packages")"
    must_contain "fastfetch" "$(cat "$image/packages")"
    must_contain "btop" "$(cat "$image/packages")"
    must_contain "fastfetch" "$(run_in "$image" /usr/bin/fastfetch --version)"
    must_contain "btop" "$(run_in "$image" /usr/bin/btop --version)"
    # Ghostty's themes, as regular files that the user can read, with
    # the license of their collection.
    local themes=$image/rootfs/usr/share/ghostty/themes
    [ "$(find "$themes" -type f | wc -l)" -gt 1000 ] || fail "Ghostty's themes are not in the image"
    must_equal "$(find "$themes" -mindepth 1 ! -type f)" ""
    must_contain "background = #282a36" "$(cat "$themes/Dracula")"
    must_contain "MIT License" "$(cat "$image/rootfs/usr/share/doc/ghostty-themes/LICENSE")"
    [ ! -e "$image/rootfs/opt/ghostty-themes" ] || fail "the build image's copy of the themes is in the runtime image"
    # The declaration of the settings draws the themes the image has, as
    # the recipe checked: every theme it lists, with its colors.
    must_equal "$(cat "$image/settings.json")" "$("$repository/ports/ghostty/scripts/make-settings.sh" "$themes")"
    must_contain '"enumPreviews": [' "$(cat "$image/settings.json")"
    ! grep -q -E '^(gcc|make|nanopb|curl|xz-utils)(:[a-z0-9]+)?	' "$image/packages" ||
        fail "what the terminal is built with is in the runtime image"

    # What the base has is one file on disk.
    must_equal "$(stat -c %i "$image/rootfs/usr/bin/dash")" "$(stat -c %i "$base/rootfs/usr/bin/dash")"
    must_equal "$(find "$out/images" -perm /6000)" ""
    [ ! -e "$out/bin" ] || fail "something was put in bin"

    command -v uv > /dev/null || fail "uv is not installed: the tests of the terminal are in Python"
    local each
    for each in release sanitized; do
        local program=()
        if [ "$each" = sanitized ]; then
            # The build with AddressSanitizer and UBSan, which the
            # recipe leaves in the build directory: a report fails a test.
            program=(--program "$PORTS_WORK_DIR/ghostty/build/asan/wireos/ghostty-vw")
        fi
        HOME=$real_home uv run --quiet --with protobuf --with grpcio-tools \
            "$repository/tests/ghostty/test_terminal.py" --image "$out/images/linux-ports/ghostty" \
            --proto "$(viewwire_proto)" --scratch "$case_dir/$each" "${program[@]}" ||
            fail "the tests of the terminal failed ($each): see above"
    done
}
