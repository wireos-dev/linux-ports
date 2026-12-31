"""The tests of the port ghostty as a terminal, run by tests/images-ghostty.sh:

    uv run --with protobuf --with grpcio-tools tests/ghostty/test_terminal.py \\
        --image OUT/images/linux-ports/ghostty --proto VIEWWIRE/proto --scratch DIR \\
        [--program FILE] [--record DIR] [PATTERN]

Each test starts the port in its image, as the launcher service will,
and is the display at the other end: tests/st/display.py, which the
tests of st use too. The display sends capabilities, as ViewWire's web
display does, with the metrics of a monospace font, so that the grid is
the one those metrics give. --program starts another build of the
terminal in the image, such as the one with sanitizers. --record keeps
what the app sent in each test, as it was on the socket.
"""

import argparse
import os
import statistics
import subprocess
import sys
import time
import traceback

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "st"))
import display  # noqa: E402

PROMPT = "app@wireos:~$"
BACKGROUND = "282c34"
FOREGROUND = "ffffff"
measured = {}
# What tests/st/test_terminal.py measured for st, to compare with.
ST = {"a typed character": 96, "a line scrolled in, median": 146}


def capabilities(pb, line_height=1.1641, zero_advance=0.6021, fixed=True):
    """What a display sends: a monospace font of these metrics, at two
    pixels of the screen for each logical pixel, as the web display."""
    caps = pb.Capabilities()
    caps.features.append("keys")
    caps.features.append("pointer-buttons")
    caps.features.append("wheel-events")
    if fixed:
        caps.features.append("fixed-pitch-text")
        caps.features.append("box-drawing")
    caps.screen_pixels_per_logical_pixel = 2
    font = caps.fonts.add()
    font.family = "monospace"
    font.zero_advance = zero_advance
    font.ascent = 0.76
    font.descent = 0.24
    font.line_height = line_height
    return caps


# The cell those metrics give at 15 logical pixels: 9.03 by 17.46,
# rounded to half pixels.
CELL = (9.0, 17.5)


def equal(got, expected):
    if got != expected:
        raise AssertionError(f"expected {expected!r}, got {got!r}")


def prompt_is_last(t):
    screen = t.screen()
    return bool(screen) and screen[-1] == PROMPT


def run_at(t, text):
    """The run that starts with the text, in the last row that has one."""
    found = [run for run in t.runs() if run.text.startswith(text)]
    if not found:
        raise AssertionError(f"no run starts with {text!r}: {t.runs()}")
    return max(found, key=lambda run: run.row)


def cursor_layer(t):
    return t.scene.layers[t.scene.layers[t.scene.root].children[1]]


def test_a_prompt_appears_and_the_keyboard_is_asked_for(t):
    t.wait_text(PROMPT)
    t.settle()
    equal(t.screen(), [PROMPT])
    equal(t.cursor(), (len(PROMPT) + 1, 0))
    equal(t.scene.focus, t.scene.root)
    root = t.scene.layers[t.scene.root]
    equal(root.frame, (0.0, 0.0, 724.0, 436.0))
    equal(display.rgb(root.background), BACKGROUND)
    (run,) = t.runs()
    equal((run.fg, run.bg, run.bold), (FOREGROUND, None, False))
    row = t.scene.layers[t.scene.layers[root.children[0]].children[0]]
    item = t.scene.layers[row.children[0]]
    equal(item.font[:2], ("monospace", 15.0))
    # Fixed pitch, at the cell of the display's font.
    equal(item.cell_width, CELL[0])
    equal(row.frame[3], CELL[1])
    # The display draws box drawing and Braille to the edges of a cell
    # as tall as a row, so that they meet across rows.
    equal(item.cell_height, CELL[1])
    # The wheel and the secondary button are the terminal's.
    equal((root.wheel_events, root.suppress_context_menu), (True, True))
    # The cursor blinks by an animation, which the display plays.
    if not cursor_layer(t).blinking:
        raise AssertionError("the cursor does not blink")
    measured["first screen, a prompt"] = sum(t.sizes)


def test_typed_keys_reach_the_shell_and_its_output_is_shown(t):
    t.wait_text(PROMPT)
    t.line("echo hello")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 3, "the output and a prompt")
    equal(t.screen(), [PROMPT + " echo hello", "hello", PROMPT])
    equal(t.cursor(), (len(PROMPT) + 1, 2))
    # One character at a time: the cost of a typed character.
    t.settle()
    costs = []
    for c in "echo abc":
        before = len(t.sizes)
        t.type(c)
        t.wait(lambda: len(t.sizes) > before, "the character to be echoed")
        t.settle(0.05)
        costs.append(sum(t.sizes[before:]))
    measured["a typed character"] = statistics.median(costs)
    # A character that is not ASCII, as the key's text; Backspace; Tab.
    t.key("é", text="é")
    t.key("x", text="x")
    t.key("Backspace", code="Backspace")
    t.type("\n")
    t.wait_text("abcé")
    equal(t.screen()[-2], "abcé")
    t.type("ech\t caf\n")
    t.wait(lambda: t.screen()[-2:] == ["caf", PROMPT], "Tab to complete echo")


def test_control_c_interrupts_and_arrows_recall_history(t):
    t.wait_text(PROMPT)
    t.line("sleep 100")
    t.settle(0.3)
    t.key("c", code="KeyC", control=True)
    t.wait_text("^C")
    t.wait(lambda: prompt_is_last(t), "a prompt after the interrupt")
    t.line("echo $?")
    t.wait_text("130")
    t.line("echo first")
    t.wait(lambda: prompt_is_last(t) and "first" in t.screen()[-2], "the output")
    t.key("ArrowUp", code="ArrowUp")
    t.wait(lambda: t.screen()[-1] == PROMPT + " echo first", "the line from the history")
    t.key("ArrowUp", code="ArrowUp")
    t.wait(lambda: t.screen()[-1] == PROMPT + " echo $?", "the line before it")
    t.key("ArrowDown", code="ArrowDown")
    t.key("Home", code="Home")
    t.key("ArrowRight", code="ArrowRight")
    t.key("Delete", code="Delete")
    t.type("\n")
    t.wait(lambda: prompt_is_last(t) and t.screen()[-3] == PROMPT + " eho first", "the edited line")
    # Alt and Backspace deletes a word.
    t.type("echo one two")
    t.key("Backspace", code="Backspace", alt=True)
    t.type("x\n")
    t.wait(lambda: t.screen()[-2:] == ["one x", PROMPT], "the line without the word")
    # Control and D ends the shell, and the terminal with it.
    t.key("d", code="KeyD", control=True)
    t.wait(lambda: t.closed, "the shell to exit", timeout=5)


