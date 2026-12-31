/* See viewwire.h. */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <pb_decode.h>
#include <pb_encode.h>

#include "viewwire.h"

/* The length prefix of a message on a byte stream. */
#define PREFIX 4
/* The largest magnitude of a number of the protocol. */
#define MAX_NUMBER 1000000.0f

void
vw_init(vw_conn *c, int fd)
{
	int flags;

	memset(c, 0, sizeof(*c));
	c->fd = fd;
	c->max_input = VW_MAX_INPUT;
	c->max_pending = VW_MAX_PENDING;
	c->next_id = 1;
	flags = fcntl(fd, F_GETFL);
	if (flags != -1)
		fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

void
vw_free(vw_conn *c)
{
	free(c->in);
	free(c->out);
	free(c->tx);
	free(c->free_ids);
	memset(c, 0, sizeof(*c));
	c->fd = -1;
}

/*
 * Makes room for `more` bytes after the `len` that *buf holds, which
 * never grows beyond `limit`. Returns 0 if it cannot.
 */
static int
reserve(uint8_t **buf, size_t *cap, size_t len, size_t more, size_t limit)
{
	size_t want;
	uint8_t *grown;

	if (more > limit || len > limit - more)
		return 0;
	if (len + more <= *cap)
		return 1;
	want = *cap ? *cap : 4096;
	if (want > limit)
		want = limit;
	while (want < len + more)
		want = want > limit / 2 ? limit : want * 2;
	grown = realloc(*buf, want);
	if (!grown)
		return 0;
	*buf = grown;
	*cap = want;
	return 1;
}

int
vw_read(vw_conn *c)
{
	uint8_t scratch[4096];
	/* A whole message and the start of the next always fit. */
	size_t bound = 2 * (c->max_input + PREFIX);
	size_t want;
	ssize_t n;

	if (c->in_failed)
		return -1;
	for (;;) {
		if (c->in_skip > 0) {
			want = c->in_skip < sizeof(scratch) ? c->in_skip : sizeof(scratch);
			n = read(c->fd, scratch, want);
			if (n > 0)
				c->in_skip -= (size_t)n;
		} else {
			/* The program takes the messages before more is read. */
			if (c->in_len >= bound)
				return 1;
			if (!reserve(&c->in, &c->in_cap, c->in_len, 1, bound))
				return -1;
			n = read(c->fd, c->in + c->in_len, c->in_cap - c->in_len);
			if (n > 0)
				c->in_len += (size_t)n;
		}
		if (n == 0)
			return 0;
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				return 1;
			return -1;
		}
		/* A message whose end is to be skipped has to be found first. */
		if (c->in_skip == 0 && c->in_len >= bound)
			return 1;
	}
}

static int
finite_within(float value, float low, float high)
{
	return isfinite(value) && value >= low && value <= high;
}

/*
 * Whether the `len` bytes at `s` are UTF-8 without control characters,
 * U+0000 to U+001F and U+007F to U+009F.
 */
static int
plain_utf8(const char *s, size_t len)
{
	const unsigned char *p = (const unsigned char *)s;
	size_t i = 0, more, k;
	uint32_t point, least;

	while (i < len) {
		if (p[i] < 0x80) {
			point = p[i];
			more = 0;
			least = 0;
		} else if ((p[i] & 0xe0) == 0xc0) {
			point = p[i] & 0x1f;
			more = 1;
			least = 0x80;
		} else if ((p[i] & 0xf0) == 0xe0) {
			point = p[i] & 0x0f;
			more = 2;
			least = 0x800;
		} else if ((p[i] & 0xf8) == 0xf0) {
			point = p[i] & 0x07;
			more = 3;
			least = 0x10000;
		} else {
			return 0;
		}
		if (more > len - i - 1)
			return 0;
		for (k = 1; k <= more; k++) {
			if ((p[i + k] & 0xc0) != 0x80)
				return 0;
			point = point << 6 | (p[i + k] & 0x3f);
		}
		if (point < least || point > 0x10ffff || (point >= 0xd800 && point <= 0xdfff))
			return 0;
		if (point < 0x20 || (point >= 0x7f && point <= 0x9f))
			return 0;
		i += more + 1;
	}
	return 1;
}

