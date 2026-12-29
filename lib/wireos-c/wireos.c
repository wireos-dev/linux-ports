/* WireOS's system channel for an app written in C: see wireos.h. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "wireos.h"

/* The largest id a request may have: 2^53 - 1. */
#define MAX_REQUEST_ID 9007199254740991LL

int
ws_open(ws_channel *ch, int fd)
{
	struct stat st;
	int flags;

	memset(ch, 0, sizeof(*ch));
	ch->fd = -1;
	ch->next_id = 1;
	if (fstat(fd, &st) != 0 || !S_ISSOCK(st.st_mode))
		return -1;
	flags = fcntl(fd, F_GETFL);
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
		return -1;
	/* What the program starts, the shell above all, does not get it. */
	fcntl(fd, F_SETFD, FD_CLOEXEC);
	ch->fd = fd;
	return 0;
}

void
ws_free(ws_channel *ch)
{
	free(ch->in);
	free(ch->out);
	ch->in = ch->out = NULL;
	ch->in_len = ch->in_cap = ch->out_len = ch->out_cap = 0;
}

int
ws_failed(const ws_channel *ch)
{
	return ch->failed;
}

size_t
ws_pending(const ws_channel *ch)
{
	return ch->out_len;
}

static int
fail(ws_channel *ch, const char *why)
{
	if (!ch->failed)
		fprintf(stderr, "system channel: %s\n", why);
	ch->failed = 1;
	return -1;
}

/* Grows a buffer to hold at least want bytes; want is bounded by the
 * callers. */
static int
reserve(uint8_t **buf, size_t *cap, size_t want)
{
	uint8_t *grown;
	size_t next = *cap ? *cap : 4096;

	if (want <= *cap)
		return 0;
	while (next < want)
		next *= 2;
	if (!(grown = realloc(*buf, next)))
		return -1;
	*buf = grown;
	*cap = next;
	return 0;
}

int
ws_read(ws_channel *ch)
{
	ssize_t n;

	if (ch->failed || ch->fd < 0)
		return -1;
	for (;;) {
		/* At most one message and its prefix are kept: what is
		 * beyond waits in the socket until the program takes the
		 * events. */
		size_t room = WS_MAX_MESSAGE + 4 + 4096;
		if (ch->in_len >= room)
			return 1;
		if (reserve(&ch->in, &ch->in_cap, room) < 0)
			return fail(ch, "out of memory");
		n = read(ch->fd, ch->in + ch->in_len, room - ch->in_len);
		if (n > 0) {
			ch->in_len += (size_t)n;
			continue;
		}
		if (n == 0)
			return 0;
		if (errno == EINTR)
			continue;
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return 1;
		return fail(ch, strerror(errno));
	}
}

int
ws_flush(ws_channel *ch)
{
	ssize_t n;

	while (ch->out_len > 0 && !ch->failed) {
		n = send(ch->fd, ch->out, ch->out_len, MSG_NOSIGNAL);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				return 0;
			return fail(ch, strerror(errno));
		}
		memmove(ch->out, ch->out + n, ch->out_len - (size_t)n);
		ch->out_len -= (size_t)n;
	}
	return ch->failed ? -1 : 0;
}

/* --- Writing JSON --- */

typedef struct {
	char *buf;
	size_t len, cap;
	int over;
} Text;

static void
put(Text *t, const char *s, size_t n)
{
	if (t->over || t->len + n > t->cap) {
		t->over = 1;
		return;
	}
	memcpy(t->buf + t->len, s, n);
	t->len += n;
}

static void
puts_(Text *t, const char *s)
{
	put(t, s, strlen(s));
}

/* A JSON string: quotes, backslashes, and control characters escaped;
 * the rest, UTF-8 or not, as it is, for the service to check. */
static void
putstr(Text *t, const char *s)
{
	char esc[8];

	put(t, "\"", 1);
	for (; s && *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') {
			esc[0] = '\\';
			esc[1] = (char)c;
			put(t, esc, 2);
		} else if (c < 0x20 || c == 0x7f) {
			snprintf(esc, sizeof(esc), "\\u%04x", c);
			put(t, esc, 6);
		} else {
			put(t, (const char *)&c, 1);
		}
	}
	put(t, "\"", 1);
}

