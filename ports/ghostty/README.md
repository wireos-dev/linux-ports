# ghostty

[Ghostty](https://ghostty.org) is a terminal emulator whose core,
**libghostty-vt**, is a library of its own with a C API: it parses what
the shell writes, keeps the screen and the scrollback, encodes keys as
the terminal's modes say, and gives a front end a render state to draw
from. The port builds that library and nothing else of Ghostty: not
its GTK app, not its OpenGL renderer, not its fonts. Under it is a
front end of the port's own, `files/wireos/`, in C, which shows the
render state as layers of a ViewWire scene graph and gives the
display's keys to libghostty-vt's key encoder.

What is built is a ViewWire app, `/usr/bin/ghostty-vw`: its standard
input is the socket to the display, it starts a shell on a PTY, and it
links the C library and nothing else, libghostty-vt being linked
statically. It has no window, no font, no GPU, and no pixel.

The port has no patch: Ghostty's source is built as it is, at the tag
`vt-1.1.0`, the release of libghostty-vt 1.1.0.

Why it is made so, and what else was weighed, is in
[decisions.md](decisions.md): the front end in C, the tag, the rows,
the cell, the cursor, the themes, the keys, the pointer, and the row
of keys above a soft keyboard.

| Part | What it does |
|---|---|
| `files/wireos/main.c` | The program: the PTY and the shell, the loop, the display's events, and what libghostty-vt asks of a front end (writing to the PTY, the size, `XTVERSION`, synchronized output) |
| `files/wireos/screen.c` | The render state as layers |
| `files/wireos/keys.c` | The display's `KeyEvent`, a W3C `code` and `key`, as libghostty-vt's key event, encoded by its key encoder |
| `files/wireos/settings.c` | The font size and the theme, and the menu that sets the font size |
| `files/wireos/theme.c` | Ghostty's theme files: listed, read, and parsed, all bounded |
| `files/wireos/mouse.c` | The display's pointer and wheel: mouse reports by libghostty-vt's mouse encoder, the selection by its selection gesture, and scrolling through the scrollback |
| `files/wireos/keybar.c` | The row of Esc, Ctrl, Alt, Tab, the arrows, and other keys that a soft keyboard lacks, shown above it while the display says one is up, with Ctrl, Alt, and Shift that lock until tapped again |
| `files/wireos/test.c` | The tests of the keys, the grid, the settings, the parser of theme files, the pointer and the wheel, and the row of keys, run by `make check` in the recipe, under AddressSanitizer and UBSan too |
| `files/wireos/Makefile` | Compiles the front end against libghostty-vt and [the ViewWire protocol in C](../../lib/viewwire-c/README.md), C99 with every warning an error |
| `Containerfile` | The build image: the base, a C compiler, make, nanopb, Zig 0.17.1 and the Zig packages libghostty-vt needs, and Ghostty's themes, downloaded and verified by SHA-256. The runtime image: the base, `less`, `vim-tiny`, `procps`, `htop`, `fastfetch`, and `btop`, and bash as the shell of the user `app` |
| `scripts/build.sh` | Compiles libghostty-vt with Zig, offline; builds the protocol library and runs its tests; compiles the front end, hardened as Debian compiles, and runs its tests; compiles both again with AddressSanitizer and UBSan for the image tests; installs `/usr/bin/ghostty-vw` and the themes; checks that `settings.json` is what `scripts/make-settings.sh` makes of the themes |
| `scripts/make-settings.sh` | Writes `settings.json`, the declaration of the settings, from the themes: the list of themes the Settings app offers, and a preview of each |

The upstream is `https://github.com/ghostty-org/ghostty.git`, under the
MIT license. The files of `files/` are under the MIT license too.

## What is downloaded

libghostty-vt is written in Zig, and its build fetches Zig packages.
Neither is in Debian 13 at the versions Ghostty needs, so the build
image downloads both, when `port.sh image` builds it, which is the step
that has the network:

| What | From | Verified by |
|---|---|---|
| Zig 0.17.1, for amd64 or arm64 | `https://ziglang.org/download/0.17.1/` | Its SHA-256 in the `Containerfile`, taken from ziglang.org's `index.json`, and the same as in Ghostty's `flatpak/dependencies.yml`. The minisign signature was verified with Zig's key when the hash was written down |
| The packages of libghostty-vt 1.1.0: `aro`, `highway`, `translate_c`, `uucode`, `wuffs` | `libghostty-vt-1.1.0-deps.tar.gz` of Ghostty's release | Its SHA-256 in the `Containerfile`, the one in the release's `SHA256SUMS`, whose minisign signature, and the tarball's, were verified with Ghostty's key when it was written down |
| Ghostty's themes: 1,243 files of [iTerm2-Color-Schemes](https://github.com/mbadolato/iTerm2-Color-Schemes), its release `release-20261204-190047-9ad0646`, in Ghostty's format | `https://deps.files.ghostty.org/ghostty-themes-release-20261204-190047-9ad0646.tgz`, Ghostty's copy of the release's `ghostty-themes.tgz`, which Ghostty's build fetches as the dependency `iterm2_themes` of `build.zig.zon` at `vt-1.1.0` | Its SHA-256 in the `Containerfile`, the one in Ghostty's `flatpak/zig-packages.json` at that tag. Nothing signs it |
| The license of the themes, MIT, which the archive does not carry | `LICENSE` of iTerm2-Color-Schemes at that tag, from `raw.githubusercontent.com` | Its SHA-256 in the `Containerfile`, taken when it was read |

The recipe then runs under `--network=none` as every recipe does: `zig
build --system /opt/libghostty-vt-deps` takes the packages from the
directory and fetches nothing, with a Zig cache that is empty at
first, as Ghostty's `PACKAGING-LIBGHOSTTY.md` asks of a package build.
The source is read-only to it. Each download is one file, pinned by its
SHA-256 and verified before it is unpacked, and nothing of upstream
runs while the network is on, as
[the rule of linux-ports](../../docs/images.md#what-uses-the-network)
asks.

A build from nothing takes about six minutes on a machine of 4 cores:
a minute for the build image, five for libghostty-vt, and seconds for
the front end. Building again after a change to `files/` takes seconds,
since Zig's cache is in the build directory. The runtime image is 100 MB
on disk, 83 MB of it the base; `ghostty-vw` is 2.8 MB stripped. The
themes are 5 MB of it, 577 KB of text in 1,243 files of a block each,
and `fastfetch` and `btop`, which show what the terminal draws, 4 MB.

## The screen as layers

```
root        the viewport, in the background color; it has keyboard focus
  content   every row on screen; scrolling moves it
    row     one for each row on screen, keyed by libghostty-vt's row ID
      item  a run of cells that look alike, or a line under, through, or over one
  cursor    blinks by an animation the display plays
  keybar    the row of keys above a soft keyboard, hidden without one
    strip   the keys, which a drag moves sideways
      key   one for each key, its cap and its label
```

- **A row is keyed by the identity libghostty-vt gives it**, which
  stays with the row as it moves and is never reused. A row keeps its
  layer while its identity is on screen. After a scroll, the front end
  finds by how many rows most rows moved, moves `content` by that, and
  sends a frame only for the rows that moved otherwise, as st's port
  does; the layer of the row that left is given the text of the row
  that came in, so nothing is created or removed. A line that scrolls
  in costs 156 bytes, against 146 for st; `seq 1 5000` is two
  transactions of 1.8 kB in all.
- **What a row shows is compared with what its layers show**, and only
  what differs is sent, so a row that libghostty-vt marks dirty and
  that did not change costs nothing.
- **A run is a text layer with a cell width**: cells next to each other
  with the same colors and attributes, their background as the layer's
  background. The display places each character on the grid, two cells
  for a wide one, so box drawing, CJK, and Latin text with accents are
  in one run with their neighbours and stay on the grid whatever font
  draws them. A cell joins a run when its width in libghostty-vt
  agrees with the display's, which is sure in the ranges `screen.c`
  lists; any other, and every grapheme of several code points, is a
  run of its own, centered in its cells. A run ends after 128 cells.
  Spaces in the default background have no layer.
- **The cell is the display's font's**: the `monospace` metrics of the
  display's `Capabilities`, the advance of `0` and the line height, at
  the font size, 15 logical pixels unless the menu changed it, the advance rounded to the screen's pixels and
  the line height rounded up to them. With ViewWire's web display and
  Noto Mono, whose metrics it gives as an advance of 0.600 em and a
  line of 1.170 em, that is 9 by 18. A display that sends no
  capabilities gets st's cell, 0.6 by 1.2 em, after 200 ms; one that
  sends them later gets a new grid.
- **Box drawing and Braille meet across rows.** With a display that
  has the feature `box-drawing`, a text's cell is as tall as a row
  (`Text.cell_height`), and the display draws box drawing, block
  elements, and Braille as shapes that fill the cell, so the vertical
  lines of a box and the graphs of `btop` have no gap between rows.
  It costs 5 bytes a text.
- **Bold, italic, faint, inverse, invisible, underline, strikethrough,
  and overline** are drawn: the first two by the font, the next three
  by the colors, and the last three as layers 1 pixel high (2 for a
  cell of 24 pixels or more). Underline styles are all one line. The
  256 colors, the colors of 24 bits, and OSC 4, 10, 11, and 12 work,
  as libghostty-vt resolves them.
- **The cursor** is one layer: a block with the character under it, of
  two cells on a wide character, a bar, or an underline, as `DECSCUSR`
  and the modes say. A hollow block is drawn as a block: a layer has
  no border. It blinks by an `Animate` of its opacity that repeats
  forever, which the display plays, and starts again when the cursor
  moves, as Ghostty's does while one types; that animation is 54 of the
  156 bytes a typed character costs, against 96 for st, whose cursor
  does not blink.
- **Colors.** The theme is Ghostty's default at first: background
  `#282c34`, foreground `#ffffff`, and libghostty-vt's palette. A
  change of a color, by a program or by the menu, changes the colors
  of the layers, and no text is sent again.
- **Bounds.** The grid is at most 300 by 120 cells. `content` is put
  back at the origin before it has moved 400,000 pixels, and the rows
  off screen are dropped if there are ever 40,000 layers, the limit
  being 50,000. libghostty-vt keeps 10,000 lines of scrollback.
- **Synchronized output**, mode 2026, is honored: the screen is not
  drawn while a program holds it, for at most a second.
- **A display that does not read** is not waited for: while more than
  256 KiB wait to be sent, the terminal goes on reading the shell and
  draws nothing, and draws what the screen is by then once the display
  has read. Keys are read all the while.

The window is resized by the display's `Viewport`: the grid is what
fits, libghostty-vt reflows to it, and the shell gets `SIGWINCH`.

## Keys

`KeyEvent` carries the W3C `key` and `code`, the modifiers, and the
text the key enters. libghostty-vt's key names are the W3C codes, so
`code` names the key; without one, as from a display that sends only
`key`, the key is found from `key` as a US layout has it. The text,
the modifiers, and the key unshifted go to libghostty-vt's key encoder,
which is set from the terminal's modes, and what it encodes goes to the
shell. So the keys are Ghostty's in every mode: the cursor keys and the
keypad in application mode, modifyOtherKeys, and the Kitty keyboard
protocol when a program asks for it.

Three keys are xterm's and st's, not Ghostty's, while the program has
not asked for the Kitty keyboard protocol: Ctrl+[, Ctrl+I, and Ctrl+M
send `ESC`, `Tab`, and `CR`. An iPad's keyboard, such as Logitech's
Combo Touch, has no Escape key, and Ctrl+[ is its Escape. Once a
program asks for the Kitty keyboard protocol, with any of its flags,
the three are what libghostty-vt's encoder answers, `CSI 91;5u`,
`CSI 105;5u`, and `CSI 109;5u`, as in Ghostty, since the program reads
them. Ctrl+Shift and a letter is `CSI` *code* `;6u` in every mode, as
Ghostty encodes it, so that a program can tell it from Ctrl and the
letter ([decision 7](decisions.md#7-ctrl-i-and-m-are-xterms-until-a-program-asks-for-the-kitty-keyboard-protocol)).

## The pointer and the wheel

The terminal's root asks the display for wheel events and keeps the
browser's context menu away from the secondary button. What the
pointer does follows Ghostty's surface
([decision 8](decisions.md#8-the-pointer-and-the-wheel-as-ghosttys-surface-handles-them)):

- **A program that asks for mouse reports**, with any of modes 9,
  1000, 1002, and 1003, in any format (X10, UTF-8, SGR, URxvt,
  SGR-Pixels), gets them from libghostty-vt's mouse encoder: presses
  and releases of the primary, middle, and secondary buttons, and back
  and forward as 8 and 9, drags and motion as its mode asks, once for
  each cell, with Shift, Control, Alt, and Meta, and the wheel as
  buttons 64 and 65, or 66 and 67 across, once for each line. The
  encoder works on cells of whole pixels: the display's cell rounded.
- **Shift selects** even then, unless the program asked for Shift with
  `XTSHIFTESCAPE`, as in Ghostty.
- **Otherwise the primary button selects**, by libghostty-vt's
  selection gesture: a drag selects cells, a double click a word, a
  triple click a line, and a single click takes the selection away.
  Selected cells are drawn in the theme's selection colors, or with
  their own colors swapped, as Ghostty draws them; a selection costs
  colors, not text. It stays on its text as the screen scrolls, and a
  key that sends anything takes it away. It cannot be copied: the
  protocol has no clipboard. A drag past the edge of the screen does
  not scroll.
- **The wheel scrolls the viewport** through libghostty-vt's 10,000
  lines of scrollback: a line for each line the display reports, a row
  for each row's height of pixels, the fraction kept for the next turn,
  and a screen for each page. Scrolled back, the cursor is hidden and
  output does not move the screen; a key that sends anything goes back
  to the bottom, as Ghostty's `scroll-to-bottom` does on a keystroke. A
  line scrolled back costs 100 bytes: the row that comes in, and the
  content moved by a row.
- **In the alternate screen**, which has no scrollback, the wheel is the
  cursor keys, Up and Down, once for each line, in the form the cursor
  key mode asks for, so that `less` and editors scroll, while mode 1007
  is set, as it is at first.

## The menu

WireOS gives the Terminal the permission `menu`, and so a system
channel on descriptor 3, which the port speaks with
[`lib/wireos-c`](../../lib/wireos-c/README.md). It sets the app's menu
as data, and WireOS's system UI draws it when the user taps the menu
button of the bar; the port draws no settings of its own, and its
choices are kept as WireOS's settings (below). When the user
picks an item, the launcher service tells the port which, and the port
sends the menu again as it is then. Started without a system channel,
as by `tests/run-image.sh`, it has no menu, and takes the shortcuts
below itself, with Ctrl.

- **Font Size**: Larger and Smaller, by one logical pixel from 8 to 32,
  and Default, 15. The heading says the size. The cell is worked out
  again from the display's metrics, the screen is drawn anew at the new
  grid, and the shell is told the new size, as when the viewport
  changes. The items have the shortcuts `=` and `+`, `-`, and `0`,
  which the launcher service picks them with when they are pressed
  with the modifier of the display's platform
  ([WireOS's design decision 25](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md#25-a-shortcut-is-a-key-of-a-menu-item-and-the-display-names-its-modifier)):
  Ctrl+= and Ctrl++, Ctrl+-, and Ctrl+0, as in Ghostty, and on a Mac
  Cmd+= and so on, as in Ghostty for macOS. The key is not sent to the
  shell, so Ctrl+- does not send `^_` either, except on a Mac, where
  Control is the shell's. ViewWire's web display keeps the browser
  from zooming on them.
- **No theme.** Until 0.8.1 the menu had the themes, eight of them
  and steps through all; they are chosen in WireOS's Settings app now,
  where each is shown with a preview
  ([decision 10](decisions.md#10-the-theme-is-chosen-in-the-settings-app-among-27-themes-each-with-a-preview-the-port-draws)).

## Themes

Ghostty's themes, the 1,243 files of iTerm2-Color-Schemes that Ghostty
ships, are in `/usr/share/ghostty/themes`, beside Ghostty's default
colors, which are no file
([decision 6](decisions.md#6-ghosttys-theme-files-in-the-image-and-a-menu-that-steps-through-them)).
A theme sets the terminal's default background, foreground, cursor,
the colors of the palette the file names, and the color of the
character under a block cursor (`cursor-text`); the rest of the
palette is libghostty-vt's, and a color the file does not set is
Ghostty's default. What a program set with OSC 4, 10, 11, or 12 stays.
The layers get their new colors and no text, and so does the
selection, in the theme's `selection-background` and
`selection-foreground`.

A theme file is read when it is chosen. It is `key = value` lines;
unknown keys, colors that are not `#rrggbb` or `#rgb`, and lines over
256 bytes are passed over. A file over 16 KiB, a link, or anything but
a regular file is not read; a name is listed only if it is valid UTF-8
of at most 46 bytes with no control or bidirectional formatting
character; at most 4,096 are listed.

## Settings

The font size and the theme are also WireOS's settings of the
Terminal, `fontSize` and `theme`, which the user's settings keep and
WireOS's Settings app changes
([WireOS's design decision 31](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md)).
The port declares them in [`settings.json`](settings.json), which is
copied beside the image's manifest: the size from 8 to 32, and the
theme a choice among 27 of the themes, or "", Ghostty's default
colors, which the Settings app calls "Ghostty's Colors". Each choice
carries a preview, a drawing as data that the Settings app shows as a
card: the theme's background, a prompt in its foreground, a listing in
its palette, and a selection and a cursor in their colors.
[`scripts/make-settings.sh`](scripts/make-settings.sh) writes the file from the
themes, and holds the list; the recipe refuses a `settings.json` that
is not what it makes of the build image's themes
([decision 10](decisions.md#10-the-theme-is-chosen-in-the-settings-app-among-27-themes-each-with-a-preview-the-port-draws)).

- **At start.** The launcher service writes the two, as Ghostty's
  configuration is written, to a file outside the sandbox and binds it
  read-only at `/home/app/.config/ghostty/config`:

  ```
  # Written by WireOS from the user's settings, which the Settings app changes.
  font-size = 18
  theme = "Nord"
  ```

  The port reads it as it starts, before it draws. A theme is in
  double quotes, with `\"` and `\\` for a quote and a backslash; a
  size out of bounds, a theme the image has not, a line over 1,100
  bytes, a file over 4 KiB, a link, or anything but a regular file is
  passed over, and the default stays.
- **From the menu.** WireOS also gives the Terminal the permission
  `settings`. A pick in the menu that changes the size sends
  `settings.set` with the new value, so the next Terminal starts with
  it and the Settings app shows it.
- **From the Settings app.** While the Terminal runs, a change there
  of the size or the theme arrives as `settings.changed`, and the port
  applies it, and sends the menu again.

The port reads nothing else of Ghostty's configuration; the file is
Ghostty's format so that what the service writes is what Ghostty's
own configuration would say.

## What is missing

| | |
|---|---|
| The clipboard | The protocol has no clipboard: a selection cannot be copied, nothing can be pasted, and OSC 52 is ignored |
| Scrolling by keys | Shift+PageUp and the other keys that scroll Ghostty's scrollback are sent to the shell; only the wheel scrolls |
| Title and bell | The protocol has neither: OSC 0 and 2 and `BEL` do nothing |
| Images | The Kitty graphics protocol, which libghostty-vt decodes, is not drawn |
| Fonts | One family, `monospace`, the display's; no ligatures |
| Themes | No theme of the user's own: only the files of the image. Ghostty's `theme = light:X,dark:Y`, which follows the system's appearance, has nothing to follow |
| IME and composition | What `KeyEvent.text` carries is entered; there is no preedit |
| Focus | Mode 1004 never reports: the app is not told when it loses focus |

## Known visual defects

Seen in headless Chromium with ViewWire's web display and Noto Mono.
The grid itself holds: 40 digits end at 360 logical pixels from the
border, box corners and wide characters land on their columns, and
backgrounds of adjacent rows meet without a seam.

- **With a display without the feature `box-drawing`, the vertical
  lines of a box have gaps between rows**: box-drawing characters are
  then glyphs of the display's font, 17.55 pixels high in a cell of 18.
  ViewWire's web display has the feature.
- **A character the display has no font for is a box**: with no CJK
  font installed, as in the trial, each wide character is a box in its
  two cells, and the cells after it stay in place.
- **A hollow block cursor is a block**, and every underline style is a
  single line.

## Not verified

- **The width of a cell outside the ranges that join a run.** A
  character there is a run of its own, centered in the cells
  libghostty-vt gives it; if the display gives it another number of
  cells, its glyph overlaps a neighbour or leaves a gap, but nothing
  after it moves. Emoji, which the two may count differently, were not
  compared.
- **arm64.** The hash of Zig for arm64 is in the `Containerfile`; the
  port was built on amd64 only.
