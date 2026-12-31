# st

[st](https://st.suckless.org) is a terminal emulator for X that uses no
toolkit: `st.c` is the terminal, which interprets what the shell writes
and keeps the cells, and `x.c` draws the cells and reads the keys with
Xlib and Xft. The two meet in `win.h`, 41 lines. The port replaces
`x.c` with `vw.c`, a front end that shows the cells as layers of a
ViewWire scene graph and takes its keys from the display. `st.c` is
not changed.

What is built is a ViewWire app: its standard input is the socket to
the display, it starts a shell on a PTY, and it links the C library and
nothing else. It has no X11, no font, and no pixel.

| Part | What it does |
|---|---|
| `patches/0001-Mark-the-version-as-that-of-the-WireOS-port.patch` | Appends `-wireos` to the version in `config.mk`, which `st -v` prints |
| `patches/0002-Build-the-ViewWire-front-end-in-place-of-the-X11-one.patch` | `Makefile` compiles `vw.c` and not `x.c`, with every warning as an error for `vw.c`; `config.mk` links [the ViewWire protocol in C](../../lib/viewwire-c/README.md) and nanopb in place of X11, Xft, fontconfig, and FreeType |
| `files/vw.c` | The front end, 1,800 lines |
| `Containerfile` | The build image: the base, a C compiler, make, and nanopb with `protoc`. The runtime image: the base, `less`, `vim-tiny`, `procps`, and `htop`; bash as the shell of the user `app`; and an `/etc/inputrc` |
| `scripts/build.sh` | Verifies that the source is the patched one; generates and builds the protocol library and runs its tests; compiles st, hardened as Debian compiles; compiles both again with AddressSanitizer and UBSan for the tests; installs `/usr/bin/st` and the terminfo entries of `st.info`, `st-256color` among them |

`x.c` stays in the source tree and is not compiled. `config.def.h` is
used as it is: the colors, the key table, the shortcuts, and the
timings are upstream's, and `vw.c` defines the few names of Xlib that
the file uses.

The upstream is `https://git.suckless.org/st`, under the MIT/X
Consortium license; the patches are under the same license.

## The cells as layers

The encoding is the one
[measured in WireOS](https://github.com/wireos-dev/wireos/blob/main/docs/experiments/terminal-grid.md).

```
root        the viewport, in the background color; it has keyboard focus
  content   the grid; scrolling moves it
    row     one for each Line of st.c
      item  a run of cells that look alike, or an underline
  cursor
```

- **A row is a layer for each `Line` of `st.c`**, not for each line of
  the screen. `st.c` scrolls by rotating its pointers to lines, so
  after a scroll every row but the new ones is the same layer at
  another place. `vw.c` finds by how many rows most of them moved,
  moves `content` by that, and sends a frame only for the rows that
  moved otherwise. A line that scrolls in costs 146 bytes; `seq 1
  5000` is one transaction of 1.4 kB once it is over.
- **A run is a text layer**: cells next to each other with the same
  colors and attributes, their background as the layer's background.
  A run ends after 128 cells. Blank cells in the default background
  have no layer.
- **Every character that is not printable ASCII is a run of its own**,
  one cell wide, or two for a wide character, so that a glyph the
  display takes from another font, or draws wider than a cell, moves
  nothing after it.
- **The font is the display's `monospace`**, and a cell is 0.6 em wide
  and 1.2 em high in whole pixels: 9 by 18 at the size of 15. The app
  cannot measure a font; the experiment found the advance of the
  display's monospace font to be 0.6 em.
- **Bold, italic, faint, reverse, invisible, blink, underline, and
  struck** are drawn: the first two by the font, the next four by the
  colors, and the last two as layers 1 pixel high. The 256 colors, the
  colors of 24 bits, and OSC 4, 10, 11, 12, and 104 work.
- **The cursor** is one layer: a block with the character under it, an
  underline, a bar, or the snowman of `DECSCUSR 7`, as `x.c` has them.
  It does not blink.
- **Bounds.** The grid is at most 300 by 120 cells. `content` is put
  back at the origin before it has moved 400,000 pixels, the
  protocol's limit being 1,000,000, and the grid is sent anew if it
  ever holds 40,000 layers, the limit being 50,000.
- **A display that does not read** is not waited for. While more than
  256 KiB wait to be sent, st stops reading the shell, which then
  blocks as on a slow terminal; keys are still read, so Ctrl+C works.

The window is resized by the display's `Viewport`: the grid is what
fits, and the shell gets `SIGWINCH`. The scene graph is sent anew then.

## Keys

`KeyEvent` carries the W3C `key` and `code`, the modifiers, and the
text the key enters. `vw.c` makes the keysym that `config.def.h` names
from `key`, and then does what `x.c` does: the shortcuts, then the key
table with the modes of the terminal, then the text.

| Key | What the shell reads |
|---|---|
| A key that enters text | Its text, in UTF-8 |
| Enter, Tab, Escape, Backspace | `\r`, `\t`, `ESC`, `DEL`; Shift+Tab `ESC [ Z`; Ctrl+Backspace `BS` |
| Ctrl and a character | As Xlib maps it: Ctrl+A to Ctrl+Z and `@ [ \ ] ^ _` are `0x00` to `0x1f`, Ctrl+Space and Ctrl+2 `NUL`, Ctrl+3 to Ctrl+7 `0x1b` to `0x1f`, Ctrl+8 and Ctrl+? `DEL`, Ctrl+/ `0x1f` |
| Alt and a key | `ESC` and then what the key sends; in the mode `8BIT`, the character with its eighth bit |
| Arrows, Home, End, Insert, Delete, Page Up, Page Down, F1 to F35 | What the key table of `config.def.h` says, by modifier and by the modes for the cursor keys and the keypad |
| The numeric keypad | Told by `code`: its digits and operators with Num Lock, the keypad's sequences in application mode |
| Ctrl+Shift+Page Up, Page Down, Home | Larger, smaller, and the default font size, in steps of 5 so that a cell stays whole pixels |

Keys that do nothing: Ctrl+Shift+C, V, and Y and Shift+Insert, which
are the clipboard's; Print and Break; and Ctrl+Shift+Num Lock, which
toggles what the display's Num Lock already decides. A key that the
display keeps for itself or for the browser never arrives: with
ViewWire's web display these are the function keys the browser acts on,
such as F5, F11, and F12, and every key with Meta. Ctrl+W, Ctrl+T, and
Ctrl+N arrive in the tests with headless Chromium; a browser with a
window closes or opens a tab on them before a page can prevent it,
which is not verified here.

bash is told `set enable-keypad on` in `/etc/inputrc`, as st's FAQ
asks: without it, Delete sends a sequence readline does not know.

## What is missing

| | |
|---|---|
| Selection and the clipboard | Not there. The protocol has no clipboard. OSC 52 is ignored |
| The pointer | No pointer event is read: no selection, no mouse reporting to programs such as `htop` and `vim`, no wheel |
| Scrollback | st has none, upstream either: use `less`, or a multiplexer that is not in the image |
| IME and composition | What the display's `KeyEvent.text` carries is entered. There is no preedit, and the display is not told where the cursor is |
| Fonts | One family, `monospace`, chosen by the display, and its fallback for what the font lacks. `-f` and the font of `config.def.h` mean nothing. Bold and italic are the display's |
| Title and bell | Kept from the display: the protocol has neither. `OSC 0`, `1`, and `2` and `BEL` do nothing |
| Focus | Focus reporting, mode 1004, never reports: the app is not told when it loses focus |
| Options | `-a`, `-e`, and `-v`, and a command. The options of the window, the font, and the line (`-l`), `-o`, and `-T` are not there |
| Printing | `toggleprinter`, `printscreen`, and `printsel` are in `st.c` and can be reached by escape sequences only: `-o` is not there, so they write nowhere |

## Known visual defects

Seen in headless Chromium with ViewWire's web display, with WebGPU and
with WebGL 2, which draw the same to within 1 of 255 in every pixel
compared.

- **Box-drawing characters join only if the display's font lets
  them.** Each is a glyph of the font in a cell of 0.6 by 1.2 em, not
  a shape st draws to the cell's edges. With Noto Mono, the font of
  the screenshots, the lines of a small box met; a font with a
  shorter glyph or another advance leaves gaps between rows or
  cells. `x.c` depends on the font in the same way.
- **A character the font lacks is a fallback glyph** of the display's,
  centered in nothing: it starts at the left of its cell and may be
  wider or narrower than it. With no CJK font installed, a wide
  character is a box.
- **A cell is 0.6 em by assumption.** With a `monospace` font of
  another advance, a long run of ASCII drifts from the grid by the
  difference times its length, at most 128 cells, and the next run
  starts in the right place again.
- **The cursor does not blink**, and a block cursor on a character
  draws the character in the display's regular weight even when the
  cell is bold.
- **Resizing redraws everything**, since the grid is sent anew.
- **Typing ahead of a program's output** leaves the echoed characters
  where the cursor was, as on any terminal.

## What a user of the terminal can and cannot reach

The shell and everything it starts run inside the sandbox of the app
([the contract](../../docs/images.md#the-contract-with-the-launcher-service)):
they are the same user in the same namespaces as st, so the terminal
gives its user exactly what the app st itself has, and no more.

**Cannot reach**

- **The network.** The network namespace has a loopback interface that
  is down, and nothing else.
- **The files of the machine.** `/` is the image, a read-only bind
  mount; `/home/app` is a tmpfs of the sandbox's. No path of the
  machine or of another app is mounted. Writing fails everywhere but
  in the home directory: `/`, `/tmp`, `/usr`, `/etc`, `/dev`, and
  `/dev/shm` were tried.
- **Other processes.** The PID namespace holds bubblewrap, st, the
  shell, and what the shell starts: 3 processes at a prompt. No
  process of the machine or of another app is in `/proc`, and none can
  be signalled or traced.
- **Privilege.** Every capability is dropped from the bounding set,
  `no_new_privs` is set, no file of the image has a setuid or setgid
  bit, and no user namespace can be made inside. `mount`, `su`,
  `unshare -U`, `dmesg`, setting the clock, and writing under
  `/proc/sys` were tried and fail.
- **The launcher service and the display**, other than as the app:
  the socket is st's standard input, and the shell does not inherit
  it. Being the same user, a child can reach it through st, by
  `ptrace` or `/proc/PID/fd`, and then speaks as the app, which the
  launcher service validates as it does st. This was not tried.
- **The system channel**: the port has no permission, and no channel.

**Can reach**

- Every file of the image, to read and to run: the base's tools, among
  them `apt`, `dpkg`, `perl`, and the image's `less`, `vi`, `ps`,
  `top`, and `htop`.
- The home directory, to write, up to the size the launcher service
  gives it, 32 MiB in the tests. It is empty at every start and gone
  at the end.
- `/dev/null`, `zero`, `full`, `random`, `urandom`, `tty`, and its own
  PTYs.

**What the sandbox lets the shell do that may not be intended.** None
of this is the port's doing: any app in the sandbox can do the same,
and a shell makes it a matter of typing.

1. **Limits for each app, and none for a user.** WireOS's launcher
   service starts the terminal in a cgroup of its own, with at most
   256 MiB of memory, 128 tasks, and one core, and with no core file
   and at most 1024 open files
   ([WireOS's design decision 22](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md#22-each-app-runs-in-a-cgroup-of-its-own-with-limits)).
   Tried in the terminal: a loop of 300 `sleep &` stops at 128 tasks,
   and bash retries until some exit; `head -c 512M /dev/zero | tail`
   gets the whole terminal killed and closed; `ulimit -n` is 1024.
   `ulimit -u` is still the machine's (31,454 here), since the limit
   of tasks is the cgroup's, and the cgroup namespace is empty, so
   the shell cannot read its limits. Each session can open a terminal
   with these limits, and nothing bounds their sum.
   `tests/run-image.sh` starts the image without a cgroup.
2. **The home directory is memory**, charged to the cgroup of the
   process that writes it, the terminal's: what it holds counts
   against the terminal's 256 MiB. Without `--size` a tmpfs takes up
   to half of the machine's memory.
3. **`/dev` is a tmpfs without a size limit**, 3.9 GiB here. It is
   remounted read-only, and writing to it and to `/dev/shm` fails, so
   it holds nothing; it is a limit that rests on one mount flag.
4. **`/proc` describes the machine, not the sandbox.** Readable:
   `/proc/version` (the kernel's exact version and build),
   `/proc/cpuinfo`, `/proc/meminfo`, `/proc/stat`, `/proc/loadavg`,
   `/proc/uptime`, `/proc/partitions` and `/proc/diskstats` (the names
   and sizes of the machine's disks), `/proc/sys/kernel/random/boot_id`
   (the same for every app until a reboot: apps can tell they share a
   machine, and when it restarted), and the count of all processes of
   the machine in `/proc/loadavg`. `htop` shows the machine's load,
   memory, and uptime on its first screen. A side channel on what the
   machine does, and what an exploit of the kernel would want to know.
   `/proc/kallsyms` shows zeros for addresses, and `/proc/kcore` and
   `dmesg` are refused.
5. **`/proc/self/mountinfo` shows the path of the image on the
   machine**, such as `/home/USER/…/out/images/linux-ports/st/rootfs`, which names
   the user who runs the launcher service, and the device and file
   system type under it.
6. **`/proc/1/cmdline` is bubblewrap's command line**: the same path,
   and every argument of the sandbox. Nothing secret is in it today;
   nothing secret may ever be passed that way.
7. **The name of the machine** was visible, as `hostname` and in the
   prompt, until the contract set one with `--hostname`, which the
   launcher service passes for every app.
8. **No seccomp filter**, when this was tried. Every system call of
   the kernel could be made: the attack surface on the kernel was all
   of it, less what the missing capabilities and user namespaces
   refuse. The launcher service now installs a denylist after
   Docker's default profile on every port
   ([WireOS's design decision 40](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md#40-the-terminal-runs-under-a-seccomp-denylist-after-dockers-default-profile)),
   which leaves every call that ordinary programs make. `/proc/keys`
   lists the session keyring of the user namespace.
9. **Standard output and standard error are the launcher
   service's.** The sandbox passes them on, as the launcher service
   does for an app without a system channel. st writes its errors
   there. The shell can open them through `/proc/1/fd/1` and `2`, and
   write lines into whatever log the launcher service's output goes
   to; the links also show where that is, a path on the machine when
   it is a file. `docs/images.md` said that no descriptor but the
   socket is passed, which holds for descriptors above 2 only.
10. **`ptrace` among the app's own processes** is allowed
    (`ptrace_scope` is 0 here), st included. It gives nothing st does
    not have.
11. **Time**: the clock cannot be set, and there is no time
    namespace: the uptime and the boot time are the machine's.

`/sys` is not mounted. The environment of the shell is what st sets,
`HOME`, `USER`, `LOGNAME`, `SHELL`, `TERM`, `LANG`, `PATH`, and
`TMPDIR`, and what bash adds: nothing of the launcher service's
environment is passed.

## Tests

`tests/st/` plays the display: it starts st exactly as
`tests/run-image.sh` does, with a socket as standard input, decodes
what st sends with Python's protobuf, not with the C code under test,
keeps the scene graph while enforcing the protocol's rules, and reads
the screen back from the layers. `scripts/check.sh --images` runs it
against the image, and again with the build that has AddressSanitizer
and UBSan. It needs [uv](https://docs.astral.sh/uv/).
