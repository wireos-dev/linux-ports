# st

[st](https://st.suckless.org) is a terminal emulator for X that uses no
toolkit: it draws its cells itself, in one file, `x.c`. That makes it
the first port planned, since a ViewWire front end can take the place
of that file.

**This port is a placeholder.** It does not make st a ViewWire app yet.
It exists to prove the cycle of a port on real upstream source: fetch,
patch, save, rebase, and build.

| Part | What it does |
|---|---|
| `patches/0001-Mark-the-version-as-that-of-the-WireOS-port.patch` | Appends `-wireos` to the version in `config.mk`, which `st -v` prints. It changes nothing else, and is there to have one patch |
| `files/README.wireos` | Says in the source tree where the tree comes from. It is there to have one file |
| `scripts/build.sh` | Verifies that the source is the patched one and archives it as `st-source.tar` in the port's build directory. It compiles nothing, since st needs the headers of X11 as it is, and installs nothing |

The upstream is `https://git.suckless.org/st`, under the MIT/X
Consortium license; the patch is under the same license.