static int
key_valid(const viewwire_v1_KeyEvent *key)
{
	size_t i, len;

	if (key->phase != viewwire_v1_KeyEvent_Phase_PHASE_DOWN &&
	    key->phase != viewwire_v1_KeyEvent_Phase_PHASE_UP)
		return 0;
	if (key->layer_id == 0)
		return 0;
	/* nanopb refused a string longer than its array, and ended each
	 * with a zero. */
	for (i = 0; key->code[i]; i++) {
		char ch = key->code[i];
		if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')))
			return 0;
	}
	len = strlen(key->key);
	if (len == 0 || !plain_utf8(key->key, len))
		return 0;
	if (!plain_utf8(key->text, strlen(key->text)))
		return 0;
	if (key->phase == viewwire_v1_KeyEvent_Phase_PHASE_UP && (key->repeat || key->text[0]))
		return 0;
	return 1;
}

/* Whether a name is 1 to 64 bytes of lowercase ASCII letters, digits,
 * and hyphens, as a feature is named. */
static int
feature_name(const char *s)
{
	size_t i;

	for (i = 0; s[i]; i++) {
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-'))
			return 0;
	}
	return i > 0;
}

/* Whether a name is 1 to 64 bytes of ASCII letters, digits, spaces,
 * and hyphens, as a font family is named. */
static int
family_name(const char *s)
{
	size_t i;

	for (i = 0; s[i]; i++) {
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') ||
		      (s[i] >= '0' && s[i] <= '9') || s[i] == ' ' || s[i] == '-'))
			return 0;
	}
	return i > 0;
}

/* The largest tap slop, in logical pixels: MAX_TAP_SLOP of ViewWire's
 * crates/viewwire-protocol/src/capabilities.rs. */
#define MAX_TAP_SLOP 64.0f

/* Whether a tap slop is greater than 0 and at most MAX_TAP_SLOP. */
static int
slop_valid(float slop)
{
	return slop > 0 && finite_within(slop, 0, MAX_TAP_SLOP);
}

static int
capabilities_valid(const viewwire_v1_Capabilities *caps)
{
	const viewwire_v1_FontMetrics *font;
	pb_size_t i, k;

	/* nanopb refused more names or fonts than the arrays hold, and a
	 * longer string, and ended each string with a zero. */
	for (i = 0; i < caps->features_count; i++) {
		if (!feature_name(caps->features[i]))
			return 0;
		for (k = 0; k < i; k++) {
			if (!strcmp(caps->features[i], caps->features[k]))
				return 0;
		}
	}
	if (!(caps->screen_pixels_per_logical_pixel > 0) ||
	    !finite_within(caps->screen_pixels_per_logical_pixel, 0, 16))
		return 0;
	if (caps->has_screen_pixels_per_inch &&
	    (!(caps->screen_pixels_per_inch > 0) ||
	     !finite_within(caps->screen_pixels_per_inch, 0, 10000)))
		return 0;
	if ((caps->has_tap_slop && !slop_valid(caps->tap_slop)) ||
	    (caps->has_touch_tap_slop && !slop_valid(caps->touch_tap_slop)))
		return 0;
	for (i = 0; i < caps->fonts_count; i++) {
		font = &caps->fonts[i];
		if (!family_name(font->family))
			return 0;
		for (k = 0; k < i; k++) {
			if (!strcmp(font->family, caps->fonts[k].family))
				return 0;
		}
		if (!finite_within(font->zero_advance, 0, 16) || !finite_within(font->ascent, 0, 16) ||
		    !finite_within(font->descent, 0, 16) || !finite_within(font->line_height, 0, 16))
			return 0;
		/* With room for rounding in a display that adds the two. */
		if (font->line_height + 1e-4f < font->ascent + font->descent)
			return 0;
	}
	return 1;
}

