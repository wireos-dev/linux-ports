/* The tests of viewwire.c: run by "make check". */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <pb_encode.h>

#include "viewwire.h"

static int failures;

#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
			failures++; \
		} \
	} while (0)

/* A connection, and the other end of its socket: the display's. */
static vw_conn conn;
static int peer;

static void
start(void)
{
	int pair[2];

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) {
		perror("socketpair");
		exit(1);
	}
	vw_init(&conn, pair[0]);
	peer = pair[1];
}

static void
finish(void)
{
	close(conn.fd);
	close(peer);
	vw_free(&conn);
}

/* Writes a message to the app, with its length prefix. */
static void
send_bytes(const uint8_t *body, size_t len)
{
	uint8_t prefix[4] = { len & 0xff, len >> 8 & 0xff, len >> 16 & 0xff, len >> 24 & 0xff };

	CHECK(write(peer, prefix, 4) == 4);
	if (len > 0)
		CHECK(write(peer, body, len) == (ssize_t)len);
}

static size_t
encode_event(const viewwire_v1_DisplayToApp *event, uint8_t *buf, size_t size)
{
	pb_ostream_t stream = pb_ostream_from_buffer(buf, size);

	CHECK(pb_encode(&stream, viewwire_v1_DisplayToApp_fields, event));
	return stream.bytes_written;
}

static void
send_event(const viewwire_v1_DisplayToApp *event)
{
	uint8_t buf[512];

	send_bytes(buf, encode_event(event, buf, sizeof(buf)));
}

static viewwire_v1_DisplayToApp
viewport(float width, float height)
{
	viewwire_v1_DisplayToApp event = viewwire_v1_DisplayToApp_init_zero;

	event.which_body = viewwire_v1_DisplayToApp_viewport_tag;
	event.body.viewport.width = width;
	event.body.viewport.height = height;
	return event;
}

static viewwire_v1_DisplayToApp
key_down(const char *key, const char *text)
{
	viewwire_v1_DisplayToApp event = viewwire_v1_DisplayToApp_init_zero;

	event.which_body = viewwire_v1_DisplayToApp_key_tag;
	event.body.key.phase = viewwire_v1_KeyEvent_Phase_PHASE_DOWN;
	event.body.key.layer_id = 1;
	strcpy(event.body.key.code, "KeyA");
	strcpy(event.body.key.key, key);
	strcpy(event.body.key.text, text);
	return event;
}

static void
test_a_message_is_read_whole_however_it_arrives(void)
{
	viewwire_v1_DisplayToApp event = viewport(800, 600), got;
	uint8_t buf[64], framed[68];
	size_t len, i;

	start();
	len = encode_event(&event, buf, sizeof(buf));
	framed[0] = (uint8_t)len;
	framed[1] = framed[2] = framed[3] = 0;
	memcpy(framed + 4, buf, len);
	CHECK(vw_read(&conn) == 1);
	CHECK(vw_next_event(&conn, &got) == 0);
	/* Byte by byte: there is no event before the last. */
	for (i = 0; i < len + 4; i++) {
		CHECK(vw_next_event(&conn, &got) == 0);
		CHECK(write(peer, framed + i, 1) == 1);
		CHECK(vw_read(&conn) == 1);
	}
	CHECK(vw_next_event(&conn, &got) == 1);
	CHECK(got.which_body == viewwire_v1_DisplayToApp_viewport_tag);
	CHECK(got.body.viewport.width == 800 && got.body.viewport.height == 600);
	CHECK(vw_next_event(&conn, &got) == 0);

	/* Three in one read, the second a key. */
	send_event(&event);
	event = key_down("é", "é");
	send_event(&event);
	event = viewport(1, 2);
	send_event(&event);
	CHECK(vw_read(&conn) == 1);
	CHECK(vw_next_event(&conn, &got) == 1);
	CHECK(vw_next_event(&conn, &got) == 1);
	CHECK(got.which_body == viewwire_v1_DisplayToApp_key_tag);
	CHECK(strcmp(got.body.key.text, "é") == 0 && strcmp(got.body.key.code, "KeyA") == 0);
	CHECK(vw_next_event(&conn, &got) == 1);
	CHECK(got.body.viewport.height == 2);
	CHECK(vw_next_event(&conn, &got) == 0);

	/* The display closes. */
	close(peer);
	peer = -1;
	CHECK(vw_read(&conn) == 0);
	finish();
}

