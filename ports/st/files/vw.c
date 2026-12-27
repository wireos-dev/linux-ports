/* See LICENSE for license details. */
/*
 * The ViewWire front end of st, in the place of x.c, the X11 one.
 *
 * st.c is the terminal: it interprets what the shell writes and keeps
 * the cells. This file shows the cells as layers of a ViewWire scene
 * graph, which the display draws with its own fonts, and turns the
 * display's key events into what the shell reads. Standard input is
 * the socket to the display. There is no window, no font, and no pixel
 * here.
 *
 * The cells as layers:
 *
 *   root      the size of the viewport, in the background color
 *     content   every visible row; scrolling moves it
 *       row       one for each Line of st.c, wherever it is on screen
 *         item      a run of cells that look alike: their text, its
 *                   color, and their background; or an underline
 *     cursor
 *
 * kmap, match, and the key handling follow x.c.
 */
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>

char *argv0;
#include "arg.h"
#include "st.h"
#include "win.h"

#include "viewwire.h"

/*
 * What config.h, which is written for x.c, takes from Xlib: the type
 * of a key, the modifier masks, the buttons, and the keys by name. The
 * values are X11's, of X11/X.h and X11/keysymdef.h, though nothing
 * here depends on that: keysym() below is all that makes them.
 */
typedef unsigned long KeySym;

enum {
	ShiftMask   = 1 << 0,
	ControlMask = 1 << 2,
	Mod1Mask    = 1 << 3,
	Mod2Mask    = 1 << 4,
	Mod3Mask    = 1 << 5,
	Mod4Mask    = 1 << 6,
};
enum { Button1 = 1, Button2, Button3, Button4, Button5 };
#define XC_xterm 152

#define XK_ISO_Left_Tab 0xfe20
#define XK_BackSpace    0xff08
#define XK_Return       0xff0d
#define XK_Home         0xff50
#define XK_Left         0xff51
#define XK_Up           0xff52
#define XK_Right        0xff53
#define XK_Down         0xff54
#define XK_Prior        0xff55
#define XK_Next         0xff56
#define XK_End          0xff57
#define XK_Print        0xff61
#define XK_Insert       0xff63
#define XK_Break        0xff6b
#define XK_Num_Lock     0xff7f
#define XK_KP_Enter     0xff8d
#define XK_KP_Home      0xff95
#define XK_KP_Left      0xff96
#define XK_KP_Up        0xff97
#define XK_KP_Right     0xff98
#define XK_KP_Down      0xff99
#define XK_KP_Prior     0xff9a
#define XK_KP_Next      0xff9b
#define XK_KP_End       0xff9c
#define XK_KP_Begin     0xff9d
#define XK_KP_Insert    0xff9e
#define XK_KP_Delete    0xff9f
#define XK_KP_Multiply  0xffaa
#define XK_KP_Add       0xffab
#define XK_KP_Subtract  0xffad
#define XK_KP_Decimal   0xffae
#define XK_KP_Divide    0xffaf
#define XK_KP_0         0xffb0
#define XK_KP_1         0xffb1
#define XK_KP_2         0xffb2
#define XK_KP_3         0xffb3
#define XK_KP_4         0xffb4
#define XK_KP_5         0xffb5
#define XK_KP_6         0xffb6
#define XK_KP_7         0xffb7
#define XK_KP_8         0xffb8
#define XK_KP_9         0xffb9
#define XK_F1           0xffbe
#define XK_F2           0xffbf
#define XK_F3           0xffc0
#define XK_F4           0xffc1
#define XK_F5           0xffc2
#define XK_F6           0xffc3
#define XK_F7           0xffc4
#define XK_F8           0xffc5
#define XK_F9           0xffc6
#define XK_F10          0xffc7
#define XK_F11          0xffc8
#define XK_F12          0xffc9
#define XK_F13          0xffca
#define XK_F14          0xffcb
#define XK_F15          0xffcc
#define XK_F16          0xffcd
#define XK_F17          0xffce
#define XK_F18          0xffcf
#define XK_F19          0xffd0
#define XK_F20          0xffd1
#define XK_F21          0xffd2
#define XK_F22          0xffd3
#define XK_F23          0xffd4
#define XK_F24          0xffd5
#define XK_F25          0xffd6
#define XK_F26          0xffd7
#define XK_F27          0xffd8
#define XK_F28          0xffd9
#define XK_F29          0xffda
#define XK_F30          0xffdb
#define XK_F31          0xffdc
#define XK_F32          0xffdd
#define XK_F33          0xffde
#define XK_F34          0xffdf
#define XK_F35          0xffe0
#define XK_Delete       0xffff
#define XK_C            0x0043
#define XK_V            0x0056
#define XK_Y            0x0059

/* types used in config.h */
typedef struct {
	uint mod;
	KeySym keysym;
	void (*func)(const Arg *);
	const Arg arg;
} Shortcut;

typedef struct {
	uint mod;
	uint button;
	void (*func)(const Arg *);
	const Arg arg;
	uint  release;
} MouseShortcut;

typedef struct {
	KeySym k;
	uint mask;
	char *s;
	/* three-valued logic variables: 0 indifferent, 1 on, -1 off */
	signed char appkey;    /* application keypad */
	signed char appcursor; /* application cursor */
} Key;

/* X modifiers */
#define XK_ANY_MOD    UINT_MAX
#define XK_NO_MOD     0
#define XK_SWITCH_MOD (1<<13|1<<14)

/* function definitions used in config.h */
static void clipcopy(const Arg *);
static void clippaste(const Arg *);
static void numlock(const Arg *);
static void selpaste(const Arg *);
static void zoom(const Arg *);
static void zoomreset(const Arg *);
static void ttysend(const Arg *);

/* config.h for applying patches and the configuration. It is upstream's,
 * and leaves fields of its tables to be zero. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "config.h"
#pragma GCC diagnostic pop

#define IS_SET(flag)		((win.mode & (flag)) != 0)
#define UTF_SIZ			4

/*
 * The font: the display's own monospace font, by its generic name, at
 * an em size that makes a cell, 0.6 em wide and 1.2 em high, a whole
 * number of logical pixels. Nothing tells the app what the font
 * advances: 0.6 em is what the common ones do.
 */
#define FONTFAMILY		"monospace"
#define FONTSTEP		5
#define FONTMIN			10
#define FONTMAX			40
static int defaultfontsize = 15;

/* The viewport is the display's to choose: the grid it gives is
 * bounded, so that a row and a screen of layers are. */
#define MAXCOLS			300
#define MAXROWS			120
/* A run of more cells is split: the display draws a text in a texture
 * of bounded width. */
#define MAXRUN			128
/* The display holds 50,000 layers, for the app and what shows it. Rows
 * that are off screen are dropped when there are this many, and no
 * more are made beyond it. */