/* Whether a capability is among the features the display named. */
int
vw_has_feature(const viewwire_v1_Capabilities *caps, const char *name)
{
	pb_size_t i;

	for (i = 0; i < caps->features_count; i++) {
		if (!strcmp(caps->features[i], name))
			return 1;
	}
	return 0;
}

/* The metrics of a family that the display named, or NULL. */
const viewwire_v1_FontMetrics *
vw_font_metrics(const viewwire_v1_Capabilities *caps, const char *family)
{
	pb_size_t i;

	for (i = 0; i < caps->fonts_count; i++) {
		if (!strcmp(caps->fonts[i].family, family))
			return &caps->fonts[i];
	}
	return NULL;
}

/* How far a pointer may move and still be a tap, as the display says. */
float
vw_tap_slop(const viewwire_v1_Capabilities *caps, float fallback)
{
	return caps && caps->has_tap_slop ? caps->tap_slop : fallback;
}

/* How far a finger or a pen may: a display that sends no touch slop but
 * a tap slop tells touches apart no differently. */
float
vw_touch_tap_slop(const viewwire_v1_Capabilities *caps, float fallback)
{
	if (caps && caps->has_touch_tap_slop)
		return caps->touch_tap_slop;
	return vw_tap_slop(caps, fallback);
}

/* The primary button goes with PHASE_DOWN and PHASE_UP, any other with
 * PHASE_BUTTON_DOWN and PHASE_BUTTON_UP, and none with the rest. */
static int
pointer_valid(const viewwire_v1_PointerEvent *p)
{
	int other = p->phase == viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_DOWN ||
	            p->phase == viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_UP;

	return p->phase >= viewwire_v1_PointerEvent_Phase_PHASE_DOWN &&
	       p->phase <= viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_UP && p->button <= 31 &&
	       other == (p->button != 0) && finite_within(p->x, -MAX_NUMBER, MAX_NUMBER) &&
	       finite_within(p->y, -MAX_NUMBER, MAX_NUMBER);
}

int
vw_event_valid(const viewwire_v1_DisplayToApp *event)
{
	switch (event->which_body) {
	case viewwire_v1_DisplayToApp_viewport_tag:
		return finite_within(event->body.viewport.width, 0, MAX_NUMBER) &&
		       finite_within(event->body.viewport.height, 0, MAX_NUMBER);
	case viewwire_v1_DisplayToApp_pointer_tag:
		return pointer_valid(&event->body.pointer);
	case viewwire_v1_DisplayToApp_gesture_tag:
		return event->body.gesture.phase >= viewwire_v1_GestureEvent_Phase_PHASE_BEGAN &&
		       event->body.gesture.phase <= viewwire_v1_GestureEvent_Phase_PHASE_ENDED &&
		       finite_within(event->body.gesture.value, 0, 1) &&
		       finite_within(event->body.gesture.span, 0, MAX_NUMBER);
	case viewwire_v1_DisplayToApp_key_tag:
		return key_valid(&event->body.key);
	case viewwire_v1_DisplayToApp_capabilities_tag:
		return capabilities_valid(&event->body.capabilities);
	case viewwire_v1_DisplayToApp_wheel_tag:
		/* A delta mode of a newer protocol is no unit to scroll by. */
		return event->body.wheel.layer_id != 0 &&
		       event->body.wheel.delta_mode >= viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_PIXEL &&
		       event->body.wheel.delta_mode <= viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_PAGE &&
		       finite_within(event->body.wheel.x, -MAX_NUMBER, MAX_NUMBER) &&
		       finite_within(event->body.wheel.y, -MAX_NUMBER, MAX_NUMBER) &&
		       finite_within(event->body.wheel.delta_x, -MAX_NUMBER, MAX_NUMBER) &&
		       finite_within(event->body.wheel.delta_y, -MAX_NUMBER, MAX_NUMBER);
	case viewwire_v1_DisplayToApp_text_size_tag:
		return event->body.text_size.layer_id != 0 &&
		       finite_within(event->body.text_size.width, 0, MAX_NUMBER) &&
		       finite_within(event->body.text_size.height, 0, MAX_NUMBER) &&
		       finite_within(event->body.text_size.baseline, 0, event->body.text_size.height);
	default:
		/* A body of a newer protocol, or none. */
		return 0;
	}
}

