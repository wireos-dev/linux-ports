/* The tests of wireos.c: run by "make check". */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "wireos.h"

static int failures;

#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
			failures++; \
		} \
	} while (0)

/* A channel, and the other end of its socket: the service's. */
static ws_channel ch;
static int peer;

static void
start(void)
{
	int pair[2];

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) {
		perror("socketpair");
		exit(1);
	}
	CHECK(ws_open(&ch, pair[0]) == 0);
	peer = pair[1];
}

static void
finish(void)
{
	close(ch.fd);
	close(peer);
	ws_free(&ch);
}

/* Writes bytes to the app, with a length prefix of len. */
static void
send_framed(const char *body, size_t len)
{
	uint8_t prefix[4] = { len & 0xff, len >> 8 & 0xff, len >> 16 & 0xff, len >> 24 & 0xff };

	CHECK(write(peer, prefix, 4) == 4);
	if (len > 0)
		CHECK(write(peer, body, len) == (ssize_t)len);
}

static void
send_text(const char *body)
{
	send_framed(body, strlen(body));
}

/* Reads one message the app sent into buf, NUL-terminated. */
static size_t
received(char *buf, size_t cap)
{
	uint8_t prefix[4];
	size_t len;

	CHECK(read(peer, prefix, 4) == 4);
	len = (size_t)prefix[0] | (size_t)prefix[1] << 8 | (size_t)prefix[2] << 16 | (size_t)prefix[3] << 24;
	CHECK(len < cap);
	CHECK(read(peer, buf, len) == (ssize_t)len);
	buf[len] = '\0';
	return len;
}

/* Reads what arrived and takes the next event. */
static int
next(ws_event *event)
{
	CHECK(ws_read(&ch) == 1 || ws_failed(&ch));
	return ws_next_event(&ch, event);
}

static void
test_only_a_socket_is_a_channel(void)
{
	int fds[2];
	ws_channel other;

	CHECK(pipe(fds) == 0);
	CHECK(ws_open(&other, fds[0]) == -1);
	close(fds[0]);
	close(fds[1]);
	/* A closed descriptor, as an app without a permission has. */
	CHECK(ws_open(&other, fds[0]) == -1);
	CHECK(ws_read(&other) == -1);
	CHECK(ws_menu_set(&other, NULL, 0) == -1);
}

static void
test_a_menu_is_sent_as_menu_set(void)
{
	static const ws_entry sizes[] = {
		{ "font.larger", "Larger", 0, 1, 0, NULL, 0, { "=", "+" } },
		{ "font.default", "Default", 0, 0, 0, NULL, 0, { NULL } },
	};
	static const ws_entry themes[] = {
		{ "theme.ghostty", "Ghostty", 1, 1, 0, NULL, 0, { NULL } },
	};
	const ws_entry menu[] = {
		{ NULL, "Font Size", 0, 0, 0, sizes, 2, { NULL } },
		{ NULL, "Theme", 0, 0, 1, themes, 1, { NULL } },
		{ "x", "a \"b\" \\ \n\x1f é", 0, 1, 0, NULL, 0, { NULL } },
	};
	char buf[4096];

	start();
	CHECK(ws_menu_set(&ch, menu, 3) == 0);
	CHECK(ws_pending(&ch) == 0);
	received(buf, sizeof(buf));
	CHECK(!strcmp(buf,
	              "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"menu.set\",\"params\":{\"items\":["
	              "{\"label\":\"Font Size\",\"radio\":false,\"items\":["
	              "{\"id\":\"font.larger\",\"label\":\"Larger\",\"checked\":false,\"enabled\":true,"
	              "\"shortcuts\":[\"=\",\"+\"]},"
	              "{\"id\":\"font.default\",\"label\":\"Default\",\"checked\":false,\"enabled\":false}]},"
	              "{\"label\":\"Theme\",\"radio\":true,\"items\":["
	              "{\"id\":\"theme.ghostty\",\"label\":\"Ghostty\",\"checked\":true,\"enabled\":true}]},"
	              "{\"id\":\"x\",\"label\":\"a \\\"b\\\" \\\\ \\u000a\\u001f é\",\"checked\":false,\"enabled\":true}]}}"));
	/* The next request has the next id; none takes the menu away. */
	CHECK(ws_menu_set(&ch, NULL, 0) == 0);
	received(buf, sizeof(buf));
	CHECK(!strcmp(buf, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"menu.set\",\"params\":{\"items\":[]}}"));
	finish();
}