static void
test_what_breaks_a_limit_is_dropped(void)
{
	viewwire_v1_DisplayToApp event, got;
	uint8_t raw[200];
	size_t i;
	const char *bad_text[] = { "\x1b", "a\x7f", "\xc2\x85", "\xff", "\xc3", "\xed\xa0\x80", "\xc0\x80" };

	start();
	event = viewport(NAN, 600);
	CHECK(!vw_event_valid(&event));
	event = viewport(INFINITY, 600);
	CHECK(!vw_event_valid(&event));
	event = viewport(-1, 600);
	CHECK(!vw_event_valid(&event));
	event = viewport(2000000, 600);
	CHECK(!vw_event_valid(&event));
	event = viewport(0, 0);
	CHECK(vw_event_valid(&event));

	event = key_down("a", "a");
	CHECK(vw_event_valid(&event));
	event = key_down("Enter", "");
	CHECK(vw_event_valid(&event));
	event = key_down("", "");
	CHECK(!vw_event_valid(&event));
	for (i = 0; i < sizeof(bad_text) / sizeof(bad_text[0]); i++) {
		event = key_down("a", bad_text[i]);
		CHECK(!vw_event_valid(&event));
		event = key_down(bad_text[i], "");
		CHECK(!vw_event_valid(&event));
	}
	event = key_down("a", "a");
	strcpy(event.body.key.code, "Key-A");
	CHECK(!vw_event_valid(&event));
	event = key_down("a", "a");
	event.body.key.layer_id = 0;
	CHECK(!vw_event_valid(&event));
	event = key_down("a", "a");
	event.body.key.phase = viewwire_v1_KeyEvent_Phase_PHASE_UP;
	CHECK(!vw_event_valid(&event));
	event = key_down("a", "");
	event.body.key.phase = (viewwire_v1_KeyEvent_Phase)7;
	CHECK(!vw_event_valid(&event));

	memset(&event, 0, sizeof(event));
	event.which_body = viewwire_v1_DisplayToApp_pointer_tag;
	event.body.pointer.phase = viewwire_v1_PointerEvent_Phase_PHASE_MOVE;
	event.body.pointer.x = -5;
	CHECK(vw_event_valid(&event));
	event.body.pointer.y = NAN;
	CHECK(!vw_event_valid(&event));
	event.body.pointer.y = 0;
	event.body.pointer.phase = viewwire_v1_PointerEvent_Phase_PHASE_UNSPECIFIED;
	CHECK(!vw_event_valid(&event));
	/* Another button goes with its own phases, and the primary with
	 * down and up. */
	event.body.pointer.phase = viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_DOWN;
	event.body.pointer.button = 2;
	event.body.pointer.buttons = 4;
	event.body.pointer.shift = true;
	CHECK(vw_event_valid(&event));
	event.body.pointer.button = 0;
	CHECK(!vw_event_valid(&event));
	event.body.pointer.phase = viewwire_v1_PointerEvent_Phase_PHASE_UP;
	CHECK(vw_event_valid(&event));
	event.body.pointer.button = 1;
	CHECK(!vw_event_valid(&event));
	event.body.pointer.phase = viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_UP;
	event.body.pointer.button = 32;
	CHECK(!vw_event_valid(&event));

	memset(&event, 0, sizeof(event));
	event.which_body = viewwire_v1_DisplayToApp_wheel_tag;
	event.body.wheel.layer_id = 4;
	event.body.wheel.delta_y = -3;
	event.body.wheel.delta_mode = viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_LINE;
	CHECK(vw_event_valid(&event));
	event.body.wheel.delta_x = INFINITY;
	CHECK(!vw_event_valid(&event));
	event.body.wheel.delta_x = 0;
	event.body.wheel.delta_mode = (viewwire_v1_WheelEvent_DeltaMode)3;
	CHECK(!vw_event_valid(&event));
	event.body.wheel.delta_mode = viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_PIXEL;
	event.body.wheel.layer_id = 0;
	CHECK(!vw_event_valid(&event));

	/* A key of 70 bytes, which the generated code has no room for:
	 * DisplayToApp.key (4), KeyEvent.phase = 1, KeyEvent.key (4). */
	raw[0] = 0x22;
	raw[1] = 2 + 2 + 70;
	raw[2] = 0x08;
	raw[3] = 0x01;
	raw[4] = 0x22;
	raw[5] = 70;
	memset(raw + 6, 'a', 70);
	CHECK(!vw_decode_event(raw, 76, &got));
	/* Not a message at all, a truncated one, an empty one, and a body
	 * of a protocol to come. */
	memset(raw, 0xff, sizeof(raw));
	CHECK(!vw_decode_event(raw, sizeof(raw), &got));
	raw[0] = 0x0a;
	raw[1] = 0x0a;
	raw[2] = 0x0d;
	CHECK(!vw_decode_event(raw, 3, &got));
	CHECK(!vw_decode_event(raw, 0, &got));
	raw[0] = 0x7a;
	raw[1] = 0x00;
	CHECK(!vw_decode_event(raw, 2, &got));

	/* On the stream, what is dropped does not stop what follows. */
	memset(raw, 0xff, sizeof(raw));
	send_bytes(raw, sizeof(raw));
	send_bytes(raw, 0);
	event = viewport(NAN, 1);
	send_event(&event);
	event = viewport(3, 4);
	send_event(&event);
	CHECK(vw_read(&conn) == 1);
	CHECK(vw_next_event(&conn, &got) == 1);
	CHECK(got.body.viewport.width == 3);
	CHECK(vw_next_event(&conn, &got) == 0);
	finish();
}

