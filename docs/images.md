# Container images

**Measured:** 2026-12-27, on Debian 13 (amd64), Linux 6.12, podman
5.4.2, bubblewrap 0.12.0.

A port is built and run in a container image of its own, which holds
the libraries it depends on. The base of that image is Debian's binary
packages. It is the one exception to building everything from source
([WireOS's principle 3](https://github.com/wireos-dev/wireos/blob/main/docs/philosophy.md)):
the image is what an app uses, not part of WireOS, so it has to be
pinned, and what is in it has to be inspectable.

podman builds the images and compiles in them. It is a build tool only:
when the system runs there is no container runtime. The runtime image
is exported to a directory, and the launcher service of WireOS starts
the app with bubblewrap, as it starts every app, with that directory as
`/` ([the contract](#the-contract-with-the-launcher-service)).

## The images

| Image | Recipe | Contents |
|---|---|---|
| base | `base/Containerfile`, `base/base.toml` | `debian:trixie-slim` at a digest; apt reading `snapshot.debian.org` at one time; the user `app` |
| build | stage `build` of `ports/NAME/Containerfile` | The base, and what the port is compiled with: compilers and `-dev` packages |
| runtime | stage `runtime` of `ports/NAME/Containerfile` | The base, and what the port runs with: shared libraries |

Both stages of a port are `FROM ${BASE}`. podman stores a layer once,
so every image of every port shares the layers of the base, and a port
adds only its own packages.

`base/base.toml` is the one place that pins Debian:

- `debian` is the image, by the digest of its manifest list, which
  covers every architecture.
- `snapshot` is a time, `YYYYMMDDTHHMMSSZ`. The base replaces apt's
  sources with `snapshot.debian.org/archive/debian/SNAPSHOT` and
  `archive/debian-security/SNAPSHOT`, for `trixie`, `trixie-updates`,
  and `trixie-security`, and runs `apt-get update` once. The package
  lists stay in the base image, so a port's `apt-get install` reads no
  index again and gets the versions of that time, whenever it is run.

The official image names the snapshot it was made from in its
`/etc/apt/sources.list.d/debian.sources`. `base.toml` uses the same
time, so `apt-get dist-upgrade` in the base upgrades nothing. Move the
two together.

The archive is read over HTTP, with `Check-Valid-Until: no`. The image
has no CA certificates, and installing them would need the archive
first. apt verifies the signature of the archive's index with the keys
in the image, and every package by its hash in the index; the date
check is off because an index of the past has expired by design.

An image is named for the content of its recipe:
`localhost/linux-ports/base:HASH`, where the hash is of `base.toml` and
the `Containerfile`, and `localhost/linux-ports/NAME:build-HASH` and
`:runtime-HASH`, where it is of the port's `Containerfile` and the ID
of the base image. A recipe that changed is another image, and so is a
port's on a base that was built anew. `scripts/port.sh image NAME`
builds what is not there and removes the port's images of other
recipes; `image --force` builds all three without the cache.

## What uses the network

| Step | Network |
|---|---|
| `fetch`, `new`, `rebase` | The upstream's git repository |
| `image` | The registry, for Debian's image, once; `snapshot.debian.org`, for packages; and what a port's build stage downloads, pinned by SHA-256: ghostty's Zig, its Zig packages, and its themes |
| `build`: the recipe, in the build image | None: `podman run --network=none` |
| `build`: the export | None: every container is created with `--network=none` |
| Starting the app | None: the sandbox has no network |

**A download in an image's build** is allowed for what Debian does not
have at the version a port needs, on three conditions, which are a rule
of this repository:

1. **It is one file**, an archive or a binary, named by a URL in the
   `Containerfile`: not a repository, a script that fetches, or a
   package manager's fetch, which would bring files no hash names.
2. **It is pinned by its SHA-256** in the `Containerfile`, beside its
   URL, and **verified before it is unpacked**: `sha256sum --check`
   runs on the file as it was downloaded, and the build stops if it
   fails. Where upstream signs its releases, the signature is verified
   by hand when the hash is written down, and the `Containerfile` says
   so.
3. **Nothing of upstream runs while the network is on.** The download
   is unpacked as data, with `--no-same-owner`, and the port's source
   is not in the image: a build file of upstream, such as Zig's
   `build.zig`, is read only by the recipe, under `--network=none`.

Moving to another version is a new URL and a new hash, written by hand
in the same commit. ghostty's
[README](../ports/ghostty/README.md#what-is-downloaded) lists what it
downloads, and from where.

The recipe runs with the source and the port's directory mounted
read-only, the build directory and the install directory writable, the
image's own file system read-only, and no capability. It is root in the
container, which in rootless podman is the user who runs the build, so
what it writes in the work directory is that user's and `distclean` can
remove it. `--userns=keep-id` would give the same ownership, and was
not chosen because it makes podman copy the image's layers to change
their owner.

The machine needs no compiler and no header.

## The exported directory

`scripts/port.sh build NAME OUT` writes:

| Path | Contents |
|---|---|
| `OUT/images/linux-ports/base/` | The base image, exported once. The ports' files are linked to it |
| `OUT/images/linux-ports/NAME/rootfs/` | The root file system of the app: the runtime image, with what the recipe installed |
| `OUT/images/linux-ports/NAME/manifest.toml` | What the launcher service needs, and where the files came from |
| `OUT/images/linux-ports/NAME/packages` | Every Debian package in the image: `NAME TAB VERSION TAB ARCHITECTURE`, in order |
| `OUT/images/linux-ports/NAME/files` | Every directory, symbolic link, and file: `TYPE TAB MODE TAB WHAT TAB PATH`, where `WHAT` is a file's SHA-256 or a link's target |
| `OUT/images/linux-ports/NAME/setuid` | The paths that had the setuid or setgid bit, which was taken away |
| `OUT/images/linux-ports/NAME/settings.json` | The port's declaration of its settings, `ports/NAME/settings.json` as it is, if the port has one. WireOS reads and checks it, and nothing in the sandbox sees it |

Nothing is put in `OUT/bin`. WireOS starts a program of `out/bin` on
the machine's own `/usr`, which is not where a port runs.

`manifest.toml` is `key = "value"` lines, like `port.toml`:

```toml
name = "st"
program = "/usr/bin/st"
commit = "fdaadd5b1e1bc900769b3c38031c0a658e5cd4da"
source_sha256 = "9cf218deffe0e8ee9027c7b1a9a6d91f6d8ee6fe24171733590e98909dcf007f"
inputs_sha256 = "…"
uid = "1000"
gid = "1000"
home = "/home/app"
image = "e56153f5e37f834c17275ae91b06418def5486b97a33243b528df92a73753b87"
base = "d3e4e46b27e95454b3249b980e56842db9dd65fa1a2672001399b8528fcc22ca"
debian = "docker.io/library/debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979"
snapshot = "20261218T000000Z"
files_sha256 = "…"
packages_sha256 = "…"
```

`program` is from `port.toml`. `inputs_sha256` is the digest of what
the image was built from, by which a later build sees that it is up
to date ([README](../README.md#what-is-up-to-date)). `uid`, `gid`, and `home` are read from
the passwd entry of `app` in the image. `image` and `base` are the IDs
of the runtime image and the base image in podman's storage.
`files_sha256` and `packages_sha256` are the SHA-256 of the two lists:
two exports hold the same files exactly when the first is the same.

### How it is exported

1. A container of the runtime image copies the port's `install/` onto
   its own `/`, with no network, and is exported with `podman export`.
   The copy is done in the container so that a symbolic link of the
   image leads into the image, never into the machine.
2. `scripts/rootfs.sh extract` unpacks the archive as the user, with the
   permissions it records, whatever the umask. Owners, extended
   attributes, and file capabilities are not unpacked. A device node
   cannot be made by a user, so an image with one fails.
3. `scripts/rootfs.sh finish` refuses anything that is not a file, a
   directory, or a symbolic link; takes the setuid and setgid bits
   away and lists what had them; empties `/var/lib/apt/lists`,
   `/var/cache`, `/var/log`, `/run`, `/tmp`, and `/var/tmp`; removes
   `/etc/hostname`, `/etc/hosts`, `/etc/resolv.conf`, and `/etc/mtab`,
   which hold the host name and the name servers of the machine that
   built the image; makes every file read-only; and sets every time to
   the snapshot's.
4. `scripts/rootfs.sh link` makes each file that the base has, at the
   same path with the same content and permissions, a hard link to the
   base's.

In Debian's image the setuid programs are `su`, `mount`, `umount`,
`passwd`, `chsh`, `chfn`, `newgrp`, and `gpasswd`, and `chage`,
`expiry`, and `unix_chkpwd` are setgid. The sandbox sets
`no_new_privs` and maps one user, so the bits could give nothing; they
are removed so that nothing appears to rely on them.

The directories stay writable by the user, so that `rm -rf` removes the
tree. The files do not: a file with several hard links that is changed
through one is changed in every image.

## Sharing

Three ways to keep the base's files once were measured with `st` when
it was still an X11 program, whose runtime image added 15 packages to
the base's 78:

| | On disk for `st` | On disk, base and `st` | At start |
|---|---|---|---|
| A copy of the whole image | 96.3 MiB | 178.5 MiB | `--ro-bind ROOTFS /` |
| Hard links to the base | 12.3 MiB | 94.4 MiB | `--ro-bind ROOTFS /` |
| An overlay: the base, and a directory of what `st` adds | 10.7 MiB | 92.8 MiB | `--overlay-src BASE --overlay-src UPPER --ro-overlay /` |

Of the 3,034 files of `st`'s image, 2,665 are the base's and 369 its
own. The 1.6 MiB between hard links and the overlay is the 501
directories, which every image has for itself.

**Hard links were chosen.** They cost 2% more disk than an overlay and
keep the start as simple as it can be: one read-only bind mount of one
directory that is a whole root file system, which can be read, listed,
and compared with ordinary tools.

**What the page cache shares.** The page cache holds the pages of a
file by its inode. With hard links, `libc.so.6` of the base and of
every port is one inode: its pages are in memory once, and are mapped
by every app of every image. With an overlay it is the same: overlayfs
reads a file of a lower directory through that directory's inode. With
copies each image has an inode of its own, and each library is in
memory once per image; this is the cost
[WireOS's design decision 7](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md#7-containers-are-the-preferred-isolation)
accepted, and the shared base removes most of it. What is not shared in
any of the three: a library that two ports install and the base does
not have, such as `libX11` for two X11 programs, exists once per port.

**The overlay works here without privilege.** bubblewrap 0.12.0 has
`--overlay-src` and `--ro-overlay`, and on Linux 6.12 they work in the
user namespace of an unprivileged user: `st -v` ran on an overlay of
the base and a directory of `st`'s own files, mounted with
`userxattr`. It was not chosen because it needs bubblewrap 0.11 and a
kernel that allows overlayfs in a user namespace (5.11), because a file
that an image removes from the base needs a whiteout that the export
would have to write, and because it saves 1.6 MiB per port.

**The limits of hard links.** All images must be on one file system,
which they are under one `OUT`. A copy of `OUT/images` must keep the
links: `cp -a`, `rsync -H`, or tar do, and `mv` within a file system
does. A copy that does not is correct and larger.

### Sizes

| | Size |
|---|---|
| `debian:trixie-slim`, in podman | 81.6 MB |
| Base image, in podman | 103 MB: the package lists of the snapshot are 21 MB |
| `st` build image | 350 MB, 247 MB over the base: 65 packages, the compiler, nanopb, and `protoc` |
| `st` runtime image | 110 MB, 7 MB over the base: 7 packages, `less`, `vim-tiny`, `procps`, `htop`, and what they need |
| Base, exported | 82.4 MiB, 2,669 files |
| `st`, exported | 8.0 MiB over the base: 106 files of its own; `st` itself is 131 KiB |
| `st` as an X11 program, exported | 12.3 MiB over the base: 15 packages, the libraries of X11, Xft, fontconfig, and FreeType |
| A port that installs no package | 1.6 MiB over the base: its directories and symbolic links |

The base is not minimal: it has apt, dpkg, perl-base, and the tools of
a Debian system, which an app does not need. It is shared, so its size
is paid once, and a terminal wants a shell and tools. Making it smaller
is possible later without changing the layout.

## Reproducibility

The exported tree does not depend on when, where, or by whom it was
built:

- Package versions are those of the snapshot.
- Permissions are the archive's, not the umask's. Every file is the
  user's.
- Every time is the snapshot's. `SOURCE_DATE_EPOCH` is set to it for
  the recipe.
- What differs between two builds of an image is removed: apt's lists
  and caches, the logs of dpkg, the cache of `ldconfig`, and the
  build machine's host name and name servers.

`tests/images-st.sh` builds the images of `st` twice, the second time
without the cache, so that the index is read and every package is
downloaded and installed again, compiles twice, and compares: the lists
of files with their SHA-256, the packages, and the permissions and
times of the trees were identical, for the base and for `st`. No file
had to be excluded from the comparison.

What is not reproducible is the images in podman's storage: their IDs
differ between two builds, since an image records when it was made.
`image` and `base` in `manifest.toml` therefore differ, and
`files_sha256` and `packages_sha256` are what to compare. That `st`
compiles to the same bytes was seen in one build directory, `/build`
in the container; a compiler on another machine's image is the same
compiler.

## The contract with the launcher service

This is what the launcher service has to do to start the app of
`out/images/linux-ports/NAME`. `tests/run-image.sh` does exactly this, and the
image tests start `st` with it. The arguments are those of
`crates/wireos-launcher/src/sandbox.rs` for an app that is a program
on the machine, with seven changes.

```sh
bwrap \
    --unshare-all --unshare-user \
    --hostname wireos \
    --uid UID --gid GID \
    --disable-userns \
    --cap-drop ALL \
    --die-with-parent \
    --new-session \
    --clearenv \
    --seccomp FD \
    --ro-bind DIR/rootfs / \
    --proc /proc --dev /dev \
    --remount-ro /dev \
    --size BYTES --tmpfs HOME \
    [--ro-bind FILE PATH]... \
    --chdir / -- PROGRAM
```

`DIR` is `out/images/linux-ports/NAME`, made absolute and resolved, and `UID`,
`GID`, `HOME`, and `PROGRAM` are `uid`, `gid`, `home`, and `program` of
`DIR/manifest.toml`. `BYTES` is the launcher service's to choose;
`tests/run-image.sh` uses 32 MiB.

**What stays:** the namespaces for users, processes, the network, IPC,
host names, and cgroups; no namespaces inside; no capability; the app
ends with the launcher service; no controlling terminal; an empty
environment;
`/proc` and `/dev` of the sandbox's own; standard input is the socket
to the launcher service, and no descriptor above 2 is passed. Standard
output and standard error are the launcher service's own, as today:
what that lets a shell do is in
[st's README](../ports/st/README.md#what-a-user-of-the-terminal-can-and-cannot-reach).

**What changes:**

1. `--ro-bind DIR/rootfs /` replaces the six `--ro-bind-try` of the
   machine's `/usr`, `/lib`, `/lib64`, `/bin`, `/sbin`, and
   `/etc/ld.so.cache`. None of them is bound any more: the app sees no
   file of the machine.
2. The program is not bound at `/app/NAME`. It is in the image, and
   `PROGRAM` is its path there. It is resolved in the sandbox, after
   the root has changed, so the launcher service does not look it up
   on the machine.
3. `--uid UID --gid GID` is new. Today the app keeps the UID of the
   user who runs the launcher service, which differs from machine to
   machine, so no image could hold a passwd entry for it. Mapped to the
   fixed UID 1000, the app is the user `app` of the image's
   `/etc/passwd` on every machine. bubblewrap allows `--uid` with
   `--unshare-user` and `--disable-userns`, without privilege.

4. `--size BYTES --tmpfs HOME` is new: the home directory of the app
   is a tmpfs of at most `BYTES`, empty at each start and gone at the
   end. It is all that the app can write. A terminal is of little use
   without it: a shell keeps its history there, an editor its file,
   and `TMPDIR` can name it. A write beyond the limit fails with
   `ENOSPC`, which a test verifies. The pages are memory, charged to
   the cgroup of the process that writes them: WireOS starts each app
   in a cgroup of its own, so they count against the app's memory
   limit, which WireOS's tests verify. Once a user
   has storage, `--bind STORAGE HOME` takes its place.
5. `--hostname wireos` is new. `--unshare-all` gives the app a UTS
   namespace of its own, and the namespace starts as a copy: without
   this argument `hostname`, `uname -n`, and a shell's prompt show the
   name of the machine that runs the launcher service. The launcher
   service now passes it for every app; no app showed the leak before
   a shell was one.

6. `--ro-bind FILE PATH`, after the tmpfs, once for each file the
   launcher service gives the app: today the settings file of a port
   whose `settings.json` has an adapter, written by the service from
   the user's settings, outside the sandbox, mode 0400, and bound
   read-only at the adapter's path in the home, such as
   `/home/app/.config/ghostty/config`. The path must be in the home,
   so that it is on the tmpfs, and the app can read the file and
   neither change nor replace it. An app without settings has none.
   `tests/run-image.sh` gives none.
7. `--seccomp FD` is new: bubblewrap installs the seccomp filter that
   it reads from descriptor `FD` just before `PROGRAM` starts, and
   every process the app starts inherits it. It is the launcher
   service's filter of the ports, a denylist after Docker's default
   profile, compiled by the service and open as descriptor 9
   ([WireOS's design decision 40](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md#40-the-terminal-runs-under-a-seccomp-denylist-after-dockers-default-profile)).
   `tests/run-image.sh` passes none, since the filter is built in
   WireOS; WireOS's tests try it inside the Terminal's image.

`--remount-ro /` is no longer needed, since `/` is a read-only bind
mount and not bubblewrap's tmpfs; it does no harm. `/proc` and `/dev`
exist in the image as empty directories to mount on.

**What a terminal needs, and where it comes from:**

| Need | Source |
|---|---|
| A passwd and group entry for its UID | The base image: `app`, 1000:1000, with `--uid` and `--gid` as above. `id -un` prints `app` in the sandbox |
| `/dev/ptmx` and `/dev/pts` | `--dev /dev`, as today |
| A shell | The base image: `/bin/sh` is dash, and bash is there. `st`'s image makes bash the shell of `app` in `/etc/passwd`, which is where `st` looks |
| terminfo `st-256color` | The port's recipe compiles `st.info` with `tic` into `/usr/share/terminfo` |
| A writable `HOME` | `--size BYTES --tmpfs HOME`, as above, on `/home/app` of the image |
| An environment | None is given, so `--clearenv` stays: the app sets what its children need. `st` sets `HOME`, `USER`, `LOGNAME`, and `SHELL` from the passwd entry, `TERM`, and for want of anything inherited `PATH`, `LANG=C.UTF-8`, and `TMPDIR`, which is the home directory, since `/tmp` is read-only |

### What WireOS does

The launcher service starts an app that its registry names as a port,
`linux-ports/st`, as above, from `out/images/linux-ports/st`
(`image.rs` and `sandbox.rs` of `crates/wireos-launcher`). What the
rest of WireOS does about images:

1. **`scripts/make-world.sh`** calls `scripts/build.sh DIR NAME...`
   with its `out/` as `DIR` and the ports its registry names. Its
   programs are built in a stage directory and moved over `out/bin`
   at the end; the images are not, since each is replaced by a rename
   here and one that is up to date is not touched.
   `scripts/make-ports.sh linux-ports/NAME` there builds one port and
   nothing else.
2. **`out/linux-ports`**, the work directory, is where the sources
   are, and is never replaced by a build: the exported images are in
   `out/images` and not beside the sources for that reason.
   `scripts/make-clean.sh` there refuses to remove `out/` while a
   source has unsaved work.
3. **The build machine** needs podman, rootless, and the network to
   build the images the first time: 82 MB for Debian's image, and the
   packages.
4. **Replacing an image while the system runs.** The directory of an
   image is replaced by a rename, and the old one is removed: an app
   that is open keeps what it has mapped, and what it opens next is
   gone. A build that finds the image up to date does not touch it,
   so only a build that changes a port disturbs the terminals that
   are open.

## Not verified

- That `tests/run-image.sh` and the launcher service pass the same
  arguments is kept by hand: no test compares the two.
- The limits of processes, memory, and CPU time are not part of these
  arguments: WireOS's launcher service puts the process in a cgroup
  with its limits before it execs bubblewrap, and `tests/run-image.sh`
  sets none. What a shell can do, and what it can read of the
  machine, is listed in
  [st's README](../ports/st/README.md#what-a-user-of-the-terminal-can-and-cannot-reach).
- Any architecture but amd64, any kernel but 6.12, a machine with
  SELinux, and podman with a systemd user session: here it has none,
  and `scripts/port.sh` passes `--cgroup-manager=cgroupfs` in that case.
- That `snapshot.debian.org` keeps serving a snapshot, at a usable
  rate, for as long as a recipe is used.
