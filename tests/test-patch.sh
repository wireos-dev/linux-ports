# shellcheck shell=bash
# Sourced by tests/run.sh: patch and save.

# Starts the port and gives it two patches and one file, saved.
start_port_with_series() {
    start_port
    change_source lines.txt two TWO "Capitalize two"
    change_source hello.sh hello goodbye "Say goodbye"
    mkdir "$source/extra"
    echo "added whole" > "$source/extra/note.txt"
    commit_all "$source" "Add a note" > /dev/null
    port save demo
    port patch demo
}

test_patch_then_save_reproduces_the_patches() {
    start_port_with_series
    must_equal "$(ls "$PORTS_DIR/demo/patches")" "0001-Capitalize-two.patch
0002-Say-goodbye.patch"
    cp -a "$PORTS_DIR/demo" "$case_dir/before"
    port distclean demo
    port fetch demo
    port patch demo
    must_equal "$(cat "$source/extra/note.txt")" "added whole"
    must_contain TWO "$(cat "$source/lines.txt")"
    port save demo
    diff -r "$case_dir/before" "$PORTS_DIR/demo"
}

test_patch_gives_the_same_commits_everywhere() {
    start_port_with_series
    tip=$(git -C "$source" rev-parse port)
    port distclean demo
    port fetch demo
    GIT_COMMITTER_NAME="Somebody Else" GIT_COMMITTER_DATE="2027-07-07T07:07:07+00:00" port patch demo
    must_equal "$(git -C "$source" rev-parse port)" "$tip"
}

test_a_patch_has_nothing_of_the_machine() {
    start_port_with_series
    patch=$(cat "$PORTS_DIR/demo/patches/0001-Capitalize-two.patch")
    must_contain "From 0000000000000000000000000000000000000000 Mon Sep 17 00:00:00 2001" "$patch"
    must_contain "Subject: Capitalize two" "$patch"
    must_contain "From: A Developer <developer@example.org>" "$patch"
    case "$patch" in
        *"$(git --version | cut -d' ' -f3)"*) fail "the patch names the version of git" ;;
    esac
}

test_save_after_a_new_commit_adds_one_patch() {
    start_port_with_series
    cp -a "$PORTS_DIR/demo" "$case_dir/before"
    change_source lines.txt four FOUR "Capitalize four"
    port save demo
    must_equal "$(diff -r "$case_dir/before" "$PORTS_DIR/demo")" \
        "Only in $PORTS_DIR/demo/patches: 0003-Capitalize-four.patch"
}

test_files_are_applied_and_are_not_patches() {
    start_port_with_series
    must_equal "$(git -C "$source" log -1 --format=%s)" "Add the files of the port"
    must_equal "$(git -C "$source" status --porcelain)" ""
    must_equal "$(grep -l note.txt "$PORTS_DIR/demo/patches"/* || true)" ""
}

test_save_puts_what_the_port_adds_in_files() {
    start_port_with_series
    echo "changed in the source" > "$source/extra/note.txt"
    printf '#!/bin/sh\n' > "$source/extra/run.sh"
    chmod +x "$source/extra/run.sh"
    sed -i s/five/FIVE/ "$source/lines.txt"
    commit_all "$source" "Capitalize five, and change the files" > /dev/null
    port save demo
    must_equal "$(cat "$PORTS_DIR/demo/files/extra/note.txt")" "changed in the source"
    [ -x "$PORTS_DIR/demo/files/extra/run.sh" ] || fail "run.sh is not executable"
    must_equal "$(find "$PORTS_DIR/demo/patches" -type f | wc -l)" 3
    must_equal "$(grep -l -e note.txt -e run.sh "$PORTS_DIR/demo/patches"/* || true)" ""
    must_contain "+FIVE" "$(cat "$PORTS_DIR/demo/patches/0003-Capitalize-five-and-change-the-files.patch")"

    # And the port, applied anew, is the tree that was saved.
    tree=$(git -C "$source" rev-parse 'port^{tree}')
    port patch demo
    must_equal "$(git -C "$source" rev-parse 'port^{tree}')" "$tree"
    [ -x "$source/extra/run.sh" ] || fail "run.sh is not executable in the source"
}

