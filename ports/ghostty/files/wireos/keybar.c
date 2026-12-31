/*
 * The row of keys above a soft keyboard: Esc, Ctrl, Alt, Tab, the
 * arrows, Shift, the characters a soft keyboard hides on another page,
 * and Home, End, Page Up, and Page Down, as Termius and Blink show on
 * an iPhone or an iPad.
 *
 * The display says in the viewport whether a soft keyboard is up below
 * the drawing area (ViewWire's design decision 37); the row is shown
 * only then, at the bottom of the screen, and the grid ends above it,
 * so that the cursor's line stays in view. With a physical keyboard, or
 * on a desktop, the row is not there.
 *
 * A key of the row is a key event like the display's, encoded by
 * libghostty-vt's key encoder for the terminal's modes (keys.c): an
 * arrow is CSI A, or SS3 A in application cursor mode, and Ctrl with
 * it CSI 1;5A, without a sequence written here.
 *
 * Ctrl, Alt, and Shift lock, as Termius's do: a tap turns one on, and
 * it stays on for every key that follows, from the row or the soft
 * keyboard, until it is tapped again; its cap is blue while it is on.
 * The owner chose this on 2026-12-31 over a modifier for one key. A
 * key acts when the finger is lifted, so
 * that the row can be dragged sideways where it is wider than the
 * screen; an arrow, Page Up, and Page Down held down repeat.
 *
 * The row is drawn on layers of its own, children of the terminal's
 * root, which has the keyboard focus, so that a tap on it leaves the
 * soft keyboard up: the web display keeps its hidden control focused
 * for a tap inside the focused layer.
 */
#include <string.h>

#include "ghostty-vw.h"

/* The width of a key, and the inset of its cap from the edges of the
 * area that a finger hits. Apple's Human Interface Guidelines ask for
 * targets of at least 44 by 44 points; 48 lets the first eight keys,
 * Esc to the right arrow, fit the 390 points of an iPhone 15's width,
 * and all of them the 834 of an iPad Pro 11's, upright. */
#define KEY_WIDTH 48.0f
#define CAP_INSET_X 3.0f
#define CAP_INSET_Y 4.0f
/* A cap's corners, as round as iOS's keyboard's keys: picked by eye. */
#define CAP_RADIUS 6.0f
/* The labels' sizes: a word, such as Ctrl, fits a cap's 42 points at
 * 14; an arrow or a character is drawn larger, to be told apart at a
 * glance. Picked by eye on an iPad. */
#define LABEL_WORD 14.0f
#define LABEL_GLYPH 18.0f

/* Logical pixels a finger may move between pressing and lifting and
 * still tap a key; further, it drags the row. The same as the web
 * display's TAP_SLOP, for a tap on the terminal. */
#define TAP_SLOP 10.0
/* A held key repeats after REPEAT_DELAY_MS, every REPEAT_INTERVAL_MS:
 * the X server's default autorepeat, 660 ms and 25 a second, as
 * `xset q` shows it. */
#define REPEAT_DELAY_MS 660.0
#define REPEAT_INTERVAL_MS 40.0

/* The colors, fixed whatever the theme, as a soft keyboard's are: the
 * row is part of the keyboard more than of the screen. A shade under
 * Ghostty's default background, a cap lighter than it, a pressed cap
 * lighter still, and Apple's systemBlue in dark mode for a modifier
 * that is on. */
#define BAR_COLOR 0x1b1e24u
#define CAP_COLOR 0x3a3f4bu
#define CAP_PRESSED_COLOR 0x5c6370u
#define CAP_ON_COLOR 0x0a84ffu
#define LABEL_COLOR 0xffffffu

typedef struct {
	const char *label;
	const char *code;     /* the W3C code, or "" for a character */
	const char *key;      /* the W3C key; for a character, its text too */
	int mod;              /* KEYBAR_CTRL and the others, or -1 */
	int repeats;
} BarKey;

static const BarKey bar[] = {
	{ "Esc", "Escape", "Escape", -1, 0 },
	{ "Ctrl", "", "", KEYBAR_CTRL, 0 },
	{ "Alt", "", "", KEYBAR_ALT, 0 },
	{ "Tab", "Tab", "Tab", -1, 0 },
	{ "\xe2\x86\x90", "ArrowLeft", "ArrowLeft", -1, 1 },
	{ "\xe2\x86\x91", "ArrowUp", "ArrowUp", -1, 1 },
	{ "\xe2\x86\x93", "ArrowDown", "ArrowDown", -1, 1 },
	{ "\xe2\x86\x92", "ArrowRight", "ArrowRight", -1, 1 },
	{ "Shift", "", "", KEYBAR_SHIFT, 0 },
	{ "|", "", "|", -1, 0 },
	{ "~", "", "~", -1, 0 },
	{ "/", "", "/", -1, 0 },
	{ "-", "", "-", -1, 0 },
	{ "Home", "Home", "Home", -1, 0 },
	{ "End", "End", "End", -1, 0 },
	{ "PgUp", "PageUp", "PageUp", -1, 1 },
	{ "PgDn", "PageDown", "PageDown", -1, 1 },
};
#define NKEYS ((int)(sizeof(bar) / sizeof(bar[0])))

