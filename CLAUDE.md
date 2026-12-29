# Linux ports

Ports of existing Linux software to
[WireOS](https://github.com/wireos-dev/wireos), after the ports of
FreeBSD: for each, the upstream commit to fetch, and the patches and
files that make it a ViewWire app. The [README](README.md) is the
reference for the layout, `port.toml`, the SHA-256, and how to work on
a port; read it first.

## Structure

- One directory per port, `ports/NAME`, named for the software:
  `port.toml`, `patches/`, `files/`, an optional `Containerfile` and
  `scripts/build.sh`, `README.md`, which says what the port changes
  and why, and `decisions.md`, once the owner has decided something
  about the port alone. Only ports are in `ports/`; what they share is beside it.
  The directory leaves room for categories (`ports/x11/st`), which are
  not used: do not add one without being asked. `PORTS_DIR` names
  another directory of ports, with `base/` and `lib/` beside it. The
  one name a port cannot have is `base`, which is where the base image
  is exported, beside the ports' images.
- A port is built and run in container images of its own
  ([docs/images.md](docs/images.md)). `base/` is the base image they
  share, pinned in `base/base.toml`; `scripts/lib/image.sh` builds the
  images with podman and exports the runtime image to
  `DIR/images/linux-ports/NAME`, replacing the directory by a rename;
  `scripts/rootfs.sh` makes the root file system of
  the exported archive, and knows nothing of podman or ports.
  `tests/run-image.sh` starts an exported image with the arguments of
  bubblewrap that the launcher service of WireOS uses
  (`crates/wireos-launcher/src/sandbox.rs` there): change it,
  `docs/images.md`, and the launcher service together.
- A port has a plain name here, `st`. Outside this repository it is
  `linux-ports/st`: in WireOS's registry, in its
  `scripts/make-ports.sh`, and in the paths of what is generated,
  `out/linux-ports/st` and `out/images/linux-ports/st`. `port.sh`
  takes the plain name only.
- An image is up to date when `inputs_sha256` in its manifest is the
  digest of the port's inputs, which `inputs_digest` in
  `scripts/lib/build.sh` computes and the README lists. A new kind of
  input must be added to both. When the meaning of the digest changes,
  raise the number in its first line, so that every image is built
  again.
- `lib/` is what ports share. `lib/viewwire-c` is the ViewWire
  protocol for a port written in C: nanopb generates the messages
  from ViewWire's `.proto` file when a port is built, and
  `viewwire.[ch]` add the framing, transactions, and the validation of
  what the display sends. Nothing generated is committed, and no port
  carries a copy of the protocol. A recipe finds it as `PORTS_LIB_DIR`,
  and ViewWire's `proto/` as `VIEWWIRE_PROTO_DIR`: of the checkout
  that `VIEWWIRE_DIR` names, or else of `../viewwire`.
- A port's own C is C99, compiled with `-Wall -Wextra -Werror`, and
  treats what the display sends as untrusted. The recipes of `st` and
  `ghostty` build it a second time with AddressSanitizer and UBSan,
  and the image tests run the terminal under both builds.
- `tests/st/` is the display that the image tests drive `st` and
  `ghostty` with (`tests/ghostty/` holds ghostty's own tests), in
  Python, run with `uv run --with protobuf --with grpcio-tools`: never
  a virtual environment, never `pip`. It decodes with Python's
  protobuf, not with the C under test, and enforces the protocol's
  rules on the scene graph.
- `scripts/port.sh` is the mechanism. Each subcommand is a function
  `cmd_NAME` in a file of `scripts/lib/`, and its usage is the lines
  there that start with `#:`. `port.sh` itself holds what they share:
  the validation of names, `port.toml`, and how git is run.
- The upstream source is in the work directory: `NAME/source`, a git
  repository with the port on the branch `port`, `NAME/build`, and
  `NAME/install`. It is `PORTS_WORK_DIR`; or else, in a checkout at
  `world/linux-ports` of a WireOS tree, that tree's `out/linux-ports`,
  which is also what WireOS sets; or else `work/` here. Nothing is
  generated in the checkout of a WireOS tree.
- What `port.sh` keeps about a port in `source/.git` is listed at the
  top of `scripts/lib/patch.sh`. Work is unsaved when it is reachable
  from `HEAD` or a branch and from no ref under `refs/ports/`, or is
  not committed.
- `wireos` builds, checks, and cleans every repository through
  `scripts/build.sh DIR`, `scripts/check.sh`, and `scripts/clean.sh`,
  and sets its version with `scripts/set-version.sh VERSION`
  ([WireOS's design decisions 10 and 13](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md)).
  Of a repository of ports it also calls
  `scripts/build.sh [--force] DIR NAME...`, with the ports it wants,
  `scripts/build.sh --list DIR`, and `scripts/port.sh unsaved`, and it
  sets `PORTS_WORK_DIR`. It calls nothing else here: keep their names,
  arguments, and what they print. `DIR` is WireOS's `out/`, not a
  stage directory: `scripts/build.sh` puts the exported images in
  `DIR/images/linux-ports`, each replaced by a rename and left alone
  when it is up to date, and would put the program of a port without
  images in `DIR/bin`; it puts nothing else in `DIR`.
- This repository has no version of its own. `VERSION` holds the version
  of the system. Never change it or make a tag here by hand:
  `scripts/release-world.sh VERSION` in `wireos` does both. The version
  of a port is its upstream commit.
- The tests in `tests/` are functions `test_*` in files `test-*.sh`,
  which `tests/run.sh` runs, each in a directory of its own with git
  repositories made there as upstreams. `tests/run.sh PATTERN` runs
  those whose names contain the pattern. They are fast and offline:
  `test-image.sh` puts a script in podman's place.
- The image tests are functions `images_*` in files `images-*.sh`,
  which `tests/run.sh --images` and `scripts/check.sh --images` run.
  They need podman, bubblewrap, uv, and the network, and take minutes; run
  them after a change to a `Containerfile`, `base/`,
  `scripts/lib/image.sh`, or `scripts/rootfs.sh`.

## Where decisions are recorded

- A decision that concerns one port alone is recorded in that port's
  `ports/NAME/decisions.md`, numbered and dated, each with the
  decision, the alternatives, and the reasons, as WireOS's
  `docs/design-decisions.md` records them, and linked from the port's
  README.
- A decision about every port or about this repository is a rule here,
  or is in [docs/images.md](docs/images.md) when it is about the
  images.
- A decision about the system is in WireOS's
  [docs/design-decisions.md](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md),
  and one about the protocol in ViewWire's.

## Rules

- Never commit upstream source. A port holds patches and the files it
  adds, and nothing that can be fetched.
- A patch is under the upstream's license, which `port.toml` names as an
  SPDX expression. What is written here, the recipes and the files of
  `files/`, is under the MIT license.
- Do not edit `patches/` by hand. Commit in `source/` on the branch
  `port` and run `scripts/port.sh save NAME`, so that `patch` and then
  `save` keeps giving the same bytes. To move to another upstream
  commit, use `scripts/port.sh rebase NAME COMMIT`, which writes
  `commit` and `sha256`.
- The network is used for two things only: the source, by `fetch`,
  `new`, and `rebase`; and Debian's packages, by `image`. `all` does
  both where they are not done. A port's image may also download what
  Debian does not have, such as ghostty's Zig, its Zig packages, and
  its themes, on three conditions: each download is one file, pinned
  by its SHA-256 in the `Containerfile`; it is verified before it is
  unpacked; and nothing of upstream runs while the network is on, so
  that no build file of upstream is read and no fetch of a package
  manager is used ([docs/images.md](docs/images.md#what-uses-the-network)).
  `scripts/check.sh` never uses it, unless it is given `--images`. A build recipe does not use it either:
  it runs under `podman run --network=none`, and writes only to its
  build directory and to `OUT`. Keep `--network=none` on every
  container that is started; a test verifies it.
- podman builds images and compiles in them, and is never used to run
  an app. Docker is not used. Remove the images you build for a test
  that are not the ports' own, and never prune images you did not make.
- What is in an image is not trusted either: nothing from an exported
  root file system is run or followed on the machine. Adding the built
  files to the image is done in a container, and `scripts/rootfs.sh`
  refuses to remove or change anything through a symbolic link.
- The versions of Debian's packages are pinned in one place,
  `base/base.toml`. A `Containerfile` installs with `apt-get install`
  from the lists in the base image and never runs `apt-get update` or
  names another archive.
- The fetched source is not trusted. Nothing but a port's recipe may
  run anything from it: run git through `g` or `sg` of `port.sh`, which
  have no hooks and no configuration of the user, never as plain `git`,
  except to fetch.
- Never let a name or a path leave the work directory: a port's name is
  validated by `check_name`, and what is copied from `files/` by
  `added_files` and `apply_series`.
- `port.toml`, `base.toml`, and the exported `manifest.toml` are
  `key = "value"` lines only, since a shell script reads them. A new
  field is added to `load_port` and to the README together.
- The scripts need nothing but bash, git, and GNU coreutils, findutils,
  sed, and tar, and podman for a port with a `Containerfile`.
  `scripts/check.sh` lints with ShellCheck when it is installed and
  says so when it is not; keep the scripts clean of its warnings.
- All documentation, code comments, commit messages, identifiers, and
  log and error messages are in English.
- The one exception is the README's translations, in
  `docs/translations/zh-TW` (Traditional Chinese, Taiwan) and
  `docs/translations/zh-CN` (Simplified Chinese, mainland China). The
  English `README.md` is the source of truth: carry a change to it to
  both translations in the same commit or the next. They keep technical
  terms such as port, patch, commit, and upstream in English.
- Write in the vocabulary engineers already use: where a standard term
  exists, use it, and not a paraphrase. Use ViewWire's
  [terms](https://github.com/wireos-dev/viewwire/blob/main/docs/philosophy.md#terms):
  **app**, **display**, **server**, **scene graph**, **screen**.
- New code needs tests. A new subcommand or a new refusal gets a test
  in `tests/`.
- `./scripts/check.sh` must pass before committing. The main CI is in
  the `wireos` repository.
- Keep commits small and self-contained: most 100 to 300 lines.
- Never commit what a tool generates, such as `node_modules`, nor a
  file over 512 KiB: a mistaken commit stays in the history for good,
  since history is never rewritten with a force push. Look at
  `git status` before committing. `scripts/check-tracked.sh`, which
  `scripts/check.sh` runs first, refuses such files in git's index.
