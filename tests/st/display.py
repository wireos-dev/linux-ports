"""A display for the tests of the terminals, st and ghostty: the other
end of the socket.

It starts the port as the launcher service of WireOS will, with
tests/run-image.sh, and plays the display's part: it sends the viewport,
the keys, the pointer, and the wheel, decodes what the app sends, and applies it to a model of
the scene graph that enforces the protocol's rules of validity. The
screen is read back from the layers, as a display would draw them.

Nothing here shares code with the port. The messages are decoded by
Google's protobuf for Python, with classes that protoc generates from
ViewWire's .proto file when the tests start.
"""

import json
import math
import os
import select
import socket
import struct
import subprocess
import sys
import time
import unicodedata

MAX_MESSAGE = 16 * 1024 * 1024
MAX_LAYERS = 50_000
MAX_NUMBER = 1_000_000
MAX_ANCESTORS = 256
MAX_TEXT = 4096

# The grid of the ports: their border, and, without capabilities, a
# cell of 0.6 by 1.2 em.
BORDER = 2
FONT_SIZE = 15


def load_protocol(proto_dir, out_dir):
    """Generates the classes of the protocol and returns their module."""
    from grpc_tools import protoc

    os.makedirs(out_dir, exist_ok=True)
    status = protoc.main(
        ["protoc", f"-I{proto_dir}", f"--python_out={out_dir}", "viewwire/v1/viewwire.proto"]
    )
    if status != 0:
        raise RuntimeError("protoc failed on ViewWire's .proto file")
    sys.path.insert(0, out_dir)
    from viewwire.v1 import viewwire_pb2

    return viewwire_pb2


class Invalid(Exception):
    """A transaction that a display rejects."""


class Layer:
    def __init__(self):
        self.frame = (0.0, 0.0, 0.0, 0.0)
        self.opacity = 1.0
        self.background = None
        self.text = ""
        self.font = ("", 0.0, 0, False)
        self.text_color = (0.0, 0.0, 0.0, 1.0)
        self.cell_width = 0.0
        self.cell_height = 0.0
        self.alignment = 0
        self.wheel_events = False
        self.suppress_context_menu = False
        self.children = []
        self.parent = None
        # Whether an animation of the opacity repeats without end: a
        # cursor that blinks.
        self.blinking = False


def _number(value, what):
    if not math.isfinite(value) or abs(value) > MAX_NUMBER:
        raise Invalid(f"{what} is {value}")
    return value


def _color(message, what):
    for name in ("red", "green", "blue"):
        if not 0 <= _number(getattr(message, name), what) <= 16:
            raise Invalid(f"{what}.{name} is out of range")
    if not 0 <= _number(message.alpha, what) <= 1:
        raise Invalid(f"{what}.alpha is out of range")
    return (message.red, message.green, message.blue, message.alpha)