static void
test_a_message_too_long_is_skipped_or_ends_the_connection(void)
{
	viewwire_v1_DisplayToApp event = viewport(5, 6), got;
	uint8_t chunk[1000];
	uint8_t prefix[4];
	size_t i, len = 5000;

	start();
	conn.max_input = 256;
	/* 5000 bytes are more than is listened to, and less than the
	 * protocol's limit: they are passed over, in pieces. */
	memset(chunk, 0x55, sizeof(chunk));
	prefix[0] = len & 0xff;
	prefix[1] = len >> 8;
	prefix[2] = prefix[3] = 0;
	CHECK(write(peer, prefix, 4) == 4);
	for (i = 0; i < 5; i++) {
		CHECK(write(peer, chunk, sizeof(chunk)) == (ssize_t)sizeof(chunk));
		CHECK(vw_read(&conn) == 1);
		CHECK(vw_next_event(&conn, &got) == 0);
	}
	CHECK(conn.in_cap <= 2 * (256 + 4));
	send_event(&event);
	CHECK(vw_read(&conn) == 1);
	CHECK(vw_next_event(&conn, &got) == 1);
	CHECK(got.body.viewport.width == 5);

	/* More than 16 MiB is invalid. */
	prefix[0] = 1;
	prefix[1] = prefix[2] = 0;
	prefix[3] = 1;
	CHECK(write(peer, prefix, 4) == 4);
	send_event(&event);
	CHECK(vw_read(&conn) == 1);
	CHECK(!vw_failed(&conn));
	CHECK(vw_next_event(&conn, &got) == 0);
	CHECK(vw_failed(&conn));
	CHECK(vw_read(&conn) == -1);
	finish();
}

static int
contains(const uint8_t *data, size_t len, const char *what, size_t what_len)
{
	size_t i;

	for (i = 0; i + what_len <= len; i++)
		if (memcmp(data + i, what, what_len) == 0)
			return 1;
	return 0;
}

static void
test_a_transaction_is_one_framed_message(void)
{
	/* SetRoot of layer 5, in an Operation, a Transaction, and an
	 * AppToDisplay, after the length. */
	const uint8_t expected[] = { 8, 0, 0, 0, 0x0a, 0x06, 0x0a, 0x04, 0x1a, 0x02, 0x08, 0x05 };
	uint8_t got[4096];
	viewwire_v1_SetLayer layer = viewwire_v1_SetLayer_init_zero;
	uint32_t children[3] = { 2, 3, 4 };
	char text[] = "hello";
	ssize_t n;
	long sent;

	start();
	CHECK(vw_commit(&conn) == 0);
	vw_set_root(&conn, 5);
	CHECK(vw_operations(&conn) == 1);
	CHECK(vw_commit(&conn) == (long)sizeof(expected));
	CHECK(vw_operations(&conn) == 0);
	CHECK(vw_pending(&conn) == sizeof(expected));
	CHECK(vw_flush(&conn) == 1);
	CHECK(vw_pending(&conn) == 0);
	n = read(peer, got, sizeof(got));
	CHECK(n == (ssize_t)sizeof(expected) && memcmp(got, expected, sizeof(expected)) == 0);

	/* A layer with text and children, which are pointers: they are
	 * encoded when the operation is added. */
	layer.id = 1;
	layer.has_properties = true;
	layer.properties.has_frame = true;
	layer.properties.frame.width = 90;
	layer.properties.has_text = true;
	layer.properties.text.content = text;
	layer.has_children = true;
	layer.children.ids = children;
	layer.children.ids_count = 3;
	vw_set_layer(&conn, &layer);
	text[0] = 'j';
	children[0] = 9;
	vw_remove_layer(&conn, 2);
	vw_set_keyboard_focus(&conn, 1);
	sent = vw_commit(&conn);
	CHECK(sent > 20);
	CHECK(vw_flush(&conn) == 1);
	n = read(peer, got, sizeof(got));
	CHECK(n == sent);
	CHECK((long)got[0] == sent - 4 && got[1] == 0);
	CHECK(contains(got, (size_t)n, "hello", 5));
	CHECK(contains(got, (size_t)n, "\x02\x03\x04", 3));
	finish();
}

