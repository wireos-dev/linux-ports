# shellcheck shell=bash
# Sourced by tests/run.sh: clean, distclean, unsaved, and status.

test_distclean_refuses_commits_that_are_not_saved() {
    start_port
    change_source lines.txt two TWO "Capitalize two"
    must_fail port distclean demo
    must_contain "1 commit(s) not saved to patches/"
    [ -d "$source" ] || fail "the source was removed"
    port distclean --force demo
    [ ! -e "$PORTS_WORK_DIR/demo" ] || fail "the work directory is still there"
}

test_distclean_refuses_uncommitted_changes() {
    start_port
    echo scratch > "$source/scratch"
    must_fail port distclean demo
    must_contain "1 file(s) with uncommitted changes"
    rm "$source/scratch"
    sed -i s/two/TWO/ "$source/lines.txt"
    must_fail port distclean demo
    must_contain "1 file(s) with uncommitted changes"
    port distclean demo --force
    [ ! -e "$PORTS_WORK_DIR/demo" ] || fail "the work directory is still there"
}

test_distclean_refuses_commits_on_another_branch() {
    start_port
    git -C "$source" checkout --quiet -b experiment
    change_source lines.txt two TWO "An experiment"
    git -C "$source" checkout --quiet port
    must_fail port distclean demo
    must_contain "1 commit(s) not saved to patches/"
}

test_clean_removes_the_build_only() {
    start_port
    mkdir "$PORTS_WORK_DIR/demo/build"
    echo scratch > "$source/scratch"
    port clean demo
    [ ! -e "$PORTS_WORK_DIR/demo/build" ] || fail "build/ is still there"
    must_equal "$(cat "$source/scratch")" scratch
}

test_unsaved_lists_the_port() {
    start_port
    port unsaved
    must_equal "$(port unsaved)" ""
    change_source lines.txt two TWO "Capitalize two"
    echo scratch > "$source/scratch"
    must_fail port unsaved
    must_equal "$output" "demo: 1 file(s) with uncommitted changes
demo: 1 commit(s) not saved to patches/"
    must_fail port unsaved demo > /dev/null

    # The work stays to be found when the port itself is gone.
    rm -r "$PORTS_DIR/demo"
    must_fail port unsaved
    must_contain "demo: 1 commit(s)"

    rm "$source/scratch"
    git -C "$source" checkout --quiet -B port "$second_commit"
    port unsaved
}

test_unsaved_with_no_work_directory() {
    port unsaved
    must_equal "$(port list)" ""
    must_equal "$(port status)" ""
}

test_status_of_every_state() {
    make_upstream
    write_port
    must_equal "$(port status)" "demo
  upstream: not fetched
  patches:  not applied
  work:     nothing"
    port fetch demo
    must_equal "$(port status demo)" "demo
  upstream: fetched at $second_commit
  patches:  not applied
  work:     nothing unsaved"
    port patch demo
    change_source lines.txt two TWO "Capitalize two"
    echo scratch > "$source/scratch"
    git -C "$source" checkout --quiet --detach
    must_equal "$(port status demo)" "demo
  upstream: fetched at $second_commit
  patches:  applied
  work:     1 file(s) with uncommitted changes
  work:     1 commit(s) not saved to patches/
  work:     HEAD is not on the branch port"
}

test_fetch_of_a_new_commit_keeps_the_source_until_verified() {
    make_upstream
    write_port "$first_commit"
    port fetch demo
    port patch demo
    set_field commit "$second_commit"
    must_fail port fetch demo
    must_contain "but port.toml has"
    must_contain "but port.toml names $second_commit" "$(port status demo)"
    must_equal "$(git -C "$source" rev-parse HEAD)" "$(git -C "$source" rev-parse port)"
}
