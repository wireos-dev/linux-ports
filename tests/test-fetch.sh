# shellcheck shell=bash
# Sourced by tests/run.sh: fetch, the SHA-256, and port.toml.

test_fetch_checks_out_the_commit() {
    make_upstream
    write_port
    port fetch demo
    must_equal "$(git -C "$source" rev-parse HEAD)" "$second_commit"
    must_equal "$(cat "$source/more.txt")" more
}

test_fetch_of_a_commit_that_is_no_branch_tip() {
    make_upstream
    write_port "$first_commit"
    port fetch demo
    must_equal "$(git -C "$source" rev-parse HEAD)" "$first_commit"
    [ ! -e "$source/more.txt" ] || fail "more.txt is of the second commit"
}

test_fetch_where_the_server_gives_no_commit_by_its_hash() {
    make_upstream
    write_port "$first_commit"
    # With version 0 of the protocol a server gives only the tips of its
    # refs by hash, as some servers do with every version.
    GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=protocol.version GIT_CONFIG_VALUE_0=0 port fetch demo
    must_equal "$(git -C "$source" rev-parse HEAD)" "$first_commit"
    must_equal "$(git -C "$source" rev-parse refs/ports/remote/heads/main)" "$second_commit"
    port patch demo
    must_contain "nothing unsaved" "$(port status demo)"
}

test_fetch_is_done_once() {
    make_upstream
    write_port
    port fetch demo
    rm -rf "$upstream"
    must_contain "already fetched" "$(port fetch demo)"
}

test_fetch_rejects_a_wrong_sha256_and_leaves_nothing() {
    make_upstream
    write_port
    set_field sha256 "$(printf '%064d' 0)"
    must_fail port fetch demo
    must_contain "but port.toml has"
    must_equal "$(ls -A "$PORTS_WORK_DIR/demo")" ""
}

test_fetch_rejects_a_commit_upstream_does_not_have() {
    make_upstream
    write_port
    set_field commit 0123456789012345678901234567890123456789
    must_fail port fetch demo
    must_contain "has no commit 0123456789012345678901234567890123456789"
    must_equal "$(ls -A "$PORTS_WORK_DIR/demo")" ""
}

test_sha256_is_that_of_the_manifest() {
    make_upstream
    printf 'x' > "$upstream/a name with spaces"
    printf 'y' > "$upstream/a
newline"
    commit_all "$upstream" "Odd names" > /dev/null
    git -C "$upstream" update-index --add --cacheinfo "160000,$first_commit,module"
    git -C "$upstream" commit --quiet -m "A submodule"
    third=$(git -C "$upstream" rev-parse HEAD)
    write_port "$third"
    port fetch demo
    must_equal "$(port sha256 demo)" "$(reference_sha256 "$upstream" "$third")"
    must_contain "160000 commit $first_commit" "$(git -C "$source" ls-tree "$third")"
    must_equal "$(port sha256 demo "$third")" "$(reference_sha256 "$upstream" "$third")"
}

test_sha256_does_not_depend_on_history() {
    make_upstream
    write_port
    port fetch demo
    git init --quiet "$case_dir/other"
    cp -a "$upstream"/. "$case_dir/copy"
    rm -rf "$case_dir/copy/.git"
    cp -a "$case_dir/copy"/. "$case_dir/other"
    other=$(commit_all "$case_dir/other" "The same tree, another history")
    must_equal "$(reference_sha256 "$case_dir/other" "$other")" "$(port sha256 demo)"
}

test_port_toml_is_validated() {
    make_upstream
    write_port
    echo 'depends = "x"' >> "$PORTS_DIR/demo/port.toml"
    must_fail port fetch demo
    must_contain "unknown key 'depends'"

    write_port
    echo "summary = 'single quotes'" >> "$PORTS_DIR/demo/port.toml"
    must_fail port fetch demo
    must_contain 'expected a line of the form key = "value"'

    write_port
    echo 'license = "MIT"' >> "$PORTS_DIR/demo/port.toml"
    must_fail port fetch demo
    must_contain "'license' is given twice"

    write_port
    set_field commit abc123
    must_fail port fetch demo
    must_contain "not a full commit hash"

    write_port
    set_field name other
    must_fail port fetch demo
    must_contain "name is 'other'"

    write_port
    sed -i '/^license/d' "$PORTS_DIR/demo/port.toml"
    must_fail port fetch demo
    must_contain "'license' is missing"
}

test_upstream_must_run_nothing() {
    make_upstream
    write_port
    for url in "ext::sh -c 'touch $case_dir/ran'" "--upload-pack=touch $case_dir/ran" "relative/path" "http://example.org/x"; do
        set_field upstream "$url"
        must_fail port fetch demo
        must_contain "is not an https, git, ssh, or file URL"
    done
    [ ! -e "$case_dir/ran" ] || fail "the upstream ran a command"
}

test_names_cannot_leave_the_directory() {
    make_upstream
    write_port
    for name in ../demo demo/../demo /demo .demo Demo "de mo" -demo "" scripts; do
        for subcommand in fetch patch save status distclean clean; do
            must_fail port "$subcommand" "$name" > /dev/null
        done
        must_fail port new "$name" "$upstream" "$second_commit" > /dev/null
    done
    must_fail port fetch ../demo
    must_contain "invalid port name"
}

test_a_work_directory_that_is_a_link_is_refused() {
    make_upstream
    write_port
    mkdir -p "$PORTS_WORK_DIR" "$case_dir/elsewhere"
    ln -s "$case_dir/elsewhere" "$PORTS_WORK_DIR/demo"
    must_fail port fetch demo
    must_contain "symbolic link"
    must_fail port distclean --force demo
    must_equal "$(ls -A "$case_dir/elsewhere")" ""
}
