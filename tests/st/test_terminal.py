"""The tests of the port st as a terminal, run by tests/images-st.sh:

    uv run --with protobuf --with grpcio-tools tests/st/test_terminal.py \\
        --image OUT/images/linux-ports/st --proto VIEWWIRE/proto --scratch DIR \\
        [--program FILE] [--record DIR] [PATTERN]

Each test starts the port in its image, as the launcher service will,
and is the display at the other end: see display.py. --program starts
another build of st in the image, such as the one with sanitizers.
--record keeps what the app sent in each test, as it was on the socket.
"""

import argparse
import os
import statistics
import subprocess
import sys
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import display  # noqa: E402

PROMPT = "app@wireos:~$"
measured = {}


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


def test_a_prompt_appears_and_the_keyboard_is_asked_for(t):
    t.wait_text(PROMPT)
    t.settle()
    equal(t.screen(), [PROMPT])
    equal(t.cursor(), (len(PROMPT) + 1, 0))
    equal(t.scene.focus, t.scene.root)
    root = t.scene.layers[t.scene.root]
    equal(root.frame, (0.0, 0.0, 724.0, 436.0))
    equal(display.rgb(root.background), "000000")
    (run,) = t.runs()
    equal((run.fg, run.bg, run.bold), ("e5e5e5", None, False))
    font = t.scene.layers[t.scene.layers[root.children[0]].children[0]]
    font = t.scene.layers[font.children[0]].font
    equal(font[0], "monospace")
    equal(font[1], display.FONT_SIZE)
    measured["first screen, a prompt"] = sum(t.sizes)


def test_typed_keys_reach_the_shell_and_its_output_is_shown(t):
    t.wait_text(PROMPT)
    t.line("echo hello")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 3, "the output and a prompt")
    equal(t.screen(), [PROMPT + " echo hello", "hello", PROMPT])
    equal(t.cursor(), (len(PROMPT) + 1, 2))
    # One character at a time: the cost of a typed character.
    t.settle()
    for c in "echo abc":
        before = len(t.sizes)
        t.type(c)
        t.wait(lambda: len(t.sizes) > before, "the character to be echoed")
        t.settle(0.05)
    measured["a typed character"] = t.sizes[-1]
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
    t.key("Backspace", alt=True)
    t.type("x\n")
    t.wait(lambda: t.screen()[-2:] == ["one x", PROMPT], "the line without the word")
    # Control and D ends the shell, and st with it.
    t.key("d", code="KeyD", control=True)
    t.wait(lambda: t.closed, "the shell to exit", timeout=5)


def test_keys_follow_st_s_key_table_and_the_modes_of_the_terminal(t):
    t.wait_text(PROMPT)
    t.line("cat -v")
    t.settle(0.3)
    keys = [
        (dict(key="ArrowUp"), "^[[A"),
        (dict(key="ArrowLeft", control=True), "^[[1;5D"),
        (dict(key="ArrowRight", shift=True), "^[[1;2C"),
        (dict(key="Home"), "^[[H"),
        (dict(key="End"), "^[[4~"),
        (dict(key="PageUp"), "^[[5~"),
        (dict(key="PageDown"), "^[[6~"),
        (dict(key="Insert"), "^[[4h"),
        (dict(key="Delete"), "^[[P"),
        (dict(key="F1"), "^[OP"),
        (dict(key="F5"), "^[[15~"),
        (dict(key="F12"), "^[[24~"),
        (dict(key="Tab", shift=True), "^[[Z"),
        (dict(key="a", text="a", alt=True), "^[a"),
        (dict(key="a", control=True), "^A"),
        (dict(key="A", control=True, shift=True), "^A"),
        (dict(key="[", control=True), "^["),
        (dict(key=" ", control=True), "^@"),
        (dict(key="x", control=True, alt=True), "^[^X"),
        # Keys that enter nothing.
        (dict(key="Shift"), ""),
        (dict(key="Control", control=True), ""),
        (dict(key="CapsLock"), ""),
        (dict(key="Dead"), ""),
        (dict(key="Unidentified"), ""),
        # A repeat is a key that went down again.
        (dict(key="ArrowDown", repeat=True), "^[[B"),
        (dict(key="Escape"), "^["),
    ]
    expected = ""
    for arguments, sequence in keys:
        t.key(**arguments)
        expected += sequence
    t.type("\n")
    t.wait(lambda: t.text().count(expected) == 2, "the keys, as the terminal echoes them and as cat prints them")
    # In application cursor mode and application keypad mode.
    t.key("d", control=True)
    t.wait(lambda: prompt_is_last(t), "a prompt")
    t.line(r"printf '\033[?1h\033='; cat -v")
    t.settle(0.3)
    t.key("ArrowUp")
    t.key("Home")
    # With Num Lock, which st takes to be on, the keypad enters digits.
    t.key("5", text="5", code="Numpad5")
    t.key("Enter", code="NumpadEnter")
    t.wait(lambda: t.screen()[-2:] == ["^[OA^[[1~5", "^[OA^[[1~5"], "the keys of the two modes")