#define LAYERBUDGET		40000
/* The content is moved back to its origin before the offset of a
 * scrolled screen comes near the largest number of the protocol. */
#define MAXSCROLLPX		400000
/* Bytes that may wait for the display before drawing waits too. */
#define BACKLOG			(256 * 1024)

enum item_kind {
	ITEM_RUN,
	ITEM_UNDERLINE,
	ITEM_STRUCK,
};

/* A layer of a row, as the display has it. */
typedef struct {
	uint32_t id;
	int kind;
	int col, cells;
	int bold, italic;
	int hasbg;
	uint32_t fg, bg;      /* 0xRRGGBB */
	char *text;           /* UTF-8; empty for a background alone */
	int len;
} Item;

/* The layer of one Line of st.c, and what it holds. */
typedef struct {
	uint32_t id;
	Line line;
	int y;                /* the row of the screen, or -1: not shown */
	int senty;            /* the row of the content its frame says */
	int placed;           /* whether a frame was sent at all */
	int listed;           /* whether the content lists it as a child */
	Item *items;
	int nitems, cap;
} Row;

typedef struct {
	int w, h;             /* the viewport */
	int tw, th;           /* the grid, in pixels */
	int cw, ch;           /* a cell */
	int col, row;
	int fontsize;
	int mode;             /* window state/mode flags */
	int cursor;           /* cursor style */
} TermWindow;

/* The cursor's layer, as the display has it. */
typedef struct {
	int x, y, w, h;
	int visible;
	int bold, italic;
	uint32_t fg, bg;
	char text[UTF_SIZ + 1];
} Cursor;

static inline ushort sixd_to_8bit(int);
static int parsecolor(const char *, uint32_t *);
static int loadcolor(int, const char *);
static void resolve(Glyph, uint32_t *, uint32_t *);
static viewwire_v1_Color color(uint32_t);
static viewwire_v1_Rect rect(int, int, int, int);
static void settext(viewwire_v1_LayerProperties *, char *, int, int);
static uint32_t newlayer(void);
static void droplayer(uint32_t);
static Row *rowof(Line, int);
static void rowclear(Row *);
static void dropgrid(void);
static void additem(int, int, int, int, int, int, uint32_t, uint32_t, const char *, int);
static void flushrun(void);
static void senditem(Row *, int, const Item *);
static void placerows(void);
static void sendcursor(void);
static void setup(void);
static void cresize(int, int);
static void setfontsize(int);
static int match(uint, uint);
static char *kmap(KeySym, uint);
static KeySym keysym(const viewwire_v1_KeyEvent *);
static void kpress(const viewwire_v1_KeyEvent *);
static int handle(const viewwire_v1_DisplayToApp *);
static int receive(void);
static void closed(void);
static void run(void);
static void usage(void);

static vw_conn conn;
static TermWindow win;
static uint32_t palette[MAX(LEN(colorname), 256)];
static uint32_t rootbg, sentrootbg;

static uint32_t rootid, contentid, cursorid;
static int nlayers;

static Row *pool;             /* at most two for each row of the screen: */
static int npool, cappool;    /* st.c keeps a second screen */
static Row **shown;           /* by row of the screen */
static int scrolled;          /* rows that the content is moved up by */

/* The items of the row being drawn, and the run being collected. */
static Item *fresh;
static int nfresh, capfresh;
static char *freshtext;
static size_t freshlen, freshcap;
static struct {
	int open;
	int col, cells;
	int blank;            /* nothing but spaces so far */
	int alone;
	int bold, italic, deco, hasbg;
	uint32_t fg, bg;
	char text[MAXRUN * UTF_SIZ + 1];
	int len;
} cur;

static Cursor cursor, sentcursor;

static char **opt_cmd = NULL;
static int started;         /* whether there is a shell */

static const struct {
	const char *name;
	uint32_t rgb;
} colornames[] = {
	/* The names config.h uses, as X11's rgb.txt has them. */
	{ "black",    0x000000 }, { "red3",     0xcd0000 },
	{ "green3",   0x00cd00 }, { "yellow3",  0xcdcd00 },
	{ "blue2",    0x0000ee }, { "magenta3", 0xcd00cd },
	{ "cyan3",    0x00cdcd }, { "gray90",   0xe5e5e5 },
	{ "gray50",   0x7f7f7f }, { "red",      0xff0000 },
	{ "green",    0x00ff00 }, { "yellow",   0xffff00 },
	{ "blue",     0x0000ff }, { "magenta",  0xff00ff },
	{ "cyan",     0x00ffff }, { "white",    0xffffff },
};

/* The keys that have a name, as W3C UI Events names them. */
static const struct {
	const char *name;
	KeySym sym;
	KeySym keypad;        /* on the numeric keypad, if it differs */
} keynames[] = {
	{ "Enter",      XK_Return,    XK_KP_Enter },
	{ "Backspace",  XK_BackSpace, 0 },
	{ "Delete",     XK_Delete,    XK_KP_Delete },
	{ "Insert",     XK_Insert,    XK_KP_Insert },
	{ "Home",       XK_Home,      XK_KP_Home },
	{ "End",        XK_End,       XK_KP_End },
	{ "PageUp",     XK_Prior,     XK_KP_Prior },
	{ "PageDown",   XK_Next,      XK_KP_Next },
	{ "ArrowUp",    XK_Up,        XK_KP_Up },
	{ "ArrowDown",  XK_Down,      XK_KP_Down },
	{ "ArrowLeft",  XK_Left,      XK_KP_Left },
	{ "ArrowRight", XK_Right,     XK_KP_Right },
	{ "Clear",      XK_KP_Begin,  0 },
	{ "Cancel",     XK_Break,     0 },
	{ "NumLock",    XK_Num_Lock,  0 },
};

void
clipcopy(const Arg *dummy)
{
	/* The protocol has no clipboard. */
	(void)dummy;
}

void
clippaste(const Arg *dummy)
{
	(void)dummy;
}

void
selpaste(const Arg *dummy)
{
	(void)dummy;
}

void
numlock(const Arg *dummy)
{
	(void)dummy;
	win.mode ^= MODE_NUMLOCK;
}

void
zoom(const Arg *arg)
{
	setfontsize(win.fontsize + (arg->f > 0 ? FONTSTEP : -FONTSTEP));
}

void
zoomreset(const Arg *arg)
{
	(void)arg;
	setfontsize(defaultfontsize);
}

void
ttysend(const Arg *arg)
{
	ttywrite(arg->s, strlen(arg->s), 1);
}

ushort
sixd_to_8bit(int x)
{
	return x == 0 ? 0 : 0x37 + 0x28 * x;
}

/*
 * A color by name: #rgb, #rrggbb, rgb:r/g/b with one to four digits a
 * component, as XParseColor takes them, or one of colornames.
 */