test_save_of_a_removed_file_and_a_removed_patch() {
    start_port_with_series
    git -C "$source" rm --quiet extra/note.txt
    commit_all "$source" "Remove the note" > /dev/null
    git -C "$source" revert --no-edit HEAD~2 > /dev/null
    port save demo
    must_equal "$(find "$PORTS_DIR/demo/patches" -type f | wc -l)" 3
    [ ! -e "$PORTS_DIR/demo/files" ] || fail "files/ is still there"
    port patch demo
    must_contain "echo hello" "$(cat "$source/hello.sh")"
}

test_save_refuses_uncommitted_changes_and_merges() {
    start_port_with_series
    echo scratch > "$source/scratch"
    must_fail port save demo
    must_contain "uncommitted changes"
    rm "$source/scratch"

    git -C "$source" checkout --quiet -b side HEAD~1
    change_source lines.txt one ONE "On a side branch"
    git -C "$source" checkout --quiet port
    git -C "$source" merge --quiet --no-ff -m "Merge" side
    must_fail port save demo
    must_contain "merge commit"
}

test_save_needs_the_patches_applied_first() {
    make_upstream
    write_port
    mkdir "$PORTS_DIR/demo/patches"
    echo "kept" > "$PORTS_DIR/demo/patches/0001-kept.patch"
    port fetch demo
    must_fail port save demo
    must_contain "were never applied"
    must_equal "$(cat "$PORTS_DIR/demo/patches/0001-kept.patch")" kept
}

test_patch_refuses_to_drop_work() {
    start_port_with_series
    echo scratch > "$source/scratch"
    must_fail port patch demo
    must_contain "1 file(s) with uncommitted changes"
    rm "$source/scratch"

    change_source lines.txt four FOUR "Capitalize four"
    must_fail port patch demo
    must_contain "1 commit(s) not saved to patches/"

    echo scratch > "$source/scratch"
    port patch --force demo
    [ ! -e "$source/scratch" ] || fail "scratch is still there"
    must_contain four "$(cat "$source/lines.txt")"
    must_contain "nothing unsaved" "$(port status demo)"
}

test_a_patch_that_does_not_apply() {
    start_port_with_series
    sed -i 's/^-echo hello$/-echo something else/' "$PORTS_DIR/demo/patches/0002-Say-goodbye.patch"
    must_fail port patch demo
    must_contain "patches/0002-Say-goodbye.patch does not apply"
    must_contain "with no patch applied"
    must_equal "$(git -C "$source" rev-parse port)" "$second_commit"
    must_equal "$(git -C "$source" status --porcelain)" ""
    status=$(port status demo)
    must_contain "not applied: patches/0002-Say-goodbye.patch does not apply" "$status"
    must_contain "nothing unsaved" "$status"
    must_fail port save demo
    must_contain "were never applied"
}

test_status_tells_a_port_that_changed_since_it_was_applied() {
    start_port_with_series
    must_contain "patches:  applied
" "$(port status demo)"
    echo "another" > "$PORTS_DIR/demo/files/another.txt"
    must_contain "applied, but the port has changed since" "$(port status demo)"
    port patch demo
    must_equal "$(cat "$source/another.txt")" another
}

test_save_refuses_to_drop_what_was_added_to_the_port() {
    start_port_with_series
    echo "another" > "$PORTS_DIR/demo/files/another.txt"
    change_source lines.txt four FOUR "Capitalize four"
    must_fail port save demo
    must_contain "has changed since it was applied"
    must_equal "$(cat "$PORTS_DIR/demo/files/another.txt")" another
    port save --force demo
    [ ! -e "$PORTS_DIR/demo/files/another.txt" ] || fail "another.txt is still there"
    must_equal "$(find "$PORTS_DIR/demo/patches" -type f | wc -l)" 3
}

test_patches_holds_only_patches() {
    start_port
    mkdir "$PORTS_DIR/demo/patches"
    echo "notes" > "$PORTS_DIR/demo/patches/series"
    must_fail port patch demo
    must_contain "patches/series is not a patch"
}