def test_colors_and_attributes_are_runs(t):
    t.wait_text(PROMPT)
    t.line(
        r"printf '\033[31mred\033[0m \033[1;32mbold\033[0m \033[44mblue\033[0m "
        r"\033[38;2;1;2;3mtrue\033[0m \033[38;5;208mx256\033[0m \033[7mrev\033[0m "
        r"\033[4munder\033[0m \033[3mital\033[0m \033[2mfaint\033[0m \033[8mhid\033[0m "
        r"\033[9mstruck\033[0m\n'"
    )
    t.wait_text("red bold blue true x256 rev under ital faint hid struck")
    row = t.row_of("red bold blue true")
    equal((run_at(t, "red").fg, run_at(t, "red").bg, run_at(t, "red").row), ("cd0000", None, row))
    bold = run_at(t, "bold")
    equal((bold.text, bold.col, bold.cells, bold.fg, bold.bold), ("bold", 4, 4, "00ff00", True))
    blue = run_at(t, "blue")
    equal((blue.text, blue.col, blue.fg, blue.bg), ("blue", 9, "e5e5e5", "0000ee"))
    equal(run_at(t, "true").fg, "010203")
    equal(run_at(t, "x256").fg, "ff8700")
    equal((run_at(t, "rev").fg, run_at(t, "rev").bg), ("000000", "e5e5e5"))
    equal((run_at(t, "ital").italic, run_at(t, "ital").bold), (True, False))
    equal(run_at(t, "faint").fg, "727272")
    # Invisible text is in the background's color.
    equal(run_at(t, "hid").fg, "000000")
    # An underline and a strike-through are thin layers over their run.
    under = run_at(t, "under")
    lines = [r for r in t.runs() if r.row == row and not r.text and r.height == 1]
    equal(sorted((r.col, r.cells, r.bg) for r in lines), [(under.col, 5, "e5e5e5"), (run_at(t, "struck").col, 6, "e5e5e5")])
    # The palette can be changed and asked for: OSC 4, 10, and 11.
    t.line(r"printf '\033]4;1;#102030\007\033]11;rgb:40/50/60\007'; printf '\033[31mnew\033[0m\n'")
    t.wait_text("new")
    t.settle()
    equal(run_at(t, "new").fg, "102030")
    equal(run_at(t, "red").fg, "102030")
    equal(display.rgb(t.scene.layers[t.scene.root].background), "405060")


def test_wide_and_box_drawing_characters_have_runs_of_their_own(t):
    t.wait_text(PROMPT)
    # "a中b│c", then "──" and "é" between letters.
    t.line(r"printf 'a\xe4\xb8\xadb\xe2\x94\x82c \xe2\x94\x80\xe2\x94\x80d\xc3\xa9e\n'")
    t.wait_text("a中b│c ──dée")
    row = t.row_of("a中b│c")
    runs = sorted((r.col, r.text, r.cells) for r in t.runs() if r.row == row)
    equal(
        runs,
        [(0, "a", 1), (1, "中", 2), (3, "b", 1), (4, "│", 1), (5, "c", 1),
         (7, "─", 1), (8, "─", 1), (9, "d", 1), (10, "é", 1), (11, "e", 1)],
    )
    # The cursor on a wide character covers its two cells.
    t.line(r"printf '\033[2J\033[H\xe4\xb8\xad\033[H'; sleep 1")
    t.wait(lambda: t.cursor() == (0, 0) and t.screen()[:1] == ["中"], "the cursor on the character")
    cursor = t.scene.layers[t.scene.layers[t.scene.root].children[1]]
    equal((cursor.frame[2], cursor.text), (2.0 * t.cell[0], "中"))