static void
putitem(Text *t, const ws_entry *e)
{
	puts_(t, "{\"id\":");
	putstr(t, e->id);
	puts_(t, ",\"label\":");
	putstr(t, e->label);
	puts_(t, e->checked ? ",\"checked\":true" : ",\"checked\":false");
	puts_(t, e->enabled ? ",\"enabled\":true" : ",\"enabled\":false");
	if (e->shortcuts[0]) {
		size_t i;
		puts_(t, ",\"shortcuts\":[");
		for (i = 0; i < WS_MAX_SHORTCUTS && e->shortcuts[i]; i++) {
			if (i)
				puts_(t, ",");
			putstr(t, e->shortcuts[i]);
		}
		puts_(t, "]");
	}
	puts_(t, "}");
}

static int
request(ws_channel *ch, const char *method, Text *params)
{
	char head[96];
	size_t len, at;
	int n;

	if (ch->failed || ch->fd < 0 || params->over)
		return -1;
	n = snprintf(head, sizeof(head), "{\"jsonrpc\":\"2.0\",\"id\":%lld,\"method\":\"%s\",\"params\":",
	             (long long)ch->next_id, method);
	if (n < 0 || (size_t)n >= sizeof(head))
		return -1;
	len = (size_t)n + params->len + 1;
	if (len > WS_MAX_MESSAGE)
		return -1;
	if (ch->out_len + 4 + len > WS_MAX_PENDING)
		return fail(ch, "the service does not read");
	if (reserve(&ch->out, &ch->out_cap, ch->out_len + 4 + len) < 0)
		return fail(ch, "out of memory");
	at = ch->out_len;
	ch->out[at] = len & 0xff;
	ch->out[at + 1] = len >> 8 & 0xff;
	ch->out[at + 2] = len >> 16 & 0xff;
	ch->out[at + 3] = len >> 24 & 0xff;
	memcpy(ch->out + at + 4, head, (size_t)n);
	memcpy(ch->out + at + 4 + n, params->buf, params->len);
	ch->out[at + 4 + len - 1] = '}';
	ch->out_len += 4 + len;
	ch->next_id++;
	ch->waiting++;
	return ws_flush(ch);
}

int
ws_menu_set(ws_channel *ch, const ws_entry *entries, size_t n)
{
	static char buf[WS_MAX_MESSAGE];
	Text t = { buf, 0, sizeof(buf) - 128, 0 };
	size_t i, j;

	puts_(&t, "{\"items\":[");
	for (i = 0; i < n; i++) {
		const ws_entry *e = &entries[i];
		if (i)
			puts_(&t, ",");
		if (e->id) {
			putitem(&t, e);
			continue;
		}
		puts_(&t, "{\"label\":");
		putstr(&t, e->label);
		puts_(&t, e->radio ? ",\"radio\":true,\"items\":[" : ",\"radio\":false,\"items\":[");
		for (j = 0; j < e->nitems; j++) {
			if (j)
				puts_(&t, ",");
			putitem(&t, &e->items[j]);
		}
		puts_(&t, "]}");
	}
	puts_(&t, "]}");
	return request(ch, "menu.set", &t);
}

/* The parameters of settings.set, up to the value, which the caller
 * puts. */
static int
settings_key(Text *t, const char *key)
{
	if (strlen(key) == 0 || strlen(key) > WS_MAX_KEY)
		return -1;
	puts_(t, "{\"key\":");
	putstr(t, key);
	puts_(t, ",\"value\":");
	return 0;
}

int
ws_settings_set_string(ws_channel *ch, const char *key, const char *text)
{
	char buf[2 * WS_MAX_KEY + 6 * WS_MAX_STRING + 64];
	Text t = { buf, 0, sizeof(buf), 0 };

	if (strlen(text) > WS_MAX_STRING || settings_key(&t, key) < 0)
		return -1;
	putstr(&t, text);
	puts_(&t, "}");
	return request(ch, "settings.set", &t);
}