static void
test_a_menu_too_long_for_a_message_is_not_sent(void)
{
	static char label[2048];
	ws_entry many[64];
	size_t i;

	start();
	memset(label, 'x', sizeof(label) - 1);
	for (i = 0; i < 64; i++) {
		ws_entry e = { "id", label, 0, 1, 0, NULL, 0, { NULL } };
		many[i] = e;
	}
	CHECK(ws_menu_set(&ch, many, 64) == -1);
	CHECK(!ws_failed(&ch) && ws_pending(&ch) == 0);
	finish();
}

static void
test_events_and_responses_are_read(void)
{
	ws_event event;
	char buf[256];

	start();
	CHECK(ws_menu_set(&ch, NULL, 0) == 0);
	received(buf, sizeof(buf));
	/* The response, then two events, the first in pieces. */
	send_text("{\"jsonrpc\": \"2.0\", \"id\": 1, \"result\": {}}");
	{
		const char *e = "{\"jsonrpc\":\"2.0\",\"method\":\"menu.picked\",\"params\":{\"id\":\"theme.dracula\"}}";
		uint8_t prefix[4] = { (uint8_t)strlen(e), 0, 0, 0 };
		CHECK(write(peer, prefix, 3) == 3);
		CHECK(next(&event) == 0);
		CHECK(write(peer, prefix + 3, 1) == 1);
		CHECK(write(peer, e, 10) == 10);
		CHECK(next(&event) == 0);
		CHECK(write(peer, e + 10, strlen(e) - 10) == (ssize_t)(strlen(e) - 10));
	}
	CHECK(next(&event) == 1);
	CHECK(!strcmp(event.method, "menu.picked") && !strcmp(event.id, "theme.dracula"));
	/* Escapes, members in any order, more than is asked for, no
	 * parameters. */
	send_text(" {\"params\": {\"x\": [1, {\"y\": null}], \"id\": \"a\\u002eb\"}, \"method\": \"menu.picked\", "
	          "\"jsonrpc\": \"2.0\"} ");
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"other.event\"}");
	CHECK(next(&event) == 1);
	CHECK(!strcmp(event.id, "a.b"));
	CHECK(next(&event) == 1);
	CHECK(!strcmp(event.method, "other.event") && event.id[0] == '\0');
	/* An id that is not a string, or too long, is no id. */
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"menu.picked\",\"params\":{\"id\":7}}");
	CHECK(next(&event) == 1 && event.id[0] == '\0');
	memset(buf, 'i', 65);
	snprintf(buf + 65, sizeof(buf) - 65, "%s", "");
	{
		char message[256];
		snprintf(message, sizeof(message),
		         "{\"jsonrpc\":\"2.0\",\"method\":\"menu.picked\",\"params\":{\"id\":\"%.65s\"}}", buf);
		send_text(message);
	}
	CHECK(next(&event) == 1 && event.id[0] == '\0');
	/* An error answers a request too, and is only written down. */
	CHECK(ws_menu_set(&ch, NULL, 0) == 0);
	received(buf, sizeof(buf));
	send_text("{\"jsonrpc\":\"2.0\",\"id\":2,\"error\":{\"code\":-32602,\"message\":\"items is not a list\"}}");
	CHECK(next(&event) == 0 && !ws_failed(&ch));
	finish();
}