int
parsecolor(const char *name, uint32_t *rgb)
{
	unsigned int part[3];
	size_t i, len = strlen(name);
	int k, digits;
	const char *p;
	char *end;

	if (name[0] == '#' && (len == 4 || len == 7)) {
		digits = (len - 1) / 3;
		for (k = 0, p = name + 1; k < 3; k++, p += digits) {
			char hex[3] = { p[0], digits == 2 ? p[1] : p[0], 0 };
			part[k] = strtoul(hex, &end, 16);
			if (*end)
				return 0;
		}
		*rgb = part[0] << 16 | part[1] << 8 | part[2];
		return 1;
	}
	if (!strncmp(name, "rgb:", 4)) {
		for (k = 0, p = name + 4; k < 3; k++) {
			for (digits = 0, part[k] = 0; digits < 4; digits++, p++) {
				char hex[2] = { *p, 0 };
				if (!*p || *p == '/')
					break;
				part[k] = part[k] << 4 | strtoul(hex, &end, 16);
				if (*end)
					return 0;
			}
			if (digits == 0 || *p != (k < 2 ? '/' : '\0'))
				return 0;
			/* The most significant eight bits of the component. */
			if (digits == 1)
				part[k] *= 0x11;
			else
				part[k] >>= 4 * (digits - 2);
			p++;
		}
		*rgb = part[0] << 16 | part[1] << 8 | part[2];
		return 1;
	}
	for (i = 0; i < LEN(colornames); i++) {
		if (!strcasecmp(name, colornames[i].name)) {
			*rgb = colornames[i].rgb;
			return 1;
		}
	}
	return 0;
}

int
loadcolor(int i, const char *name)
{
	uint32_t rgb;

	if (!name) {
		if (BETWEEN(i, 16, 255)) { /* 256 color */
			if (i < 6*6*6+16) { /* same colors as xterm */
				rgb = sixd_to_8bit(((i-16)/36)%6) << 16
				    | sixd_to_8bit(((i-16)/6)%6) << 8
				    | sixd_to_8bit(((i-16)/1)%6);
			} else { /* greyscale */
				rgb = 0x08 + 0x0a * (i - (6*6*6+16));
				rgb = rgb << 16 | rgb << 8 | rgb;
			}
			palette[i] = rgb;
			return 1;
		}
		name = colorname[i];
	}
	if (!name || !parsecolor(name, &rgb))
		return 0;
	palette[i] = rgb;
	return 1;
}

void
xloadcols(void)
{
	size_t i;

	for (i = 0; i < LEN(palette); i++) {
		if (!loadcolor(i, NULL)) {
			if (colorname[i])
				die("could not allocate color '%s'\n", colorname[i]);
			else
				die("could not allocate color %d\n", (int)i);
		}
	}
}

int
xgetcolor(int x, unsigned char *r, unsigned char *g, unsigned char *b)
{
	if (!BETWEEN(x, 0, (int)LEN(palette) - 1))
		return 1;

	*r = palette[x] >> 16;
	*g = palette[x] >> 8 & 0xff;
	*b = palette[x] & 0xff;

	return 0;
}

int
xsetcolorname(int x, const char *name)
{
	if (!BETWEEN(x, 0, (int)LEN(palette) - 1))
		return 1;

	return !loadcolor(x, name);
}

void
xsettitle(char *p)
{
	/* The protocol has no title. */
	(void)p;
}

void
xseticontitle(char *p)
{
	(void)p;
}

void
xbell(void)
{
}

void
xclipcopy(void)
{
}

void
xsetsel(char *str)
{
	/* Nothing takes the selection: st.c gave it to be kept. */
	free(str);
}

void
xsetpointermotion(int set)
{
	(void)set;
}

void
xximspot(int x, int y)
{
	(void)x;
	(void)y;
}

void
xsetmode(int set, unsigned int flags)
{
	int mode = win.mode;
	MODBIT(win.mode, set, flags);
	if ((win.mode & MODE_REVERSE) != (mode & MODE_REVERSE))
		redraw();
}

int
xsetcursor(int cursor)
{
	if (!BETWEEN(cursor, 0, 7)) /* 7: st extension */
		return 1;
	win.cursor = cursor;
	return 0;
}

/*
 * The two colors a glyph is drawn in, as xdrawglyphfontspecs of x.c
 * works them out.
 */
void
resolve(Glyph base, uint32_t *fgp, uint32_t *bgp)
{
	uint32_t fg, bg, temp;
	int fgdefault = 0, bgdefault = 0;

	if (IS_TRUECOL(base.fg)) {
		fg = base.fg & 0xffffff;
	} else {
		if (base.fg >= LEN(palette))
			base.fg = defaultfg;
		/* Change basic system colors [0-7] to bright system colors [8-15] */
		if ((base.mode & ATTR_BOLD_FAINT) == ATTR_BOLD && base.fg <= 7)
			base.fg += 8;
		fg = palette[base.fg];
		fgdefault = base.fg == defaultfg;
	}

	if (IS_TRUECOL(base.bg)) {
		bg = base.bg & 0xffffff;
	} else {
		if (base.bg >= LEN(palette))
			base.bg = defaultbg;
		bg = palette[base.bg];
		bgdefault = base.bg == defaultbg;
	}

	if (IS_SET(MODE_REVERSE)) {
		fg = fgdefault ? palette[defaultbg] : ~fg & 0xffffff;
		bg = bgdefault ? palette[defaultfg] : ~bg & 0xffffff;
	}

	if ((base.mode & ATTR_BOLD_FAINT) == ATTR_FAINT)
		fg = (fg >> 1) & 0x7f7f7f;

	if (base.mode & ATTR_REVERSE) {
		temp = fg;
		fg = bg;
		bg = temp;
	}

	if (base.mode & ATTR_BLINK && win.mode & MODE_BLINK)
		fg = bg;

	if (base.mode & ATTR_INVISIBLE)
		fg = bg;

	*fgp = fg;
	*bgp = bg;
}

viewwire_v1_Color
color(uint32_t rgb)
{
	viewwire_v1_Color c = viewwire_v1_Color_init_zero;

	c.red = (rgb >> 16 & 0xff) / 255.0f;
	c.green = (rgb >> 8 & 0xff) / 255.0f;
	c.blue = (rgb & 0xff) / 255.0f;
	c.alpha = 1;
	return c;
}

viewwire_v1_Rect
rect(int x, int y, int w, int h)
{
	viewwire_v1_Rect r = viewwire_v1_Rect_init_zero;

	r.x = x;
	r.y = y;
	r.width = w;
	r.height = h;
	return r;
}

/* Text in the terminal's font; empty text takes a layer's text away. */
void
settext(viewwire_v1_LayerProperties *props, char *text, int bold, int italic)
{
	props->has_text = true;
	props->text.content = text;
	if (!text[0])
		return;
	props->text.has_font = true;
	strcpy(props->text.font.family, FONTFAMILY);
	props->text.font.size = win.fontsize;
	props->text.font.weight = bold ? 700 : 0;
	props->text.font.italic = italic;
}

