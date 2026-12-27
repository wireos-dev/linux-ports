# shellcheck shell=bash
# Sourced by tests/run.sh: rebase.

# Starts the port at the second commit with one patch and one file, and
# gives the upstream a third commit that changes line $1 of lines.txt.
start_rebase() {
    start_port
    change_source lines.txt two TWO "Capitalize two"
    echo "added whole" > "$source/note.txt"
    commit_all "$source" "Add a note" > /dev/null
    port save demo
    sed -i "s/$1/$1, upstream/" "$upstream/lines.txt"
    third_commit=$(commit_all "$upstream" "Change $1 upstream")
}

field() {
    sed -n "s/^$1 = \"\(.*\)\"\$/\1/p" "$PORTS_DIR/demo/port.toml"
}

test_rebase_moves_the_port_to_a_new_commit() {
    start_rebase five
    before=$(cat "$PORTS_DIR/demo/patches/0001-Capitalize-two.patch")
    port rebase demo "$third_commit"
    must_equal "$(field commit)" "$third_commit"
    must_equal "$(field sha256)" "$(reference_sha256 "$upstream" "$third_commit")"
    must_equal "$(field license)" MIT
    after=$(cat "$PORTS_DIR/demo/patches/0001-Capitalize-two.patch")
    must_contain " five, upstream" "$after"
    must_contain "From: A Developer <developer@example.org>" "$after"
    [ "$before" != "$after" ] || fail "the patch did not change"
    must_equal "$(cat "$PORTS_DIR/demo/files/note.txt")" "added whole"
    must_equal "$(port status demo)" "demo
  upstream: fetched at $third_commit
  patches:  applied
  work:     nothing unsaved"

    # The port as it is now is reproduced from nothing.
    cp -a "$PORTS_DIR/demo" "$case_dir/before"
    port distclean demo
    port fetch demo
    port patch demo
    must_contain TWO "$(cat "$source/lines.txt")"
    must_contain "five, upstream" "$(cat "$source/lines.txt")"
    port save demo
    diff -r "$case_dir/before" "$PORTS_DIR/demo"
}

test_rebase_stops_on_a_conflict() {
    start_rebase two
    cp -a "$PORTS_DIR/demo" "$case_dir/before"
    must_fail port rebase demo "$third_commit"
    must_contain "do not apply to $third_commit"
    must_contain "git rebase --continue"
    diff -r "$case_dir/before" "$PORTS_DIR/demo"
    must_contain "a git am or git rebase is in progress" "$(port status demo)"
    must_fail port unsaved > /dev/null
    must_fail port rebase demo "$third_commit"
    must_contain "a git rebase is in progress"
    must_fail port save demo
    must_contain "in progress"
}

test_rebase_is_finished_after_the_conflict_is_resolved() {
    start_rebase two
    must_fail port rebase demo "$third_commit" > /dev/null
    echo "resolved" > "$source/lines.txt"
    git -C "$source" add lines.txt
    GIT_EDITOR=true git -C "$source" rebase --continue > /dev/null
    port rebase demo "$third_commit"
    must_equal "$(field commit)" "$third_commit"
    must_equal "$(field sha256)" "$(reference_sha256 "$upstream" "$third_commit")"
    must_contain "+resolved" "$(cat "$PORTS_DIR/demo/patches/0001-Capitalize-two.patch")"
    must_contain "nothing unsaved" "$(port status demo)"
    port distclean demo
    port fetch demo
    port patch demo
    must_equal "$(cat "$source/lines.txt")" resolved
}

test_rebase_starts_again_after_it_was_aborted() {
    start_rebase two
    must_fail port rebase demo "$third_commit" > /dev/null
    git -C "$source" rebase --abort
    must_contain "nothing unsaved" "$(port status demo)"
    must_equal "$(field commit)" "$second_commit"
    must_fail port rebase demo "$third_commit"
    must_contain "do not apply to $third_commit"
    git -C "$source" rebase --abort
    # And back to a commit that the port is based on already.
    port rebase demo "$first_commit"
    must_equal "$(field commit)" "$first_commit"
    [ ! -e "$source/more.txt" ] || fail "more.txt is of the second commit"
}

test_rebase_refuses_work_that_is_not_saved() {
    start_rebase five
    change_source lines.txt four FOUR "Capitalize four"
    must_fail port rebase demo "$third_commit"
    must_contain "1 commit(s) not saved to patches/"
    must_equal "$(field commit)" "$second_commit"
}

test_rebase_onto_a_commit_upstream_does_not_have() {
    start_rebase five
    must_fail port rebase demo 0123456789012345678901234567890123456789
    must_contain "has no commit"
    must_fail port rebase demo "$second_commit"
    must_contain "already"
    must_contain "nothing unsaved" "$(port status demo)"
}