int
ws_settings_set_integer(ws_channel *ch, const char *key, long long integer)
{
	char buf[2 * WS_MAX_KEY + 64], number[32];
	Text t = { buf, 0, sizeof(buf), 0 };

	if (integer > MAX_REQUEST_ID || integer < -MAX_REQUEST_ID || settings_key(&t, key) < 0)
		return -1;
	snprintf(number, sizeof(number), "%lld", integer);
	puts_(&t, number);
	puts_(&t, "}");
	return request(ch, "settings.set", &t);
}

/* --- Reading JSON --- */

/*
 * A parser over one message, which checks that it is JSON as RFC 8259
 * has it, of bounded depth, and keeps nothing: what the caller wants
 * of a value is read as the value is passed over.
 */
typedef struct {
	const uint8_t *p, *end;
	int bad;
} Parser;

static void
spaces(Parser *ps)
{
	while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r'))
		ps->p++;
}

static int
hex4(Parser *ps, unsigned *out)
{
	unsigned v = 0;
	int i;

	if (ps->end - ps->p < 4)
		return -1;
	for (i = 0; i < 4; i++) {
		int c = ps->p[i];
		v <<= 4;
		if (c >= '0' && c <= '9')
			v |= (unsigned)(c - '0');
		else if (c >= 'a' && c <= 'f')
			v |= (unsigned)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			v |= (unsigned)(c - 'A' + 10);
		else
			return -1;
	}
	ps->p += 4;
	*out = v;
	return 0;
}

/* The length of the UTF-8 sequence at p, which is valid, or 0. */
static size_t
utf8_len(const uint8_t *p, const uint8_t *end)
{
	size_t n, i;
	uint32_t c;

	if (p[0] < 0x80)
		return 1;
	if (p[0] >= 0xc2 && p[0] <= 0xdf)
		n = 2;
	else if (p[0] >= 0xe0 && p[0] <= 0xef)
		n = 3;
	else if (p[0] >= 0xf0 && p[0] <= 0xf4)
		n = 4;
	else
		return 0;
	if ((size_t)(end - p) < n)
		return 0;
	c = p[0] & (0x7f >> n);
	for (i = 1; i < n; i++) {
		if ((p[i] & 0xc0) != 0x80)
			return 0;
		c = c << 6 | (p[i] & 0x3f);
	}
	if ((n == 3 && (c < 0x800 || (c >= 0xd800 && c <= 0xdfff))) || (n == 4 && (c < 0x10000 || c > 0x10ffff)))
		return 0;
	return n;
}

/* Appends a code point as UTF-8, if it fits. */
static void
emit(char *out, size_t cap, size_t *len, int *over, uint32_t c)
{
	char b[4];
	size_t n;

	if (c < 0x80) {
		b[0] = (char)c;
		n = 1;
	} else if (c < 0x800) {
		b[0] = (char)(0xc0 | c >> 6);
		b[1] = (char)(0x80 | (c & 0x3f));
		n = 2;
	} else if (c < 0x10000) {
		b[0] = (char)(0xe0 | c >> 12);
		b[1] = (char)(0x80 | (c >> 6 & 0x3f));
		b[2] = (char)(0x80 | (c & 0x3f));
		n = 3;
	} else {
		b[0] = (char)(0xf0 | c >> 18);
		b[1] = (char)(0x80 | (c >> 12 & 0x3f));
		b[2] = (char)(0x80 | (c >> 6 & 0x3f));
		b[3] = (char)(0x80 | (c & 0x3f));
		n = 4;
	}
	if (*len + n >= cap) {
		*over = 1;
		return;
	}
	memcpy(out + *len, b, n);
	*len += n;
}

/*
 * Passes over a string, at the opening quote. If out is not NULL, the
 * string is decoded into it as UTF-8, NUL-terminated, and *fits says
 * whether all of it fitted in cap bytes.
 */