uint32_t
newlayer(void)
{
	uint32_t id = vw_new_id(&conn);

	if (!id)
		die("no layer ID is left\n");
	nlayers++;
	return id;
}

void
droplayer(uint32_t id)
{
	vw_remove_layer(&conn, id);
	vw_free_id(&conn, id);
	nlayers--;
}

/* Forgets the layers of a row, which the display removed with it. */
void
rowclear(Row *r)
{
	int i;

	for (i = 0; i < r->nitems; i++) {
		vw_free_id(&conn, r->items[i].id);
		free(r->items[i].text);
		nlayers--;
	}
	free(r->items);
	if (r->id) {
		vw_remove_layer(&conn, r->id);
		vw_free_id(&conn, r->id);
		nlayers--;
	}
	memset(r, 0, sizeof(*r));
	r->y = -1;
}

/* Removes every row: the grid has another size, or other cells. */
void
dropgrid(void)
{
	int i;

	for (i = 0; i < npool; i++)
		rowclear(&pool[i]);
	npool = 0;
	for (i = 0; i < win.row; i++)
		shown[i] = NULL;
	scrolled = 0;
}

/*
 * The row that shows a Line, which is now at row y of the screen.
 *
 * st.c scrolls by rotating its Lines, and then has every row of the
 * region drawn again. A Line that has moved keeps its row here, so
 * that what is sent is that the row moved, not its cells anew. Nothing
 * depends on a Line being the one it was: what a row holds is compared
 * with what the Line has, whichever it is.
 */
Row *
rowof(Line line, int y)
{
	Row *r = NULL, *old;
	int i;

	for (i = 0; i < npool; i++) {
		if (pool[i].line == line) {
			r = &pool[i];
			break;
		}
	}
	if (!r && npool < cappool) {
		r = &pool[npool++];
		memset(r, 0, sizeof(*r));
		r->y = -1;
	}
	if (!r) {
		/* Every row is taken: one that is off screen will do, or
		 * else the one that was here. */
		for (i = 0; i < npool && !r; i++) {
			if (pool[i].y < 0)
				r = &pool[i];
		}
		if (!r)
			r = shown[y] ? shown[y] : &pool[0];
	}
	r->line = line;

	if (r->y != y) {
		if (r->y >= 0 && shown[r->y] == r)
			shown[r->y] = NULL;
		r->y = y;
	}
	old = shown[y];
	if (old && old != r && old->y == y)
		old->y = -1;
	shown[y] = r;
	return r;
}

/* Adds an item to the row being drawn. */
void
additem(int kind, int col, int cells, int bold, int italic, int hasbg,
		uint32_t fg, uint32_t bg, const char *text, int len)
{
	Item *it;

	if (nfresh == capfresh || freshlen + len + 1 > freshcap)
		return;
	it = &fresh[nfresh++];
	it->id = 0;
	it->kind = kind;
	it->col = col;
	it->cells = cells;
	it->bold = bold;
	it->italic = italic;
	it->hasbg = hasbg;
	it->fg = fg;
	it->bg = bg;
	it->text = freshtext + freshlen;
	it->len = len;
	memcpy(it->text, text, len);
	it->text[len] = '\0';
	freshlen += len + 1;
}

/* Ends the run being collected, and makes its items. */
void
flushrun(void)
{
	const char *text = cur.text;

	if (!cur.open)
		return;
	cur.open = 0;
	if (cur.blank)
		cur.len = 0;
	if (!cur.hasbg && !cur.deco) {
		/* Spaces at either end draw nothing. */
		while (cur.len > 0 && cur.text[cur.len - 1] == ' ') {
			cur.len--;
			cur.cells--;
		}
		while (text[0] == ' ' && cur.len > 0) {
			text++;
			cur.len--;
			cur.cells--;
			cur.col++;
		}
		if (cur.len == 0)
			return;
	}
	additem(ITEM_RUN, cur.col, cur.cells, cur.bold, cur.italic, cur.hasbg,
			cur.fg, cur.bg, text, cur.len);
	/* The display's text has no underline: a thin layer is one. */
	if (cur.deco & ATTR_UNDERLINE)
		additem(ITEM_UNDERLINE, cur.col, cur.cells, 0, 0, 1, 0, cur.fg, "", 0);
	if (cur.deco & ATTR_STRUCK)
		additem(ITEM_STRUCK, cur.col, cur.cells, 0, 0, 1, 0, cur.fg, "", 0);
}

/*
 * Sends what differs between an item and the layer the row has in its
 * place, or the whole item if it has none, and keeps the item.
 */
void
senditem(Row *r, int i, const Item *new)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	viewwire_v1_LayerProperties *props = &set.properties;
	Item *old = &r->items[i];
	int created = i >= r->nitems;
	int y = 0, h = win.ch;

	if (created) {
		memset(old, 0, sizeof(*old));
		old->id = newlayer();
		old->text = xmalloc(1);
		old->text[0] = '\0';
	}
	set.id = old->id;
	set.has_properties = true;

	if (created || old->kind != new->kind || old->col != new->col ||
	    old->cells != new->cells) {
		if (new->kind == ITEM_UNDERLINE) {
			y = win.ch * 5 / 6;
			h = 1;
		} else if (new->kind == ITEM_STRUCK) {
			y = win.ch / 2 + 1;
			h = 1;
		}
		props->has_frame = true;
		props->frame = rect(new->col * win.cw, y, new->cells * win.cw, h);
	}
	if (old->len != new->len || memcmp(old->text, new->text, new->len) ||
	    (new->len && (old->bold != new->bold || old->italic != new->italic))) {
		settext(props, new->text, new->bold, new->italic);
	}
	/* A layer is made with black text and no background. */
	if (new->len && (created ? new->fg != 0 : old->fg != new->fg)) {
		props->has_text_color = true;
		props->text_color = color(new->fg);
	}
	if (created ? new->hasbg : (old->hasbg != new->hasbg ||
	    (new->hasbg && old->bg != new->bg))) {
		/* All zeros is transparent. */
		props->has_background_color = true;
		if (new->hasbg)
			props->background_color = color(new->bg);
	}
	if (props->has_frame || props->has_text || props->has_text_color ||
	    props->has_background_color)
		vw_set_layer(&conn, &set);

	old->kind = new->kind;
	old->col = new->col;
	old->cells = new->cells;
	old->bold = new->bold;
	old->italic = new->italic;
	old->hasbg = new->hasbg;
	old->bg = new->bg;
	/* The color of a text that is not there was not sent. */
	if (new->len || created)
		old->fg = new->len ? new->fg : 0;
	if (old->len != new->len || memcmp(old->text, new->text, new->len)) {
		old->text = xrealloc(old->text, new->len + 1);
		memcpy(old->text, new->text, new->len + 1);
		old->len = new->len;
	}
}

