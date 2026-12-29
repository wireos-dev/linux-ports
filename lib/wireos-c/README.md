# WireOS's system channel in C

What a port written in C asks WireOS with, shared by every such port:
the client of the
[system channel](https://github.com/wireos-dev/wireos/blob/main/docs/system-channel.md),
the second socket, on descriptor 3, that an app has when its entry in
WireOS's registry has a permission. It carries JSON-RPC 2.0, each
message framed by its length as on the ViewWire stream.

It has what the ports use and no more: the area `menu`, an app's menu
as data, which WireOS's system UI draws, and the events that say which
item the user picked; and the area `settings`, with which an app sets
its own settings as the user chooses them in the app, and the events
that say a setting changed, wherever it was changed.

| File | Contents |
|---|---|
| `wireos.h`, `wireos.c` | The framing, `menu.set`, `settings.set`, and a JSON parser of bounded depth for the responses and events the service sends |
| `test.c` | The tests, run by `make check` |
| `Makefile` | Builds `libwireos.a` |

It needs nothing but the C library.

## Building

A port's recipe finds this directory as `$PORTS_LIB_DIR/wireos-c`,
copies it into its build directory, and runs `make check` there; the
port compiles with `-I` of that directory and links `libwireos.a`.
[ghostty](../../ports/ghostty/scripts/build.sh) does it so.

## Using it

```c
ws_channel sys;
ws_event event;
static const ws_entry sizes[] = {
	{ "font.larger", "Larger", 0, 1, 0, NULL, 0, { "=", "+" } },
	{ "font.smaller", "Smaller", 0, 1, 0, NULL, 0, { "-" } },
};
const ws_entry menu[] = { { NULL, "Font Size", 0, 0, 0, sizes, 2, { NULL } } };

if (ws_open(&sys, WS_DESCRIPTOR) == 0)      /* else: no system channel */
	ws_menu_set(&sys, menu, 1);

/* When the descriptor is readable: */
if (ws_read(&sys) != 1)
	exit(0);                                /* the service is gone */
while (ws_next_event(&sys, &event))
	if (!strcmp(event.method, "menu.picked"))
		pick(event.id);
	else if (!strcmp(event.method, "settings.changed") &&
	         event.value_kind == WS_VALUE_INTEGER && !strcmp(event.key, "fontSize"))
		resize(event.integer);

/* When the user picks a size in the app's own menu: */
ws_settings_set_integer(&sys, "fontSize", 18);

/* And when it is writable, while ws_pending(&sys) is not 0: */
ws_flush(&sys);
```

## What is bounded, and what is not trusted

Everything read from the descriptor is untrusted.

- A message is at most 64 KiB; a longer length fails the channel
  before anything of the message is kept. The read buffer holds one
  message at most, and the rest waits in the socket.
- The parser checks the JSON as RFC 8259 has it: UTF-8 that is valid,
  escapes and surrogate pairs that are, no control character in a
  string, no member twice, nothing after the object, and arrays and
  objects nested 32 deep at most. It allocates nothing, and keeps only
  the members asked of it, each in an array of fixed size.
- A response must answer a request that waits, with one of a result
  and an error; an event must have a method. Anything else fails the
  channel: what follows it cannot be trusted.
- At most 256 KiB wait for a service that does not read.

- The value of `settings.changed` is taken only if it is a string of
  at most 1,024 bytes, an integer of at most 2^53 - 1, or a boolean,
  and its key only if it is a string of at most 64 bytes. The app still
  checks the value against what it accepts.

What is not checked: what the app sends. The service checks the menu
and a setting against their bounds, and answers with an error, which
is written to standard error.