class Scene:
    """The scene graph of a display, and the protocol's validation."""

    # What the terminal has no reason to send: seeing one is a failure.
    UNEXPECTED = (
        "transform", "child_perspective", "backface_visible", "shadow", "child_light",
        "background_gradient", "blend_mode", "subtree_effect",
        "background_image", "pointer_transparent",
    )

    def __init__(self, animations=False):
        self.layers = {}
        self.root = 0
        self.focus = 0
        # Whether the app may animate, as ghostty's cursor does.
        self.animations = animations
        # Each text a layer was given, in order: what a change of colors
        # alone must not add to.
        self.texts_set = []

    def apply(self, transaction):
        for operation in transaction.operations:
            kind = operation.WhichOneof("kind")
            if kind == "set_layer":
                self._set_layer(operation.set_layer)
            elif kind == "remove_layer":
                self._remove(operation.remove_layer.id)
            elif kind == "set_root":
                if operation.set_root.id and operation.set_root.id not in self.layers:
                    raise Invalid(f"the root {operation.set_root.id} does not exist")
                self.root = operation.set_root.id
            elif kind == "animate" and self.animations:
                self._animate(operation.animate)
            elif kind == "set_keyboard_focus":
                layer = operation.set_keyboard_focus.layer_id
                if layer and layer not in self.layers:
                    raise Invalid(f"the focus {layer} does not exist")
                self.focus = layer
            else:
                raise Invalid(f"an operation the terminal does not use: {kind}")

    def _set_layer(self, message):
        if message.id == 0:
            raise Invalid("a layer with ID 0")
        layer = self.layers.get(message.id)
        if layer is None:
            if len(self.layers) >= MAX_LAYERS:
                raise Invalid("more than 50,000 layers")
            layer = self.layers[message.id] = Layer()
        if message.HasField("properties"):
            self._set_properties(layer, message.properties)
        if message.HasField("children"):
            self._set_children(message.id, layer, list(message.children.ids))

    def _animate(self, message):
        layer = self.layers.get(message.layer_id)
        if layer is None:
            raise Invalid(f"animating layer {message.layer_id}, which does not exist")
        if [f[0].name for f in message.to.ListFields()] != ["opacity"]:
            raise Invalid("an animation of something other than the opacity")
        offsets = [frame.offset for frame in message.keyframes]
        if any(not 0 < o < 1 for o in offsets) or offsets != sorted(set(offsets)):
            raise Invalid(f"keyframes at {offsets}")
        for frame in message.keyframes:
            if [f[0].name for f in frame.values.ListFields()] != ["opacity"]:
                raise Invalid("a keyframe that sets other than the opacity")
            if not 0 <= _number(frame.values.opacity, "opacity") <= 1:
                raise Invalid("opacity is out of range")
        # The layer's value is the end value at once (rule 1); the
        # animation shows it now and again.
        layer.opacity = message.to.opacity
        layer.blinking = message.repeat_forever

    def _set_properties(self, layer, props):
        for name in self.UNEXPECTED:
            if props.HasField(name):
                raise Invalid(f"a property the terminal does not use: {name}")
        if props.HasField("frame"):
            frame = props.frame
            values = tuple(_number(v, "frame") for v in (frame.x, frame.y, frame.width, frame.height))
            if values[2] < 0 or values[3] < 0:
                raise Invalid("a frame of negative size")
            layer.frame = values
        if props.HasField("opacity"):
            if not 0 <= _number(props.opacity, "opacity") <= 1:
                raise Invalid("opacity is out of range")
            layer.opacity = props.opacity
            # Setting a property cancels its animation.
            layer.blinking = False
        if props.HasField("background_color"):
            layer.background = _color(props.background_color, "background_color")
        if props.HasField("wheel_events"):
            layer.wheel_events = props.wheel_events
        if props.HasField("suppress_context_menu"):
            layer.suppress_context_menu = props.suppress_context_menu
        if props.HasField("text_color"):
            layer.text_color = _color(props.text_color, "text_color")
        if props.HasField("text"):
            text = props.text
            if len(text.content.encode()) > MAX_TEXT:
                raise Invalid("text of more than 4096 bytes")
            family = text.font.family
            if len(family) > 64 or not all(c.isascii() and (c.isalnum() or c in " -") for c in family):
                raise Invalid(f"the font family {family!r}")
            if not 0 <= _number(text.font.size, "font size") <= 1024:
                raise Invalid("a font size out of range")
            if text.font.weight > 1000:
                raise Invalid("a font weight above 1000")
            if not 0 <= _number(text.cell_width, "cell width") <= 1024:
                raise Invalid("a cell width out of range")
            if not 0 <= _number(text.cell_height, "cell height") <= 1024:
                raise Invalid("a cell height out of range")
            if text.cell_height and not text.cell_width:
                raise Invalid("a cell height without a cell width")
            self.texts_set.append(text.content)
            layer.text = text.content
            layer.font = (family, text.font.size, text.font.weight, text.font.italic)
            layer.cell_width = text.cell_width
            layer.cell_height = text.cell_height
            layer.alignment = text.horizontal_alignment

    def _set_children(self, layer_id, layer, ids):
        if len(set(ids)) != len(ids):
            raise Invalid(f"layer {layer_id} lists a child twice")
        ancestors = set()
        at = layer_id
        while at is not None:
            ancestors.add(at)
            at = self.layers[at].parent
        if len(ancestors) - 1 > MAX_ANCESTORS:
            raise Invalid("children on a layer with more than 256 ancestors")
        for child in ids:
            if child not in self.layers:
                raise Invalid(f"layer {layer_id} lists the child {child}, which does not exist")
            if child in ancestors:
                raise Invalid(f"layer {child} would be its own ancestor")
        for child in layer.children:
            self.layers[child].parent = None
        for child in ids:
            old = self.layers[child].parent
            if old is not None and old != layer_id:
                self.layers[old].children.remove(child)
            self.layers[child].parent = layer_id
        layer.children = ids

    def _remove(self, layer_id):
        layer = self.layers.get(layer_id)
        if layer is None:
            raise Invalid(f"removing layer {layer_id}, which does not exist")
        if layer.parent is not None:
            self.layers[layer.parent].children.remove(layer_id)
        pending = [layer_id]
        while pending:
            at = pending.pop()
            pending.extend(self.layers[at].children)
            del self.layers[at]
            if self.root == at:
                self.root = 0
            if self.focus == at:
                self.focus = 0

    def drawn(self, layer_id=None, x=0.0, y=0.0):
        """Every layer under the root that is drawn, with its position on
        screen: (id, layer, x, y), in the order they are drawn."""
        if layer_id is None:
            layer_id = self.root
        if not layer_id:
            return
        layer = self.layers[layer_id]
        if layer.opacity == 0 and not layer.blinking:
            return
        x += layer.frame[0]
        y += layer.frame[1]
        yield layer_id, layer, x, y
        for child in layer.children:
            yield from self.drawn(child, x, y)