def test_keys_are_encoded_as_xterm_does_and_by_the_modes_of_the_terminal(t):
    t.wait_text(PROMPT)
    t.line("cat -v")
    t.settle(0.3)
    keys = [
        (dict(key="ArrowUp", code="ArrowUp"), "^[[A"),
        (dict(key="ArrowLeft", code="ArrowLeft", control=True), "^[[1;5D"),
        (dict(key="ArrowRight", code="ArrowRight", shift=True), "^[[1;2C"),
        (dict(key="Home", code="Home"), "^[[H"),
        (dict(key="End", code="End"), "^[[F"),
        (dict(key="PageUp", code="PageUp"), "^[[5~"),
        (dict(key="PageDown", code="PageDown"), "^[[6~"),
        (dict(key="Insert", code="Insert"), "^[[2~"),
        (dict(key="Delete", code="Delete"), "^[[3~"),
        (dict(key="F1", code="F1"), "^[OP"),
        (dict(key="F5", code="F5"), "^[[15~"),
        (dict(key="F12", code="F12"), "^[[24~"),
        (dict(key="Tab", code="Tab", shift=True), "^[[Z"),
        (dict(key="a", code="KeyA", text="a", alt=True), "^[a"),
        (dict(key="a", code="KeyA", control=True), "^A"),
        # Ghostty encodes this as Kitty does, as CSI u, so that a
        # program can tell it from Control and A.
        (dict(key="A", code="KeyA", control=True, shift=True), "^[[97;6u"),
        # Control and [ is Escape, as in xterm and st: the Escape of an
        # iPad's keyboard, which has no Escape key.
        (dict(key="[", code="BracketLeft", control=True), "^["),
        (dict(key=" ", code="Space", control=True), "^@"),
        (dict(key="x", code="KeyX", control=True, alt=True), "^[^X"),
        # Keys that enter nothing.
        (dict(key="Shift", code="ShiftLeft", shift=True), ""),
        (dict(key="Control", code="ControlLeft", control=True), ""),
        (dict(key="CapsLock", code="CapsLock"), ""),
        (dict(key="Dead", code="Quote"), ""),
        (dict(key="Unidentified"), ""),
        # A repeat is a key that went down again.
        (dict(key="ArrowDown", code="ArrowDown", repeat=True), "^[[B"),
        (dict(key="Escape", code="Escape"), "^["),
    ]
    expected = ""
    for arguments, sequence in keys:
        t.key(**arguments)
        expected += sequence
    t.type("\n")
    t.wait(lambda: t.text().count(expected) == 2, "the keys, as the terminal echoes them and as cat prints them")
    # In application cursor mode and application keypad mode.
    t.key("d", code="KeyD", control=True)
    t.wait(lambda: prompt_is_last(t), "a prompt")
    t.line(r"printf '\033[?1h\033='; cat -v")
    t.settle(0.3)
    t.key("ArrowUp", code="ArrowUp")
    t.key("Home", code="Home")
    t.key("Enter", code="Enter")
    t.wait(lambda: t.screen()[-2:] == ["^[OA^[OH", "^[OA^[OH"], "the keys of application cursor mode")
    # Control and I and Control and M are Tab and CR, as in xterm: cat
    # shows the Tab, and the CR ends the line, as Enter does.
    t.key("d", code="KeyD", control=True)
    t.wait(lambda: prompt_is_last(t), "a prompt")
    t.line("cat -vT")
    t.settle(0.3)
    t.key("[", code="BracketLeft", control=True)
    t.key("i", code="KeyI", control=True)
    t.key("m", code="KeyM", control=True)
    # cat prints the line only once the CR ends it.
    t.wait(lambda: "^[^I" in t.screen(), "Control and I as Tab, and Control and M as CR")
    # The Kitty keyboard protocol, which a program asks for: a key is
    # CSI code u, Escape is not a bare ESC, and Control and [, I, and M
    # are CSI u too, as Ghostty sends them, since the program reads them.
    t.key("d", code="KeyD", control=True)
    t.wait(lambda: prompt_is_last(t), "a prompt")
    t.line(r"printf '\033[>1u'; cat -v")
    t.settle(0.3)
    t.key("Escape", code="Escape")
    t.key("c", code="KeyC", control=True)
    t.key("[", code="BracketLeft", control=True)
    t.key("i", code="KeyI", control=True)
    t.key("m", code="KeyM", control=True)
    t.key("A", code="KeyA", control=True, shift=True)
    t.wait(lambda: "^[[27u^[[99;5u^[[91;5u^[[105;5u^[[109;5u^[[97;6u" in t.text(),
           "the keys of the Kitty keyboard protocol")


def test_colors_and_attributes_are_runs(t):
    t.wait_text(PROMPT)
    t.line(
        r"printf '\033[31mred\033[0m \033[1;32mbold\033[0m \033[44mblue\033[0m "
        r"\033[38;2;1;2;3mtrue\033[0m \033[38;5;208mx256\033[0m \033[7mrev\033[0m "
        r"\033[4munder\033[0m \033[3mital\033[0m \033[2mfaint\033[0m \033[8mhid\033[0m "
        r"\033[9mstruck\033[0m\n'"
    )
    t.wait_text("red bold blue true x256 rev")
    row = t.row_of("red bold blue true")
    red = run_at(t, "red")
    equal((red.bg, red.row), (None, row))
    bold = run_at(t, "bold")
    equal((bold.text, bold.col, bold.cells, bold.bold), ("bold", 4, 4, True))
    blue = run_at(t, "blue")
    equal((blue.text, blue.col, blue.fg), ("blue", 9, FOREGROUND))
    if blue.bg is None:
        raise AssertionError("the run on blue has no background")
    equal(run_at(t, "true").fg, "010203")
    equal(run_at(t, "x256").fg, "ff8700")
    equal((run_at(t, "rev").fg, run_at(t, "rev").bg), (BACKGROUND, FOREGROUND))
    equal((run_at(t, "ital").italic, run_at(t, "ital").bold), (True, False))
    # Faint is halfway to the background.
    equal(run_at(t, "faint").fg, "939599")
    # Invisible text is not drawn at all.
    if any("hid" in r.text for r in t.runs() if r.row == row):
        raise AssertionError("invisible text is drawn")
    # An underline and a strike-through are thin layers over their run.
    under = run_at(t, "under")
    lines = [r for r in t.runs() if r.row == row and not r.text and r.height <= 2]
    equal(sorted((r.col, r.cells, r.bg) for r in lines),
          [(under.col, 5, FOREGROUND), (run_at(t, "struck").col, 6, FOREGROUND)])
    # The palette can be changed: OSC 4 and 11. A run whose text stays
    # gets only its new color.
    before = len(t.sizes)
    t.line(r"printf '\033]4;1;#102030\007\033]11;rgb:40/50/60\007'; printf '\033[31mnew\033[0m\n'")
    t.wait_text("new")
    t.settle()
    equal(run_at(t, "new").fg, "102030")
    equal(run_at(t, "red").fg, "102030")
    equal(display.rgb(t.scene.layers[t.scene.root].background), "405060")
    measured["a change of the palette, bytes"] = sum(t.sizes[before:])