int
vw_decode_event(const uint8_t *data, size_t len, viewwire_v1_DisplayToApp *event)
{
	pb_istream_t stream = pb_istream_from_buffer(data, len);

	memset(event, 0, sizeof(*event));
	if (!pb_decode(&stream, viewwire_v1_DisplayToApp_fields, event))
		return 0;
	return vw_event_valid(event);
}

int
vw_next_event(vw_conn *c, viewwire_v1_DisplayToApp *event)
{
	size_t len, have, used;
	int valid;

	for (;;) {
		if (c->in_failed || c->in_skip > 0 || c->in_len < PREFIX)
			return 0;
		len = (size_t)c->in[0] | (size_t)c->in[1] << 8 | (size_t)c->in[2] << 16 |
		      (size_t)c->in[3] << 24;
		have = c->in_len - PREFIX;
		if (len > VW_MAX_MESSAGE) {
			c->in_failed = 1;
			return 0;
		}
		if (len > c->max_input) {
			/* Too long to be an event: it is passed over. */
			if (have >= len) {
				used = PREFIX + len;
			} else {
				c->in_skip = len - have;
				used = c->in_len;
			}
			valid = 0;
		} else {
			if (have < len)
				return 0;
			used = PREFIX + len;
			valid = vw_decode_event(c->in + PREFIX, len, event);
		}
		memmove(c->in, c->in + used, c->in_len - used);
		c->in_len -= used;
		if (valid)
			return 1;
	}
}

int
vw_failed(const vw_conn *c)
{
	return c->in_failed;
}

uint32_t
vw_new_id(vw_conn *c)
{
	if (c->free_len > 0)
		return c->free_ids[--c->free_len];
	if (c->next_id == UINT32_MAX)
		return 0;
	return c->next_id++;
}

void
vw_free_id(vw_conn *c, uint32_t id)
{
	uint32_t *grown;
	size_t want;

	if (id == 0 || c->free_len >= VW_MAX_FREE_IDS)
		return;
	if (c->free_len == c->free_cap) {
		want = c->free_cap ? c->free_cap * 2 : 256;
		grown = realloc(c->free_ids, want * sizeof(*grown));
		if (!grown)
			return;
		c->free_ids = grown;
		c->free_cap = want;
	}
	c->free_ids[c->free_len++] = id;
}

void
vw_operation(vw_conn *c, const viewwire_v1_Operation *operation)
{
	pb_ostream_t stream;
	size_t size;

	if (c->tx_failed)
		return;
	/* The operation, as a field of Transaction: its tag, its length,
	 * at most five bytes each, and itself. */
	if (!pb_get_encoded_size(&size, viewwire_v1_Operation_fields, operation) ||
	    !reserve(&c->tx, &c->tx_cap, c->tx_len, size + 10, VW_MAX_MESSAGE)) {
		c->tx_failed = 1;
		return;
	}
	stream = pb_ostream_from_buffer(c->tx + c->tx_len, c->tx_cap - c->tx_len);
	if (!pb_encode_tag(&stream, PB_WT_STRING, viewwire_v1_Transaction_operations_tag) ||
	    !pb_encode_submessage(&stream, viewwire_v1_Operation_fields, operation)) {
		c->tx_failed = 1;
		return;
	}
	c->tx_len += stream.bytes_written;
	c->tx_ops++;
}

void
vw_set_layer(vw_conn *c, const viewwire_v1_SetLayer *set_layer)
{
	viewwire_v1_Operation operation = viewwire_v1_Operation_init_zero;

	operation.which_kind = viewwire_v1_Operation_set_layer_tag;
	operation.kind.set_layer = *set_layer;
	vw_operation(c, &operation);
}

