/*
 * The ViewWire protocol for an app written in C.
 *
 * The messages are the structs that nanopb generates from ViewWire's
 * .proto file, viewwire.pb.h, when the library is built. What is here
 * is what the .proto file does not say: the framing of a byte stream,
 * a transaction built one operation at a time, layer IDs, and the
 * validation of what the display sends.
 *
 * Nothing here blocks. The program owns the loop: it waits with
 * poll or select for the descriptor to be readable, and writable while
 * vw_pending is not zero, and calls vw_read and vw_flush.
 *
 * Everything read from the descriptor is untrusted: a length is
 * bounded before anything is allocated for it, and an event that
 * breaks a limit of the protocol is dropped.
 */
#ifndef VIEWWIRE_H
#define VIEWWIRE_H

#include <stddef.h>
#include <stdint.h>

#include "viewwire.pb.h"

/* The longest message of the protocol, in either direction. */
#define VW_MAX_MESSAGE (16u * 1024u * 1024u)
/* The longest message the display is listened to, unless max_input
 * is changed: a longer one, up to VW_MAX_MESSAGE, is skipped without
 * being kept. An input event is at most a few hundred bytes. */
#define VW_MAX_INPUT (64u * 1024u)
/* How many bytes may wait for a display that does not read, unless
 * max_pending is changed. */
#define VW_MAX_PENDING (64u * 1024u * 1024u)
/* How many freed layer IDs are kept to be given out again. */
#define VW_MAX_FREE_IDS 65536u

typedef struct {
	int fd;
	/* The two limits above, which a program may change after vw_init. */
	size_t max_input, max_pending;
	/* Bytes read and not yet taken as messages. */
	uint8_t *in;
	size_t in_len, in_cap;
	/* Bytes of a message too long to listen to, still to skip. */
	size_t in_skip;
	int in_failed;
	/* Messages waiting for the descriptor to take them. */
	uint8_t *out;
	size_t out_len, out_off, out_cap;
	/* The operations of the transaction being built, encoded. */
	uint8_t *tx;
	size_t tx_len, tx_cap;
	unsigned int tx_ops;
	int tx_failed;
	/* Layer IDs. */
	uint32_t next_id;
	uint32_t *free_ids;
	size_t free_len, free_cap;
} vw_conn;

/* Starts a connection on a descriptor, which is made non-blocking. */
void vw_init(vw_conn *c, int fd);
void vw_free(vw_conn *c);

/*
 * Reads what the descriptor has, without blocking. Returns 1 if the
 * connection is open, 0 if the display closed it, and -1 on an error
 * or a message longer than VW_MAX_MESSAGE, after which the connection
 * is of no use.
 */
int vw_read(vw_conn *c);

/*
 * Takes the next message that was read. Returns 1 and fills *event if
 * there is one that is valid; 0 if there is none yet. A message that
 * cannot be decoded, whose body is unknown, or that breaks a limit of
 * the protocol is dropped: see vw_event_valid.
 */
int vw_next_event(vw_conn *c, viewwire_v1_DisplayToApp *event);

/*
 * Whether a message longer than VW_MAX_MESSAGE was announced, which
 * vw_next_event finds: the stream is invalid, vw_read returns -1 from
 * then on, and the program closes the connection.
 */
int vw_failed(const vw_conn *c);

/*
 * Decodes one message, without its length prefix. Returns 1 if it is
 * valid, 0 if it is to be dropped.
 */
int vw_decode_event(const uint8_t *data, size_t len, viewwire_v1_DisplayToApp *event);

/*
 * Whether an event keeps the limits of the protocol: numbers finite
 * and at most 1,000,000 in magnitude, a viewport that is not negative,
 * known phases, and in a key event the strings without control
 * characters, as valid UTF-8, with a key of at least one byte; in
 * capabilities, feature names and font families as the protocol names
 * them, none twice, metrics within their bounds, and tap slops greater
 * than 0 and at most 64; in a text size, a
 * layer that is not 0 and a baseline within the height.
 */
int vw_event_valid(const viewwire_v1_DisplayToApp *event);

/* Whether the display named the feature in its capabilities. */
int vw_has_feature(const viewwire_v1_Capabilities *caps, const char *name);

/* The metrics of the font the display uses for a family, such as
 * "monospace", or NULL if it gave none. */
const viewwire_v1_FontMetrics *vw_font_metrics(const viewwire_v1_Capabilities *caps,
                                               const char *family);

/* How far, in logical pixels, a pointer of any kind may move between
 * going down and up and still be a tap to the display: its
 * Capabilities.tap_slop, or fallback if caps is NULL or the display
 * sends none. */
float vw_tap_slop(const viewwire_v1_Capabilities *caps, float fallback);

/* How far, in logical pixels, a finger or a pen may move and still be a
 * tap to the display, which brings up its soft keyboard: its
 * Capabilities.touch_tap_slop, else its tap_slop, else fallback. A
 * program that must not drag on what the display takes for a finger's
 * tap waits for this: a pointer event does not say its kind. */
float vw_touch_tap_slop(const viewwire_v1_Capabilities *caps, float fallback);

/* A layer ID that is not in use: never 0, unless there is none left. */
uint32_t vw_new_id(vw_conn *c);
/* Gives an ID back, once its layer is removed. */
void vw_free_id(vw_conn *c, uint32_t id);

/*
 * Adds an operation to the transaction being built. The operation is
 * encoded at once, so what it points to need not outlive the call.
 */
void vw_operation(vw_conn *c, const viewwire_v1_Operation *operation);
void vw_set_layer(vw_conn *c, const viewwire_v1_SetLayer *set_layer);
void vw_remove_layer(vw_conn *c, uint32_t id);
void vw_set_root(vw_conn *c, uint32_t id);
void vw_set_keyboard_focus(vw_conn *c, uint32_t id);

/* How many operations the transaction being built has. */
unsigned int vw_operations(const vw_conn *c);

/*
 * Ends the transaction and queues it as one message; vw_flush sends
 * it. Returns the length of the message with its prefix, 0 if the
 * transaction was empty, and -1 if it could not be encoded, is longer
 * than VW_MAX_MESSAGE, or would make more than max_pending bytes
 * wait: the transaction is dropped then, and what the display shows no
 * longer follows what the program sent.
 */
long vw_commit(vw_conn *c);

/*
 * Writes what waits, without blocking. Returns 1 if nothing waits any
 * more, 0 if the descriptor took no more for now, -1 on an error.
 */
int vw_flush(vw_conn *c);

/* How many bytes wait to be written. */
size_t vw_pending(const vw_conn *c);

#endif
