# st

[st](https://st.suckless.org) is a terminal emulator for X that uses no
toolkit: it draws its cells itself, in one file, `x.c`. That makes it
the first port planned, since a ViewWire front end can take the place
of that file.

**This port is a placeholder.** It does not make st a ViewWire app yet.
It exists to prove the cycle of a port on real upstream source: fetch,
patch, save, rebase, build in a container image, and export. What is
built is upstream's st with its X11 front end, which cannot open a
display in WireOS: `st -v` prints its version in the sandbox, and that
is as far as it runs.

| Part | What it does |
|---|---|
| `patches/0001-Mark-the-version-as-that-of-the-WireOS-port.patch` | Appends `-wireos` to the version in `config.mk`, which `st -v` prints. It changes nothing else, and is there to have one patch |
| `files/README.wireos` | Says in the source tree where the tree comes from. It is there to have one file |
| `Containerfile` | The build image: the base, a C compiler, make, pkg-config, and the headers of X11, Xft, fontconfig, and FreeType. The runtime image: the base and the four shared libraries |
| `scripts/build.sh` | Verifies that the source is the patched one, compiles it in the build image, and installs `/usr/bin/st` and the terminfo entries of `st.info`, `st-256color` among them, compiled with `tic` |

The runtime image has what the port will need as a terminal, from the
base: the passwd entry of the user `app`, whom the sandbox runs the app
as, its home directory `/home/app`, and a shell, `dash` as `/bin/sh` and
`bash`. See [docs/images.md](../docs/images.md).

The upstream is `https://git.suckless.org/st`, under the MIT/X
Consortium license; the patch is under the same license.