static void
test_a_display_that_does_not_read_never_blocks_the_app(void)
{
	viewwire_v1_SetLayer layer = viewwire_v1_SetLayer_init_zero;
	char text[2001];
	uint8_t sink[65536];
	size_t queued = 0, drained = 0;
	ssize_t n;
	long sent;
	int i, flushed = 1;

	start();
	conn.max_pending = 1024 * 1024;
	memset(text, 'x', sizeof(text) - 1);
	text[sizeof(text) - 1] = 0;
	layer.id = 1;
	layer.has_properties = true;
	layer.properties.has_text = true;
	layer.properties.text.content = text;
	/* Two megabytes, into a socket that holds a fraction of them. */
	for (i = 0; i < 1000; i++) {
		vw_set_layer(&conn, &layer);
		sent = vw_commit(&conn);
		if (sent < 0)
			break;
		queued += (size_t)sent;
		flushed = vw_flush(&conn);
		CHECK(flushed >= 0);
	}
	/* The queue has a bound, and says when it is reached. */
	CHECK(i < 1000 && i > 100);
	CHECK(flushed == 0);
	CHECK(vw_pending(&conn) <= conn.max_pending);
	CHECK(vw_operations(&conn) == 0);
	/* Once the display reads, everything that was queued arrives. */
	while (drained < queued) {
		n = read(peer, sink, sizeof(sink));
		if (n <= 0)
			break;
		drained += (size_t)n;
		CHECK(vw_flush(&conn) >= 0);
	}
	CHECK(drained == queued);
	CHECK(vw_pending(&conn) == 0);

	/* A display that is gone is an error, not a signal. */
	close(peer);
	peer = -1;
	vw_set_root(&conn, 1);
	CHECK(vw_commit(&conn) > 0);
	CHECK(vw_flush(&conn) == -1);
	finish();
}

static void
test_layer_ids_are_never_zero_and_are_given_out_again(void)
{
	uint32_t a, b, c;

	start();
	a = vw_new_id(&conn);
	b = vw_new_id(&conn);
	CHECK(a != 0 && b != 0 && a != b);
	vw_free_id(&conn, a);
	vw_free_id(&conn, 0);
	c = vw_new_id(&conn);
	CHECK(c == a);
	c = vw_new_id(&conn);
	CHECK(c != a && c != b && c != 0);
	conn.next_id = UINT32_MAX;
	CHECK(vw_new_id(&conn) == 0);
	finish();
}

static viewwire_v1_DisplayToApp
capabilities(void)
{
	viewwire_v1_DisplayToApp event = viewwire_v1_DisplayToApp_init_zero;
	viewwire_v1_Capabilities *caps = &event.body.capabilities;

	event.which_body = viewwire_v1_DisplayToApp_capabilities_tag;
	caps->features_count = 2;
	strcpy(caps->features[0], "keys");
	strcpy(caps->features[1], "fixed-pitch-text");
	caps->screen_pixels_per_logical_pixel = 2;
	caps->fonts_count = 1;
	strcpy(caps->fonts[0].family, "monospace");
	caps->fonts[0].zero_advance = 0.6f;
	caps->fonts[0].ascent = 0.8f;
	caps->fonts[0].descent = 0.2f;
	caps->fonts[0].line_height = 1.2f;
	return event;
}