static struct {
	int shown;
	float w, h;           /* the viewport */
	float x0;             /* where the first key is, unscrolled */
	float scroll;         /* how far the row is dragged left */
	int mods[KEYBAR_MODS];       /* whether each is on */
	/* A finger on the row: the key it pressed, where, and whether it
	 * has dragged the row or repeated the key since. */
	int pressing, key, dragging, repeated;
	uint32_t pointer;
	float downx, downscroll;
	double repeat_at;
	/* The layers, once keybar_setup made them, and what they show. */
	uint32_t barid, stripid, capid[NKEYS];
	int made, dirty;
	int sentshown;
	float sentw, senth, sentx;
	uint32_t sentcap[NKEYS];
} k;

int
keybar_modifier(int mod)
{
	return k.mods[mod];
}

void
keybar_tap_modifier(int mod)
{
	k.mods[mod] = !k.mods[mod];
	k.dirty = 1;
}

int
keybar_find(const char *label)
{
	int i;

	for (i = 0; i < NKEYS; i++) {
		if (!strcmp(bar[i].label, label))
			return i;
	}
	return -1;
}

/* A modifier key, which the row's modifiers do not apply to. */
static int
is_modifier(const char *key)
{
	static const char *const names[] = { "Shift", "Control", "Alt", "AltGraph", "Meta", "CapsLock" };
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (!strcmp(key, names[i]))
			return 1;
	}
	return 0;
}

void
keybar_apply(viewwire_v1_KeyEvent *e)
{
	if (!k.shown || is_modifier(e->key))
		return;
	if (k.mods[KEYBAR_SHIFT]) {
		e->shift = 1;
		/* What a soft keyboard's Shift would have entered. */
		if (e->key[0] >= 'a' && e->key[0] <= 'z' && !e->key[1]) {
			e->key[0] -= 'a' - 'A';
			if (e->text[0] >= 'a' && e->text[0] <= 'z' && !e->text[1])
				e->text[0] -= 'a' - 'A';
		}
	}
	if (k.mods[KEYBAR_CTRL]) {
		/* A display sends no text while Control is held. */
		e->control = 1;
		e->text[0] = '\0';
	}
	if (k.mods[KEYBAR_ALT])
		e->alt = 1;
}

size_t
keybar_press(GhosttyTerminal terminal, int index, uint8_t *buf, size_t cap)
{
	viewwire_v1_KeyEvent e = viewwire_v1_KeyEvent_init_zero;
	const BarKey *b;
	size_t n;

	if (index < 0 || index >= NKEYS || bar[index].mod >= 0)
		return 0;
	b = &bar[index];
	e.phase = viewwire_v1_KeyEvent_Phase_PHASE_DOWN;
	strcpy(e.code, b->code);
	strcpy(e.key, b->key);
	if (!b->code[0])
		strcpy(e.text, b->key);
	keybar_apply(&e);
	n = key_encode(terminal, &e, buf, cap);
	/* Its release, which a program that asked the Kitty keyboard
	 * protocol for releases reads, and which is nothing otherwise. */
	e.phase = viewwire_v1_KeyEvent_Phase_PHASE_UP;
	e.text[0] = '\0';
	return n + key_encode(terminal, &e, buf + n, cap - n);
}

/* Types key index: sends it, or taps the modifier. Returns whether
 * anything was sent to the shell. */
static int
activate(GhosttyTerminal terminal, int index)
{
	uint8_t buf[256];
	size_t n;

	if (bar[index].mod >= 0) {
		keybar_tap_modifier(bar[index].mod);
		return 0;
	}
	n = keybar_press(terminal, index, buf, sizeof(buf));
	if (!n)
		return 0;
	pty_send(buf, n);
	mouse_typed(terminal);
	return 1;
}

/* How far the row can be dragged: by what it is wider than the screen. */
static float
max_scroll(void)
{
	float over = NKEYS * KEY_WIDTH - k.w;

	return over > 0 ? over : 0;
}