int
xstartdraw(void)
{
	Glyph blank = { ' ', ATTR_NULL, defaultfg, defaultbg };
	uint32_t fg;
	int i;

	/* What a cell without a background of its own stands on. */
	resolve(blank, &fg, &rootbg);

	/* Too many layers: the rows that are not shown go first. */
	if (nlayers > LAYERBUDGET) {
		for (i = 0; i < npool; i++) {
			if (pool[i].y < 0 && pool[i].id) {
				rowclear(&pool[i]);
				pool[i].line = NULL;
			}
		}
	}
	return 1;
}

void
xdrawline(Line line, int x1, int y1, int x2)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	uint32_t *ids;
	Glyph g;
	Row *r;
	uint32_t fg, bg;
	int x, i, wide, space, alone, bold, italic, deco, hasbg, join;
	int created = 0, grown;
	char utf[UTF_SIZ];
	size_t n;

	if (y1 < 0 || y1 >= win.row)
		return;
	x1 = MAX(x1, 0);
	x2 = MIN(x2, win.col);

	nfresh = 0;
	freshlen = 0;
	cur.open = 0;
	for (x = x1; x < x2; x++) {
		g = line[x];
		if (g.mode == ATTR_WDUMMY)
			continue;
		if (selected(x, y1))
			g.mode ^= ATTR_REVERSE;
		resolve(g, &fg, &bg);
		if (g.u < 0x20)
			g.u = ' ';
		wide = (g.mode & ATTR_WIDE) != 0;
		space = g.u == ' ';
		/* A character the font may not have comes from another
		 * font, of another advance: alone in a run, it stays in
		 * its cell, and so does what follows. */
		alone = wide || g.u > 0x7e;
		bold = (g.mode & ATTR_BOLD) != 0;
		italic = (g.mode & ATTR_ITALIC) != 0;
		deco = g.mode & (ATTR_UNDERLINE | ATTR_STRUCK);
		hasbg = bg != rootbg;

		/* A space shows nothing of the text's color and font. */
		join = cur.open && !alone && !cur.alone && cur.cells < MAXRUN &&
		       cur.hasbg == hasbg && (!hasbg || cur.bg == bg) &&
		       cur.deco == deco && (!deco || cur.fg == fg) &&
		       (space || cur.blank || (cur.fg == fg &&
		        cur.bold == bold && cur.italic == italic));
		if (!join) {
			flushrun();
			cur.open = 1;
			cur.col = x;
			cur.cells = 0;
			cur.len = 0;
			cur.blank = 1;
			cur.alone = alone;
			cur.deco = deco;
			cur.hasbg = hasbg;
			cur.bg = bg;
			cur.fg = fg;
			cur.bold = bold;
			cur.italic = italic;
		}
		if (!space && cur.blank) {
			cur.blank = 0;
			cur.fg = fg;
			cur.bold = bold;
			cur.italic = italic;
		}
		n = utf8encode(g.u, utf);
		memcpy(cur.text + cur.len, utf, n);
		cur.len += n;
		cur.cells += wide ? 2 : 1;
	}
	flushrun();

	r = rowof(line, y1);
	if (nlayers + nfresh - r->nitems + 1 > LAYERBUDGET)
		nfresh = MIN(nfresh, r->nitems);
	if (nfresh > r->cap) {
		r->items = xrealloc(r->items, nfresh * sizeof(Item));
		r->cap = nfresh;
	}
	for (i = 0; i < nfresh; i++)
		senditem(r, i, &fresh[i]);
	grown = nfresh > r->nitems;
	for (i = nfresh; i < r->nitems; i++) {
		/* Removing a layer takes it from its parent's children. */
		droplayer(r->items[i].id);
		free(r->items[i].text);
	}
	r->nitems = nfresh;

	if (!r->id) {
		r->id = newlayer();
		created = 1;
	}
	if (created || grown) {
		ids = xmalloc(MAX(r->nitems, 1) * sizeof(*ids));
		for (i = 0; i < r->nitems; i++)
			ids[i] = r->items[i].id;
		set.id = r->id;
		set.has_children = true;
		set.children.ids = ids;
		set.children.ids_count = r->nitems;
		vw_set_layer(&conn, &set);
		free(ids);
	}
}

/*
 * Puts each row where it is on screen.
 *
 * A row's frame is in the content, which is moved up by `scrolled`
 * rows. When most rows have moved by the same number of rows, as when
 * the screen scrolls, the content is moved by that and they stay
 * where they are in it: one frame for the screen, and one for each row
 * that came in.
 */
void
placerows(void)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	uint32_t *ids;
	Row *r;
	int i, k, n, best = scrolled, bestn = 0, stay = 0, relist = 0;

	for (i = 0; i < win.row; i++) {
		r = shown[i];
		if (!r || !r->placed)
			continue;
		if (r->senty - r->y == scrolled) {
			stay++;
			continue;
		}
		for (k = 0, n = 0; k < win.row; k++) {
			if (shown[k] && shown[k]->placed &&
			    shown[k]->senty - shown[k]->y == r->senty - r->y)
				n++;
		}
		if (n > bestn) {
			bestn = n;
			best = r->senty - r->y;
		}
	}
	if (bestn <= stay)
		best = scrolled;
	if (abs(best) > MAXSCROLLPX / win.ch)
		best = 0;
	if (best != scrolled) {
		scrolled = best;
		set.id = contentid;
		set.has_properties = true;
		set.properties.has_frame = true;
		set.properties.frame = rect(borderpx, borderpx - scrolled * win.ch,
				win.tw, win.th);
		vw_set_layer(&conn, &set);
	}

	for (i = 0; i < win.row; i++) {
		r = shown[i];
		if (!r || (r->placed && r->senty == r->y + scrolled))
			continue;
		r->senty = r->y + scrolled;
		r->placed = 1;
		memset(&set, 0, sizeof(set));
		set.id = r->id;
		set.has_properties = true;
		set.properties.has_frame = true;
		set.properties.frame = rect(0, r->senty * win.ch, win.tw, win.ch);
		vw_set_layer(&conn, &set);
	}

	/* The rows on screen are the content's children, in any order:
	 * a row that left it stays a layer, to come back as it was. */
	for (i = 0; i < npool; i++) {
		if ((pool[i].y >= 0) != pool[i].listed)
			relist = 1;
	}
	if (!relist)
		return;
	ids = xmalloc(MAX(npool, 1) * sizeof(*ids));
	for (i = 0, n = 0; i < npool; i++) {
		pool[i].listed = pool[i].y >= 0;
		if (pool[i].listed)
			ids[n++] = pool[i].id;
	}
	memset(&set, 0, sizeof(set));
	set.id = contentid;
	set.has_children = true;
	set.children.ids = ids;
	set.children.ids_count = n;
	vw_set_layer(&conn, &set);
	free(ids);
}

