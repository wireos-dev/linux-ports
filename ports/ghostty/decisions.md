# Decisions of the port ghostty

This document records the decisions that concern the port
`linux-ports/ghostty` alone, with their rationale, in the form of
[WireOS's design decisions](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md).
Each is numbered and dated with the day the owner made it. A decision
marked **Proposed** was made by the agent that wrote it, on the day
given, and waits for the owner to confirm or change it.

The port was written while the owner was away, and these were its
proposals, in WireOS's `docs/ports.md`, until the owner decided them.
What concerns more than this port is recorded elsewhere, as
[CLAUDE.md](../../CLAUDE.md#where-decisions-are-recorded) says:

- That an image's build may download what Debian does not have, one
  file pinned by SHA-256 and verified before it is unpacked, with
  nothing of upstream running while the network is on, is a rule of
  linux-ports, in [docs/images.md](../../docs/images.md#what-uses-the-network).
- That the Terminal is `linux-ports/ghostty`, and `linux-ports/st`
  stays in linux-ports, unregistered, is a decision of WireOS:
  [design decision 24](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md#24-the-terminal-is-linux-portsghostty-and-st-stays-unregistered).
- What the protocol could gain for a terminal (box drawing to the
  cell's edges, a border on a layer, underline styles, the pointer) was
  handed to ViewWire.

## 1. A front end in C over libghostty-vt's C API

**Decided:** 2026-12-28

The front end is C99, `files/wireos/`, linked statically to
`libghostty-vt.a` and to `lib/viewwire-c` and `lib/wireos-c`, compiled
with every warning an error, and tested under AddressSanitizer and
UBSan as st's is.

libghostty-vt 1.1.0 has 31 headers of C API, about 16,000 lines with
their documentation, and some 30 example programs in C. Everything the
front end needed is there and nothing had to be patched: the render
state, with each row's dirty flag and an identity that stays with the
row; the cells' graphemes, styles, and resolved colors; the cursor; the
key encoder, set from the terminal's modes, with the Kitty keyboard
protocol and the W3C key names that ViewWire's `KeyEvent` carries; the
effects a front end gives (writing to the PTY, the size, `XTVERSION`,
synchronized output); and the default colors and the palette as
options. The static library links with gcc and the C library alone.

- **Cost:** "every row is currently marked dirty after the viewport
  scrolls" (`include/ghostty/vt/render.h`). The front end compares what
  a row shows with what its layers have, so this costs CPU, not bytes.

| Alternative | Why not |
|---|---|
| A front end in Zig that imports the module and calls `libviewwire.a` | It would reach the terminal's internals, which the C API exposes as far as a front end needs; it would put Zig into the front end, reach nanopb's C through `translate-c`, and lose the build with sanitizers |
| A front end in Zig that speaks the protocol itself | A second copy of the protocol, which [WireOS's design decision 20](https://github.com/wireos-dev/wireos/blob/main/docs/design-decisions.md#20-a-port-in-c-speaks-the-protocol-in-generated-c) avoids |

## 2. The tag `vt-1.1.0`

**Decided:** 2026-12-28

`port.toml` pins commit `58deb5fb92503433c9da25047f9e7932b0ef1a2c`, the
tag `vt-1.1.0` of 2026-12-10, the release of libghostty-vt 1.1.0, with
the SHA-256 of its tree as every port has.

**Rationale.** A released tag has an archive of its Zig packages,
signed, which a commit of `main` has not, and an API that upstream
released. Moving on is `port.sh rebase ghostty COMMIT` and the new
hashes of what the `Containerfile` downloads.

| Alternative | Why not |
|---|---|
| A commit of `main` | No signed archive of its packages, so `zig build --fetch` over the source with the network on, which [the rule](../../docs/images.md#what-uses-the-network) refuses; and an API that may change |

## 3. Rows keyed by libghostty-vt's identity, and scrolling by the container

**Decided:** 2026-12-28

As in st's port, `content` holds the rows and moves when the screen
scrolls, and a row's frame is sent only when it moved otherwise. A row
keeps its layer while libghostty-vt's identity of it is on screen, and
**the row that comes in takes the layer of the row that left**, which
is then given the new text: nothing is created or removed.

Measured: a new layer for each row, from a pool of two for each row of
the screen, cost 185 bytes a scrolled line, since the content's list of
children changes each time; reusing the layer that left costs 151,
against 146 for st. No text of a row that stays on screen is sent
again.

- **Cost:** a row that comes back, as when a full-screen program exits,
  is drawn again: leaving vi is about 500 bytes.

| Alternative | Why not |
|---|---|
| A new layer for each row that comes in | 185 bytes a line instead of 151 |
| Keeping the layers of rows that left, to show them again when they come back | Memory for rows that may never come back, and bookkeeping for a case that costs 500 bytes |

## 4. The cell from the display's capabilities

**Decided:** 2026-12-28

The cell is the display's `monospace` advance of `0` and its line
height at the font size, the first rounded to a whole pixel of the
screen and the second rounded up to one: 9 by 18 at 15 logical pixels
with the web display's Noto Mono. The program waits for `Capabilities`
after the first `Viewport`, **at most 200 ms**, then uses st's 0.6 by
1.2 em; a later `Capabilities` gives a new grid. Without the feature
`fixed-pitch-text`, only ASCII joins a run.

| Alternative | Why not |
|---|---|
| Whole logical pixels always, as st | The same with this font, and a row taller than the font's line where a ratio of 2 allows a half pixel |
| No wait: st's cell until the capabilities come | The first screen drawn twice, at two grids |

## 5. The cursor blinks on the display, and starts again when it moves

**Decided:** 2026-12-28

The cursor's opacity is an `Animate` from 1 to 0 over 1,200 ms with
keyframes that make it a step, repeated forever, which the display
plays. It is sent again when the cursor moves, so that a cursor that
moves shows at once, as Ghostty's does while one types.

- **Cost:** 54 bytes of the 150 a typed character costs; st's cursor
  does not blink, and a character costs it 96.

| Alternative | Why not |
|---|---|
| Not starting it again | About 96 bytes a character, but a cursor that may be hidden for up to 600 ms after a key |
| Starting it again on keys only, not on output | Less for programs that move the cursor, the same for typing; a cursor moved by a program would be hidden at times |
| A property in the protocol that restarts a layer's animations | Fewer bytes, but a change of ViewWire for one app; it can come later |

## 6. Ghostty's theme files, in the image, and a menu that steps through them

**Decided:** 2026-12-28

The themes are **Ghostty's own**: the 1,243 files of
[iTerm2-Color-Schemes](https://github.com/mbadolato/iTerm2-Color-Schemes)
in Ghostty's format, which Ghostty's build fetches at `vt-1.1.0` as the
dependency `iterm2_themes` of `build.zig.zon` and installs with
`-Demit-themes` (the themes are not part of libghostty-vt). The build
image downloads the archive Ghostty fetches,
`ghostty-themes-release-20261204-190047-9ad0646.tgz` from Ghostty's
`deps.files.ghostty.org`, at the SHA-256 that Ghostty's
`flatpak/zig-packages.json` gives, and the collection's `LICENSE`, MIT,
which the archive does not carry, at its own SHA-256, as
[the rule](../../docs/images.md#what-uses-the-network) asks. The recipe
installs them in `/usr/share/ghostty/themes` and
`/usr/share/doc/ghostty-themes/LICENSE`. The license covers the
collection; each theme's copyright stays with its author, as the
license says.

The front end parses a file when it is picked: `background`,
`foreground`, `cursor-color`, `cursor-text`, `selection-background`,
`selection-foreground`, and `palette = N=#rrggbb`; it passes over
unknown keys and malformed lines. Everything about a file is bounded:
16 KiB, lines of 256 bytes, regular files only, not through a link, and
names that can be labels, at most 4,096.

**The menu**, until 0.8.1, when [decision 10](#10-the-theme-is-chosen-in-the-settings-app-among-27-themes-each-with-a-preview-the-port-draws)
took the themes out of it. A menu holds at most 64 items in two
levels, and the system UI does not scroll it, so it cannot list 1,243
themes:

- **Theme:** *name*: a radio group whose heading names the theme in
  use, with eight widely used themes: Ghostty's default colors, which
  are no file, Dracula, Nord, Solarized Dark, Solarized Light,
  Catppuccin Mocha, Gruvbox Dark, and Tokyo Night.
- **All Themes:** *n* **of 1244**: Next, Previous, Next Letter, and
  Previous Letter, which step through every theme from A to Z,
  whatever the case, and wrap around; each item names the theme it goes
  to, as "Next: Dracula+".

With the font size, that is 15 items, some 590 logical pixels high,
which an iPad's screen holds. The five themes that were built in are
now the files of those names (Solarized is `iTerm2 Solarized Dark` and
`iTerm2 Solarized Light`), and Ghostty's default colors stay the first.

- **Cost:** 5 MB of the image: 577 KB of text, in 1,243 files of a
  block each.
- **Cost:** finding one theme of 1,243 is many steps; Next Letter makes
  it tens, not hundreds.

| Alternative | Why not |
|---|---|
| The five themes built in, as before | The owner chose Ghostty's own themes |
| The themes compiled into the program | 577 KB more of a binary, and a theme file is data that a user may one day add to |
| A list of 60 themes, the most the menu holds | Taller than any screen, as the system UI does not scroll; and still not all |
| A submenu for each letter | The menu has two levels, and its first is the groups |
| A theme of the user's own, from the home | The home is a tmpfs, and nothing is kept ([WireOS's open question 9](https://github.com/wireos-dev/wireos/blob/main/docs/open-questions.md)) |

## 7. Ctrl+[, I, and M are xterm's until a program asks for the Kitty keyboard protocol

**Decided:** 2026-12-28

While the program in the terminal has not asked for the Kitty keyboard
protocol, Ctrl+[, Ctrl+I, and Ctrl+M send `ESC`, `Tab`, and `CR`, as st
and xterm do. Once it has, with any of its flags, they are what
libghostty-vt's key encoder answers, `CSI 91;5u`, `CSI 105;5u`, and
`CSI 109;5u`, as in Ghostty. Ctrl+Shift and a letter is `CSI` *code*
`;6u` in every mode, as Ghostty encodes it. Every other key is the
encoder's.

**The owner's reason.** iPad keyboards such as Logitech's Combo Touch
have no Escape key, and Ctrl+[ is their Escape. Ghostty sends CSI u for
it in every mode, which a shell or vi that has not asked for the Kitty
keyboard protocol does not read as Escape. A program that asks for the
protocol reads CSI u, and gets it.

Tested by `test_keys_are_encoded_by_the_terminal_s_modes` and
`test_kitty_keyboard_protocol_takes_the_three_keys` in
`files/wireos/test.c`, and by
`test_keys_are_encoded_as_xterm_does_and_by_the_modes_of_the_terminal`
in `tests/ghostty/test_terminal.py`.

| Alternative | Why not |
|---|---|
| Ghostty's encoding in every mode (option A), as the port had | Ctrl+[ is not Escape for a program that reads legacy keys, and an iPad's keyboard has no other |
| xterm's bytes for the three in every mode | A program that asked for the Kitty keyboard protocol could not tell Ctrl+[ from Escape, which is what it asked for |

## 8. The pointer and the wheel, as Ghostty's surface handles them

**Decided:** 2026-12-29

ViewWire's display now reports every pointer button, the modifiers,
and wheels. The port takes them as Ghostty's `Surface.zig` does, with
libghostty-vt doing the work:

- **Mouse reports.** While a program has asked for any mouse tracking,
  presses, releases, drags, motion, and the wheel go to it, encoded by
  libghostty-vt's mouse encoder from the terminal's modes, motion once
  for each cell. Buttons are numbered as xterm numbers them: W3C's back
  and forward are 8 and 9. The wheel is a press of 64 or 65 (66 or 67
  across) for each line. Shift bypasses reporting to select, unless the
  program asked for Shift with `XTSHIFTESCAPE`.
- **Selection.** Otherwise the primary button selects through
  libghostty-vt's selection gesture: cells by a drag, a word by a
  double click, a line by a triple, within 500 ms and 6 pixels; a single
  click clears it. Selected cells are drawn in the theme's selection
  colors, or their own swapped, by the colors of the runs, as Ghostty's
  renderer does; a key that sends anything clears it
  (`selection-clear-on-typing`). Other buttons select nothing.
- **The wheel.** In the alternate screen without reports and with mode
  1007, as it is at first, the wheel sends Up or Down for each line, in
  the cursor key mode's form. Otherwise it scrolls the viewport: lines
  as the display reports them, pixels divided by the row's height with
  the fraction kept, pages as the screen's rows. Scrolled back, output
  leaves the viewport where it is, and a key that sends anything
  scrolls to the bottom (`scroll-to-bottom = keystroke, no-output`,
  Ghostty's default).

**Rationale.** The terminal is Ghostty's core, and its users expect
Ghostty's behavior; libghostty-vt's C API has the mouse encoder, the
selection gesture, the per-row selection of the render state, and
viewport scrolling, so the port adds 400 lines of mapping and no
encoding of its own. Measured with the tests' display: a line
scrolled back by the wheel costs 100 bytes, the row that comes in and
the content's frame, against 156 for a line scrolled in by output,
which also moves the cursor.

- **Cost:** the selection cannot be copied: the protocol has no
  clipboard (WireOS's TODO). The encoder and the gesture take whole
  pixels, so positions are mapped onto cells of the display's cell
  rounded; SGR-Pixels reports positions on that grid, not the
  display's. A drag beyond the screen's edge stops at the edge and does
  not autoscroll, and Shift+PageUp does not scroll.

Tested by `test_the_wheel_scrolls_the_scrollback`,
`test_the_wheel_is_the_cursor_keys_in_the_alternate_screen`,
`test_a_program_that_asks_gets_mouse_reports`, and
`test_the_primary_button_selects` in `files/wireos/test.c`, and by
`test_the_wheel_scrolls_back_through_the_scrollback`,
`test_the_wheel_is_the_cursor_keys_in_the_alternate_screen`,
`test_a_program_that_asks_gets_mouse_reports`, and
`test_a_drag_selects_in_the_selection_colors` in
`tests/ghostty/test_terminal.py`.

| Alternative | Why not |
|---|---|
| Encoding SGR reports in the port | libghostty-vt's encoder knows every format and mode, and the deduplication of motion by cell |
| A highlight layer for each selected run | More layers and bytes than recoloring the runs, which the port compares and sends only where they differ; and not how Ghostty draws a selection |
| Ghostty's discrete multiplier of 3 lines a notch | The display reports pixels for most wheels (100 a notch in Chromium, some 5.7 rows) and lines for others (3 a notch in Firefox) already scaled; multiplying again would scroll too far |
| Output scrolling to the bottom | Not Ghostty's default; reading back while a build runs would be impossible |

## 9. The cell is as tall as a row on a display that draws box drawing

**Decided:** 2026-12-29

With the feature `box-drawing`, every text gets `Text.cell_height`, the
row's height, and the display draws box drawing, blocks, and Braille as
shapes that fill it, meeting across rows. Without the feature, the
text has no cell height, as before.

- **Cost:** 5 bytes a text: a typed character is 156 bytes, a line
  scrolled in 156.

| Alternative | Why not |
|---|---|
| A cell height only on runs that hold box drawing or Braille | A run's height would change with its text, and a row's runs would center their glyphs differently |


## 10. The theme is chosen in the Settings app, among 27 themes, each with a preview the port draws

**Decided:** 2026-12-29

The menu of decision 6 was hard to choose from: a theme is known by
its colors, not its name, and stepping through 1,244 names shows none
of them. The theme is chosen in WireOS's Settings app instead, and the
menu keeps the font size alone.

- **A list, chosen by the owner.** `theme` is an `enum` of 28 choices,
  not `enumFrom` of every file: Ghostty's default colors, then the
  themes of Mac Terminal's profiles (Apple Classic, Homebrew, Man Page,
  Novel, Ocean, Red Sands, Grass, Pro), the dark themes most used
  (Dracula, Nord, Gruvbox Dark, Catppuccin Mocha, TokyoNight, One Half
  Dark, iTerm2 Solarized Dark, Monokai Pro, Rose Pine, Kanagawa Wave,
  GitHub Dark, Night Owl, Everforest Dark Hard, Tomorrow Night), and
  light ones (Gruvbox Light, Catppuccin Latte, iTerm2 Solarized Light,
  Rose Pine Dawn, GitHub Light Default). Every theme stays in the image,
  and the port still applies any of them that its settings file names;
  offering all of them is WireOS's TODO.
- **A preview of each, drawn by the port as data.** Each choice carries
  a drawing in WireOS's format of previews, rectangles and lines of
  text in fractions of a frame of 4:3, which the Settings app shows as
  a card with no knowledge of terminals: the theme's background as the
  frame; `user$ ls` in its foreground; a listing whose words are in the
  first seven colors of its palette (`docs` blue, `lib` cyan, `run`
  green, `todo` red, `notes` yellow, `art` magenta); and `user$` with
  `vim` selected in the selection colors, before a cursor in the
  cursor color. What a theme does not set is Ghostty's: a selection
  inverts the foreground and the background. `scripts/make-settings.sh`
  writes `settings.json` from the themes, and the recipe refuses a
  `settings.json` that is not what it makes of the build image's
  themes, so that a preview is always of the theme the image has.
- **Cost:** 26 KB of the declaration, which is read whole and may be
  at most 32 KiB; a preview is some 900 bytes.
- **Cost:** `settings.json` is generated and committed, and must be
  made again when the list or the themes change.

| Alternative | Why not |
|---|---|
| Keeping the theme in the menu, with fewer items | A menu shows names, not colors, and does not scroll |
| A pane of the port's own, embedded in the Settings app | WireOS considered and set it aside: the port would have to run to show its settings, in C, through a mechanism of composition the system does not have, and look unlike the rest; open question 11 of WireOS |
| A picture of each theme, made by the port | ViewWire's display cannot yet show a picture an app made; a drawing as data is small and checked |
| Writing `settings.json` in the recipe, uncommitted | The image's export would take the declaration from the build, not the port; a committed file is reviewed, and the recipe checks it |
| A row of the palette as colored circles | The owner chose text, as a terminal shows it |

## 11. A row of terminal keys above a soft keyboard, drawn by the Terminal, with modifiers that lock

**Decided:** 2026-12-31, by the owner: the row, and that its modifiers
lock as Termius's do. Where it is drawn, its keys, and how a finger
works it were proposed by the agent that wrote it, the same day.

While a soft keyboard is up, which the display reports in the viewport
([ViewWire's design decision 37](https://github.com/wireos-dev/viewwire/blob/main/docs/design-decisions.md#37-the-display-reports-when-a-soft-keyboard-is-shown-or-hidden-and-its-height)),
the Terminal draws a row of keys, 44 points high, at the bottom of its
screen, and the grid ends above it, so that the cursor's line stays in
view. Its keys, in order: Esc, Ctrl, Alt, Tab, the four arrows, Shift,
`|`, `~`, `/`, `-`, Home, End, PgUp, PgDn. Each is 48 points wide; the
first eight fit an iPhone's 390 points, all of them an iPad's, and
where the row is wider than the screen a finger drags it sideways. A
key acts when the finger is lifted, unless it dragged; an arrow, PgUp,
and PgDn held repeat, as the X server's autorepeat does.

Ctrl, Alt, and Shift lock: a tap turns one on, its cap turns blue, and
it applies to every key that follows, from the row or the soft
keyboard, until it is tapped again. Ctrl, then c and d, sends `^C` and
`^D`. The row going away with the keyboard turns them all off.

A key of the row is a key event, as the display's are, encoded by
libghostty-vt's key encoder, so that the arrows follow application
cursor mode and the Kitty keyboard protocol with no sequence written in
the port.

**The owner's reason.** A soft keyboard has no Esc, Ctrl, Tab, or
arrows, so the Terminal could not be used on an iPad without a
keyboard. Termius's modifiers lock by default, and a user of a terminal
on an iPad expects them to.

Tested by the four `test_..._row...` and
`test_a_modifier_stays_on_until_it_is_tapped_again` tests in
`files/wireos/test.c`, by
`test_a_soft_keyboard_brings_the_row_of_keys_whose_ctrl_locks` in
`tests/ghostty/test_terminal.py`, and by WireOS's
`scripts/test-onscreen-keyboard.py`, which taps the row in Chromium.

| Alternative | Why not |
|---|---|
| The web display draws the row | The keys of one kind of app in every display, which cannot know the terminal's modes ([ViewWire's design decision 37](https://github.com/wireos-dev/viewwire/blob/main/docs/design-decisions.md#37-the-display-reports-when-a-soft-keyboard-is-shown-or-hidden-and-its-height)) |
| A modifier for the next key only, locked by a double tap, as in Blink | The owner chose Termius's way: a user types several control keys in a row, such as `^X^S` |
| The row always shown on a touch screen | With a physical keyboard it takes a line of the screen for keys the user has |
| Pages of keys behind a key that turns them | One more tap for the keys of the second page; a drag reaches them as quickly and shows where they are |