static void
string(Parser *ps, char *out, size_t cap, int *fits)
{
	size_t len = 0;
	int over = 0;
	unsigned u, lo;

	ps->p++;
	while (ps->p < ps->end && *ps->p != '"') {
		uint32_t c;
		if (*ps->p < 0x20) {
			ps->bad = 1;
			return;
		}
		if (*ps->p == '\\') {
			ps->p++;
			if (ps->p >= ps->end) {
				ps->bad = 1;
				return;
			}
			switch (*ps->p++) {
			case '"': c = '"'; break;
			case '\\': c = '\\'; break;
			case '/': c = '/'; break;
			case 'b': c = '\b'; break;
			case 'f': c = '\f'; break;
			case 'n': c = '\n'; break;
			case 'r': c = '\r'; break;
			case 't': c = '\t'; break;
			case 'u':
				if (hex4(ps, &u) < 0) {
					ps->bad = 1;
					return;
				}
				c = u;
				if (u >= 0xd800 && u <= 0xdbff) {
					if (ps->end - ps->p < 6 || ps->p[0] != '\\' || ps->p[1] != 'u') {
						ps->bad = 1;
						return;
					}
					ps->p += 2;
					if (hex4(ps, &lo) < 0 || lo < 0xdc00 || lo > 0xdfff) {
						ps->bad = 1;
						return;
					}
					c = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
				} else if (u >= 0xdc00 && u <= 0xdfff) {
					ps->bad = 1;
					return;
				}
				break;
			default:
				ps->bad = 1;
				return;
			}
			if (out)
				emit(out, cap, &len, &over, c);
			continue;
		}
		{
			size_t n = utf8_len(ps->p, ps->end);
			if (!n) {
				ps->bad = 1;
				return;
			}
			if (out) {
				if (len + n >= cap)
					over = 1;
				else
					memcpy(out + len, ps->p, n);
				if (!over)
					len += n;
			}
			ps->p += n;
		}
	}
	if (ps->p >= ps->end) {
		ps->bad = 1;
		return;
	}
	ps->p++;
	if (out) {
		out[len] = '\0';
		*fits = !over;
	}
}

static int
literal(Parser *ps, const char *word)
{
	size_t n = strlen(word);

	if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, word, n) != 0)
		return -1;
	ps->p += n;
	return 0;
}

/* Passes over a number. If out is not NULL, it is set to the number
 * if it is an integer of at most 2^53 - 1, written without a fraction
 * or an exponent, and *whole says whether it is. */
static void
number(Parser *ps, long long *out, int *whole)
{
	int digits = 0, frac = 0;
	long long v = 0;
	int neg = 0, big = 0;

	if (ps->p < ps->end && *ps->p == '-') {
		neg = 1;
		ps->p++;
	}
	if (ps->p < ps->end && *ps->p == '0') {
		ps->p++;
		digits = 1;
	} else {
		while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9') {
			if (v > MAX_REQUEST_ID / 10)
				big = 1;
			else
				v = v * 10 + (*ps->p - '0');
			ps->p++;
			digits++;
		}
	}
	if (!digits) {
		ps->bad = 1;
		return;
	}
	if (ps->p < ps->end && *ps->p == '.') {
		frac = 1;
		ps->p++;
		if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') {
			ps->bad = 1;
			return;
		}
		while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9')
			ps->p++;
	}
	if (ps->p < ps->end && (*ps->p == 'e' || *ps->p == 'E')) {
		frac = 1;
		ps->p++;
		if (ps->p < ps->end && (*ps->p == '+' || *ps->p == '-'))
			ps->p++;
		if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') {
			ps->bad = 1;
			return;
		}
		while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9')
			ps->p++;
	}
	if (out) {
		*whole = !frac && !big && v <= MAX_REQUEST_ID;
		*out = neg ? -v : v;
	}
}

static void value(Parser *ps, int depth);

/* What is read of an object as it is passed over: the members wanted,
 * by name, at its top level. */
typedef struct {
	const char *name;
	int kind;               /* the JSON type found: one of the below */
	char *text;             /* for a string, decoded here */
	size_t cap;
	int fits;
	long long integer;      /* for a number */
	int whole;
	const uint8_t *at;      /* where the value begins */
} Member;

enum { NONE, STRING, NUMBER, OBJECT, ARRAY, LITERAL, NULLVALUE };

static void
object(Parser *ps, int depth, Member *wanted, size_t nwanted)
{
	char name[32];
	int fits, first = 1;
	size_t i;

