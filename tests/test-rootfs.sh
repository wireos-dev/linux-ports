# shellcheck shell=bash
# Sourced by tests/run.sh: scripts/rootfs.sh, which makes a root file
# system of an image's archive. The archives are made here, of files
# written here: nothing needs podman.

rootfs() {
    "$repository/scripts/rootfs.sh" "$@"
}

# Makes the archive $case_dir/image.tar of a small tree, as an image's
# is: with a setuid program, a directory that cannot be written, what
# apt and the build machine leave, and a symbolic link.
make_archive() {
    local tree=$case_dir/tree
    mkdir -p "$tree/usr/bin" "$tree/etc" "$tree/var/lib/apt/lists/partial" "$tree/var/cache/apt" \
        "$tree/var/log" "$tree/tmp" "$tree/home/app" "$tree/root"
    printf '#!/bin/sh\necho hello\n' > "$tree/usr/bin/hello"
    cp "$tree/usr/bin/hello" "$tree/usr/bin/su"
    chmod 755 "$tree/usr/bin/hello"
    chmod 4755 "$tree/usr/bin/su"
    ln -s usr/bin "$tree/bin"
    echo "app:x:1000:1000:WireOS app:/home/app:/bin/sh" > "$tree/etc/passwd"
    echo builder > "$tree/etc/hostname"
    echo "nameserver 192.0.2.1" > "$tree/etc/resolv.conf"
    echo index > "$tree/var/lib/apt/lists/index"
    echo cache > "$tree/var/cache/apt/pkgcache.bin"
    echo log > "$tree/var/log/dpkg.log"
    chmod 1777 "$tree/tmp"
    chmod 2775 "$tree/home/app"
    chmod 500 "$tree/root"
    tar --create --file "$case_dir/image.tar" --directory "$tree" .
    chmod 700 "$tree/root"
}

test_rootfs_is_extracted_and_finished() {
    make_archive
    (umask 077 && rootfs extract "$case_dir/image.tar" "$case_dir/image")
    rootfs finish "$case_dir/image" 86400
    local root=$case_dir/image/rootfs

    # No bit that asks for a privilege is left, and what had one is listed.
    must_equal "$(find "$root" -perm /6000)" ""
    must_equal "$(cat "$case_dir/image/setuid")" "home/app
usr/bin/su"
    # The permissions are the archive's, not the umask's; no file can be
    # written, and every directory can, so that the tree can be removed.
    must_equal "$(stat -c %a "$root/usr/bin/hello")" 555
    must_equal "$(stat -c %a "$root/usr/bin/su")" 555
    must_equal "$(stat -c %a "$root/etc/passwd")" 444
    must_equal "$(stat -c %a "$root/root")" 700
    must_equal "$(stat -c %a "$root/tmp")" 1777
    # What apt, the logs, and the build machine left is gone.
    must_equal "$(find "$root/var/lib/apt/lists" "$root/var/cache" "$root/var/log" -mindepth 1)" ""
    if [ -e "$root/etc/hostname" ] || [ -e "$root/etc/resolv.conf" ]; then
        fail "the build machine's files are left"
    fi
    # Every time is the one given.
    must_equal "$(find "$root" ! -newermt @86399 -o -newermt @86400)" ""
    must_equal "$(stat -c %Y "$root/bin")" 86400

    local hash
    hash=$(sha256sum < "$root/usr/bin/hello" | cut -d' ' -f1)
    must_contain "f	555	$hash	usr/bin/hello" "$(cat "$case_dir/image/files")"
    must_contain "l	777	usr/bin	bin" "$(cat "$case_dir/image/files")"
    must_contain "d	1777	-	tmp" "$(cat "$case_dir/image/files")"
    must_equal "$(cut -f4 "$case_dir/image/files")" "$(cut -f4 "$case_dir/image/files" | sort)"
    rm -rf "$case_dir/image"
    [ ! -e "$case_dir/image" ] || fail "the tree could not be removed"
}

test_rootfs_is_the_same_twice() {
    make_archive
    rootfs extract "$case_dir/image.tar" "$case_dir/one"
    rootfs finish "$case_dir/one" 86400
    (umask 027 && rootfs extract "$case_dir/image.tar" "$case_dir/two")
    rootfs finish "$case_dir/two" 86400
    must_equal "$(cat "$case_dir/one/files")" "$(cat "$case_dir/two/files")"
    must_equal "$(cd "$case_dir/one/rootfs" && find . -printf '%p %m %T@ %l\n' | sort)" \
        "$(cd "$case_dir/two/rootfs" && find . -printf '%p %m %T@ %l\n' | sort)"
}