def test_wide_and_box_drawing_characters_stay_on_the_grid(t):
    t.wait_text(PROMPT)
    # "a中文b│c", then "──" and "é" between letters: with fixed pitch,
    # one run, whose characters the display places on the grid, the
    # wide ones on two cells.
    t.line(r"printf 'a\xe4\xb8\xad\xe6\x96\x87b\xe2\x94\x82c \xe2\x94\x80\xe2\x94\x80d\xc3\xa9e\n'")
    t.wait_text("a中文b│c ──dée")
    row = t.row_of("a中文b│c")
    runs = sorted((r.col, r.text, r.cells) for r in t.runs() if r.row == row)
    equal(runs, [(0, "a中文b│c ──dée", 14)])
    # A box, every corner and edge in its cell.
    t.line(r"printf '\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x90\n\xe2\x94\x82\xe4\xb8\x80\xe2\x94\x82\n"
           r"\xe2\x94\x94\xe2\x94\x80\xe2\x94\x98\n'")
    t.wait_text("└─┘")
    top = t.row_of("┌─┐")
    equal(t.screen()[top:top + 3], ["┌─┐", "│一│", "└─┘"])
    # A grapheme of several code points is a cell of its own, centered.
    t.line(r"printf 'e\xcc\x81x\n'")
    t.wait(lambda: any(r.text == "e\u0301" for r in t.runs()), "the accented e")
    (accent,) = [r for r in t.runs() if r.text == "e\u0301"]
    layer_ids = [i for i, layer, _, _ in t.scene.drawn() if layer.text == "e\u0301"]
    equal((accent.cells, t.scene.layers[layer_ids[0]].alignment), (1, 1))
    # The cursor on a wide character covers its two cells.
    t.line(r"printf '\033[2J\033[H\xe4\xb8\xad\033[H'; sleep 1")
    t.wait(lambda: t.cursor() == (0, 0) and t.screen()[:1] == ["中"], "the cursor on the character")
    cursor = cursor_layer(t)
    equal((cursor.frame[2], cursor.text), (2.0 * t.cell[0], "中"))


def test_scrolling_moves_the_content_and_sends_only_the_new_row(t):
    t.wait_text(PROMPT)
    t.line("for i in $(seq 1 100); do echo line $i; sleep 0.04; done")
    t.wait_text("line 30")
    start = len(t.sizes)
    layers = len(t.scene.layers)
    t.wait(lambda: prompt_is_last(t) and "line 100" in t.screen()[-2], "the last line", timeout=30)
    t.settle()
    equal(t.screen(), [f"line {i}" for i in range(78, 101)] + [PROMPT])
    sizes = t.sizes[start:]
    # A transaction for each line, give or take what arrived together.
    if not 60 <= len(sizes) <= 80:
        raise AssertionError(f"{len(sizes)} transactions for 70 lines")
    measured["a line scrolled in, median"] = statistics.median(sizes)
    measured["a line scrolled in, largest"] = max(sizes)
    if statistics.median(sizes) > 200 or max(sizes) > 400:
        raise AssertionError(f"scrolling sent {sizes}")
    # No layer was made for it: the rows that left came back in.
    if len(t.scene.layers) > layers + 1:
        raise AssertionError(f"{len(t.scene.layers)} layers after scrolling, {layers} before")
    # A burst is one transaction, or a few, and the rows are right.
    before = len(t.sizes)
    t.line("seq 1 5000")
    t.wait(lambda: prompt_is_last(t) and t.screen()[-2] == "5000", "the end of the burst", timeout=30)
    equal(t.screen(), [str(i) for i in range(4978, 5001)] + [PROMPT])
    measured["seq 1 5000, transactions"] = len(t.sizes) - before
    measured["seq 1 5000, bytes"] = sum(t.sizes[before:])
    # Far enough to move the content back to its origin, more than once.
    t.line("seq 1 60000 | tail -n 3; yes | head -n 50000 | tail -n 2")
    t.wait(lambda: prompt_is_last(t) and t.screen()[-3:-1] == ["y", "y"], "the end", timeout=60)
    content = t.scene.layers[t.scene.layers[t.scene.root].children[0]]
    if abs(content.frame[1]) > 500000:
        raise AssertionError(f"the content is at {content.frame[1]}")
    # A scroll region: the rows inside move, the others stay.
    t.line(r"printf '\033[2J\033[1;1Htop\033[24;1Hbottom\033[2;23r\033[23;1H'; "
           r"for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25; do "
           r"printf '\nregion %s' $i; done; printf '\033[r\033[12;1H'; sleep 1")
    t.wait_text("region 25")
    t.settle()
    screen = t.screen()
    equal(screen[0], "top")
    equal(screen[23], "bottom")
    equal(screen[1:23], [f"region {i}" for i in range(4, 26)])


