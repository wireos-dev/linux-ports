# shellcheck shell=bash
# Sourced by tests/run.sh: the scripts that WireOS calls.

test_the_repository_builds_every_port() {
    make_upstream
    write_port
    write_recipe
    "$repository/scripts/build.sh" "$case_dir/out"
    must_contain two "$(cat "$case_dir/out/bin/demo")"
    "$repository/scripts/clean.sh"
    [ ! -e "$PORTS_WORK_DIR/demo/build" ] || fail "build/ is still there"
    [ -d "$source" ] || fail "the source was removed"
}

test_the_repository_builds_nothing_without_ports() {
    must_contain "Built no port" "$("$repository/scripts/build.sh" "$case_dir/out")"
    [ -d "$case_dir/out" ] || fail "no directory"
    "$repository/scripts/clean.sh"
}

test_set_version_writes_the_version() {
    mkdir "$case_dir/copy"
    cp -a "$repository/scripts" "$case_dir/copy/scripts"
    "$case_dir/copy/scripts/set-version.sh" 1.2.3
    must_equal "$(cat "$case_dir/copy/VERSION")" 1.2.3
    must_fail "$case_dir/copy/scripts/set-version.sh" "1.2.3; rm -rf /"
    must_fail "$case_dir/copy/scripts/set-version.sh"
    must_equal "$(cat "$case_dir/copy/VERSION")" 1.2.3
}

test_the_version_is_one_line() {
    must_equal "$(wc -l < "$repository/VERSION")" 1
}