float
keybar_place(float width, float height, int shown)
{
	int i;

	if (!shown && k.shown) {
		/* Nothing stays on for keys typed without the row. */
		for (i = 0; i < KEYBAR_MODS; i++)
			k.mods[i] = 0;
		k.pressing = 0;
	}
	k.shown = shown && height > 2 * KEYBAR_HEIGHT;
	k.w = width;
	k.h = height;
	/* Centered where it fits, else from the left edge. */
	k.x0 = NKEYS * KEY_WIDTH < width ? (width - NKEYS * KEY_WIDTH) / 2 : 0;
	if (k.scroll > max_scroll())
		k.scroll = max_scroll();
	k.dirty = 1;
	return k.shown ? KEYBAR_HEIGHT : 0;
}

/* The key under x, or -1. */
static int
key_at(float x)
{
	float at = x - k.x0 + k.scroll;
	int i = at < 0 ? -1 : (int)(at / KEY_WIDTH);

	return i >= 0 && i < NKEYS ? i : -1;
}

int
keybar_pointer(GhosttyTerminal terminal, const viewwire_v1_PointerEvent *e, double now)
{
	float scroll;
	int sent = 0;

	if (!k.shown)
		return KEYBAR_NOT_MINE;
	switch (e->phase) {
	case viewwire_v1_PointerEvent_Phase_PHASE_DOWN:
		if (e->y < k.h - KEYBAR_HEIGHT || k.pressing)
			return KEYBAR_NOT_MINE;
		k.key = key_at(e->x);
		k.pressing = 1;
		k.dragging = 0;
		k.repeated = 0;
		k.pointer = e->pointer_id;
		k.downx = e->x;
		k.downscroll = k.scroll;
		k.repeat_at = now + REPEAT_DELAY_MS;
		k.dirty = 1;
		return 0;
	case viewwire_v1_PointerEvent_Phase_PHASE_MOVE:
		if (!k.pressing || e->pointer_id != k.pointer)
			return KEYBAR_NOT_MINE;
		if (!k.dragging && (e->x - k.downx > TAP_SLOP || k.downx - e->x > TAP_SLOP)) {
			/* A drag: no key is typed, and the row follows. */
			k.dragging = 1;
			k.dirty = 1;
		}
		if (k.dragging) {
			scroll = k.downscroll - (e->x - k.downx);
			scroll = scroll < 0 ? 0 : scroll > max_scroll() ? max_scroll() : scroll;
			if (scroll != k.scroll) {
				k.scroll = scroll;
				k.dirty = 1;
			}
		}
		return 0;
	case viewwire_v1_PointerEvent_Phase_PHASE_UP:
		if (!k.pressing || e->pointer_id != k.pointer)
			return KEYBAR_NOT_MINE;
		if (!k.dragging && !k.repeated && k.key >= 0 && k.key == key_at(e->x))
			sent = activate(terminal, k.key);
		k.pressing = 0;
		k.dirty = 1;
		return sent;
	case viewwire_v1_PointerEvent_Phase_PHASE_CANCEL:
		if (!k.pressing || e->pointer_id != k.pointer)
			return KEYBAR_NOT_MINE;
		k.pressing = 0;
		k.dirty = 1;
		return 0;
	default:
		/* Other buttons, and leaving, are the terminal's. */
		return k.pressing ? 0 : KEYBAR_NOT_MINE;
	}
}

/* Whether a held key is due to repeat. */
static int
repeating(void)
{
	return k.shown && k.pressing && !k.dragging && k.key >= 0 && bar[k.key].repeats;
}

int
keybar_timeout(double now)
{
	double wait;

	if (!repeating())
		return -1;
	wait = k.repeat_at - now;
	return wait > 0 ? (int)wait + 1 : 0;
}

int
keybar_tick(GhosttyTerminal terminal, double now)
{
	int sent = 0;

	if (repeating() && now >= k.repeat_at) {
		sent = activate(terminal, k.key);
		k.repeated = 1;
		/* Counted from now: a terminal that was kept waiting does not
		 * catch up with a burst. */
		k.repeat_at = now + REPEAT_INTERVAL_MS;
	}
	return sent;
}

/* --- The layers --- */

static viewwire_v1_Color
rgba(uint32_t c)
{
	viewwire_v1_Color v = viewwire_v1_Color_init_zero;

	v.red = (c >> 16 & 0xff) / 255.0f;
	v.green = (c >> 8 & 0xff) / 255.0f;
	v.blue = (c & 0xff) / 255.0f;
	v.alpha = 1;
	return v;
}

static viewwire_v1_Rect
frame(float x, float y, float w, float h)
{
	viewwire_v1_Rect r = viewwire_v1_Rect_init_zero;

	r.x = x;
	r.y = y;
	r.width = w;
	r.height = h;
	return r;
}