def test_a_new_viewport_resizes_the_terminal(t):
    t.wait_text(PROMPT)
    t.line("stty size")
    t.wait_text("24 80")
    t.viewport(544, 328)
    t.settle(0.3)
    t.line("stty size")
    t.wait_text("18 60")
    equal(t.scene.layers[t.scene.root].frame, (0.0, 0.0, 544.0, 328.0))
    t.line("seq 1 40")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 18, "a screen of 18 rows")
    # A viewport of the same grid changes nothing but the root.
    t.viewport(548, 330)
    t.line("stty size")
    t.settle(0.3)
    equal(t.screen()[-2], "18 60")
    equal(t.scene.layers[t.scene.root].frame, (0.0, 0.0, 548.0, 330.0))
    # Larger than any screen, and smaller than a cell.
    t.viewport(100000, 100000)
    t.line("stty size")
    t.wait_text("120 300")
    t.viewport(3, 3)
    t.line("stty size")
    t.settle(0.3)
    t.viewport(724, 436)
    t.line("clear; stty size")
    t.wait_text("24 80")
    # Capabilities of another font: another cell, and another grid.
    message = t.pb.DisplayToApp()
    message.capabilities.CopyFrom(capabilities(t.pb, line_height=1.5, zero_advance=0.5))
    t.send(message)
    t.cell = (7.5, 22.5)
    t.settle(0.3)
    t.line("clear; stty size")
    t.wait_text("19 96")


def test_without_capabilities_the_cell_is_st_s(t):
    t.wait_text(PROMPT)
    t.line("stty size")
    t.wait_text("24 80")
    row = t.scene.layers[t.scene.layers[t.scene.layers[t.scene.root].children[0]].children[0]]
    equal(row.frame[3], 18.0)
    # A display that does not say it draws box drawing gets no cell height.
    equal(t.scene.layers[row.children[0]].cell_height, 0.0)


def test_full_screen_programs_draw_and_restore_the_screen(t):
    t.wait_text(PROMPT)
    t.line("echo before")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 3, "a prompt")
    before = t.screen()
    layers = len(t.scene.layers)

    start = len(t.sizes)
    t.line("vi")
    t.wait_text("VIM - Vi IMproved")
    t.settle()
    equal(t.screen()[1], "~")
    measured["vi, its first screen"] = sum(t.sizes[start:])
    t.type("ihello vim")
    t.key("Escape", code="Escape")
    t.wait(lambda: t.screen()[0] == "hello vim", "the text in the buffer")
    start = len(t.sizes)
    t.type(":q!\n")
    t.wait(lambda: prompt_is_last(t), "the shell's screen")
    t.settle()
    equal(t.screen(), before[:-1] + [PROMPT + " vi", PROMPT])
    measured["leaving vi"] = sum(t.sizes[start:])

    start = len(t.sizes)
    t.line("htop")
    t.wait(lambda: any("PID" in row for row in t.screen()) and "F10" in t.screen()[-1], "htop")
    t.settle(0.5)
    measured["htop, its first screen"] = sum(t.sizes[start:])
    measured["htop, layers"] = len(t.scene.layers)
    backgrounds = {run.bg for run in t.runs() if run.bg}
    if len(backgrounds) < 2 or len(t.runs()) < 40:
        raise AssertionError(f"htop is {len(t.runs())} runs with the backgrounds {backgrounds}")
    equal(t.cursor(), None)
    start = len(t.sizes)
    t.settle(2.5, timeout=4)
    measured["htop, one refresh"] = statistics.median(t.sizes[start:]) if t.sizes[start:] else 0
    t.type("q")
    t.wait(lambda: prompt_is_last(t), "the shell's screen")
    t.settle()
    equal(t.screen(), before[:-1] + [PROMPT + " vi", PROMPT + " htop", PROMPT])
    if t.cursor() is None:
        raise AssertionError("the cursor stayed hidden")

    t.line("seq 1 200 | less")
    t.wait(lambda: t.screen()[0] == "1" and t.screen()[-1] == ":", "less")
    t.key("PageDown", code="PageDown")
    t.wait(lambda: t.screen()[0] == "24", "the next page")
    t.key("ArrowUp", code="ArrowUp")
    t.wait(lambda: t.screen()[0] == "23", "a line back")
    t.type("q")
    t.wait(lambda: prompt_is_last(t), "the shell's screen")
    # The rows of the second screen are kept, off screen, and no more.
    if len(t.scene.layers) > layers + 400:
        raise AssertionError(f"{len(t.scene.layers)} layers are left, of {layers}")


def test_the_wheel_scrolls_back_through_the_scrollback(t):
    t.wait_text(PROMPT)
    t.line("seq 1 500")
    t.wait(lambda: prompt_is_last(t) and t.screen()[-2] == "500", "the end of seq")
    t.settle()
    equal(t.cursor(), (len(PROMPT) + 1, 23))
    # A line at a time: one row comes in, and the rest move with the
    # content.
    costs = []
    for i in range(10):
        before = len(t.sizes)
        t.wheel(-1)
        t.wait(lambda: t.screen()[-1] == str(500 - i), f"line {500 - i} at the bottom")
        t.settle(0.05)
        costs.append(sum(t.sizes[before:]))
    measured["a line scrolled back by the wheel, median"] = statistics.median(costs)
    if statistics.median(costs) > 200:
        raise AssertionError(f"scrolling back cost {costs}")
    equal(t.screen(), [str(i) for i in range(468, 492)])
    # Scrolled back, the cursor is not on the screen.
    equal(t.cursor(), None)
    # Pixels, as a trackpad sends them: a row is the row's height, and
    # what is less is kept for the next turn.
    t.wheel(-t.cell[1] * 2.5, mode="PIXEL")
    t.wait(lambda: t.screen()[0] == "466", "two rows back")
    t.wheel(-t.cell[1] * 0.5, mode="PIXEL")
    t.wait(lambda: t.screen()[0] == "465", "the half rows")
    # Output does not move the screen while it is scrolled back.
    t.line("echo typed while scrolled")
    t.wait(lambda: prompt_is_last(t), "the bottom again, at a key")
    t.wait_text("typed while scrolled")
    # The top of the scrollback is as far as it goes.
    t.wheel(-100000)
    t.wait(lambda: t.screen()[:2] == [PROMPT + " seq 1 500", "1"], "the top of the scrollback")
    t.wheel(100000)
    t.wait(lambda: prompt_is_last(t), "the bottom")