def test_scrolling_moves_rows_and_sends_little(t):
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
    # Control, Shift, and Page Up is st's shortcut for a larger font.
    t.key("PageUp", control=True, shift=True)
    t.cell = (12, 24)
    t.line("stty size")
    t.wait_text("18 60")
    row = t.scene.layers[t.scene.layers[t.scene.layers[t.scene.root].children[0]].children[0]]
    equal(t.scene.layers[row.children[0]].font[1], 20.0)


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
    t.key("Escape")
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
    if len(backgrounds) < 2 or len(t.runs()) < 60:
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
    t.key("PageDown")
    t.wait(lambda: t.screen()[0] == "24", "the next page")
    t.key("ArrowUp")
    t.wait(lambda: t.screen()[0] == "23", "a line back")
    t.type("q")
    t.wait(lambda: prompt_is_last(t), "the shell's screen")
    # The rows of the second screen are kept, off screen, and no more.
    if len(t.scene.layers) > layers + 400:
        raise AssertionError(f"{len(t.scene.layers)} layers are left, of {layers}")


def test_the_home_is_writable_and_nothing_else_is(t):
    t.wait_text(PROMPT)
    t.line("pwd; echo data > file && cat file; echo $TMPDIR; mktemp")
    t.wait_text("/home/app/tmp.")
    equal(t.screen()[1:4], ["/home/app", "data", "/home/app"])
    t.line("clear; touch /x /tmp/x /usr/x /etc/x /dev/x 2>&1 | wc -l")
    t.wait(lambda: prompt_is_last(t) and t.screen()[-2] == "5", "five refusals")
    # The home has a size, and a file that is larger is refused.
    t.line("clear; head -c 40000000 /dev/zero > big; echo status $?; rm big")
    t.wait_text("status 1", timeout=30)
    t.line("clear; id -un; hostname; echo $SHELL $TERM $LANG; ls /proc | grep -c '^[0-9]'")
    t.wait(lambda: prompt_is_last(t) and len(t.screen()) == 5, "the answers")
    # The shell sees bubblewrap, st, itself, and the two it started.
    equal(t.screen()[:4], ["app", "wireos", "/bin/bash st-256color C.UTF-8", "5"])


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
    # Keys that break the protocol's bounds: a control character, a
    # text that is too long, no key at all, an unknown phase.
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
    # Nothing is read for a while: the socket fills, and st goes on.
    time.sleep(3)
    t.key("c", control=True)
    t.wait(lambda: prompt_is_last(t), "a prompt after the interrupt", timeout=20)
    t.line("clear; echo alive")
    t.wait(lambda: t.screen() == ["alive", PROMPT], "the screen as it is now")


def test_closing_the_socket_ends_st_and_its_shell(t):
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


def test_st_ends_when_the_shell_does(t):
    t.wait_text(PROMPT)
    t.line("exit")
    t.wait(lambda: t.closed, "the app to close", timeout=5)
    equal(t.close(), 0)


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

    failed = 0
    tests = [(name, test) for name, test in globals().items() if name.startswith("test_") and arguments.pattern in name]
    for name, test in tests:
        log = os.path.join(arguments.scratch, name + ".log")
        terminal = display.Terminal(protocol, run_image, arguments.image, log, program=arguments.program)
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
        print(f"measured: {what}: {value}")
    print(f"{len(tests) - failed} test(s) of the terminal passed, {failed} failed.")
    sys.exit(1 if failed or not tests else 0)


if __name__ == "__main__":
    main()