	if (depth > WS_MAX_DEPTH) {
		ps->bad = 1;
		return;
	}
	ps->p++;
	spaces(ps);
	if (ps->p < ps->end && *ps->p == '}') {
		ps->p++;
		return;
	}
	while (!ps->bad) {
		Member *m = NULL;
		if (!first) {
			spaces(ps);
			if (ps->p < ps->end && *ps->p == '}') {
				ps->p++;
				return;
			}
			if (ps->p >= ps->end || *ps->p != ',') {
				ps->bad = 1;
				return;
			}
			ps->p++;
			spaces(ps);
		}
		first = 0;
		if (ps->p >= ps->end || *ps->p != '"') {
			ps->bad = 1;
			return;
		}
		string(ps, name, sizeof(name), &fits);
		if (ps->bad)
			return;
		for (i = 0; fits && i < nwanted; i++) {
			if (!strcmp(wanted[i].name, name))
				m = &wanted[i];
		}
		spaces(ps);
		if (ps->p >= ps->end || *ps->p != ':') {
			ps->bad = 1;
			return;
		}
		ps->p++;
		spaces(ps);
		if (ps->p >= ps->end) {
			ps->bad = 1;
			return;
		}
		if (m && m->kind != NONE) {
			/* A member twice: which one counts is not clear. */
			ps->bad = 1;
			return;
		}
		if (m)
			m->at = ps->p;
		if (m && *ps->p == '"') {
			m->kind = STRING;
			if (m->text)
				string(ps, m->text, m->cap, &m->fits);
			else
				string(ps, NULL, 0, NULL);
		} else if (m && (*ps->p == '-' || (*ps->p >= '0' && *ps->p <= '9'))) {
			m->kind = NUMBER;
			number(ps, &m->integer, &m->whole);
		} else {
			if (m)
				m->kind = *ps->p == '{' ? OBJECT : *ps->p == '[' ? ARRAY : *ps->p == 'n' ? NULLVALUE : LITERAL;
			value(ps, depth + 1);
		}
	}
}

static void
value(Parser *ps, int depth)
{
	int first = 1;

	spaces(ps);
	if (ps->p >= ps->end || depth > WS_MAX_DEPTH) {
		ps->bad = 1;
		return;
	}
	switch (*ps->p) {
	case '{':
		object(ps, depth, NULL, 0);
		return;
	case '[':
		ps->p++;
		spaces(ps);
		if (ps->p < ps->end && *ps->p == ']') {
			ps->p++;
			return;
		}
		while (!ps->bad) {
			if (!first) {
				spaces(ps);
				if (ps->p < ps->end && *ps->p == ']') {
					ps->p++;
					return;
				}
				if (ps->p >= ps->end || *ps->p != ',') {
					ps->bad = 1;
					return;
				}
				ps->p++;
			}
			first = 0;
			value(ps, depth + 1);
		}
		return;
	case '"':
		string(ps, NULL, 0, NULL);
		return;
	case 't':
		ps->bad |= literal(ps, "true") < 0;
		return;
	case 'f':
		ps->bad |= literal(ps, "false") < 0;
		return;
	case 'n':
		ps->bad |= literal(ps, "null") < 0;
		return;
	default:
		number(ps, NULL, NULL);
		return;
	}
}

/* Reads one message, and fills *event if it is an event. Returns 1 for
 * an event, 0 for a response, -1 for what the service does not send. */