static void
test_a_setting_is_set_and_its_change_is_read(void)
{
	ws_event event;
	char buf[8192], key[WS_MAX_KEY + 2], text[WS_MAX_STRING + 2], message[2 * WS_MAX_STRING];

	start();
	CHECK(ws_settings_set_string(&ch, "theme", "Ann \"A\"\\\n") == 0);
	received(buf, sizeof(buf));
	CHECK(!strcmp(buf, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"settings.set\",\"params\":"
	                   "{\"key\":\"theme\",\"value\":\"Ann \\\"A\\\"\\\\\\u000a\"}}"));
	CHECK(ws_settings_set_integer(&ch, "fontSize", -17) == 0);
	received(buf, sizeof(buf));
	CHECK(!strcmp(buf, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"settings.set\",\"params\":"
	                   "{\"key\":\"fontSize\",\"value\":-17}}"));
	/* What is longer than its bound is not sent. */
	memset(key, 'k', sizeof(key) - 1);
	key[sizeof(key) - 1] = '\0';
	memset(text, 't', sizeof(text) - 1);
	text[sizeof(text) - 1] = '\0';
	CHECK(ws_settings_set_string(&ch, key, "a") == -1);
	CHECK(ws_settings_set_string(&ch, "", "a") == -1);
	CHECK(ws_settings_set_string(&ch, "theme", text) == -1);
	CHECK(ws_settings_set_integer(&ch, "fontSize", 9007199254740992LL) == -1);
	CHECK(ws_pending(&ch) == 0 && !ws_failed(&ch));
	text[WS_MAX_STRING] = '\0';
	CHECK(ws_settings_set_string(&ch, "theme", text) == 0);
	received(buf, sizeof(buf));
	send_text("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}");
	send_text("{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{}}");
	send_text("{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{}}");

	/* Each kind of value. */
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":"
	          "{\"key\":\"theme\",\"value\":\"Rose \\\"Pine\\\"\"}}");
	CHECK(next(&event) == 1);
	CHECK(!strcmp(event.method, "settings.changed") && !strcmp(event.key, "theme"));
	CHECK(event.value_kind == WS_VALUE_STRING && !strcmp(event.text, "Rose \"Pine\""));
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"value\":18,\"key\":\"fontSize\"}}");
	CHECK(next(&event) == 1 && !strcmp(event.key, "fontSize"));
	CHECK(event.value_kind == WS_VALUE_INTEGER && event.integer == 18);
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"key\":\"on\",\"value\":true}}");
	CHECK(next(&event) == 1 && event.value_kind == WS_VALUE_BOOLEAN && event.integer == 1);
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"key\":\"on\",\"value\":false}}");
	CHECK(next(&event) == 1 && event.value_kind == WS_VALUE_BOOLEAN && event.integer == 0);
	/* A value that is none of them, or too long, is no value; the key
	 * of the event before is not kept. */
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"value\":1.5}}");
	CHECK(next(&event) == 1 && event.value_kind == WS_VALUE_NONE && event.key[0] == '\0');
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"key\":\"k\",\"value\":null}}");
	CHECK(next(&event) == 1 && event.value_kind == WS_VALUE_NONE);
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"key\":\"k\",\"value\":[\"a\"]}}");
	CHECK(next(&event) == 1 && event.value_kind == WS_VALUE_NONE);
	text[WS_MAX_STRING] = 't';
	snprintf(message, sizeof(message),
	         "{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"key\":\"%s\",\"value\":\"%s\"}}",
	         key, text);
	send_text(message);
	CHECK(next(&event) == 1 && event.value_kind == WS_VALUE_NONE && event.key[0] == '\0');
	text[WS_MAX_STRING] = '\0';
	key[WS_MAX_KEY] = '\0';
	snprintf(message, sizeof(message),
	         "{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"key\":\"%s\",\"value\":\"%s\"}}",
	         key, text);
	send_text(message);
	CHECK(next(&event) == 1 && event.value_kind == WS_VALUE_STRING && strlen(event.text) == WS_MAX_STRING);
	CHECK(strlen(event.key) == WS_MAX_KEY);
	/* A parameter twice is no parameter, and the channel stays open. */
	send_text("{\"jsonrpc\":\"2.0\",\"method\":\"settings.changed\",\"params\":{\"value\":1,\"value\":2}}");
	CHECK(next(&event) == 1 && event.value_kind == WS_VALUE_NONE);
	CHECK(!ws_failed(&ch));
	finish();
}

