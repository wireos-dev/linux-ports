/*
 * WireOS's system channel for an app written in C: the requests and
 * events of the areas a port uses, the area menu and the area settings.
 *
 * An app whose entry in WireOS's registry has a permission has, beside
 * the ViewWire stream on its standard input, a second socket on
 * descriptor 3: the system channel. It carries JSON-RPC 2.0, each
 * message one JSON object framed by its length, a 32-bit little-endian
 * integer, and at most 64 KiB. The app sends requests and the launcher
 * service answers each, and sends events. An app without a permission
 * has no descriptor 3. See docs/system-channel.md in WireOS.
 *
 * Nothing here blocks: the program owns the loop, waits for the
 * descriptor to be readable, and writable while ws_pending is not
 * zero, and calls ws_read and ws_flush, as with viewwire.h.
 *
 * Everything read is untrusted. A length is bounded before anything is
 * kept for it, the JSON is parsed by a parser of bounded depth that
 * keeps nothing but what is asked of it, and a message that is not a
 * response to a request that waits, or an event, fails the channel.
 */
#ifndef WIREOS_H
#define WIREOS_H

#include <stddef.h>
#include <stdint.h>

/* The descriptor of the system channel. */
#define WS_DESCRIPTOR 3
/* The longest message, either way. */
#define WS_MAX_MESSAGE (64u * 1024u)
/* How many bytes may wait for a service that does not read. */
#define WS_MAX_PENDING (4u * WS_MAX_MESSAGE)
/* How deeply a message may nest arrays and objects. */
#define WS_MAX_DEPTH 32
/* The bounds of a menu, as the service has them. */
#define WS_MAX_ITEMS 64
#define WS_MAX_ID 64
#define WS_MAX_LABEL 64
/* The bounds of a setting, as the service has them: its key, in bytes,
 * and a string value, in bytes. */
#define WS_MAX_KEY 64
#define WS_MAX_STRING 1024

typedef struct {
	int fd;
	/* Bytes read and not yet taken as messages. */
	uint8_t *in;
	size_t in_len, in_cap;
	/* Messages waiting for the descriptor to take them. */
	uint8_t *out;
	size_t out_len, out_cap;
	/* The id of the next request, and how many wait for a response. */
	int64_t next_id;
	unsigned int waiting;
	int failed;
} ws_channel;

/*
 * Opens the channel on a descriptor, which is made non-blocking.
 * Returns 0, or -1 if the descriptor is not a socket, as when the app
 * has no permission and descriptor 3 is closed, or was started from a
 * shell: the app then has no system channel.
 */
int ws_open(ws_channel *ch, int fd);
void ws_free(ws_channel *ch);

/*
 * Reads what the descriptor has, without blocking. Returns 1 if the
 * channel is open, 0 if the service closed it, and -1 on an error, a
 * message too long, or one that is not what the service sends; the
 * channel is then of no use, and ws_failed says so.
 */
int ws_read(ws_channel *ch);
int ws_failed(const ws_channel *ch);

/* The JSON type of the parameter "value" of an event. */
enum { WS_VALUE_NONE, WS_VALUE_STRING, WS_VALUE_INTEGER, WS_VALUE_BOOLEAN };

/* An event from the service. */
typedef struct {
	/* Its method, such as "menu.picked". */
	char method[64];
	/* The parameter "id", if it has one that is a string. */
	char id[WS_MAX_ID + 1];
	/* The parameters "key" and "value" of settings.changed: the key if
	 * it is a string that fits, and the value if it is a string that
	 * fits, an integer of at most 2^53 - 1 written without a fraction,
	 * or a boolean; value_kind says which, or WS_VALUE_NONE. */
	char key[WS_MAX_KEY + 1];
	int value_kind;
	char text[WS_MAX_STRING + 1];
	long long integer;      /* or the boolean, 0 or 1 */
} ws_event;

/*
 * Takes the next event that was read. Returns 1 and fills *event if
 * there is one; 0 if there is none yet, or the channel failed. A
 * response is taken on the way: an error is written to standard error
 * with the method's name, and a result is dropped, since no request the
 * app sends has one that matters.
 */
int ws_next_event(ws_channel *ch, ws_event *event);

/* Writes what waits, as much as the descriptor takes. Returns 0, or -1
 * on an error. */
int ws_flush(ws_channel *ch);
/* How many bytes wait for the descriptor. */
size_t ws_pending(const ws_channel *ch);

/*
 * An entry of a menu: an item, with an id, or a group, with items and
 * no id. The strings are read when the menu is sent and not after.
 */
#define WS_MAX_SHORTCUTS 4

typedef struct ws_entry {
	const char *id;           /* NULL for a group */
	const char *label;
	int checked, enabled;     /* of an item */
	int radio;                /* of a group */
	const struct ws_entry *items;
	size_t nitems;
	/*
	 * The keys of an item's shortcuts, up to the first NULL: each one
	 * character, such as "=" or "+", which picks the item when pressed
	 * with the modifier of the platform's shortcuts, Command on a Mac
	 * and Control elsewhere. The service picks it, and the key does not
	 * reach the app.
	 */
	const char *shortcuts[WS_MAX_SHORTCUTS];
} ws_entry;

/*
 * Sends menu.set with the menu of n entries, in place of the one the
 * app had; none takes it away. The service checks the menu and answers
 * with an error if it breaks a bound. Returns 0, or -1 if the request
 * is longer than a message may be, or the channel failed.
 */
int ws_menu_set(ws_channel *ch, const ws_entry *entries, size_t n);

/*
 * Sends settings.set: the app's own setting key is to be value, a
 * string or an integer, as the user chose it in the app; with the
 * permission settings. The service checks it against the app's
 * declaration and answers with an error if it is refused, and tells
 * the app with settings.changed if the value changed. Returns 0, or -1
 * if the key or the string is longer than its bound, or the channel
 * failed.
 */
int ws_settings_set_string(ws_channel *ch, const char *key, const char *text);
int ws_settings_set_integer(ws_channel *ch, const char *key, long long integer);

#endif