void
xdrawcursor(int cx, int cy, Glyph g, int ox, int oy, Glyph og)
{
	Cursor *c = &cursor;
	uint32_t fg, bg;
	size_t n;

	/* The old cursor is not in the cells: there is nothing to erase. */
	(void)ox;
	(void)oy;
	(void)og;

	memset(c, 0, sizeof(*c));
	if (IS_SET(MODE_HIDE) || !BETWEEN(cx, 0, win.col - 1) ||
	    !BETWEEN(cy, 0, win.row - 1))
		return;
	c->visible = 1;

	/*
	 * Select the right color for the right mode.
	 */
	g.mode &= ATTR_BOLD|ATTR_ITALIC|ATTR_UNDERLINE|ATTR_STRUCK|ATTR_WIDE;

	if (IS_SET(MODE_REVERSE)) {
		g.mode |= ATTR_REVERSE;
		g.bg = defaultfg;
		if (selected(cx, cy)) {
			bg = palette[defaultcs];
			g.fg = defaultrcs;
		} else {
			bg = palette[defaultrcs];
			g.fg = defaultcs;
		}
	} else {
		if (selected(cx, cy)) {
			g.fg = defaultfg;
			g.bg = defaultrcs;
		} else {
			g.fg = defaultbg;
			g.bg = defaultcs;
		}
		bg = palette[g.bg];
	}

	c->x = borderpx + cx * win.cw;
	c->y = borderpx + cy * win.ch;
	c->w = win.cw;
	c->h = win.ch;
	c->bg = bg;
	switch (win.cursor) {
	case 7: /* st extension */
		g.u = 0x2603; /* snowman (U+2603) */
		/* FALLTHROUGH */
	case 0: /* Blinking Block */
	case 1: /* Blinking Block (Default) */
	case 2: /* Steady Block */
		/* The glyph under the cursor, in the cursor's colors. */
		resolve(g, &fg, &bg);
		c->fg = fg;
		c->bg = bg;
		c->bold = (g.mode & ATTR_BOLD) != 0;
		c->italic = (g.mode & ATTR_ITALIC) != 0;
		if (g.mode & ATTR_WIDE)
			c->w = 2 * win.cw;
		if (g.u > 0x20 && g.u != 0x7f) {
			n = utf8encode(g.u, c->text);
			c->text[n] = '\0';
		}
		break;
	case 3: /* Blinking Underline */
	case 4: /* Steady Underline */
		c->y += win.ch - cursorthickness;
		c->h = cursorthickness;
		break;
	case 5: /* Blinking bar */
	case 6: /* Steady bar */
		c->w = cursorthickness;
		break;
	}
}

/* Sends what differs between the cursor and its layer. */
void
sendcursor(void)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	viewwire_v1_LayerProperties *props = &set.properties;
	Cursor *c = &cursor, *sent = &sentcursor;

	set.id = cursorid;
	set.has_properties = true;
	if (c->visible != sent->visible) {
		props->has_opacity = true;
		props->opacity = c->visible;
	}
	if (c->visible) {
		if (c->x != sent->x || c->y != sent->y || c->w != sent->w ||
		    c->h != sent->h) {
			props->has_frame = true;
			props->frame = rect(c->x, c->y, c->w, c->h);
		}
		if (strcmp(c->text, sent->text) || (c->text[0] &&
		    (c->bold != sent->bold || c->italic != sent->italic)))
			settext(props, c->text, c->bold, c->italic);
		if (c->fg != sent->fg) {
			props->has_text_color = true;
			props->text_color = color(c->fg);
		}
		if (c->bg != sent->bg) {
			props->has_background_color = true;
			props->background_color = color(c->bg);
		}
	}
	if (props->has_opacity || props->has_frame || props->has_text ||
	    props->has_text_color || props->has_background_color)
		vw_set_layer(&conn, &set);
	if (c->visible) {
		*sent = *c;
	} else {
		/* A hidden cursor keeps the rest of what it had. */
		sent->visible = 0;
	}
}

void
xfinishdraw(void)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;

	placerows();
	sendcursor();
	if (rootbg != sentrootbg) {
		sentrootbg = rootbg;
		set.id = rootid;
		set.has_properties = true;
		set.properties.has_background_color = true;
		set.properties.background_color = color(rootbg);
		vw_set_layer(&conn, &set);
	}
	if (vw_commit(&conn) < 0)
		die("the display does not take what is drawn\n");
	if (vw_flush(&conn) < 0)
		closed();
}

/*
 * Makes the layers that are there from the start, and asks for the
 * keys. The viewport is known.
 */
void
setup(void)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	uint32_t children[2];

	rootid = newlayer();
	contentid = newlayer();
	cursorid = newlayer();

	set.id = contentid;
	vw_set_layer(&conn, &set);

	/* Hidden, with black text, as a layer is made, and a background
	 * that no color is equal to, so that the first is sent. */
	memset(&sentcursor, 0, sizeof(sentcursor));
	sentcursor.bg = UINT32_MAX;
	set.id = cursorid;
	set.has_properties = true;
	set.properties.has_opacity = true;
	set.properties.opacity = 0;
	vw_set_layer(&conn, &set);

	memset(&set, 0, sizeof(set));
	sentrootbg = rootbg = palette[defaultbg];
	children[0] = contentid;
	children[1] = cursorid;
	set.id = rootid;
	set.has_properties = true;
	set.properties.has_background_color = true;
	set.properties.background_color = color(rootbg);
	set.has_children = true;
	set.children.ids = children;
	set.children.ids_count = 2;
	vw_set_layer(&conn, &set);
	vw_set_root(&conn, rootid);
	vw_set_keyboard_focus(&conn, rootid);
}

/*
 * Fits the grid to a viewport; with 0 by 0, to the one it has, after
 * the font has changed.
 */
void
cresize(int width, int height)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	int col, row, cw, ch;

	if (width != 0)
		win.w = width;
	if (height != 0)
		win.h = height;

	cw = win.fontsize * 3 / 5;
	ch = win.fontsize * 6 / 5;
	col = (win.w - 2 * borderpx) / cw;
	row = (win.h - 2 * borderpx) / ch;
	col = MIN(MAX(1, col), MAXCOLS);
	row = MIN(MAX(1, row), MAXROWS);

	set.id = rootid;
	set.has_properties = true;
	set.properties.has_frame = true;
	set.properties.frame = rect(0, 0, win.w, win.h);
	vw_set_layer(&conn, &set);

	if (col == win.col && row == win.row && cw == win.cw && ch == win.ch)
		return;

	/* Every Line is another after this, and every frame. */
	if (shown)
		dropgrid();
	win.col = col;
	win.row = row;
	win.cw = cw;
	win.ch = ch;
	win.tw = col * cw;
	win.th = row * ch;

	cappool = 2 * row;
	pool = xrealloc(pool, cappool * sizeof(Row));
	shown = xrealloc(shown, row * sizeof(Row *));
	memset(shown, 0, row * sizeof(Row *));
	/* A row of nothing but underlined runs of one cell. */
	capfresh = 3 * col;
	fresh = xrealloc(fresh, capfresh * sizeof(Item));
	freshcap = (size_t)col * (UTF_SIZ + 3) + 1;
	freshtext = xrealloc(freshtext, freshcap);

	set.id = contentid;
	set.properties.frame = rect(borderpx, borderpx, win.tw, win.th);
	vw_set_layer(&conn, &set);

	tresize(col, row);
	ttyresize(win.tw, win.th);
	redraw();
}