def test_the_wheel_is_the_cursor_keys_in_the_alternate_screen(t):
    t.wait_text(PROMPT)
    t.line("seq 1 200 | less")
    t.wait(lambda: t.screen()[0] == "1" and t.screen()[-1] == ":", "less")
    t.wheel(3)
    t.wait(lambda: t.screen()[0] == "4", "less three lines down")
    t.wheel(-t.cell[1], mode="PIXEL")
    t.wait(lambda: t.screen()[0] == "3", "less a line up")
    t.type("q")
    t.wait(lambda: prompt_is_last(t), "the shell's screen")


def test_a_program_that_asks_gets_mouse_reports(t):
    t.wait_text(PROMPT)
    # A program asks for button tracking in SGR, and prints what it reads.
    t.line(r"printf '\033[?1002h\033[?1006h'; stty -echo; cat -v")
    t.settle(0.3)
    t.click(2, 3)
    t.pointer("BUTTON_DOWN", 5, 1, button=2, buttons=4)
    t.pointer("BUTTON_UP", 5, 1, button=2)
    t.pointer("DOWN", 0, 0, buttons=1, control=True)
    t.pointer("MOVE", 1, 0, buttons=1, control=True)
    t.pointer("UP", 1, 0, control=True)
    t.wheel(-1)
    t.wheel(2, col=7, row=4)
    t.key("Enter", code="Enter")
    expected = ("^[[<0;3;4M^[[<0;3;4m^[[<2;6;2M^[[<2;6;2m^[[<16;1;1M^[[<48;2;1M^[[<16;2;1m"
                "^[[<64;1;1M^[[<65;8;5M^[[<65;8;5M")
    t.wait(lambda: expected in t.text(), "the reports")
    # Shift is the user's: it selects, and the program is told nothing.
    t.drag((0, 0), (3, 0), shift=True)
    t.settle(0.3)
    if not any(run.bg == FOREGROUND for run in t.runs()):
        raise AssertionError(f"nothing is selected: {t.runs()}")
    t.key("c", code="KeyC", control=True)
    t.wait(lambda: prompt_is_last(t), "a prompt")
    t.line(r"printf '\033[?1002l\033[?1006l'; stty echo")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) > 3, "a prompt")
    if "^[[<" in t.screen()[-2]:
        raise AssertionError("shift-drag was reported")


def test_a_tap_that_moves_a_little_selects_nothing(t):
    """A finger moves a few pixels during a tap: from the right of the
    cell of the h to the left of the next, across the cells' border,
    but less than TAP_SLOP_FALLBACK in files/wireos/input.h, used while
    the display sends no tap slop, it selects nothing. Once the display
    says that a finger's tap moves less, it is a drag that selects."""
    t.wait_text(PROMPT)
    t.line("echo hello world")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 3, "the output")
    t.settle()
    row = t.row_of("hello world")
    t.pointer("DOWN", 0, row, buttons=1, across=0.8)
    t.pointer("MOVE", 1, row, buttons=1, across=0.2)
    t.pointer("UP", 1, row, across=0.2)
    t.settle(0.3)
    equal([r.text for r in t.runs() if r.bg == FOREGROUND], [])
    message = t.pb.DisplayToApp()
    message.capabilities.CopyFrom(capabilities(t.pb))
    # Less than the cell that the press then moves, from the left half
    # of the h's cell to the left half of the next, which selects the h
    # once it drags; still less than the fallback.
    message.capabilities.touch_tap_slop = 2
    t.send(message)
    # Not a double click with the tap before.
    time.sleep(0.6)
    t.pointer("DOWN", 0, row, buttons=1, across=0.3)
    t.pointer("MOVE", 1, row, buttons=1, across=0.3)
    t.pointer("UP", 1, row, across=0.3)
    t.wait(lambda: any(run.bg == FOREGROUND for run in t.runs()), "the selection")


def test_a_drag_selects_in_the_selection_colors(t):
    t.wait_text(PROMPT)
    t.line("echo hello world")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 3, "the output")
    t.settle()
    row = t.row_of("hello world")
    before = len(t.scene.texts_set)
    # From the h to the o: the cells' colors swapped, as Ghostty's theme
    # has no selection colors.
    t.drag((0, row), (4, row))
    t.wait(lambda: any(run.bg == FOREGROUND for run in t.runs()), "the selection")
    selected = [(r.col, r.text, r.fg) for r in t.runs() if r.bg == FOREGROUND]
    equal(selected, [(0, "hello", BACKGROUND)])
    # Drawn by colors: no text is sent that a row did not have.
    if any(text not in ("hello", " world", "world") for text in t.scene.texts_set[before:]):
        raise AssertionError(f"the selection sent the texts {t.scene.texts_set[before:]}")
    # The secondary button selects nothing, and a click takes the
    # selection away.
    t.pointer("BUTTON_DOWN", 8, row, button=2, buttons=4)
    t.pointer("BUTTON_UP", 8, row, button=2)
    t.settle(0.2)
    equal([r.text for r in t.runs() if r.bg == FOREGROUND], ["hello"])
    t.click(8, row)
    t.wait(lambda: not any(run.bg == FOREGROUND for run in t.runs()), "no selection")
    # A double click selects a word, after the click before has been
    # let alone long enough not to make it a triple; and a key takes it
    # away.
    time.sleep(0.6)
    t.click(8, row)
    t.click(8, row)
    t.wait(lambda: [r.text for r in t.runs() if r.bg == FOREGROUND] == ["world"], "the word")
    t.type("x")
    t.wait(lambda: not any(run.bg == FOREGROUND for run in t.runs()), "no selection after a key")


def test_the_cursor_takes_the_shape_a_program_asks_for(t):
    t.wait_text(PROMPT)
    t.settle()
    # A steady bar, and then a blinking underline (DECSCUSR).
    t.line(r"printf '\033[6 q'")
    t.settle(0.3)
    cursor = cursor_layer(t)
    if cursor.frame[2] > 2 or cursor.blinking or cursor.opacity != 1:
        raise AssertionError(f"not a steady bar: {cursor.frame}, blinking {cursor.blinking}")
    t.line(r"printf '\033[3 q'")
    t.settle(0.3)
    cursor = cursor_layer(t)
    if cursor.frame[3] > 2 or not cursor.blinking:
        raise AssertionError(f"not a blinking underline: {cursor.frame}")
    # Hidden, and shown again.
    t.line(r"printf '\033[?25l'")
    t.settle(0.3)
    equal(t.cursor(), None)
    t.line(r"printf '\033[?25h'")
    t.settle(0.3)
    if t.cursor() is None:
        raise AssertionError("the cursor stayed hidden")