test_files_cannot_leave_the_source() {
    start_port
    files=$PORTS_DIR/demo/files
    mkdir -p "$files" "$case_dir/outside"

    ln -s "$case_dir/outside/secret" "$files/link"
    must_fail port patch demo
    must_contain "files/link is a symbolic link"
    rm "$files/link"

    mkdir -p "$files/.git/hooks"
    echo "#!/bin/sh" > "$files/.git/hooks/pre-commit"
    must_fail port patch demo
    must_contain "is inside a .git"
    rm -r "$files/.git"

    mkdir -p "$files/sub/.GIT"
    echo x > "$files/sub/.GIT/config"
    must_fail port patch demo
    must_contain "is inside a .git"
    rm -r "$files/sub"

    echo "overwritten" > "$files/lines.txt"
    must_fail port patch demo
    must_contain "files/lines.txt is already in the source"
    rm "$files/lines.txt"

    mkdir "$files/link"
    echo x > "$files/link/x"
    must_fail port patch demo
    must_contain "link is not a directory in the source"
    rm -r "$files/link"

    mkfifo "$files/pipe"
    must_fail port patch demo
    must_contain "files/pipe is not a regular file"
    rm "$files/pipe"

    must_equal "$(git -C "$source" status --porcelain)" ""
    must_equal "$(ls -A "$case_dir/outside")" ""
}

test_files_do_not_follow_a_link_of_the_source() {
    make_upstream
    ln -s "$case_dir/outside" "$upstream/out"
    mkdir "$case_dir/outside"
    third=$(commit_all "$upstream" "A link that leads out")
    write_port "$third"
    mkdir -p "$PORTS_DIR/demo/files/out"
    echo x > "$PORTS_DIR/demo/files/out/planted"
    port fetch demo
    must_fail port patch demo
    must_contain "out is not a directory in the source"
    must_equal "$(ls -A "$case_dir/outside")" ""
}

test_a_patch_cannot_write_outside_the_source() {
    start_port
    mkdir "$PORTS_DIR/demo/patches"
    cat > "$PORTS_DIR/demo/patches/0001-escape.patch" << 'END'
From 0000000000000000000000000000000000000000 Mon Sep 17 00:00:00 2001
From: A Developer <developer@example.org>
Date: Fri, 2 Jan 2026 03:04:05 +0000
Subject: Escape

---
diff --git a/../escaped b/../escaped
new file mode 100644
index 0000000000000000000000000000000000000000..5716ca5987cbf97d6bb54920bea6adde242d87e6
--- /dev/null
+++ b/../escaped
@@ -0,0 +1 @@
+bar
END
    must_fail port patch demo
    must_contain "does not apply"
    [ ! -e "$PORTS_WORK_DIR/demo/escaped" ] || fail "the patch wrote outside the source"
}

test_hooks_of_the_source_are_not_run() {
    start_port
    change_source lines.txt two TWO "Capitalize two"
    port save demo
    for hook in applypatch-msg pre-applypatch post-applypatch pre-commit post-checkout; do
        printf '#!/bin/sh\ntouch "%s/ran"\n' "$case_dir" > "$source/.git/hooks/$hook"
        chmod +x "$source/.git/hooks/$hook"
    done
    port patch demo
    port save demo
    [ ! -e "$case_dir/ran" ] || fail "a hook ran"
}

test_distclean_removes_what_is_saved() {
    start_port
    change_source lines.txt two TWO "Capitalize two"
    port save demo
    port distclean demo
    [ ! -e "$PORTS_WORK_DIR/demo" ] || fail "the work directory is still there"
    port distclean demo
}

test_a_renamed_file_is_a_deletion_and_a_file() {
    start_port
    git -C "$source" mv more.txt renamed.txt
    commit_all "$source" "Rename more.txt" > /dev/null
    port save demo
    must_equal "$(cat "$PORTS_DIR/demo/files/renamed.txt")" more
    patch=$(cat "$PORTS_DIR/demo/patches/0001-Rename-more.txt.patch")
    must_contain "deleted file mode 100644" "$patch"
    case "$patch" in
        *renamed.txt*) fail "the patch names the new file" ;;
    esac
    port patch demo
    [ ! -e "$source/more.txt" ] || fail "more.txt is still there"
    must_equal "$(cat "$source/renamed.txt")" more
}
