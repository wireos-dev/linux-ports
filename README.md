# Linux ports

[繁體中文](docs/translations/zh-TW/README.md) · [简体中文](docs/translations/zh-CN/README.md)

Ports of existing Linux software to
[WireOS](https://github.com/wireos-dev/wireos), after the ports of
FreeBSD. A port does not hold the software. It names the upstream
repository and the commit to fetch, and holds the patches and the files
that make the software a [ViewWire](https://github.com/wireos-dev/viewwire)
app: one that sends a scene graph to the display, not pixels.

## Ports

| Port | Upstream | State |
|---|---|---|
| [ghostty](ports/ghostty/README.md) | [Ghostty](https://ghostty.org)'s terminal core, libghostty-vt | A ViewWire app: libghostty-vt under a front end of layers of the port's own, in place of Ghostty's GTK app and OpenGL renderer, and a shell in the app's sandbox. No selection, clipboard, pointer, or scrolling back yet. WireOS starts it as its Terminal |
| [st](ports/st/README.md) | [st](https://st.suckless.org), a terminal emulator that uses no toolkit | A ViewWire app: a front end of layers in place of the X11 one, and a shell in the app's sandbox. No selection, clipboard, or pointer yet. Kept as the reference port |

GTK 4 is to follow.

## Layout

A port has a plain name here, `st`, which is what `scripts/port.sh`
takes. From outside the repository it is named with the repository,
`linux-ports/st`: that is how WireOS names it in its registry and in
`scripts/make-ports.sh linux-ports/st`, and where what is generated for
it goes, so that another repository of ports can have an `st` of its
own.

Each port is a directory of `ports/`, named for the software. The
ports have that directory to themselves, apart from what they share, so
that a hundred of them do not fill the top of the repository; it also
leaves room for categories, as FreeBSD's ports have them (`x11/st`),
which are not used yet.

| Path | Contents |
|---|---|
| `ports/NAME/port.toml` | The upstream repository, the commit, the SHA-256 of its source, the license, and a summary |
| `ports/NAME/patches/` | The changes to the files upstream has, as a patch series made by `git format-patch` |
| `ports/NAME/files/` | The files upstream does not have, added to the source as a whole |
| `ports/NAME/Containerfile` | The container images the port is built in and runs in, optional: the stages `build` and `runtime`, each on the base image |
| `ports/NAME/scripts/build.sh` | The build recipe of the port, optional |
| `ports/NAME/settings.json` | The declaration of the port's settings, optional: what WireOS's Settings app shows of it, and how the launcher service writes them in the port's own settings file. It is copied beside the exported image's `manifest.toml`, and WireOS checks it ([WireOS's design decision 31](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md)) |
| `ports/NAME/README.md` | What the port changes, and why |
| `ports/NAME/decisions.md` | The decisions about the port alone, with the alternatives and the reasons, where there are any |

The rest is the mechanism:

| Path | Contents |
|---|---|
| `scripts/port.sh` | Works on one port: `fetch`, `patch`, `save`, `status`, `image`, `build`, `rebase`, `new`, and the others below. Each subcommand is a file of `scripts/lib/` |
| `lib/` | What ports share. `lib/viewwire-c` is the ViewWire protocol for a port written in C: the messages are generated from ViewWire's `.proto` file when a port is built. `lib/wireos-c` is WireOS's system channel for one, for an app's menu and its settings |
| `base/` | The base image that the images of every port start from: `base.toml` pins Debian by the digest of its image and by the time of its snapshot, and `Containerfile` builds it |
| `scripts/rootfs.sh` | Makes a root file system in a directory of an image's archive; `scripts/port.sh build` calls it |
| `scripts/build.sh [--force] DIR [NAME...]`, `scripts/check.sh`, `scripts/clean.sh`, `scripts/set-version.sh VERSION` | What WireOS builds, checks, and cleans every repository through, and gives it the version of the system with. Of this repository it also calls `scripts/build.sh --list DIR`, and `scripts/port.sh unsaved` before it removes its `out/` |
| `tests/` | The tests of `scripts/port.sh`, which `scripts/check.sh` runs. They use git repositories made on the spot as upstreams, and no network. The image tests, which build images with podman and use the network, are run by `scripts/check.sh --images` only; `tests/st/` is the display that they test both terminals with, in Python, and `tests/ghostty/` the tests of ghostty |
| `docs/images.md` | The container images: their layout, what they share, and what the launcher service of WireOS does with one |
| `VERSION` | The version of the system, as every repository of WireOS carries it. It is not the version of any port |

The upstream source is never committed here. It is fetched into the
**work directory**, where the patches are applied and the port is built:

| Path | Contents |
|---|---|
| `$PORTS_WORK_DIR/NAME/source/` | The upstream source, a git repository, with the port's patches and files as commits on the branch `port` |
| `$PORTS_WORK_DIR/NAME/build/` | What the port's recipe keeps between builds |
| `$PORTS_WORK_DIR/NAME/install/` | What the recipe of a port with images installed, before it is added to the runtime image |

The work directory is `PORTS_WORK_DIR` if that is set. If it is not,
and the repository is checked out in a WireOS tree, as
`world/linux-ports` of a directory that has `world.lock` and
`scripts/make-world.sh`, it is `out/linux-ports` of that tree, which is
also what WireOS sets: `scripts/port.sh fetch st` by hand and a build by
WireOS work on the same `out/linux-ports/st`, and nothing is generated
inside the checkout. Anywhere else it is `work/` in this repository,
which git ignores. `scripts/port.sh status` prints the directory first.
`PORTS_DIR` names another directory of ports than `ports/` here, with
its `base/` and `lib/` beside it, as the tests do.

The scripts need bash, git, and GNU coreutils, findutils, sed, and tar,
which a Debian system has. A port with a `Containerfile` also needs
[podman](https://podman.io), to build its images and to compile in
one; it needs no compiler and no header on the machine. The image
tests of st also need [uv](https://docs.astral.sh/uv/), which runs their
Python.

### port.toml

```toml
name = "st"
upstream = "https://git.suckless.org/st"
commit = "fdaadd5b1e1bc900769b3c38031c0a658e5cd4da"
sha256 = "9cf218deffe0e8ee9027c7b1a9a6d91f6d8ee6fe24171733590e98909dcf007f"
license = "MIT"
summary = "A terminal emulator that uses no toolkit, with a ViewWire front end in place of its X11 one"
program = "/usr/bin/st"
```

The file is read by a shell script and not by a TOML parser, so it is
kept to a subset of TOML that both read the same way: comments, blank
lines, and lines of the form `key = "value"` with exactly that spacing
and no escape in the value. The first six keys are required, each
once, and any other key but `program` is an error; a field that is
added later is added to the script with it.

- `name` is the name of the directory: lower-case letters, digits, and
  `+`, `.`, `_`, `-`, starting with a letter or a digit.
- `upstream` is a git repository: an `https://`, `git://`, `ssh://`, or
  `file://` URL, or an absolute path.
- `commit` is the full hash of the commit, never a branch or a tag,
  which can be moved.
- `sha256` is the SHA-256 of the source at that commit, defined below.
- `license` is the SPDX expression of the upstream's license, which the
  patches are under too.
- `program` is the path, in the runtime image, of the program that
  WireOS starts: absolute, of letters, digits, and `+`, `.`, `_`, `-`.
  A port with a `Containerfile` must give it, and no other port may.

### The SHA-256 of the source

`sha256` is the SHA-256 of a manifest that has one record for each file
in the tree of the commit, in the order of `git ls-tree -r`, which is
the order of the paths as bytes:

```
MODE SP HASH SP PATH NUL
```

`MODE` is git's mode of the file: `100644`, `100755`, `120000` for a
symbolic link, `160000` for a submodule. `HASH` is the SHA-256 of the
file's content in lower-case hexadecimal; for a symbolic link, of its
target; for a submodule, the commit that git records, as it is.
`PATH` is the path from the root of the tree, as bytes, unquoted. `SP`
is one space and `NUL` one zero byte. `scripts/port.sh sha256 NAME`
prints it.

It is defined this way, and not as the SHA-256 of `git archive`'s
output, because it depends on nothing but the content. The bytes of a
tar archive are not promised to be the same across versions of git,
and `export-subst` and `export-ignore` in a `.gitattributes` change
what is archived. Git's own tree hash is stable, but with SHA-1: a
manifest of `git ls-tree`'s blob hashes would add nothing to the commit
hash. The cost is that the content of every file is hashed when a
commit is fetched.

The hash covers the tree of the commit, not its history or its message.
Two commits with the same files have the same `sha256`.

## Working on a port

```sh
scripts/port.sh fetch st     # the commit of port.toml, into source/, verified
scripts/port.sh patch st     # the branch "port": patches/, then files/
```

Two steps use the network, and no other: fetching the source, which is
`fetch` here, and `rebase` and `new` below, which fetch a commit too;
and building the images, which is `image`, and downloads Debian's
packages, and, for a port that needs what Debian does not have, that,
one file pinned by its SHA-256 in the `Containerfile` and verified
before it is unpacked: ghostty downloads Zig, the Zig packages of
libghostty-vt, and Ghostty's themes so. `fetch` fetches the one
commit where the server gives a commit by its hash, and every branch
and tag where it does not; it verifies that it has exactly that commit
and that the SHA-256 is the one in `port.toml`, and leaves no `source/`
when one of them does not hold.

Now edit in `$PORTS_WORK_DIR/st/source` and commit there, with git, on
the branch `port`: one commit for each change that should be one patch.
Then:

```sh
scripts/port.sh save st      # the commits, back into patches/ and files/
git add st && git commit     # here: the port is what is kept
```

`save` divides the commits by path. A path that upstream does not have
at the commit is a file of `files/`, as it is at the tip of the branch,
whichever commits made it. What the commits change in the paths that
upstream has is the patches: one for each commit that changes any, in
order. So a new file is added by creating it in `source/` and
committing it, and it does not matter that the commit `patch` makes of
`files/` is in the middle of the branch afterwards. A file upstream has
that is renamed becomes a deletion in a patch and a file in `files/`.
`files/` holds regular files only, and a merge commit cannot be saved.

`patch` and then `save` gives `patches/` and `files/` again, byte for
byte: the patches carry no commit hash, no version of git, and full
blob hashes, and `git` is run without the user's configuration. Before
`save` replaces anything, it applies what it wrote to the upstream
commit and verifies that the result is the tree of the branch.

```sh
scripts/port.sh status       # every port: fetched? applied? anything unsaved?
scripts/port.sh unsaved      # fails, and lists the ports, if there is
```

Work is **unsaved** when it is in `source/` and neither in the port nor
upstream: uncommitted changes, files git neither tracks nor ignores,
commits on any branch since the last `patch` or `save`, a `git am` or
`git rebase` that has stopped. `patch` and `distclean` refuse to drop unsaved work
without `--force`, and `save` refuses, without `--force`, to replace a
port that was changed since it was applied. The work directory is under
`out/` in WireOS, which is removed as a whole: its `scripts/make-clean.sh`
runs `unsaved` first, and stops if there is such work.

```sh
scripts/port.sh image st         # build the images of the port, with podman
scripts/port.sh build st DIR     # run the recipe on source/ as it is, and export
scripts/port.sh clean st         # remove build/ and install/
scripts/port.sh distclean st     # remove the work directory of the port
```

### Upgrading to a new upstream commit

```sh
scripts/port.sh rebase st COMMIT
```

It fetches the commit, rebases the branch `port` onto it, and writes
`commit` and `sha256` in `port.toml`, `patches/`, and `files/` anew. If
a patch conflicts, the rebase stops in `source/`: resolve it there with
git, `git add`, `git rebase --continue`, and run the same command again
to finish; or `git rebase --abort`, and nothing has changed.

### A new port

```sh
scripts/port.sh new NAME UPSTREAM COMMIT
```

It fetches the commit and writes `ports/NAME/port.toml`, with the SHA-256,
and a `ports/NAME/README.md`. Set `license` and `summary`, then `patch`, and
work as above.

### The build recipe

`scripts/port.sh build NAME DIR` runs `ports/NAME/scripts/build.sh SOURCE OUT`
in the port's `build/` directory. `SOURCE` is the patched source and
`OUT` is where to install, both absolute. `PORT_BUILD_DIR` is the build
directory, `PORT_DIR` the port's directory, and `PORT_NAME` its name. A
recipe does not use the network, and writes only to the build directory
and to `OUT`: the build fails if git sees a change in the source
afterwards.

A recipe may read two more directories, each if it exists.
`PORTS_LIB_DIR` is `lib/` of this repository, what ports share:
[`lib/viewwire-c`](lib/viewwire-c/README.md) is the ViewWire protocol
for a port in C, and [`lib/wireos-c`](lib/wireos-c/README.md) WireOS's
system channel for one. `VIEWWIRE_PROTO_DIR` is `proto/` of a checkout of
ViewWire, which holds the `.proto` file of the protocol: the checkout
that `VIEWWIRE_DIR` names, as WireOS sets it for every repository it
builds, or else `viewwire/` beside this repository, which is where
WireOS keeps it. A port generates its protocol code from that file when
it is built, so it speaks the protocol of the system it is built with.

A port with a `Containerfile` is compiled in its build image, in a
container that podman starts with `--network=none`: the recipe has no
network, sees nothing of the machine but the source, the port, and
those two directories, all read-only, and writes to the build directory
and to `OUT`, which is the
root of the runtime image, so a program goes in `OUT/usr/bin`.
`SOURCE_DATE_EPOCH` is the time of the base's snapshot. The machine
needs no compiler. `build` then exports the runtime image, with what
the recipe installed, as described below.

A port without a `Containerfile` is built on the machine, with the
compilers it has, and a program goes in `OUT/bin`. No port here is built
that way. A port without a recipe and without a `Containerfile` builds
nothing.

`scripts/build.sh DIR` builds every port into `DIR`, fetching and
patching those that need it and building their images, and so uses the
network the first time. `scripts/build.sh DIR NAME...` builds the ports
that are named: WireOS's `scripts/make-world.sh` names those its
registry has, and its `scripts/make-ports.sh` those it is given.

### What is up to date

`scripts/port.sh all NAME DIR`, and so `scripts/build.sh`, leaves the
image of a port as it is when it was built from the same **inputs**,
and says so. The inputs of a port are:

| Input | What |
|---|---|
| The port | `ports/NAME/`: `port.toml`, `patches/`, `files/`, the `Containerfile`, `scripts/`, and `settings.json` |
| The base | `base/` |
| What ports share | `lib/` |
| The protocol | `proto/` of ViewWire, as the recipe is given it |
| The scripts | `scripts/` here, which build and export |
| The source | Only while `source/` has unsaved work: its tree as it is, files that are not committed included |

For each file, its path, its permissions, and its SHA-256 count; its
time does not, and neither does a `README.md`. The SHA-256 of all of it
is `inputs_sha256` in the image's `manifest.toml`. Computing it needs
no image, no network, and not even the source, so a port that is up to
date costs a fraction of a second, and a machine that has the exported
image needs no podman to find that out.

`--force`, of `all` and of `build.sh`, builds a port that is up to
date. It uses podman's cache and drops no work: `image --force` and
`patch --force` do that, and are not implied.
`scripts/port.sh built DIR` and `scripts/build.sh --list DIR` say for
each port whether its image in `DIR` is not built, out of date, or up
to date.

What is not an input: podman's images, which are named for their
recipes and built when they are missing; and the versions of podman
and of the tools on the machine.

### Container images

A port is built and run in a container image of its own, which holds
the libraries it depends on. This is the one place where WireOS runs
binaries it did not build from source
([principle 3](https://github.com/wireos-dev/wireos/blob/main/docs/philosophy.md)):
the image's base is Debian's binary packages. [docs/images.md](docs/images.md)
has the details, the measurements, and what the launcher service does
with an image; in short:

- **One base, pinned.** `base/base.toml` names Debian's image by its
  digest and the time at which `snapshot.debian.org` is read, so the
  same recipe installs the same versions of the same packages later.
  Every port's `Containerfile` has two stages, `build` and `runtime`,
  both `FROM ${BASE}`: the base's layers exist once in podman's storage.
- **podman is a build tool only.** `scripts/port.sh image NAME` builds
  the three images. Nothing runs in a container when the system does.
- **An image is exported to a directory.** `build` writes
  `DIR/images/linux-ports/NAME/`: `rootfs/`, a read-only root file system that the
  launcher service gives the app's sandbox as `/`; `manifest.toml`,
  which names the program, the UID and GID it runs as, the images, the
  base, and the snapshot; `packages`, every Debian package in it with
  its version; `files`, every file with its SHA-256; `setuid`, the
  files whose setuid or setgid bit was taken away; and `settings.json`,
  the port's, if it has one. The base is exported
  once, to `DIR/images/linux-ports/base/`, and a file that a port's image has
  unchanged from the base is a hard link to it: one file on disk and in
  the page cache, for all ports.
- **Nothing is put in `DIR/bin`** for a port with images: WireOS starts
  what is there on the machine's own file system.
- **The same tree for the same recipe.** No time, owner, or umask of the
  build is in the exported files, and none can be written.

```sh
scripts/port.sh all st out                   # fetch, patch, image, build, export
tests/run-image.sh out/images/linux-ports/st -v   # start it as the launcher service does
```

### What is trusted

The port is trusted: its recipe is run, in a container with no network
when the port has images. The fetched source is not, and neither is
what is in a package: nothing of either is run on the machine itself,
only in a container of podman, which has the network while an image
installs its packages and never while the source is compiled, and in
the sandbox of bubblewrap, to start the program.
`fetch`, `patch`, `save`, `status`, `unsaved`, and `rebase` run nothing
from it: git runs without hooks, without the user's and the system's
configuration except to fetch, and without the transport that runs a
command. A file of `files/` cannot be a symbolic link, be inside a
`.git`, replace a file of the source, or be written through a symbolic
link of the source, and `git am` refuses a patch that would write
outside the work tree.

## License

The recipes and the files written here are under the MIT license; see
[LICENSE](LICENSE). A patch is a derivative work of the software it
changes and is under that software's license, which `port.toml` names.