void
setfontsize(int size)
{
	size = MIN(MAX(size, FONTMIN), FONTMAX);
	if (size == win.fontsize)
		return;
	win.fontsize = size;
	/* The cursor's text is in the font too. */
	sentcursor.text[0] = '\0';
	sentcursor.x = -1;
	cresize(0, 0);
}

int
match(uint mask, uint state)
{
	return mask == XK_ANY_MOD || mask == (state & ~ignoremod);
}

char*
kmap(KeySym k, uint state)
{
	Key *kp;
	size_t i;

	/* Check for mapped keys out of X11 function keys. */
	for (i = 0; i < LEN(mappedkeys); i++) {
		if (mappedkeys[i] == k)
			break;
	}
	if (i == LEN(mappedkeys)) {
		if ((k & 0xFFFF) < 0xFD00)
			return NULL;
	}

	for (kp = key; kp < key + LEN(key); kp++) {
		if (kp->k != k)
			continue;

		if (!match(kp->mask, state))
			continue;

		if (IS_SET(MODE_APPKEYPAD) ? kp->appkey < 0 : kp->appkey > 0)
			continue;
		if (IS_SET(MODE_NUMLOCK) && kp->appkey == 2)
			continue;

		if (IS_SET(MODE_APPCURSOR) ? kp->appcursor < 0 : kp->appcursor > 0)
			continue;

		return kp->s;
	}

	return NULL;
}

/*
 * The key of an event as config.h names keys, or 0. `key` is the name
 * of a key that enters no character, or the characters it enters;
 * `code` is the physical key, which tells the numeric keypad.
 */
KeySym
keysym(const viewwire_v1_KeyEvent *e)
{
	const char *k = e->key;
	int keypad = !strncmp(e->code, "Numpad", 6);
	size_t i;
	char *end;
	long n;

	for (i = 0; i < LEN(keynames); i++) {
		if (!strcmp(k, keynames[i].name))
			return keypad && keynames[i].keypad ? keynames[i].keypad : keynames[i].sym;
	}
	if (!strcmp(k, "Tab"))
		return e->shift ? XK_ISO_Left_Tab : 0;
	if (k[0] == 'F' && k[1] >= '1' && k[1] <= '9') {
		n = strtol(k + 1, &end, 10);
		if (!*end && n <= 35)
			return XK_F1 + n - 1;
	}
	if (!k[1]) {
		if (keypad) {
			if (k[0] >= '0' && k[0] <= '9')
				return XK_KP_0 + (k[0] - '0');
			switch (k[0]) {
			case '+': return XK_KP_Add;
			case '-': return XK_KP_Subtract;
			case '*': return XK_KP_Multiply;
			case '/': return XK_KP_Divide;
			case '.':
			case ',': return XK_KP_Decimal;
			}
		}
		/* A character of Latin-1 is its own keysym. */
		return (unsigned char)k[0] < 0x80 ? (unsigned char)k[0] : 0;
	}
	return 0;
}

void
kpress(const viewwire_v1_KeyEvent *e)
{
	KeySym ksym;
	char buf[1 + sizeof(e->text)], *customkey;
	const char *k = e->key;
	size_t len = 0;
	Rune c;
	Shortcut *bp;
	uint state;

	/* A key that repeats is a key that went down again. */
	if (e->phase != viewwire_v1_KeyEvent_Phase_PHASE_DOWN)
		return;
	if (IS_SET(MODE_KBDLOCK))
		return;

	state = (e->shift ? ShiftMask : 0) | (e->control ? ControlMask : 0) |
	        (e->alt ? Mod1Mask : 0) | (e->meta ? Mod4Mask : 0);
	ksym = keysym(e);

	/* 1. shortcuts */
	for (bp = shortcuts; ksym && bp < shortcuts + LEN(shortcuts); bp++) {
		if (ksym == bp->keysym && match(bp->mod, state)) {
			bp->func(&(bp->arg));
			return;
		}
	}

	/* 2. custom keys from config.h */
	if (ksym && (customkey = kmap(ksym, state))) {
		ttywrite(customkey, strlen(customkey), 1);
		return;
	}

	/* 3. composed string from input method */
	if (e->text[0]) {
		len = strlen(e->text);
		memcpy(buf, e->text, len);
	} else if (!strcmp(k, "Tab")) {
		buf[len++] = '\t';
	} else if (!strcmp(k, "Escape")) {
		buf[len++] = '\033';
	} else if (!strcmp(k, "Backspace")) {
		buf[len++] = e->control ? '\b' : '\177';
	} else if (!strcmp(k, "Enter")) {
		buf[len++] = '\r';
	} else if (e->control && !e->meta && k[0] && !k[1]) {
		/* What Xlib makes of Control and a character. */
		if (k[0] >= '@' && k[0] <= '~')
			buf[len++] = k[0] & 0x1f;
		else if (k[0] == ' ' || k[0] == '2')
			buf[len++] = '\0';
		else if (k[0] >= '3' && k[0] <= '7')
			buf[len++] = '\033' + (k[0] - '3');
		else if (k[0] == '8' || k[0] == '?')
			buf[len++] = '\177';
		else if (k[0] == '/')
			buf[len++] = '\037';
		else
			buf[len++] = k[0];
	}
	if (len == 0)
		return;
	if (e->alt) {
		if (len == 1 && IS_SET(MODE_8BIT)) {
			if ((uchar)*buf < 0177) {
				c = *buf | 0x80;
				len = utf8encode(c, buf);
			}
		} else {
			memmove(buf + 1, buf, len);
			buf[0] = '\033';
			len++;
		}
	}
	ttywrite(buf, len, 1);
}

/* Returns whether the event may have changed what is to be drawn. */
int
handle(const viewwire_v1_DisplayToApp *event)
{
	int w, h;

	switch (event->which_body) {
	case viewwire_v1_DisplayToApp_viewport_tag:
		w = event->body.viewport.width;
		h = event->body.viewport.height;
		if (w < 1 || h < 1 || (w == win.w && h == win.h))
			return 0;
		cresize(w, h);
		return 1;
	case viewwire_v1_DisplayToApp_key_tag:
		kpress(&event->body.key);
		return 1;
	default:
		/* The pointer is not used yet. */
		return 0;
	}
}