# The settings the app set with settings.set, in order, as (key, value),
# which menu_of answers on its way to the menu.
SET = []


def menu_of(t):
    """The next menu.set the app sends, answered as the launcher service
    answers it: {group label: [(id, label, checked, enabled, shortcuts)]}.
    A settings.set before it is answered too, and kept in SET."""
    request = t.system_receive()
    while request["method"] == "settings.set":
        equal(sorted(request["params"]), ["key", "value"])
        SET.append((request["params"]["key"], request["params"]["value"]))
        t.system_send({"jsonrpc": "2.0", "id": request["id"], "result": {}})
        request = t.system_receive()
    equal((request["jsonrpc"], request["method"]), ("2.0", "menu.set"))
    t.system_send({"jsonrpc": "2.0", "id": request["id"], "result": {}})
    return {
        group["label"]: [(i["id"], i["label"], i["checked"], i["enabled"], tuple(i.get("shortcuts", [])))
                         for i in group["items"]]
        for group in request["params"]["items"]
    }


def pick(t, item):
    t.system_send({"jsonrpc": "2.0", "method": "menu.picked", "params": {"id": item}})


# The theme files of the image, which main() lists.
THEMES = []


def theme(t, name):
    """Sets the theme as the Settings app does: the launcher service
    tells the app of the change."""
    t.system_send({"jsonrpc": "2.0", "method": "settings.changed",
                   "params": {"key": "theme", "value": name}})


def font_of(t):
    """The font size of the text drawn, and the cell it is drawn in."""
    sizes = {run.font_size for run in t.runs() if run.text}
    if len(sizes) != 1:
        raise AssertionError(f"text of sizes {sizes}")
    return sizes.pop()


def test_the_menu_sets_the_font_size_and_resizes_the_terminal_system(t):
    menu = menu_of(t)
    # The font size alone: the themes are chosen in the Settings app.
    equal(list(menu), ["Font Size: 15"])
    equal(menu["Font Size: 15"], [
        ("font.larger", "Larger", False, True, ("=", "+")),
        ("font.smaller", "Smaller", False, True, ("-",)),
        ("font.default", "Default", False, False, ("0",)),
    ])
    t.wait_text(PROMPT)
    t.line("stty size")
    t.wait_text("24 80")
    # Larger twice: 17 logical pixels, a cell of 10.24 by 19.79,
    # rounded to half pixels, and a grid of fewer cells.
    pick(t, "font.larger")
    equal(list(menu_of(t))[0], "Font Size: 16")
    pick(t, "font.larger")
    menu = menu_of(t)
    equal(menu["Font Size: 17"][2], ("font.default", "Default", False, True, ("0",)))
    t.cell = (10.0, 20.0)
    t.settle(0.3)
    t.line("clear; stty size")
    t.wait_text("21 72")
    equal(font_of(t), 17.0)
    row = t.scene.layers[t.scene.layers[t.scene.layers[t.scene.root].children[0]].children[0]]
    equal(row.frame[3], 20.0)
    # Smaller and Default too. With a system channel, the service
    # takes the shortcuts: Ctrl+- reaches the port as a key, and changes
    # nothing, as a key on a Mac would.
    t.key("-", code="Minus", control=True)
    pick(t, "font.smaller")
    equal(list(menu_of(t))[0], "Font Size: 16")
    pick(t, "font.default")
    equal(list(menu_of(t))[0], "Font Size: 15")
    t.cell = CELL
    t.settle(0.3)
    t.line("clear; stty size")
    t.wait_text("24 80")
    equal(font_of(t), 15.0)
    # An item it does not have changes nothing, and sends no menu.
    pick(t, "font.nonsense")
    pick(t, "font.larger")
    equal(list(menu_of(t))[0], "Font Size: 16")
    # Each pick set the user's setting, WireOS's fontSize, before the
    # menu was sent again.
    equal(SET, [("fontSize", 16), ("fontSize", 17), ("fontSize", 16), ("fontSize", 15),
                ("fontSize", 16)])
    SET.clear()
    # A change in the Settings app reaches it as an event, and sets
    # nothing back; one out of bounds, or of another type, changes
    # nothing.
    t.system_send({"jsonrpc": "2.0", "method": "settings.changed",
                   "params": {"key": "fontSize", "value": 33}})
    t.system_send({"jsonrpc": "2.0", "method": "settings.changed",
                   "params": {"key": "fontSize", "value": "20"}})
    t.system_send({"jsonrpc": "2.0", "method": "settings.changed",
                   "params": {"key": "fontSize", "value": 17}})
    equal(list(menu_of(t))[0], "Font Size: 17")
    equal(SET, [])
    t.cell = (10.0, 20.0)
    t.settle(0.3)
    equal(font_of(t), 17.0)


def test_a_theme_changes_the_colors_and_no_text_system(t):
    # Ghostty's theme files are in the image, hundreds of them.
    if len(THEMES) < 400:
        raise AssertionError(f"{len(THEMES)} theme files in the image")
    # The menu has no theme, and an item of the menu of 0.8.0 that
    # picked one picks nothing.
    equal(list(menu_of(t)), ["Font Size: 15"])
    t.wait_text(PROMPT)
    t.line(r"printf '\033[31mred\033[0m plain\n'")
    t.wait_text("red plain")
    t.settle()
    texts = len(t.scene.texts_set)
    SET.clear()
    pick(t, "theme.1")
    pick(t, "theme.next")
    # The theme is the name of the file, as the Settings app sets it.
    theme(t, "Dracula")
    equal(list(menu_of(t)), ["Font Size: 15"])
    t.settle(0.3)
    equal(display.rgb(t.scene.layers[t.scene.root].background), "282a36")
    equal(run_at(t, "red").fg, "ff5555")
    equal(run_at(t, "plain").fg, "f8f8f2")
    # The colors changed, and no layer was sent its text again.
    equal(t.scene.texts_set[texts:], [])
    # A light theme, whose cursor-text colors the character under the
    # block cursor; the same theme again changes nothing, and nor does
    # one the image has not.
    t.type("x")
    t.key("ArrowLeft", code="ArrowLeft")
    t.settle(0.3)
    texts = len(t.scene.texts_set)
    theme(t, "iTerm2 Solarized Light")
    menu_of(t)
    t.settle(0.3)
    equal(display.rgb(t.scene.layers[t.scene.root].background), "fdf6e3")
    equal(run_at(t, "plain").fg, "657b83")
    equal((cursor_layer(t).text, display.rgb(cursor_layer(t).text_color)), ("x", "eee8d5"))
    equal([text for text in t.scene.texts_set[texts:] if text != "x"], [])
    before = len(t.sizes)
    theme(t, "iTerm2 Solarized Light")
    theme(t, "No Such Theme")
    t.settle(0.3)
    equal(len(t.sizes), before)
    equal(display.rgb(t.scene.layers[t.scene.root].background), "fdf6e3")
    t.key("End", code="End")
    t.key("Backspace", code="Backspace")
    # Back to Ghostty's own colors, and a program's color still wins
    # over the theme's, as with OSC 4. A change from the Settings app
    # sets nothing back.
    theme(t, "")
    menu_of(t)
    t.settle(0.3)
    equal(display.rgb(t.scene.layers[t.scene.root].background), BACKGROUND)
    equal(SET, [])
    t.line(r"printf '\033]4;1;#102030\007'")
    t.settle(0.3)
    equal(run_at(t, "red").fg, "102030")


