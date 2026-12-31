# The ViewWire protocol in C

What a port written in C speaks
[ViewWire's protocol](https://github.com/wireos-dev/viewwire/blob/main/docs/protocol.md)
with, shared by every such port. It is not a binding to ViewWire's Rust
library: the messages are C structs that
[nanopb](https://jpa.kapsi.fi/nanopb/) generates from ViewWire's
`.proto` file each time a port is built, so a port never carries a copy
of the protocol
([the decision](https://github.com/wireos-dev/wireos/blob/main/docs/ports.md#how-a-program-in-c-speaks-the-protocol)).

| File | Contents |
|---|---|
| `viewwire.options` | What nanopb cannot tell from the `.proto` file: which strings and lists are arrays of the protocol's own bound, and which are pointers |
| `viewwire.h`, `viewwire.c` | What the `.proto` file does not say: the framing on a byte stream, a transaction built one operation at a time, layer IDs, and the validation of what the display sends |
| `test.c` | The tests, run by `make check` |
| `Makefile` | Generates `viewwire.pb.h` and `viewwire.pb.c`, and builds `libviewwire.a` |

Nothing generated is committed.

## Building

In a port's build image, which needs the Debian packages `nanopb`,
`libnanopb-dev`, and `protobuf-compiler`, and a C compiler:

```sh
make PROTO=/path/to/viewwire/proto check
```

A port's recipe finds this directory as `$PORTS_LIB_DIR/viewwire-c` and
ViewWire's `proto/` as `$VIEWWIRE_PROTO_DIR`
([the README](../../README.md#the-build-recipe)), copies the directory
into its build directory, since the source is read-only, and runs
`make` there. The port then compiles with `-I` of that directory and of
`/usr/include/nanopb`, and links `libviewwire.a` and
`-lprotobuf-nanopb`. [st](../../ports/st/scripts/build.sh) does it so.

## Using it

The program owns its loop. Nothing here blocks: the descriptor is made
non-blocking, and the program waits with `poll` or `select`.

```c
vw_conn conn;
viewwire_v1_DisplayToApp event;
viewwire_v1_SetLayer layer = viewwire_v1_SetLayer_init_zero;

vw_init(&conn, STDIN_FILENO);       /* the socket to the display */

/* When the descriptor is readable: */
if (vw_read(&conn) != 1 || vw_failed(&conn))
	exit(0);                        /* the display closed, or is invalid */
while (vw_next_event(&conn, &event)) {
	if (event.which_body == viewwire_v1_DisplayToApp_viewport_tag)
		resize(event.body.viewport.width, event.body.viewport.height);
}

/* To change what is shown: */
layer.id = vw_new_id(&conn);
layer.has_properties = true;
layer.properties.has_frame = true;
layer.properties.frame.width = 100;
layer.properties.frame.height = 20;
vw_set_layer(&conn, &layer);
vw_set_root(&conn, layer.id);
vw_commit(&conn);                   /* one transaction, one message */
vw_flush(&conn);                    /* and again when writable, while
                                       vw_pending(&conn) is not 0 */
```

The messages are nanopb's structs, used as they are: a field of a
message type has a `has_` flag beside it, a `oneof` a `which_` tag, and
the fields `viewwire.options` makes pointers (`Text.content`,
`LayerList.ids`, `Image.url`, and the lists of `Animate` and
`SetGestureValue`) point to memory of the program's, which is read when
the operation is added and not after.

## What is bounded, and what is not trusted

Everything read from the descriptor is untrusted.

- A message from the display longer than `max_input`, 64 KiB, is
  skipped without being stored; one longer than 16 MiB, the protocol's
  limit, ends the connection. The read buffer never holds more than two
  messages of `max_input`.
- No message of `DisplayToApp` has a pointer or a callback: decoding
  allocates nothing, and a string longer than the protocol allows does
  not fit its array, fails to decode, and is dropped.
- An event is dropped unless it keeps the protocol's limits
  (`vw_event_valid`): finite numbers of at most 1,000,000, known
  phases, and key strings that are valid UTF-8 without control
  characters. `Capabilities` must name each feature and font once, with
  a ratio of screen pixels in (0, 16] and font metrics in [0, 16] ems
  whose line height holds the ascent and the descent; a `TextSizeEvent`
  must name a layer and a baseline within its height. A `PointerEvent`
  has the primary button, 0, with `PHASE_DOWN` and `PHASE_UP`, another
  button, at most 31, with `PHASE_BUTTON_DOWN` and `PHASE_BUTTON_UP`,
  and none with the other phases; a `WheelEvent` names a layer and a
  known delta mode.
  `vw_has_feature` and `vw_font_metrics` read capabilities so checked,
  and `vw_tap_slop` and `vw_touch_tap_slop` how far a pointer may move
  and still be a tap to the display, or the program's own number for a
  display that does not say.
- A transaction is at most 16 MiB, and at most `max_pending`, 64 MiB,
  wait for a display that does not read: `vw_commit` fails beyond
  that, and the program decides what then.
- `LayerList.ids_count` is 16 bits wide, as nanopb makes it: a layer
  has at most 65,535 children.

What is not checked: what the app sends. The launcher service validates
every transaction and stops an app that sends an invalid one.

## nanopb and the `.proto` file

nanopb 0.4.9.1, as Debian 13 has it, generates code for every construct
ViewWire's `.proto` file uses: `oneof`, nested messages and enums,
proto3 `optional`, `repeated`, strings, and floats. Without options, a
string or a list of unknown size becomes a callback; `viewwire.options`
chooses arrays and pointers instead. `Transaction.operations` stays a
callback, which `vw_commit` uses to write the operations that
`vw_operation` encoded one by one.
