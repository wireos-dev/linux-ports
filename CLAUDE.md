# Linux ports

Ports of existing Linux software to
[WireOS](https://github.com/wireos-dev/wireos), after the ports of
FreeBSD: for each, the upstream commit to fetch, and the patches and
files that make it a ViewWire app. The [README](README.md) is the
reference for the layout, `port.toml`, the SHA-256, and how to work on
a port; read it first.

## Structure

- One directory per port, named for the software: `port.toml`,
  `patches/`, `files/`, an optional `scripts/build.sh`, and `README.md`,
  which says what the port changes and why.
- `scripts/port.sh` is the mechanism. Each subcommand is a function
  `cmd_NAME` in a file of `scripts/lib/`, and its usage is the lines
  there that start with `#:`. `port.sh` itself holds what they share:
  the validation of names, `port.toml`, and how git is run.
- The upstream source is in the work directory, `PORTS_WORK_DIR`, or
  else `work/` here: `NAME/source`, a git repository with the port on
  the branch `port`, and `NAME/build`. WireOS sets `PORTS_WORK_DIR` to
  its `out/ports/linux`.
- What `port.sh` keeps about a port in `source/.git` is listed at the
  top of `scripts/lib/patch.sh`. Work is unsaved when it is reachable
  from `HEAD` or a branch and from no ref under `refs/ports/`, or is
  not committed.
- `wireos` builds, checks, and cleans every repository through
  `scripts/build.sh DIR`, `scripts/check.sh`, and `scripts/clean.sh`,
  and sets its version with `scripts/set-version.sh VERSION`
  ([WireOS's design decisions 10 and 13](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md)).
  It calls nothing else here: keep their names and arguments.
  `scripts/build.sh` puts programs in `DIR/bin` and nothing else in
  `DIR`: WireOS takes `bin` from it and expects nothing to be left.
- This repository has no version of its own. `VERSION` holds the version
  of the system. Never change it or make a tag here by hand:
  `scripts/release-world.sh VERSION` in `wireos` does both. The version
  of a port is its upstream commit.
- The tests in `tests/` are functions `test_*` in files `test-*.sh`,
  which `tests/run.sh` runs, each in a directory of its own with git
  repositories made there as upstreams. `tests/run.sh PATTERN` runs
  those whose names contain the pattern.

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
- `fetch`, `new`, `rebase`, and `all`, which fetches a port that is not
  fetched, are the only subcommands that use the network, and
  `scripts/check.sh` never does. A build recipe does not
  use it either, and writes only to its build directory and to `OUT`.
- The fetched source is not trusted. Nothing but a port's recipe may
  run anything from it: run git through `g` or `sg` of `port.sh`, which
  have no hooks and no configuration of the user, never as plain `git`,
  except to fetch.
- Never let a name or a path leave the work directory: a port's name is
  validated by `check_name`, and what is copied from `files/` by
  `added_files` and `apply_series`.
- `port.toml` is `key = "value"` lines only, since a shell script reads
  it. A new field is added to `load_port` and to the README together.
- The scripts need nothing but bash, git, and GNU coreutils, findutils,
  sed, and tar. `scripts/check.sh` lints with ShellCheck when it is
  installed and says so when it is not; keep the scripts clean of its
  warnings.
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
