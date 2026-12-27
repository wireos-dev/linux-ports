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
    must_equal "$(port_states)" ""
}

test_status_names_the_work_directory() {
    must_equal "$(port status)" "work directory: $PORTS_WORK_DIR"
    # A relative one is made absolute, from where the script is run.
    must_equal "$(PORTS_WORK_DIR=elsewhere port status)" "work directory: $case_dir/elsewhere"
}

# Copies the scripts to $1, a checkout of this repository that is not
# told where its work directory is, and prints the one it chooses.
chosen_work_directory() {
    mkdir -p "$1/ports"
    cp -a "$repository/scripts" "$1/scripts"
    env -u PORTS_DIR -u PORTS_WORK_DIR "$1/scripts/port.sh" status | sed -n 's/^work directory: //p'
}

test_the_work_directory_is_in_the_repository_when_it_stands_alone() {
    must_equal "$(chosen_work_directory "$case_dir/alone/linux-ports")" "$case_dir/alone/linux-ports/work"
    # A tree that only looks a little like WireOS is not one.
    mkdir -p "$case_dir/half/scripts"
    touch "$case_dir/half/world.lock"
    must_equal "$(chosen_work_directory "$case_dir/half/world/linux-ports")" \
        "$case_dir/half/world/linux-ports/work"
}

test_the_work_directory_is_under_out_of_the_wireos_tree_it_is_checked_out_in() {
    local tree=$case_dir/wireos checkout
    checkout=$tree/world/linux-ports
    mkdir -p "$tree/scripts"
    touch "$tree/world.lock" "$tree/scripts/make-world.sh"
    must_equal "$(chosen_work_directory "$checkout")" "$tree/out/linux-ports"
    # From any directory, and by a relative path.
    must_equal "$(cd "$checkout/scripts" && env -u PORTS_DIR -u PORTS_WORK_DIR ./port.sh status)" \
        "work directory: $tree/out/linux-ports"
    # Nothing is made by asking, and no work/ appears in the checkout.
    [ ! -e "$tree/out" ] && [ ! -e "$checkout/work" ] || fail "a directory was made"
    # The variable still decides, and so does another directory of ports.
    must_equal "$(env -u PORTS_DIR PORTS_WORK_DIR="$case_dir/set" "$checkout/scripts/port.sh" status)" \
        "work directory: $case_dir/set"
    must_equal "$(env -u PORTS_WORK_DIR "$checkout/scripts/port.sh" status)" \
        "work directory: $case_dir/repository/work"
}

test_status_of_every_state() {
    make_upstream
    write_port
    must_equal "$(port_states)" "demo
  upstream: not fetched
  patches:  not applied
  work:     nothing"
    port fetch demo
    must_equal "$(port_states demo)" "demo
  upstream: fetched at $second_commit
  patches:  not applied
  work:     nothing unsaved"
    port patch demo
    change_source lines.txt two TWO "Capitalize two"
    echo scratch > "$source/scratch"
    git -C "$source" checkout --quiet --detach
    must_equal "$(port_states demo)" "demo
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