static void
test_capabilities_and_text_sizes_are_validated(void)
{
	viewwire_v1_DisplayToApp event, got;
	const viewwire_v1_FontMetrics *mono;
	uint8_t buf[8192];
	size_t len;

	start();
	event = capabilities();
	CHECK(vw_event_valid(&event));
	len = encode_event(&event, buf, sizeof(buf));
	CHECK(vw_decode_event(buf, len, &got) == 1);
	CHECK(vw_has_feature(&got.body.capabilities, "fixed-pitch-text"));
	CHECK(!vw_has_feature(&got.body.capabilities, "fixed-pitch"));
	mono = vw_font_metrics(&got.body.capabilities, "monospace");
	CHECK(mono && mono->zero_advance == 0.6f && mono->line_height == 1.2f);
	CHECK(!vw_font_metrics(&got.body.capabilities, "serif"));
	/* A display older than the tap slops sends none. */
	CHECK(vw_tap_slop(&got.body.capabilities, 3) == 3);
	CHECK(vw_touch_tap_slop(&got.body.capabilities, 12) == 12);
	CHECK(vw_touch_tap_slop(NULL, 12) == 12);

	event = capabilities();
	event.body.capabilities.has_tap_slop = true;
	event.body.capabilities.tap_slop = 4;
	event.body.capabilities.has_touch_tap_slop = true;
	event.body.capabilities.touch_tap_slop = 10;
	len = encode_event(&event, buf, sizeof(buf));
	CHECK(vw_decode_event(buf, len, &got) == 1);
	CHECK(vw_tap_slop(&got.body.capabilities, 3) == 4);
	CHECK(vw_touch_tap_slop(&got.body.capabilities, 12) == 10);
	/* Without a touch slop, a touch is a pointer like any other. */
	got.body.capabilities.has_touch_tap_slop = false;
	CHECK(vw_touch_tap_slop(&got.body.capabilities, 12) == 4);
	event.body.capabilities.tap_slop = 0;
	CHECK(!vw_event_valid(&event));
	event.body.capabilities.tap_slop = 4;
	event.body.capabilities.touch_tap_slop = 65;
	CHECK(!vw_event_valid(&event));
	event.body.capabilities.touch_tap_slop = NAN;
	CHECK(!vw_event_valid(&event));
	event.body.capabilities.touch_tap_slop = 64;
	CHECK(vw_event_valid(&event));

	event = capabilities();
	strcpy(event.body.capabilities.features[1], "Keys");
	CHECK(!vw_event_valid(&event));
	event = capabilities();
	strcpy(event.body.capabilities.features[1], "keys");
	CHECK(!vw_event_valid(&event));
	event = capabilities();
	event.body.capabilities.features[1][0] = '\0';
	CHECK(!vw_event_valid(&event));
	event = capabilities();
	event.body.capabilities.screen_pixels_per_logical_pixel = 0;
	CHECK(!vw_event_valid(&event));
	event = capabilities();
	event.body.capabilities.has_screen_pixels_per_inch = true;
	event.body.capabilities.screen_pixels_per_inch = NAN;
	CHECK(!vw_event_valid(&event));
	event = capabilities();
	strcpy(event.body.capabilities.fonts[0].family, "mono;space");
	CHECK(!vw_event_valid(&event));
	event = capabilities();
	event.body.capabilities.fonts[0].zero_advance = 17;
	CHECK(!vw_event_valid(&event));
	event = capabilities();
	event.body.capabilities.fonts[0].line_height = 0.5f;
	CHECK(!vw_event_valid(&event));
	event = capabilities();
	event.body.capabilities.fonts_count = 2;
	event.body.capabilities.fonts[1] = event.body.capabilities.fonts[0];
	CHECK(!vw_event_valid(&event));

	memset(&event, 0, sizeof(event));
	event.which_body = viewwire_v1_DisplayToApp_text_size_tag;
	event.body.text_size.layer_id = 3;
	event.body.text_size.width = 90;
	event.body.text_size.height = 18;
	event.body.text_size.baseline = 14;
	CHECK(vw_event_valid(&event));
	event.body.text_size.baseline = 19;
	CHECK(!vw_event_valid(&event));
	event.body.text_size.baseline = 14;
	event.body.text_size.layer_id = 0;
	CHECK(!vw_event_valid(&event));
	finish();
}

int
main(void)
{
	test_a_message_is_read_whole_however_it_arrives();
	test_what_breaks_a_limit_is_dropped();
	test_a_message_too_long_is_skipped_or_ends_the_connection();
	test_a_transaction_is_one_framed_message();
	test_a_display_that_does_not_read_never_blocks_the_app();
	test_layer_ids_are_never_zero_and_are_given_out_again();
	test_capabilities_and_text_sizes_are_validated();
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("viewwire-c: all tests passed\n");
	return 0;
}