def test_without_a_system_channel_there_is_no_menu_and_ctrl_plus_still_works(t):
    t.wait_text(PROMPT)
    t.key("=", code="Equal", control=True)
    t.cell = (9.5, 19.0)
    t.settle(0.3)
    equal(font_of(t), 16.0)
    t.line("clear; stty size")
    t.wait_text("22 75")


def test_the_home_is_writable_and_nothing_else_is(t):
    t.wait_text(PROMPT)
    t.line("pwd; echo data > file && cat file; echo $TMPDIR; mktemp")
    t.wait_text("/home/app/tmp.")
    equal(t.screen()[1:4], ["/home/app", "data", "/home/app"])
    t.line("clear; touch /x /tmp/x /usr/x /etc/x /dev/x 2>&1 | wc -l")
    t.wait(lambda: prompt_is_last(t) and t.screen()[-2] == "5", "five refusals")
    t.line("clear; id -un; hostname; echo $SHELL $TERM $LANG $COLORTERM")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 4, "the answers")
    equal(t.screen()[:3], ["app", "wireos", "/bin/bash xterm-256color C.UTF-8 truecolor"])


def test_what_the_display_sends_is_not_trusted(t):
    t.wait_text(PROMPT)
    pb = t.pb
    # Not a message; a message too long to be an event; an empty one.
    t.send_raw(b"\x05\x00\x00\x00\xff\xff\xff\xff\xff")
    t.send_raw((100000).to_bytes(4, "little") + b"\x55" * 100000)
    t.send_raw(b"\x00\x00\x00\x00")
    # A viewport that is not a number, and one that is negative.
    for width in (float("nan"), float("inf"), -5.0, 3e9):
        message = pb.DisplayToApp()
        message.viewport.width = width
        message.viewport.height = 400
        t.send(message)
    # Capabilities that break a bound: a font of 20 ems, a ratio of 0.
    for caps in (capabilities(pb, zero_advance=20), capabilities(pb)):
        message = pb.DisplayToApp()
        message.capabilities.CopyFrom(caps)
        if caps.fonts[0].zero_advance < 1:
            message.capabilities.screen_pixels_per_logical_pixel = 0
        t.send(message)
    # Keys that break the protocol's bounds.
    for key, text in (("a", "\x1b[2J"), ("a", "\x03"), ("b" * 65, ""), ("", "x"), ("a", "c" * 65), ("\x7f", "")):
        message = pb.DisplayToApp()
        message.key.phase = pb.KeyEvent.PHASE_DOWN
        message.key.layer_id = 1
        message.key.key = key
        message.key.text = text
        t.send(message)
    message = pb.DisplayToApp()
    message.key.phase = 9
    message.key.layer_id = 1
    message.key.key = "z"
    message.key.text = "z"
    t.send(message)
    # A pointer and a gesture, which the terminal has no use for, and a
    # body of a protocol to come.
    message = pb.DisplayToApp()
    message.pointer.phase = pb.PointerEvent.PHASE_DOWN
    message.pointer.x = 10
    message.pointer.layer_id = 4000000000
    t.send(message)
    # Buttons that do not go with their phase, and wheels that break a
    # bound.
    for phase, button in ((pb.PointerEvent.PHASE_BUTTON_DOWN, 0), (pb.PointerEvent.PHASE_DOWN, 2),
                          (pb.PointerEvent.PHASE_BUTTON_UP, 40)):
        message = pb.DisplayToApp()
        message.pointer.phase = phase
        message.pointer.button = button
        t.send(message)
    for layer, delta, mode in ((0, 1.0, 1), (1, float("nan"), 1), (1, 2e6, 0), (1, 1.0, 7)):
        message = pb.DisplayToApp()
        message.wheel.layer_id = layer
        message.wheel.delta_y = delta
        message.wheel.delta_mode = mode
        t.send(message)
    message = pb.DisplayToApp()
    message.gesture.phase = pb.GestureEvent.PHASE_CHANGED
    message.gesture.value = 0.5
    t.send(message)
    t.send_raw(b"\x02\x00\x00\x00\x7a\x00")
    # A key for a layer that never had the focus is still a key.
    message = pb.DisplayToApp()
    message.key.phase = pb.KeyEvent.PHASE_DOWN
    message.key.layer_id = 123456
    message.key.key = "e"
    message.key.text = "e"
    t.send(message)
    t.line("cho still here; stty size")
    t.wait_text("still here")
    t.wait_text("24 80")
    equal(t.screen()[0], PROMPT + " echo still here; stty size")
    # A length beyond the protocol's limit ends the connection.
    t.send_raw((17 * 1024 * 1024).to_bytes(4, "little"))
    t.wait(lambda: t.closed, "the app to close", timeout=5)
    equal(t.close(), 0)