static uint32_t
id(void)
{
	uint32_t n = vw_new_id(&conn);

	if (!n)
		die("no layer ID is left\n");
	return n;
}

uint32_t
keybar_setup(void)
{
	viewwire_v1_SetLayer set;
	uint32_t children[NKEYS], line[1];
	int i;

	k.barid = id();
	k.stripid = id();
	for (i = 0; i < NKEYS; i++) {
		k.capid[i] = id();
	}
	for (i = 0; i < NKEYS; i++) {
		memset(&set, 0, sizeof(set));
		set.id = k.capid[i];
		set.has_properties = true;
		set.properties.has_frame = true;
		set.properties.frame = frame(i * KEY_WIDTH + CAP_INSET_X, CAP_INSET_Y, KEY_WIDTH - 2 * CAP_INSET_X,
		                             KEYBAR_HEIGHT - 2 * CAP_INSET_Y);
		set.properties.has_corner_radius = true;
		set.properties.corner_radius = CAP_RADIUS;
		set.properties.has_background_color = true;
		set.properties.background_color = rgba(CAP_COLOR);
		set.properties.has_text = true;
		set.properties.text.content = (char *)bar[i].label;
		set.properties.text.has_font = true;
		strcpy(set.properties.text.font.family, "sans-serif");
		set.properties.text.font.size = bar[i].label[1] ? LABEL_WORD : LABEL_GLYPH;
		set.properties.text.horizontal_alignment = viewwire_v1_HorizontalAlignment_HORIZONTAL_ALIGNMENT_CENTER;
		set.properties.text.vertical_alignment = viewwire_v1_VerticalAlignment_VERTICAL_ALIGNMENT_MIDDLE;
		set.properties.has_text_color = true;
		set.properties.text_color = rgba(LABEL_COLOR);
		vw_set_layer(&conn, &set);
		children[i] = k.capid[i];
		k.sentcap[i] = CAP_COLOR;
	}
	memset(&set, 0, sizeof(set));
	set.id = k.stripid;
	set.has_children = true;
	set.children.ids = children;
	set.children.ids_count = NKEYS;
	vw_set_layer(&conn, &set);

	memset(&set, 0, sizeof(set));
	line[0] = k.stripid;
	set.id = k.barid;
	set.has_properties = true;
	set.properties.has_background_color = true;
	set.properties.background_color = rgba(BAR_COLOR);
	set.properties.has_clips_children = true;
	set.properties.clips_children = true;
	set.properties.has_opacity = true;
	set.properties.opacity = 0;
	set.has_children = true;
	set.children.ids = line;
	set.children.ids_count = 1;
	vw_set_layer(&conn, &set);
	k.made = 1;
	k.dirty = 1;
	return k.barid;
}

void
keybar_draw(void)
{
	viewwire_v1_SetLayer set;
	uint32_t cap;
	int i;

	if (!k.made || !k.dirty)
		return;
	k.dirty = 0;
	if (k.shown != k.sentshown || (k.shown && (k.w != k.sentw || k.h != k.senth))) {
		memset(&set, 0, sizeof(set));
		set.id = k.barid;
		set.has_properties = true;
		set.properties.has_opacity = true;
		set.properties.opacity = k.shown ? 1 : 0;
		set.properties.has_frame = true;
		set.properties.frame = k.shown ? frame(0, k.h - KEYBAR_HEIGHT, k.w, KEYBAR_HEIGHT) : frame(0, 0, 0, 0);
		vw_set_layer(&conn, &set);
		k.sentshown = k.shown;
		k.sentw = k.w;
		k.senth = k.h;
		k.sentx = -1;
	}
	if (!k.shown)
		return;
	if (k.x0 - k.scroll != k.sentx) {
		memset(&set, 0, sizeof(set));
		set.id = k.stripid;
		set.has_properties = true;
		set.properties.has_frame = true;
		set.properties.frame = frame(k.x0 - k.scroll, 0, NKEYS * KEY_WIDTH, KEYBAR_HEIGHT);
		vw_set_layer(&conn, &set);
		k.sentx = k.x0 - k.scroll;
	}
	for (i = 0; i < NKEYS; i++) {
		int mod = bar[i].mod;
		cap = mod >= 0 && k.mods[mod] ? CAP_ON_COLOR : CAP_COLOR;
		if (k.pressing && !k.dragging && k.key == i)
			cap = CAP_PRESSED_COLOR;
		if (cap != k.sentcap[i]) {
			memset(&set, 0, sizeof(set));
			set.id = k.capid[i];
			set.has_properties = true;
			set.properties.has_background_color = true;
			set.properties.background_color = rgba(cap);
			vw_set_layer(&conn, &set);
			k.sentcap[i] = cap;
		}
	}
}