/* Each of these fails the channel. */
static void
test_what_the_service_does_not_send_fails_the_channel(void)
{
	static const char *bad[] = {
		"",
		"nonsense",
		"[]",
		"{}",
		"{\"jsonrpc\":\"1.0\",\"method\":\"m\"}",
		"{\"jsonrpc\":\"2.0\",\"method\":7}",
		"{\"jsonrpc\":\"2.0\",\"method\":\"m\",\"params\":[]}",
		"{\"jsonrpc\":\"2.0\",\"method\":\"m\"} x",
		"{\"jsonrpc\":\"2.0\",\"method\":\"m\",\"method\":\"n\"}",
		"{\"jsonrpc\":\"2.0\",\"method\":\"m\",}",
		"{\"jsonrpc\":\"2.0\",\"method\":\"a\x01\"}",
		"{\"jsonrpc\":\"2.0\",\"method\":\"\\ud800\"}",
		"{\"jsonrpc\":\"2.0\",\"method\":\"\xc3\x28\"}",
		"{\"jsonrpc\":\"2.0\",\"method\":\"m\",\"params\":{\"a\":01}}",
		"{\"jsonrpc\":\"2.0\",\"method\":\"m\",\"params\":{\"a\":tru}}",
		/* A response to no request, and one with both. */
		"{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}",
	};
	char deep[200];
	ws_event event;
	size_t i;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		start();
		send_text(bad[i]);
		CHECK(next(&event) == 0);
		if (!ws_failed(&ch))
			fprintf(stderr, "not refused: %s\n", bad[i]);
		CHECK(ws_failed(&ch));
		CHECK(ws_read(&ch) == -1);
		finish();
	}
	/* Nested beyond the bound. */
	start();
	strcpy(deep, "{\"jsonrpc\":\"2.0\",\"method\":\"m\",\"params\":{\"a\":");
	for (i = strlen(deep); i < 150; i++)
		deep[i] = '[';
	deep[i] = '\0';
	send_text(deep);
	CHECK(next(&event) == 0 && ws_failed(&ch));
	finish();
	/* A length beyond a message's: nothing of it is kept. */
	start();
	{
		uint8_t prefix[4] = { 1, 0, 1, 0 };
		CHECK(write(peer, prefix, 4) == 4);
	}
	CHECK(next(&event) == 0 && ws_failed(&ch));
	finish();
	/* A response with a result and an error, after a request. */
	start();
	CHECK(ws_menu_set(&ch, NULL, 0) == 0);
	{
		char buf[256];
		received(buf, sizeof(buf));
	}
	send_text("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{},\"error\":{\"code\":1,\"message\":\"\"}}");
	CHECK(next(&event) == 0 && ws_failed(&ch));
	finish();
}

static void
test_the_longest_message_is_read(void)
{
	static char body[WS_MAX_MESSAGE + 1];
	const char *head = "{\"jsonrpc\":\"2.0\",\"method\":\"menu.picked\",\"params\":{\"id\":\"z\",\"pad\":\"";
	size_t len = strlen(head);
	ws_event event;

	start();
	memcpy(body, head, len);
	memset(body + len, 'p', WS_MAX_MESSAGE - len - 3);
	memcpy(body + WS_MAX_MESSAGE - 3, "\"}}", 3);
	send_framed(body, WS_MAX_MESSAGE);
	/* The socket gives it in pieces. */
	while (ws_read(&ch) == 1 && !ws_next_event(&ch, &event))
		;
	CHECK(!ws_failed(&ch) && !strcmp(event.id, "z"));
	finish();
}

static void
test_a_closed_service_is_seen(void)
{
	start();
	close(peer);
	CHECK(ws_read(&ch) == 0);
	close(ch.fd);
	ws_free(&ch);
}

int
main(void)
{
	test_only_a_socket_is_a_channel();
	test_a_menu_is_sent_as_menu_set();
	test_a_menu_too_long_for_a_message_is_not_sent();
	test_events_and_responses_are_read();
	test_a_setting_is_set_and_its_change_is_read();
	test_what_the_service_does_not_send_fails_the_channel();
	test_the_longest_message_is_read();
	test_a_closed_service_is_seen();
	if (failures) {
		fprintf(stderr, "%d check(s) of wireos.c failed\n", failures);
		return 1;
	}
	printf("All tests of wireos.c passed.\n");
	return 0;
}