static int
message(ws_channel *ch, const uint8_t *body, size_t len, ws_event *event)
{
	char version[8], method[64], error[128], id[WS_MAX_ID + 1], key[WS_MAX_KEY + 1];
	static char text[WS_MAX_STRING + 1];
	Member top[] = {
		{ "jsonrpc", NONE, version, sizeof(version), 0, 0, 0, NULL },
		{ "method", NONE, method, sizeof(method), 0, 0, 0, NULL },
		{ "id", NONE, NULL, 0, 0, 0, 0, NULL },
		{ "result", NONE, NULL, 0, 0, 0, 0, NULL },
		{ "error", NONE, NULL, 0, 0, 0, 0, NULL },
		{ "params", NONE, NULL, 0, 0, 0, 0, NULL },
	};
	Member err[] = {
		{ "code", NONE, NULL, 0, 0, 0, 0, NULL },
		{ "message", NONE, error, sizeof(error), 0, 0, 0, NULL },
	};
	Member params[] = {
		{ "id", NONE, id, sizeof(id), 0, 0, 0, NULL },
		{ "key", NONE, key, sizeof(key), 0, 0, 0, NULL },
		{ "value", NONE, text, sizeof(text), 0, 0, 0, NULL },
	};
	Parser ps = { body, body + len, 0 };
	Parser inner;

	spaces(&ps);
	if (ps.p >= ps.end || *ps.p != '{')
		return -1;
	object(&ps, 0, top, sizeof(top) / sizeof(top[0]));
	spaces(&ps);
	if (ps.bad || ps.p != ps.end)
		return -1;
	if (top[0].kind != STRING || !top[0].fits || strcmp(version, "2.0") != 0)
		return -1;
	if (top[2].kind == NONE) {
		/* An event: a method, and parameters by name if any. */
		if (top[1].kind != STRING || !top[1].fits || (top[5].kind != NONE && top[5].kind != OBJECT))
			return -1;
		memset(event, 0, sizeof(*event));
		memcpy(event->method, method, sizeof(event->method));
		if (top[5].kind == OBJECT) {
			inner.p = top[5].at;
			inner.end = ps.end;
			inner.bad = 0;
			object(&inner, 1, params, 3);
			if (!inner.bad && params[0].kind == STRING && params[0].fits)
				memcpy(event->id, id, sizeof(event->id));
			if (!inner.bad && params[1].kind == STRING && params[1].fits)
				memcpy(event->key, key, sizeof(event->key));
			if (inner.bad) {
				/* Nothing of the parameters is taken. */
			} else if (params[2].kind == STRING && params[2].fits) {
				event->value_kind = WS_VALUE_STRING;
				memcpy(event->text, text, sizeof(event->text));
			} else if (params[2].kind == NUMBER && params[2].whole) {
				event->value_kind = WS_VALUE_INTEGER;
				event->integer = params[2].integer;
			} else if (params[2].kind == LITERAL) {
				event->value_kind = WS_VALUE_BOOLEAN;
				event->integer = *params[2].at == 't';
			}
		}
		return 1;
	}
	/* A response, to a request that waits: one of a result and an
	 * error. */
	if (top[1].kind != NONE || top[2].kind != NUMBER || !top[2].whole || top[2].integer < 1 ||
	    top[2].integer >= ch->next_id || ch->waiting == 0 || (top[3].kind == NONE) == (top[4].kind == NONE))
		return -1;
	ch->waiting--;
	if (top[4].kind != NONE) {
		if (top[4].kind != OBJECT)
			return -1;
		inner.p = top[4].at;
		inner.end = ps.end;
		inner.bad = 0;
		object(&inner, 1, err, 2);
		if (inner.bad || err[0].kind != NUMBER || err[1].kind != STRING)
			return -1;
		fprintf(stderr, "system channel: request %lld refused: %s (%lld)\n", top[2].integer,
		        err[1].fits ? error : "(a long message)", err[0].integer);
	}
	return 0;
}

int
ws_next_event(ws_channel *ch, ws_event *event)
{
	size_t len;
	int kind;

	while (!ch->failed && ch->in_len >= 4) {
		len = (size_t)ch->in[0] | (size_t)ch->in[1] << 8 | (size_t)ch->in[2] << 16 | (size_t)ch->in[3] << 24;
		if (len > WS_MAX_MESSAGE) {
			fail(ch, "a message is too long");
			return 0;
		}
		if (ch->in_len < 4 + len)
			return 0;
		kind = message(ch, ch->in + 4, len, event);
		memmove(ch->in, ch->in + 4 + len, ch->in_len - 4 - len);
		ch->in_len -= 4 + len;
		if (kind < 0) {
			fail(ch, "a message is not what the service sends");
			return 0;
		}
		if (kind == 1)
			return 1;
	}
	return 0;
}