void
closed(void)
{
	/* The display is gone, and the shell goes with it: that it ends
	 * is no failure now, as st.c would take it to be. */
	if (started) {
		signal(SIGCHLD, SIG_DFL);
		ttyhangup();
	}
	exit(0);
}

/* Reads the socket and handles its events; returns whether any was. */
int
receive(void)
{
	viewwire_v1_DisplayToApp event;
	int got = 0, state;

	state = vw_read(&conn);
	while (vw_next_event(&conn, &event))
		got |= handle(&event);
	if (state != 1 || vw_failed(&conn))
		closed();
	return got;
}

void
run(void)
{
	viewwire_v1_DisplayToApp event;
	fd_set rfd, wfd;
	int sock = conn.fd, ttyfd, xev, drawing, state;
	struct timespec seltv, *tv, now, lastblink, trigger;
	double timeout;

	/* Waiting for the viewport, which the display sends first */
	for (state = 1;;) {
		while ((xev = vw_next_event(&conn, &event))) {
			if (event.which_body == viewwire_v1_DisplayToApp_viewport_tag &&
			    event.body.viewport.width >= 1 && event.body.viewport.height >= 1)
				break;
		}
		if (xev)
			break;
		if (state != 1 || vw_failed(&conn))
			exit(state == 0 ? 0 : 1);
		FD_ZERO(&rfd);
		FD_SET(sock, &rfd);
		if (pselect(sock + 1, &rfd, NULL, NULL, NULL, NULL) < 0) {
			if (errno == EINTR)
				continue;
			die("select failed: %s\n", strerror(errno));
		}
		state = vw_read(&conn);
	}

	setup();
	ttyfd = ttynew(NULL, shell, NULL, opt_cmd);
	started = 1;
	cresize(event.body.viewport.width, event.body.viewport.height);

	for (timeout = -1, drawing = 0, lastblink = (struct timespec){0};;) {
		FD_ZERO(&rfd);
		FD_ZERO(&wfd);
		FD_SET(ttyfd, &rfd);
		FD_SET(sock, &rfd);
		if (vw_pending(&conn))
			FD_SET(sock, &wfd);

		seltv.tv_sec = timeout / 1E3;
		seltv.tv_nsec = 1E6 * (timeout - 1E3 * seltv.tv_sec);
		tv = timeout >= 0 ? &seltv : NULL;

		if (pselect(MAX(sock, ttyfd)+1, &rfd, &wfd, NULL, tv, NULL) < 0) {
			if (errno == EINTR)
				continue;
			die("select failed: %s\n", strerror(errno));
		}
		clock_gettime(CLOCK_MONOTONIC, &now);

		if (FD_ISSET(ttyfd, &rfd))
			ttyread();

		xev = 0;
		if (FD_ISSET(sock, &rfd))
			xev = receive();
		if (FD_ISSET(sock, &wfd) && vw_flush(&conn) < 0)
			closed();

		/*
		 * To reduce flicker and tearing, when new content or event
		 * triggers drawing, we first wait a bit to ensure we got
		 * everything, and if nothing new arrives - we draw.
		 * We start with trying to wait minlatency ms. If more content
		 * arrives sooner, we retry with shorter and shorter periods,
		 * and eventually draw even without idle after maxlatency ms.
		 * Typically this results in low latency while interacting,
		 * maximum latency intervals during `cat huge.txt`, and perfect
		 * sync with periodic updates from animations/key-repeats/etc.
		 */
		if (FD_ISSET(ttyfd, &rfd) || xev) {
			if (!drawing) {
				trigger = now;
				drawing = 1;
			}
			timeout = (maxlatency - TIMEDIFF(now, trigger)) \
			          / maxlatency * minlatency;
			if (timeout > 0)
				continue;  /* we have time, try to find idle */
		}

		/*
		 * A display that is behind is not sent more: the terminal
		 * goes on, and what it shows by then is drawn once.
		 */
		if (vw_pending(&conn) > BACKLOG) {
			timeout = maxlatency;
			continue;
		}

		/* idle detected or maxlatency exhausted -> draw */
		timeout = -1;
		if (blinktimeout && tattrset(ATTR_BLINK)) {
			timeout = blinktimeout - TIMEDIFF(now, lastblink);
			if (timeout <= 0) {
				if (-timeout > blinktimeout) /* start visible */
					win.mode |= MODE_BLINK;
				win.mode ^= MODE_BLINK;
				tsetdirtattr(ATTR_BLINK);
				lastblink = now;
				timeout = blinktimeout;
			}
		}

		draw();
		drawing = 0;
	}
}

void
usage(void)
{
	die("usage: %s [-av] [[-e] command [args ...]]\n", argv0);
}

int
main(int argc, char *argv[])
{
	struct passwd *pw;

	xsetcursor(cursorshape);

	ARGBEGIN {
	case 'a':
		allowaltscreen = 0;
		break;
	case 'e':
		if (argc > 0)
			--argc, ++argv;
		goto run;
	case 'v':
		die("%s " VERSION "\n", argv0);
		break;
	default:
		usage();
	} ARGEND;

run:
	if (argc > 0) /* eat all remaining arguments */
		opt_cmd = argv;

	/* What config.h has for a front end with a window. */
	(void)font, (void)cwscale, (void)chscale, (void)doubleclicktimeout;
	(void)tripleclicktimeout, (void)bellvolume, (void)mouseshape;
	(void)mousefg, (void)mousebg, (void)defaultattr, (void)forcemousemod;
	(void)mshortcuts, (void)selmasks, (void)ascii_printable;

	/*
	 * The sandbox starts an app with no environment. st.c gives the
	 * shell its user, its home, and TERM; the rest of what a shell
	 * and its programs expect is set here, unless it is set already.
	 */
	setenv("LANG", "C.UTF-8", 0);
	setenv("PATH", "/usr/local/bin:/usr/bin:/bin", 0);
	if ((pw = getpwuid(getuid())) && pw->pw_dir[0]) {
		/* The home is all that can be written. */
		setenv("TMPDIR", pw->pw_dir, 0);
		if (chdir(pw->pw_dir) < 0)
			fprintf(stderr, "%s: %s: %s\n", argv0, pw->pw_dir, strerror(errno));
	}

	setlocale(LC_CTYPE, "");
	cols = MAX(cols, 1);
	rows = MAX(rows, 1);
	win.mode = MODE_VISIBLE | MODE_FOCUSED | MODE_NUMLOCK;
	win.fontsize = defaultfontsize;
	vw_init(&conn, STDIN_FILENO);
	xloadcols();
	tnew(cols, rows);
	selinit();
	run();

	return 0;
}
