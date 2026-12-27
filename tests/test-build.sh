# shellcheck shell=bash
# Sourced by tests/run.sh: new, build, all, and check.

# Gives the port a recipe that installs lines.txt as the program "demo".
write_recipe() {
    mkdir -p "$PORTS_DIR/demo/scripts"
    cat > "$PORTS_DIR/demo/scripts/build.sh" << 'END'
#!/bin/sh
set -eu
[ "$PWD" = "$PORT_BUILD_DIR" ]
[ -f "$PORT_DIR/port.toml" ]
echo "$PORT_NAME built" > built
mkdir -p "$2/bin"
cp "$1/lines.txt" "$2/bin/demo"
END
    chmod +x "$PORTS_DIR/demo/scripts/build.sh"
}

test_new_writes_a_port() {
    make_upstream
    port new demo "$upstream" "$second_commit"
    must_contain "sha256 = \"$(reference_sha256 "$upstream" "$second_commit")\"" "$(cat "$PORTS_DIR/demo/port.toml")"
    [ -f "$PORTS_DIR/demo/README.md" ] || fail "no README.md"
    port check
    must_contain "already fetched" "$(port fetch demo)"
    must_fail port new demo "$upstream" "$second_commit"
    must_contain "exists already"
}

test_new_of_a_commit_upstream_does_not_have_writes_nothing() {
    make_upstream
    must_fail port new demo "$upstream" 0123456789012345678901234567890123456789
    [ ! -e "$PORTS_DIR/demo" ] || fail "the port was written"
    must_equal "$(ls -A "$PORTS_WORK_DIR/demo")" ""
}

test_build_runs_the_recipe() {
    start_port
    write_recipe
    port build demo "$case_dir/out"
    must_contain two "$(cat "$case_dir/out/bin/demo")"
    must_equal "$(cat "$PORTS_WORK_DIR/demo/build/built")" "demo built"
    must_contain "nothing unsaved" "$(port status demo)"
}

test_build_needs_the_patches_applied() {
    make_upstream
    write_port
    write_recipe
    must_fail port build demo "$case_dir/out"
    must_contain "is not fetched"
    port fetch demo
    must_fail port build demo "$case_dir/out"
    must_contain "are not applied"
}

test_build_fails_when_the_recipe_does() {
    start_port
    write_recipe
    echo "exit 3" >> "$PORTS_DIR/demo/scripts/build.sh"
    must_fail port build demo "$case_dir/out"
    must_contain "the build of demo failed"
}

test_build_fails_when_the_recipe_changes_the_source() {
    start_port
    write_recipe
    # shellcheck disable=SC2016 # The recipe expands it.
    echo 'echo litter > "$1/litter"' >> "$PORTS_DIR/demo/scripts/build.sh"
    must_fail port build demo "$case_dir/out"
    must_contain "changed its source"
}

test_a_port_without_a_recipe_builds_nothing() {
    start_port
    must_contain "nothing to build" "$(port build demo "$case_dir/out")"
}

test_all_fetches_patches_and_builds() {
    make_upstream
    write_port
    write_recipe
    port all demo "$case_dir/out"
    must_contain two "$(cat "$case_dir/out/bin/demo")"

    # Work that is not saved is built as it is.
    sed -i s/two/TWO/ "$source/lines.txt"
    port all demo "$case_dir/out" 2> "$case_dir/note"
    must_contain "with work that is not saved" "$(cat "$case_dir/note")"
    must_contain TWO "$(cat "$case_dir/out/bin/demo")"

    # But not when the port has changed too: one of the two would be lost.
    mkdir "$PORTS_DIR/demo/files"
    echo x > "$PORTS_DIR/demo/files/x"
    must_fail port all demo "$case_dir/out"
    must_contain "has changed since it was applied"

    # A port that changed is applied anew when nothing is in the way.
    git -C "$source" checkout --quiet lines.txt
    port all demo "$case_dir/out"
    must_equal "$(cat "$source/x")" x
}

test_check_finds_a_port_that_is_not_well_formed() {
    make_upstream
    write_port
    port check
    rm "$PORTS_DIR/demo/README.md"
    must_fail port check
    must_contain "has no README.md"
    echo "# demo" > "$PORTS_DIR/demo/README.md"
    mkdir "$PORTS_DIR/demo/files"
    ln -s /etc/passwd "$PORTS_DIR/demo/files/passwd"
    must_fail port check demo
    must_contain "symbolic link"
}

test_a_recipe_is_given_the_shared_library_and_the_proto_files() {
    start_port
    write_recipe
    # shellcheck disable=SC2016 # The recipe expands it.
    echo 'echo "${PORTS_LIB_DIR:-none} ${VIEWWIRE_PROTO_DIR:-none}" > "$2/bin/given"' >> "$PORTS_DIR/demo/scripts/build.sh"
    # Neither is there.
    port build demo "$case_dir/out"
    must_equal "$(cat "$case_dir/out/bin/given")" "none none"
    # lib/ of the ports' directory, and viewwire/ beside it.
    mkdir -p "$PORTS_DIR/../lib" "$case_dir/viewwire/proto" "$case_dir/other/proto"
    port build demo "$case_dir/out"
    must_equal "$(cat "$case_dir/out/bin/given")" "$case_dir/repository/lib $case_dir/viewwire/proto"
    # VIEWWIRE_DIR names another checkout.
    VIEWWIRE_DIR=$case_dir/other port build demo "$case_dir/out"
    must_equal "$(cat "$case_dir/out/bin/given")" "$case_dir/repository/lib $case_dir/other/proto"
    # A directory is not a port for being beside them.
    must_equal "$(port list)" demo
}