def test_a_display_that_does_not_read_does_not_stop_the_terminal(t):
    t.wait_text(PROMPT)
    t.line("yes 0123456789012345678901234567890123456789")
    t.wait_text("0123456789")
    # Nothing is read for a while: the socket fills, and the terminal
    # goes on.
    time.sleep(3)
    t.key("c", code="KeyC", control=True)
    t.wait(lambda: prompt_is_last(t), "a prompt after the interrupt", timeout=20)
    t.line("clear; echo alive")
    t.wait(lambda: t.screen() == ["alive", PROMPT], "the screen as it is now")


def test_closing_the_socket_ends_the_terminal_and_its_shell(t):
    t.wait_text(PROMPT)
    marker = f"3{os.getpid() % 100000:05d}7"
    t.line(f"sleep {marker} & sleep {marker}")
    t.settle(0.5)
    find = ["pgrep", "-f", f"^sleep {marker}$"]
    equal(len(subprocess.run(find, capture_output=True, text=True).stdout.split()), 2)
    equal(t.close(), 0)
    for _ in range(50):
        left = subprocess.run(find, capture_output=True, text=True).stdout.split()
        if not left:
            break
        time.sleep(0.1)
    equal(left, [])


def test_the_terminal_ends_when_the_shell_does(t):
    t.wait_text(PROMPT)
    t.line("exit")
    t.wait(lambda: t.closed, "the app to close", timeout=5)
    equal(t.close(), 0)


def test_fewer_rows_keep_the_cursor_s_line_in_view(t):
    """As when a soft keyboard comes up under a full screen: the rows
    that no longer fit go into the scrollback, and the cursor's line,
    the prompt after the output, stays on the last row."""
    t.wait_text(PROMPT)
    t.line("seq 1 200")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 24, "a full screen")
    t.viewport(724, 436 - 200)
    t.settle(0.5)
    t.wait(lambda: len(t.screen()) <= 13 and prompt_is_last(t), "the prompt on the last of fewer rows", 3)
    equal(t.screen()[-2], "200")


# The row of keys above a soft keyboard, as files/wireos/keybar.c lays it
# out: 44 logical pixels high, keys 48 wide, from the left edge where the
# row, 17 keys, is wider than the viewport.
ROW_HEIGHT = 44
KEY_WIDTH = 48


def test_a_soft_keyboard_brings_the_row_of_keys_whose_ctrl_locks(t):
    t.wait_text(PROMPT)
    t.line("stty size")
    t.wait_text("24 80")
    row = t.scene.layers[t.scene.root].children[2]
    equal(t.scene.layers[row].opacity, 0.0)
    # A keyboard of 300 below: the row is shown, and the grid ends
    # above it, (436 - 44 - 4) / 17.5 rows.
    t.viewport(724, 436, soft_keyboard=300)
    t.settle(0.3)
    t.line("clear; stty size")
    t.wait_text("22 80")
    equal(t.scene.layers[row].opacity, 1.0)
    equal(t.scene.layers[row].frame, (0.0, 436.0 - ROW_HEIGHT, 724.0, float(ROW_HEIGHT)))
    # Ctrl stays on for c and d, which a shell in raw mode reads as ^C
    # and ^D, and goes off when it is tapped again.
    ctrl = (KEY_WIDTH * 1.5, 436 - ROW_HEIGHT / 2)
    t.line("clear; stty raw -echo; head -c 2 | od -An -tx1; stty sane")
    t.settle(0.3)
    t.tap(*ctrl)
    t.key("c", text="c")
    t.key("d", text="d")
    t.wait_text("03 04")
    t.tap(*ctrl)
    t.line("echo plain")
    t.wait_text("plain")
    # The left arrow of the row, and Esc, are keys of the terminal: the
    # left arrow moves the cursor back over the line typed.
    t.type("echo ab")
    t.tap(KEY_WIDTH * 4.5, 436 - ROW_HEIGHT / 2)
    t.type("X\n")
    t.wait_text("aXb")
    # The keyboard goes away, and the row with it.
    t.viewport(724, 436)
    t.settle(0.3)
    t.line("clear; stty size")
    t.wait_text("24 80")
    equal(t.scene.layers[row].opacity, 0.0)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--image", required=True)
    parser.add_argument("--proto", required=True)
    parser.add_argument("--scratch", required=True)
    parser.add_argument("--program")
    parser.add_argument("--record")
    parser.add_argument("pattern", nargs="?", default="")
    arguments = parser.parse_args()

    here = os.path.dirname(os.path.abspath(__file__))
    run_image = os.path.join(here, "..", "run-image.sh")
    os.makedirs(arguments.scratch, exist_ok=True)
    if arguments.record:
        os.makedirs(arguments.record, exist_ok=True)
    protocol = display.load_protocol(arguments.proto, os.path.join(arguments.scratch, "protocol"))
    themes = os.path.join(arguments.image, "rootfs", "usr", "share", "ghostty", "themes")
    if os.path.isdir(themes):
        THEMES.extend(sorted(os.listdir(themes), key=lambda name: (name.encode().lower(), name.encode())))

    failed = 0
    tests = [(name, test) for name, test in globals().items() if name.startswith("test_") and arguments.pattern in name]
    for name, test in tests:
        log = os.path.join(arguments.scratch, name + ".log")
        plain = "without_capabilities" in name
        terminal = display.Terminal(
            protocol, run_image, arguments.image, log, program=arguments.program,
            capabilities=None if plain else capabilities(protocol),
            cell=(9, 18) if plain else CELL, animations=True, system=name.endswith("_system"),
        )
        if arguments.record:
            terminal.record = open(os.path.join(arguments.record, name + ".bin"), "wb")
        try:
            test(terminal)
            error = None
        except Exception:
            error = traceback.format_exc()
        terminal.close()
        if terminal.record:
            terminal.record.close()
        with open(log, errors="replace") as file:
            output = file.read()
        # What a sanitizer reports is a failure, whatever the test saw.
        if error is None and ("Sanitizer" in output or "runtime error" in output):
            error = "the program reported:\n"
        if error is None:
            print(f"ok      {name}")
        else:
            failed += 1
            print(f"FAILED  {name}\n{error}{output}")
    for what, value in measured.items():
        compare = f" (st: {ST[what]})" if what in ST else ""
        print(f"measured: {what}: {value}{compare}")
    print(f"{len(tests) - failed} test(s) of the terminal passed, {failed} failed.")
    sys.exit(1 if failed or not tests else 0)


if __name__ == "__main__":
    main()