void
vw_remove_layer(vw_conn *c, uint32_t id)
{
	viewwire_v1_Operation operation = viewwire_v1_Operation_init_zero;

	operation.which_kind = viewwire_v1_Operation_remove_layer_tag;
	operation.kind.remove_layer.id = id;
	vw_operation(c, &operation);
}

void
vw_set_root(vw_conn *c, uint32_t id)
{
	viewwire_v1_Operation operation = viewwire_v1_Operation_init_zero;

	operation.which_kind = viewwire_v1_Operation_set_root_tag;
	operation.kind.set_root.id = id;
	vw_operation(c, &operation);
}

void
vw_set_keyboard_focus(vw_conn *c, uint32_t id)
{
	viewwire_v1_Operation operation = viewwire_v1_Operation_init_zero;

	operation.which_kind = viewwire_v1_Operation_set_keyboard_focus_tag;
	operation.kind.set_keyboard_focus.layer_id = id;
	vw_operation(c, &operation);
}

unsigned int
vw_operations(const vw_conn *c)
{
	return c->tx_ops;
}

/* Writes the operations of a Transaction, which are encoded already. */
static bool
write_operations(pb_ostream_t *stream, const pb_field_t *field, void *const *arg)
{
	const vw_conn *c = *arg;

	(void)field;
	return pb_write(stream, c->tx, c->tx_len);
}

long
vw_commit(vw_conn *c)
{
	viewwire_v1_AppToDisplay message = viewwire_v1_AppToDisplay_init_zero;
	pb_ostream_t stream;
	size_t size = 0;
	uint8_t *at;
	int failed = c->tx_failed;

	if (c->tx_ops == 0 && !failed)
		return 0;
	message.which_body = viewwire_v1_AppToDisplay_transaction_tag;
	message.body.transaction.operations.funcs.encode = write_operations;
	message.body.transaction.operations.arg = c;
	if (!failed && !pb_get_encoded_size(&size, viewwire_v1_AppToDisplay_fields, &message))
		failed = 1;
	if (!failed && size > VW_MAX_MESSAGE)
		failed = 1;
	if (!failed && c->out_off > 0) {
		/* What was written makes room for what is to be. */
		memmove(c->out, c->out + c->out_off, c->out_len - c->out_off);
		c->out_len -= c->out_off;
		c->out_off = 0;
	}
	if (!failed && !reserve(&c->out, &c->out_cap, c->out_len, PREFIX + size, c->max_pending))
		failed = 1;
	if (!failed) {
		at = c->out + c->out_len;
		at[0] = size & 0xff;
		at[1] = size >> 8 & 0xff;
		at[2] = size >> 16 & 0xff;
		at[3] = size >> 24 & 0xff;
		stream = pb_ostream_from_buffer(at + PREFIX, size);
		if (!pb_encode(&stream, viewwire_v1_AppToDisplay_fields, &message) ||
		    stream.bytes_written != size)
			failed = 1;
		else
			c->out_len += PREFIX + size;
	}
	c->tx_len = 0;
	c->tx_ops = 0;
	c->tx_failed = 0;
	return failed ? -1 : (long)(PREFIX + size);
}

int
vw_flush(vw_conn *c)
{
	ssize_t n;

	while (c->out_off < c->out_len) {
		/* A socket that the display closed must not raise SIGPIPE. */
		n = send(c->fd, c->out + c->out_off, c->out_len - c->out_off, MSG_NOSIGNAL);
		if (n < 0 && errno == ENOTSOCK)
			n = write(c->fd, c->out + c->out_off, c->out_len - c->out_off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				return 0;
			return -1;
		}
		c->out_off += (size_t)n;
	}
	c->out_off = 0;
	c->out_len = 0;
	return 1;
}

size_t
vw_pending(const vw_conn *c)
{
	return c->out_len - c->out_off;
}