test_rootfs_refuses_what_is_not_a_file() {
    mkdir -p "$case_dir/tree"
    mkfifo "$case_dir/tree/pipe"
    tar --create --file "$case_dir/image.tar" --directory "$case_dir/tree" .
    rootfs extract "$case_dir/image.tar" "$case_dir/image"
    must_fail rootfs finish "$case_dir/image" 0
    must_contain "is not a file, a directory, or a symbolic link"
    must_fail rootfs extract "$case_dir/image.tar" "$case_dir/image"
    must_contain "exists already"
}

test_rootfs_refuses_a_name_that_breaks_the_list() {
    mkdir -p "$case_dir/tree"
    : > "$case_dir/tree/a"$'\n'"f	555	0	su"
    tar --create --file "$case_dir/image.tar" --directory "$case_dir/tree" .
    rootfs extract "$case_dir/image.tar" "$case_dir/image"
    must_fail rootfs finish "$case_dir/image" 0
    must_contain "has a tab, a newline, or a backslash"
    must_fail rootfs finish "$case_dir/image" tomorrow
    must_contain "is not a time"
}

test_rootfs_removes_nothing_through_a_symbolic_link() {
    mkdir -p "$case_dir/tree/etc" "$case_dir/precious/cache"
    echo keep > "$case_dir/precious/cache/file"
    echo keep > "$case_dir/precious/hostname"
    ln -s "$case_dir/precious" "$case_dir/tree/var"
    rm -r "$case_dir/tree/etc"
    ln -s "$case_dir/precious" "$case_dir/tree/etc"
    tar --create --file "$case_dir/image.tar" --directory "$case_dir/tree" .
    # What the file's mode is depends on the umask; it must not change.
    local mode
    mode=$(stat -c %a "$case_dir/precious/hostname")
    rootfs extract "$case_dir/image.tar" "$case_dir/image"
    rootfs finish "$case_dir/image" 0
    must_equal "$(cat "$case_dir/precious/cache/file" "$case_dir/precious/hostname")" "keep
keep"
    must_equal "$(stat -c %a "$case_dir/precious/hostname")" "$mode"
}

test_rootfs_links_what_two_images_share() {
    make_archive
    rootfs extract "$case_dir/image.tar" "$case_dir/base"
    rootfs finish "$case_dir/base" 86400
    # A second image: the first, with one file changed, one with other
    # permissions, and one added.
    echo "other:x:1001:1001::/:/bin/sh" >> "$case_dir/tree/etc/passwd"
    chmod 700 "$case_dir/tree/usr/bin/hello"
    echo new > "$case_dir/tree/usr/bin/new"
    tar --create --file "$case_dir/image.tar" --directory "$case_dir/tree" .
    rootfs extract "$case_dir/image.tar" "$case_dir/port"
    rootfs finish "$case_dir/port" 86400
    local before
    before=$(cat "$case_dir/port/files")

    must_contain "1 file(s) shared" "$(rootfs link "$case_dir/base" "$case_dir/port")"
    same() {
        [ "$(stat -c %i "$case_dir/base/rootfs/$1")" = "$(stat -c %i "$case_dir/port/rootfs/$1")" ]
    }
    same usr/bin/su || fail "su is not shared"
    ! same usr/bin/hello || fail "hello is shared, with other permissions"
    ! same etc/passwd || fail "passwd is shared, with other content"
    must_equal "$(stat -c %h "$case_dir/port/rootfs/usr/bin/new")" 1
    # The tree is what it was.
    must_equal "$(find "$case_dir/port/rootfs" ! -newermt @86399 -o -newermt @86400)" ""
    rm "$case_dir/port/files"
    rootfs finish "$case_dir/port" 86400
    must_equal "$(cat "$case_dir/port/files")" "$before"
}

test_packages_are_validated_and_ordered() {
    must_equal "$(printf 'zlib1g:amd64\t1:1.3.dfsg+really1.3.1-1+b1\tamd64\nbase-files\t13.8+deb13u2\tamd64\n' | rootfs packages)" \
        "base-files	13.8+deb13u2	amd64
zlib1g:amd64	1:1.3.dfsg+really1.3.1-1+b1	amd64"
    must_fail rootfs packages < /dev/null
    must_contain "no package is installed"
    must_fail rootfs packages <<< 'name = "st"'
    must_contain "does not name a package"
    must_fail rootfs packages <<< $'libc6\t2.41-12\tamd64\textra'
    must_fail rootfs frobnicate
}