def cells_of(text):
    """How many cells of a terminal a text takes."""
    return sum(2 if unicodedata.east_asian_width(c) in "WF" else 1 for c in text)


def rgb(color):
    """A color as 'rrggbb'."""
    return "".join(f"{round(c * 255):02x}" for c in color[:3])


class Run:
    """A run of cells of one look, as the port sends it."""

    def __init__(self, row, col, cells, layer):
        self.row = row
        self.col = col
        self.text = layer.text
        self.cells = cells
        self.fg = rgb(layer.text_color)
        self.bg = rgb(layer.background) if layer.background and layer.background[3] else None
        self.bold = layer.font[2] >= 700
        self.italic = layer.font[3]
        self.font_size = layer.font[1]
        self.height = layer.frame[3]

    def __repr__(self):
        return f"Run({self.row},{self.col} {self.text!r} cells={self.cells} fg={self.fg} bg={self.bg})"


class Terminal:
    """The port st, started in its image, and the display it talks to."""

    def __init__(self, protocol, run_image, image, log, width=724, height=436, program=None,
                 capabilities=None, cell=(9, 18), animations=False, system=False):
        self.pb = protocol
        self.scene = Scene(animations)
        # A cell, in logical pixels: without capabilities, 0.6 by 1.2 em.
        self.cell = cell
        self.sizes = []  # the length of each message of the app
        self.record = None
        self.buffer = b""
        self.closed = False
        ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
        env = dict(os.environ)
        if program:
            env["IMAGE_REPLACE_PROGRAM"] = program
        self.log = open(log, "wb")
        command = [run_image, image]
        stdout = self.log
        # WireOS's system channel, as the launcher service gives it to an
        # app with a permission: a second socket, which a shell makes
        # descriptor 3, putting standard output back on standard error.
        self.system = None
        self.system_buffer = b""
        if system:
            self.system, stdout = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
            command = ["/bin/sh", "-c", 'exec "$@" 3<&1 1>&2', "sh"] + command
        self.process = subprocess.Popen(
            command, stdin=theirs, stdout=stdout, stderr=self.log, env=env, close_fds=True
        )
        theirs.close()
        if system:
            stdout.close()
        ours.setblocking(False)
        self.socket = ours
        self.viewport(width, height)
        # A display sends its capabilities right after the first viewport.
        if capabilities is not None:
            message = self.pb.DisplayToApp()
            message.capabilities.CopyFrom(capabilities)
            self.send(message)

    # -- what the display sends --

    def send(self, message):
        body = message.SerializeToString()
        self.send_raw(struct.pack("<I", len(body)) + body)

    def send_raw(self, data):
        self.socket.setblocking(True)
        try:
            self.socket.sendall(data)
        finally:
            self.socket.setblocking(False)

    def viewport(self, width, height, soft_keyboard=0.0):
        """The drawing area, with a soft keyboard of that height below it
        if soft_keyboard is not 0."""
        message = self.pb.DisplayToApp()
        message.viewport.width = width
        message.viewport.height = height
        message.viewport.soft_keyboard = soft_keyboard > 0
        message.viewport.soft_keyboard_height = soft_keyboard
        self.send(message)

    def key(self, key, text="", code="", shift=False, control=False, alt=False, repeat=False):
        """A key that goes down and up."""
        message = self.pb.DisplayToApp()
        event = message.key
        event.phase = self.pb.KeyEvent.PHASE_DOWN
        event.layer_id = self.scene.focus or 1
        event.code = code
        event.key = key
        event.text = text
        event.shift = shift
        event.control = control
        event.alt = alt
        event.repeat = repeat
        self.send(message)
        event.phase = self.pb.KeyEvent.PHASE_UP
        event.text = ""
        event.repeat = False
        self.send(message)

    def at(self, col, row, across=0.5):
        """A point of the cell (col, row), in logical pixels: across its
        width by the fraction `across`, and halfway down."""
        return BORDER + (col + across) * self.cell[0], BORDER + (row + 0.5) * self.cell[1]

    def pointer(self, phase, col, row, button=0, buttons=0, shift=False, control=False, across=0.5):
        """A pointer event over the cell (col, row): phase is the name of
        a phase, such as "DOWN" or "BUTTON_DOWN"; buttons are those held
        after it."""
        message = self.pb.DisplayToApp()
        event = message.pointer
        event.phase = getattr(self.pb.PointerEvent, "PHASE_" + phase)
        event.pointer_id = 1
        event.x, event.y = self.at(col, row, across)
        event.layer_id = self.scene.root or 1
        event.button = button
        event.buttons = buttons
        event.shift = shift
        event.control = control
        self.send(message)

    def tap(self, x, y):
        """A finger pressed and lifted at (x, y), in logical pixels."""
        for phase in ("DOWN", "UP"):
            message = self.pb.DisplayToApp()
            event = message.pointer
            event.phase = getattr(self.pb.PointerEvent, "PHASE_" + phase)
            event.pointer_id = 1
            event.x, event.y = x, y
            event.layer_id = self.scene.root or 1
            self.send(message)

    def click(self, col, row, shift=False):
        """The primary button pressed and released over a cell."""
        self.pointer("DOWN", col, row, buttons=1, shift=shift)
        self.pointer("UP", col, row, shift=shift)

    def drag(self, start, end, shift=False):
        """The primary button pressed at the left of the cell start,
        moved to the right of the cell end, and released there: both
        cells and those between them."""
        self.pointer("DOWN", *start, buttons=1, shift=shift, across=0.1)
        self.pointer("MOVE", *end, buttons=1, shift=shift, across=0.9)
        self.pointer("UP", *end, shift=shift, across=0.9)

    def wheel(self, delta_y, mode="LINE", col=0, row=0, delta_x=0.0, shift=False):
        """A wheel over the cell (col, row), by deltas in the unit mode
        names: positive to scroll down."""
        message = self.pb.DisplayToApp()
        event = message.wheel
        event.layer_id = self.scene.root or 1
        event.x, event.y = self.at(col, row)
        event.delta_x = delta_x
        event.delta_y = delta_y
        event.delta_mode = getattr(self.pb.WheelEvent, "DELTA_MODE_" + mode)
        event.shift = shift
        self.send(message)

    def type(self, text):
        """The keys that enter a text, as a keyboard would send them."""
        for c in text:
            if c == "\n":
                self.key("Enter", code="Enter")
            elif c == "\t":
                self.key("Tab", code="Tab")
            else:
                self.key(c, text=c, shift=c.isupper())

    def line(self, text):
        self.type(text + "\n")

    # -- the system channel, if there is one --

    def system_send(self, message):
        """Sends a JSON-RPC message to the app, as the launcher service."""
        body = json.dumps(message).encode()
        self.system.sendall(struct.pack("<I", len(body)) + body)

    def system_receive(self, timeout=10.0):
        """The next JSON-RPC message the app sent on the system channel,
        while what it sends the display is applied."""
        deadline = time.monotonic() + timeout
        while True:
            if len(self.system_buffer) >= 4:
                (length,) = struct.unpack_from("<I", self.system_buffer)
                if length > 64 * 1024:
                    raise Invalid(f"a message of {length} bytes on the system channel")
                if len(self.system_buffer) >= 4 + length:
                    body = self.system_buffer[4 : 4 + length]
                    self.system_buffer = self.system_buffer[4 + length :]
                    return json.loads(body)
            if time.monotonic() > deadline:
                raise AssertionError("nothing on the system channel")
            self.pump(0.01)
            ready, _, _ = select.select([self.system], [], [], 0.01)
            if ready:
                data = self.system.recv(1 << 16)
                if not data:
                    raise AssertionError("the app closed the system channel")
                self.system_buffer += data

    # -- what the app sends --

    def pump(self, timeout=0.05):
        """Reads what the app has sent, for at most `timeout` seconds, and
        applies it. Returns how many messages there were."""
        count = 0
        deadline = time.monotonic() + timeout
        while not self.closed:
            remaining = deadline - time.monotonic()
            ready, _, _ = select.select([self.socket], [], [], max(remaining, 0))
            if not ready:
                break
            try:
                data = self.socket.recv(1 << 20)
            except BlockingIOError:
                continue
            except ConnectionResetError:
                data = b""
            if not data:
                self.closed = True
                break
            if self.record:
                self.record.write(data)
            self.buffer += data
            while len(self.buffer) >= 4:
                (length,) = struct.unpack_from("<I", self.buffer)
                if length > MAX_MESSAGE:
                    raise Invalid(f"a message of {length} bytes")
                if len(self.buffer) < 4 + length:
                    break
                body = self.buffer[4 : 4 + length]
                self.buffer = self.buffer[4 + length :]
                message = self.pb.AppToDisplay()
                message.ParseFromString(body)
                if message.WhichOneof("body") != "transaction":
                    raise Invalid("a message that is not a transaction")
                self.scene.apply(message.transaction)
                self.sizes.append(length)
                count += 1
        return count

    def wait(self, condition, what, timeout=10.0):
        """Pumps until condition() holds; fails with the screen if it never does."""
        deadline = time.monotonic() + timeout
        while True:
            self.pump(0.02)
            if condition():
                return
            if self.closed or time.monotonic() > deadline:
                why = "the app closed the connection" if self.closed else "timed out"
                raise AssertionError(f"{why} waiting for {what}; the screen:\n" + "\n".join(self.screen()))

    def wait_text(self, text, timeout=10.0):
        self.wait(lambda: any(text in row for row in self.screen()), f"{text!r} on the screen", timeout)

    def settle(self, quiet=0.15, timeout=10.0):
        """Pumps until the app has sent nothing for `quiet` seconds."""
        deadline = time.monotonic() + timeout
        while self.pump(quiet) and time.monotonic() < deadline:
            pass

    # -- what the screen shows --

    def parts(self):
        """The content's layers and the cursor's: (runs, cursor), where
        cursor is (col, row) or None if it is hidden."""
        scene = self.scene
        runs = []
        cursor = None
        if not scene.root:
            return runs, cursor
        root = scene.layers[scene.root]
        # The content and the cursor, and over them, in ghostty, the row
        # of keys above a soft keyboard, which is not the screen.
        if len(root.children) not in (2, 3):
            raise AssertionError(f"the root has {len(root.children)} children, not the content and the cursor")
        content, cursor_id = root.children[:2]
        overlay = root.children[2] if len(root.children) == 3 else None
        width, height = self.cell
        for layer_id, layer, x, y in scene.drawn():
            if overlay is not None and self.within(layer_id, overlay):
                continue
            if layer_id == cursor_id:
                cursor = (round((x - BORDER) / width), math.floor((y - BORDER) / height))
                continue
            if layer_id in (scene.root, content) or layer.parent == content:
                continue
            col = (x - BORDER) / width
            row = math.floor((y - BORDER) / height)
            if col != int(col) or layer.frame[2] % width:
                raise AssertionError(f"layer {layer_id} is not on the grid: x {x}, width {layer.frame[2]}")
            runs.append(Run(row, int(col), round(layer.frame[2] / width), layer))
        return runs, cursor

    def within(self, layer_id, ancestor):
        """Whether layer_id is ancestor or one of its descendants."""
        while layer_id is not None:
            if layer_id == ancestor:
                return True
            layer_id = self.scene.layers[layer_id].parent
        return False

    def runs(self):
        return self.parts()[0]

    def cursor(self):
        return self.parts()[1]

    def screen(self):
        """The rows of the screen as text, read from the layers."""
        rows = {}
        for run in self.runs():
            if not run.text:
                continue
            if run.cells != cells_of(run.text):
                raise AssertionError(f"{run} is {run.cells} cells wide for a text of {cells_of(run.text)}")
            line = rows.setdefault(run.row, {})
            col = run.col
            for c in run.text:
                if col in line:
                    raise AssertionError(f"two runs draw the cell {run.row},{col}")
                line[col] = c
                width = cells_of(c)
                if width == 2:
                    line[col + 1] = ""
                col += width
        result = []
        for row in range(max(rows, default=-1) + 1):
            line = rows.get(row, {})
            result.append("".join(line.get(col, " ") for col in range(max(line, default=-1) + 1)).rstrip())
        return result

    def text(self):
        """The screen as one text, with rows that are full joined to the next."""
        return "".join(self.screen())

    def row_of(self, text):
        """The index of the last row that contains the text."""
        found = [i for i, row in enumerate(self.screen()) if text in row]
        if not found:
            raise AssertionError(f"{text!r} is not on the screen:\n" + "\n".join(self.screen()))
        return found[-1]

    # -- the end --

    def close(self):
        """Closes the display's end, and returns the app's exit status."""
        try:
            self.socket.close()
            if self.system:
                self.system.close()
        except OSError:
            pass
        try:
            status = self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
            status = None
        self.log.close()
        return status
