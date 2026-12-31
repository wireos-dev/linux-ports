/*
 * The terminal's render state as layers of a ViewWire scene graph.
 *
 *   root      the size of the viewport, in the background color
 *     content   every visible row; scrolling moves it
 *       row       one for each row of the terminal, by its identity
 *         item      a run of cells that look alike, as a text layer of
 *                   fixed pitch with its color and background; or a
 *                   line under, through, or over a run
 *     cursor    a layer of its own, which blinks by an animation
 *
 * libghostty-vt gives each row an identity that stays with it as it
 * moves. A row keeps its layer while its identity is on screen, and a
 * layer is moved, not drawn again, when its row moves: when the screen
 * scrolls, the content moves by a row, which is one property, and only
 * the row that came in is drawn. What a row's layers show is compared
 * with what its cells are, so a row drawn again sends only what differs.
 *
 * Every text has a cell width, which the display places each character
 * on: box drawing and wide characters stay on the grid, whatever font
 * the display draws them from. With a display that draws box drawing
 * and Braille to a cell's edges, a cell is as tall as a row, so that
 * lines and graphs meet across rows.
 *
 * The selection is drawn in the colors of its cells: the theme's
 * selection colors, or else the cell's colors swapped, as Ghostty does.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ghostty-vw.h"

/* A run of more cells is split: the display draws a text in a texture
 * of bounded width. */
#define MAX_RUN 128
/* The display holds 50,000 layers. Rows that are off screen are dropped
 * when there are this many. */
#define LAYER_BUDGET 40000
/* The content is moved back to its origin before the offset of a
 * scrolled screen comes near the largest number of the protocol. */
#define MAX_SCROLL_PX 400000.0f
/* The bytes of a cell's text, a grapheme of at most 16 code points. */
#define CELL_TEXT (16 * 4)
/* How long the cursor shows, and then does not, in milliseconds:
 * Ghostty's interval. */
#define BLINK_MS 600

enum item_kind {
	ITEM_RUN,
	ITEM_LINE,
};

/* A layer of a row, as the display has it. */
typedef struct {
	uint32_t id;
	int kind;
	int col, cells;
	float y, h;           /* within the row */
	int bold, italic;
	int center;           /* a cell of its own, centered in its cells */
	int hasbg;
	uint32_t fg, bg;      /* 0xRRGGBB */
	char *text;           /* UTF-8; empty for a background or a line */
	int len;
} Item;

/* The layer of one row of the terminal, and what it holds. */
typedef struct {
	uint32_t id;
	GhosttyRenderStateRowId key;  /* which row of the terminal; 0: none */
	int y;                /* the row of the screen, or -1: not shown */
	int senty;            /* the row of the content its frame says */
	int placed;           /* whether a frame was sent at all */
	int listed;           /* whether the content lists it as a child */
	int seen;
	Item *items;
	int nitems, cap;
} Row;

/* The cursor's layer, as the display has it. */
typedef struct {
	float x, y, w, h;
	int visible, blinking;
	int bold, italic;
	uint32_t fg, bg;
	char text[CELL_TEXT + 1];
} Cursor;

static struct {
	float w, h;           /* the viewport */
	Grid g;
	int fixed;            /* whether the display places text on the grid */
	int boxes;            /* whether it draws box drawing to the cell's edges */
	GhosttyRenderState state;
	GhosttyRenderStateRowIterator rows;
	GhosttyRenderStateRowCells cells;
	GhosttyRenderStateColors colors;
	uint32_t rootid, contentid, cursorid;
	int nlayers;
	Row *pool;            /* at most two for each row of the screen */
	int npool, cappool;
	Row **shown;          /* by row of the screen */
	int scrolled;         /* rows that the content is moved up by */
	uint32_t rootbg, sentrootbg;
	Cursor cursor, sentcursor;
	int cursor_text_set;  /* the theme's color of the text under a block cursor */
	uint32_t cursor_text;
	int selection_bg_set, selection_fg_set;  /* the theme's selection colors */
	uint32_t selection_bg, selection_fg;
	int redraw;           /* every row is to be compared */
} s;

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
	uint32_t fg, bg, line;
	char text[MAX_RUN * CELL_TEXT + 1];
	int len;
} cur;

static uint32_t
rgb(GhosttyColorRgb c)
{
	return (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b;
}

static viewwire_v1_Color
color(uint32_t c)
{
	viewwire_v1_Color v = viewwire_v1_Color_init_zero;

	v.red = (c >> 16 & 0xff) / 255.0f;
	v.green = (c >> 8 & 0xff) / 255.0f;
	v.blue = (c & 0xff) / 255.0f;
	v.alpha = 1;
	return v;
}

static viewwire_v1_Rect
rect(float x, float y, float w, float h)
{
	viewwire_v1_Rect r = viewwire_v1_Rect_init_zero;

	r.x = x;
	r.y = y;
	r.width = w;
	r.height = h;
	return r;
}

/* Halfway between two colors: faint text. */
static uint32_t
blend(uint32_t a, uint32_t b)
{
	return ((a >> 16 & 0xff) + (b >> 16 & 0xff)) / 2 << 16 |
	       ((a >> 8 & 0xff) + (b >> 8 & 0xff)) / 2 << 8 | ((a & 0xff) + (b & 0xff)) / 2;
}

static uint32_t
newlayer(void)
{
	uint32_t id = vw_new_id(&conn);

	if (!id)
		die("no layer ID is left\n");
	s.nlayers++;
	return id;
}

static void
droplayer(uint32_t id)
{
	vw_remove_layer(&conn, id);
	vw_free_id(&conn, id);
	s.nlayers--;
}

/* Text in the terminal's font, of fixed pitch; empty text takes a
 * layer's text away. */
static void
settext(viewwire_v1_LayerProperties *props, char *text, int bold, int italic, int center)
{
	props->has_text = true;
	props->text.content = text;
	if (!text[0])
		return;
	props->text.has_font = true;
	strcpy(props->text.font.family, "monospace");
	props->text.font.size = s.g.size;
	props->text.font.weight = bold ? 700 : 0;
	props->text.font.italic = italic;
	props->text.cell_width = s.g.cw;
	if (s.boxes)
		props->text.cell_height = s.g.ch;
	props->text.horizontal_alignment = center ? viewwire_v1_HorizontalAlignment_HORIZONTAL_ALIGNMENT_CENTER
	                                          : viewwire_v1_HorizontalAlignment_HORIZONTAL_ALIGNMENT_LEFT;
}

/* Rounds logical pixels to whole pixels of the screen. */
static float
snap(float v, float ratio, int up)
{
	return (up ? ceilf(v * ratio - 0.01f) : roundf(v * ratio)) / ratio;
}

Grid
grid_for(float width, float height, float size, const viewwire_v1_Capabilities *caps)
{
	const viewwire_v1_FontMetrics *mono = caps ? vw_font_metrics(caps, "monospace") : NULL;
	float ratio = caps && caps->screen_pixels_per_logical_pixel > 0 ? caps->screen_pixels_per_logical_pixel : 1;
	Grid g;

	if (mono && mono->zero_advance > 0.2f && mono->line_height > 0.5f) {
		g.cw = snap(mono->zero_advance * size, ratio, 0);
		g.ch = snap(mono->line_height * size, ratio, 1);
	} else {
		/* What the common monospace fonts advance, as st assumes. */
		g.cw = snap(0.6f * size, ratio, 0);
		g.ch = snap(1.2f * size, ratio, 1);
	}
	g.size = size;
	g.cols = (int)((width - 2 * BORDER) / g.cw);
	g.rows = (int)((height - 2 * BORDER) / g.ch);
	g.cols = g.cols < 1 ? 1 : g.cols > MAX_COLS ? MAX_COLS : g.cols;
	g.rows = g.rows < 1 ? 1 : g.rows > MAX_ROWS ? MAX_ROWS : g.rows;
	return g;
}

static GhosttyColorRgb
rgbof(uint32_t c)
{
	GhosttyColorRgb v = { c >> 16 & 0xff, c >> 8 & 0xff, c & 0xff };

	return v;
}

void
theme_apply(GhosttyTerminal terminal, const ThemeColors *theme)
{
	static GhosttyColorRgb builtin[256];
	static int known;
	uint32_t background = theme->has & THEME_BACKGROUND ? theme->background : THEME_DEFAULT_BACKGROUND;
	uint32_t foreground = theme->has & THEME_FOREGROUND ? theme->foreground : THEME_DEFAULT_FOREGROUND;
	GhosttyColorRgb bg = rgbof(background), fg = rgbof(foreground);
	GhosttyColorRgb cursor = rgbof(theme->cursor), palette[256];
	int i;

	/* libghostty-vt's own palette, before any theme replaced it. */
	if (!known) {
		ghostty_terminal_set(terminal, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, NULL);
		if (ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, builtin) !=
		    GHOSTTY_SUCCESS)
			die("cannot read the terminal's palette\n");
		known = 1;
	}
	ghostty_terminal_set(terminal, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &bg);
	ghostty_terminal_set(terminal, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &fg);
	/* A cursor of the foreground's color follows the foreground, as a
	 * program sets it with OSC 10. */
	ghostty_terminal_set(terminal, GHOSTTY_TERMINAL_OPT_COLOR_CURSOR,
	                     !(theme->has & THEME_CURSOR) || theme->cursor == foreground ? NULL : &cursor);
	memcpy(palette, builtin, sizeof(palette));
	for (i = 0; i < 256; i++) {
		if (theme->palette_set[i])
			palette[i] = rgbof(theme->palette[i]);
	}
	ghostty_terminal_set(terminal, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, palette);
	/* libghostty-vt has no color for the text under a block cursor: it
	 * is the background's, unless the theme names one. */
	s.cursor_text_set = (theme->has & THEME_CURSOR_TEXT) != 0;
	s.cursor_text = theme->cursor_text;
	s.selection_bg_set = (theme->has & THEME_SELECTION_BACKGROUND) != 0;
	s.selection_bg = theme->selection_background;
	s.selection_fg_set = (theme->has & THEME_SELECTION_FOREGROUND) != 0;
	s.selection_fg = theme->selection_foreground;
}

void
screen_recolor(void)
{
	s.redraw = 1;
}

/* Forgets the layers of a row, which the display removes with it. */
static void
rowclear(Row *r)
{
	int i;

	for (i = 0; i < r->nitems; i++) {
		vw_free_id(&conn, r->items[i].id);
		free(r->items[i].text);
		s.nlayers--;
	}
	free(r->items);
	if (r->id)
		droplayer(r->id);
	memset(r, 0, sizeof(*r));
	r->y = -1;
}

/* Removes every row: the grid has another size. */
static void
dropgrid(void)
{
	int i;

	for (i = 0; i < s.npool; i++)
		rowclear(&s.pool[i]);
	s.npool = 0;
	for (i = 0; i < s.g.rows; i++)
		s.shown[i] = NULL;
	s.scrolled = 0;
}

static int
samekey(GhosttyRenderStateRowId a, GhosttyRenderStateRowId b)
{
	return a.bits[0] == b.bits[0] && a.bits[1] == b.bits[1];
}

/* Adds an item to the row being drawn. */
static void
additem(int kind, int col, int cells, float y, float h, int bold, int italic, int center,
        int hasbg, uint32_t fg, uint32_t bg, const char *text, int len)
{
	Item *it;

	if (nfresh == capfresh || freshlen + len + 1 > freshcap)
		return;
	it = &fresh[nfresh++];
	memset(it, 0, sizeof(*it));
	it->kind = kind;
	it->col = col;
	it->cells = cells;
	it->y = y;
	it->h = h;
	it->bold = bold;
	it->italic = italic;
	it->center = center;
	it->hasbg = hasbg;
	it->fg = fg;
	it->bg = bg;
	it->text = freshtext + freshlen;
	it->len = len;
	memcpy(it->text, text, len);
	it->text[len] = '\0';
	freshlen += len + 1;
}

/* The decorations of a run, which the display's text does not have. */
#define DECO_UNDER   1
#define DECO_STRUCK  2
#define DECO_OVER    4

/* Ends the run being collected, and makes its items. */
static void
flushrun(void)
{
	const char *text = cur.text;
	float thick = s.g.ch >= 24 ? 2 : 1;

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
	additem(ITEM_RUN, cur.col, cur.cells, 0, s.g.ch, cur.bold, cur.italic, cur.alone,
	        cur.hasbg, cur.fg, cur.bg, text, cur.len);
	if (cur.deco & DECO_UNDER)
		additem(ITEM_LINE, cur.col, cur.cells, roundf(s.g.ch * 0.88f) - thick, thick, 0, 0, 0,
		        1, 0, cur.line, "", 0);
	if (cur.deco & DECO_STRUCK)
		additem(ITEM_LINE, cur.col, cur.cells, roundf(s.g.ch / 2), thick, 0, 0, 0,
		        1, 0, cur.fg, "", 0);
	if (cur.deco & DECO_OVER)
		additem(ITEM_LINE, cur.col, cur.cells, 0, thick, 0, 0, 0, 1, 0, cur.fg, "", 0);
}

/*
 * Whether a cell, of one code point and of the width libghostty-vt gave
 * it, takes as many cells where the display places it: the display
 * gives two cells to a character of the East_Asian_Width W or F, and one
 * to any other. Such a cell joins a run. Any other is a run of its own,
 * centered in its cells, which keeps the next on the grid whatever the
 * two think of it: a grapheme of several code points, a character that
 * joins its neighbors, and the ranges of Unicode where Ghostty's width
 * and the display's may differ.
 */
static int
joins(uint32_t c, int wide)
{
	if (!wide) {
		return (c >= 0x20 && c < 0x7f) || (c >= 0xa0 && c < 0x300) ||
		       (c >= 0x370 && c < 0x483) || (c >= 0x48a && c < 0x530) ||
		       (c >= 0x2010 && c < 0x2028) || (c >= 0x2030 && c < 0x205f) ||
		       (c >= 0x2070 && c < 0x20d0) || (c >= 0x2100 && c < 0x231a) ||
		       (c >= 0x2500 && c < 0x25fd) || (c >= 0x2800 && c < 0x2900) ||
		       (c >= 0xe000 && c < 0xf900);
	}
	return (c >= 0x3041 && c < 0x3097) || (c >= 0x30a1 && c < 0x30fb) ||
	       (c >= 0x3400 && c < 0x4dc0) || (c >= 0x4e00 && c < 0xa000) ||
	       (c >= 0xac00 && c < 0xd7a4) || (c >= 0xf900 && c < 0xfb00) ||
	       (c >= 0xff01 && c < 0xff61) || (c >= 0xffe0 && c < 0xffe7) ||
	       (c >= 0x20000 && c < 0x2fffe) || (c >= 0x30000 && c < 0x3fffe);
}

static int
utf8(uint32_t c, char *out)
{
	if (c < 0x80) {
		out[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		out[0] = (char)(0xc0 | c >> 6);
		out[1] = (char)(0x80 | (c & 0x3f));
		return 2;
	}
	if (c < 0x10000) {
		if (c >= 0xd800 && c < 0xe000)
			c = 0xfffd;
		out[0] = (char)(0xe0 | c >> 12);
		out[1] = (char)(0x80 | (c >> 6 & 0x3f));
		out[2] = (char)(0x80 | (c & 0x3f));
		return 3;
	}
	if (c > 0x10ffff)
		c = 0xfffd;
	out[0] = (char)(0xf0 | c >> 18);
	out[1] = (char)(0x80 | (c >> 12 & 0x3f));
	out[2] = (char)(0x80 | (c >> 6 & 0x3f));
	out[3] = (char)(0x80 | (c & 0x3f));
	return 4;
}

/* What one cell shows, as resolved from its style. */
typedef struct {
	int width;            /* 1 or 2; 0 for the tail of a wide cell */
	char text[CELL_TEXT + 1];
	int len;
	uint32_t first;       /* the first code point, or ' ' */
	int ncp;
	int bold, italic, deco;
	uint32_t fg, bg, line;
} Look;

static uint32_t
stylecolor(GhosttyStyleColor c, uint32_t fallback)
{
	if (c.tag == GHOSTTY_STYLE_COLOR_RGB)
		return rgb(c.value.rgb);
	if (c.tag == GHOSTTY_STYLE_COLOR_PALETTE)
		return rgb(s.colors.palette[c.value.palette]);
	return fallback;
}

/* Reads the cell that the cells iterator is at. */
static void
lookof(Look *k)
{
	GhosttyCell raw = 0;
	GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
	GhosttyStyle style;
	GhosttyColorRgb c;
	uint32_t cps[16], fg, bg, t;
	GhosttyCodepointBuffer graphemes = { cps, 16, 0 };
	uint32_t i, n;

	memset(k, 0, sizeof(*k));
	ghostty_render_state_row_cells_get(s.cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &raw);
	ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
	k->width = wide == GHOSTTY_CELL_WIDE_WIDE ? 2 : wide == GHOSTTY_CELL_WIDE_SPACER_TAIL ? 0 : 1;
	if (ghostty_render_state_row_cells_get(s.cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF,
	                                       &graphemes) != GHOSTTY_SUCCESS && graphemes.len <= 16)
		graphemes.len = 0;
	n = graphemes.len < 16 ? (uint32_t)graphemes.len : 16;
	for (i = 0; i < n; i++) {
		/* What no font draws as itself is a space. */
		if (cps[i] < 0x20 || (cps[i] >= 0x7f && cps[i] < 0xa0))
			cps[i] = i == 0 ? ' ' : 0x200b;
		k->len += utf8(cps[i], k->text + k->len);
	}
	k->ncp = (int)n;
	k->first = n ? cps[0] : ' ';
	if (!n) {
		k->text[0] = ' ';
		k->len = 1;
	}

	memset(&style, 0, sizeof(style));
	ghostty_render_state_row_cells_get(s.cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE, &style);
	fg = rgb(s.colors.foreground);
	bg = rgb(s.colors.background);
	if (ghostty_render_state_row_cells_get(s.cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_FG_COLOR,
	                                       &c) == GHOSTTY_SUCCESS)
		fg = rgb(c);
	if (ghostty_render_state_row_cells_get(s.cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_BG_COLOR,
	                                       &c) == GHOSTTY_SUCCESS)
		bg = rgb(c);
	if (style.flags & GHOSTTY_STYLE_FLAG_INVERSE) {
		t = fg;
		fg = bg;
		bg = t;
	}
	if (style.flags & GHOSTTY_STYLE_FLAG_FAINT)
		fg = blend(fg, bg);
	if (style.flags & GHOSTTY_STYLE_FLAG_INVISIBLE) {
		memset(k->text, ' ', (size_t)(k->width ? k->width : 1));
		k->len = k->width ? k->width : 1;
		k->first = ' ';
		k->ncp = 1;
	}
	k->fg = fg;
	k->bg = bg;
	k->bold = (style.flags & GHOSTTY_STYLE_FLAG_BOLD) != 0;
	k->italic = (style.flags & GHOSTTY_STYLE_FLAG_ITALIC) != 0;
	if (GHOSTTY_STYLE_UNDERLINE(style) != 0)
		k->deco |= DECO_UNDER;
	if (style.flags & GHOSTTY_STYLE_FLAG_STRIKETHROUGH)
		k->deco |= DECO_STRUCK;
	if (style.flags & GHOSTTY_STYLE_FLAG_OVERLINE)
		k->deco |= DECO_OVER;
	k->line = stylecolor(style.underline_color, fg);
}

/* A selected cell's colors: the theme's, or the cell's swapped. */
static void
selected(Look *k)
{
	uint32_t fg = k->fg;

	k->fg = s.selection_fg_set ? s.selection_fg : k->bg;
	k->bg = s.selection_bg_set ? s.selection_bg : fg;
}

/* Collects the items of the row the iterator is at into fresh. The cell
 * at column cx is copied to *under, for the cursor, if under is given. */
static void
collect(int cx, Look *under)
{
	GhosttyRenderStateRowSelection sel;
	Look k;
	int x, space, alone, hasbg, join, deco, from = -1, to = -1;

	nfresh = 0;
	freshlen = 0;
	cur.open = 0;
	if (ghostty_render_state_row_get(s.rows, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &s.cells) != GHOSTTY_SUCCESS)
		return;
	memset(&sel, 0, sizeof(sel));
	sel.size = sizeof(sel);
	if (ghostty_render_state_row_get(s.rows, GHOSTTY_RENDER_STATE_ROW_DATA_SELECTION, &sel) == GHOSTTY_SUCCESS) {
		from = sel.start_x;
		to = sel.end_x;
	}
	for (x = 0; x < s.g.cols && ghostty_render_state_row_cells_next(s.cells); x++) {
		lookof(&k);
		if (x == cx && under)
			*under = k;
		if (x >= from && x <= to)
			selected(&k);
		if (k.width == 0)
			continue;
		if (x + k.width > s.g.cols)
			k.width = 1;
		space = k.ncp <= 1 && k.first == ' ';
		alone = !(k.ncp <= 1 && (s.fixed ? joins(k.first, k.width == 2) : (k.first < 0x7f && k.width == 1)));
		hasbg = k.bg != s.rootbg;
		deco = k.deco;
		/* A space shows nothing of the text's color and font. */
		join = cur.open && !alone && !cur.alone && cur.cells < MAX_RUN &&
		       cur.hasbg == hasbg && (!hasbg || cur.bg == k.bg) &&
		       cur.deco == deco && (!deco || (cur.fg == k.fg && cur.line == k.line)) &&
		       (space || cur.blank || (cur.fg == k.fg && cur.bold == k.bold && cur.italic == k.italic));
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
			cur.bg = k.bg;
			cur.fg = k.fg;
			cur.line = k.line;
			cur.bold = k.bold;
			cur.italic = k.italic;
		}
		if (!space && cur.blank) {
			cur.blank = 0;
			cur.fg = k.fg;
			cur.line = k.line;
			cur.bold = k.bold;
			cur.italic = k.italic;
		}
		memcpy(cur.text + cur.len, k.text, (size_t)k.len);
		cur.len += k.len;
		cur.cells += k.width;
		if (alone)
			flushrun();
	}
	flushrun();
}

/*
 * Sends what differs between an item and the layer the row has in its
 * place, or the whole item if it has none, and keeps the item.
 */
static void
senditem(Row *r, int i, const Item *new)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	viewwire_v1_LayerProperties *props = &set.properties;
	Item *old = &r->items[i];
	int created = i >= r->nitems;

	if (created) {
		memset(old, 0, sizeof(*old));
		old->id = newlayer();
		old->text = malloc(1);
		if (!old->text)
			die("out of memory\n");
		old->text[0] = '\0';
	}
	set.id = old->id;
	set.has_properties = true;

	if (created || old->col != new->col || old->cells != new->cells || old->y != new->y ||
	    old->h != new->h) {
		props->has_frame = true;
		props->frame = rect(new->col * s.g.cw, new->y, new->cells * s.g.cw, new->h);
	}
	if (old->len != new->len || memcmp(old->text, new->text, (size_t)new->len) ||
	    (new->len && (old->bold != new->bold || old->italic != new->italic ||
	                  old->center != new->center)))
		settext(props, new->text, new->bold, new->italic, new->center);
	/* A layer is made with black text and no background. */
	if (new->len && (created ? new->fg != 0 : old->fg != new->fg)) {
		props->has_text_color = true;
		props->text_color = color(new->fg);
	}
	if (created ? new->hasbg : (old->hasbg != new->hasbg || (new->hasbg && old->bg != new->bg))) {
		/* All zeros is transparent. */
		props->has_background_color = true;
		if (new->hasbg)
			props->background_color = color(new->bg);
	}
	if (props->has_frame || props->has_text || props->has_text_color || props->has_background_color)
		vw_set_layer(&conn, &set);

	old->kind = new->kind;
	old->col = new->col;
	old->cells = new->cells;
	old->y = new->y;
	old->h = new->h;
	old->bold = new->bold;
	old->italic = new->italic;
	old->center = new->center;
	old->hasbg = new->hasbg;
	old->bg = new->bg;
	/* The color of a text that is not there was not sent. */
	if (new->len || created)
		old->fg = new->len ? new->fg : 0;
	if (old->len != new->len || memcmp(old->text, new->text, (size_t)new->len)) {
		char *text = realloc(old->text, (size_t)new->len + 1);
		if (!text)
			die("out of memory\n");
		old->text = text;
		memcpy(old->text, new->text, (size_t)new->len + 1);
		old->len = new->len;
	}
}

/* Gives a row the items collected in fresh. */
static void
fillrow(Row *r)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	uint32_t *ids;
	int i, created = 0, grown;
	Item *items;

	if (s.nlayers + nfresh - r->nitems + 1 > LAYER_BUDGET)
		nfresh = nfresh < r->nitems ? nfresh : r->nitems;
	if (nfresh > r->cap) {
		items = realloc(r->items, (size_t)nfresh * sizeof(Item));
		if (!items)
			die("out of memory\n");
		r->items = items;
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
		ids = malloc((size_t)(r->nitems > 0 ? r->nitems : 1) * sizeof(*ids));
		if (!ids)
			die("out of memory\n");
		for (i = 0; i < r->nitems; i++)
			ids[i] = r->items[i].id;
		set.id = r->id;
		set.has_children = true;
		set.children.ids = ids;
		set.children.ids_count = (pb_size_t)r->nitems;
		vw_set_layer(&conn, &set);
		free(ids);
	}
}

/* A row for a row of the terminal that no layer shows yet: an unused
 * one, one that is not on screen, or the one at y. */
static Row *
freerow(int y)
{
	Row *r = NULL;
	int i;

	(void)y;
	/* A row that left the screen before this frame; then one that
	 * left in it, as when the screen scrolls: its layer is kept, and
	 * listed in the content already, and is given the new row's text. */
	for (i = 0; i < s.npool && !r; i++) {
		if (!s.pool[i].seen && s.pool[i].y < 0 && s.pool[i].id)
			r = &s.pool[i];
	}
	for (i = 0; i < s.npool && !r; i++) {
		if (!s.pool[i].seen && s.pool[i].id)
			r = &s.pool[i];
	}
	if (r)
		return r;
	for (i = 0; i < s.npool; i++) {
		if (!s.pool[i].id && !s.pool[i].seen)
			return &s.pool[i];
	}
	if (s.npool < s.cappool) {
		r = &s.pool[s.npool++];
		memset(r, 0, sizeof(*r));
		r->y = -1;
	}
	return r;
}

/*
 * Puts each row where it is on screen, as vw.c of st does: a row's frame
 * is in the content, which is moved up by `scrolled` rows. When most
 * rows have moved by the same number of rows, as when the screen
 * scrolls, the content is moved by that and they stay where they are in
 * it: one frame for the screen, and one for each row that came in.
 */
static void
placerows(void)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	uint32_t *ids;
	Row *r;
	int i, k, n, best = s.scrolled, bestn = 0, stay = 0, relist = 0;

	for (i = 0; i < s.g.rows; i++) {
		r = s.shown[i];
		if (!r || !r->placed)
			continue;
		if (r->senty - r->y == s.scrolled) {
			stay++;
			continue;
		}
		for (k = 0, n = 0; k < s.g.rows; k++) {
			if (s.shown[k] && s.shown[k]->placed &&
			    s.shown[k]->senty - s.shown[k]->y == r->senty - r->y)
				n++;
		}
		if (n > bestn) {
			bestn = n;
			best = r->senty - r->y;
		}
	}
	if (bestn <= stay)
		best = s.scrolled;
	if (fabsf((float)best * s.g.ch) > MAX_SCROLL_PX)
		best = 0;
	if (best != s.scrolled) {
		s.scrolled = best;
		set.id = s.contentid;
		set.has_properties = true;
		set.properties.has_frame = true;
		set.properties.frame = rect(BORDER, BORDER - s.scrolled * s.g.ch,
		                            s.g.cols * s.g.cw, s.g.rows * s.g.ch);
		vw_set_layer(&conn, &set);
	}

	for (i = 0; i < s.g.rows; i++) {
		r = s.shown[i];
		if (!r || (r->placed && r->senty == r->y + s.scrolled))
			continue;
		r->senty = r->y + s.scrolled;
		r->placed = 1;
		memset(&set, 0, sizeof(set));
		set.id = r->id;
		set.has_properties = true;
		set.properties.has_frame = true;
		set.properties.frame = rect(0, r->senty * s.g.ch, s.g.cols * s.g.cw, s.g.ch);
		vw_set_layer(&conn, &set);
	}

	/* The rows on screen are the content's children, in any order: a
	 * row that left it stays a layer, to come back as it was. */
	for (i = 0; i < s.npool; i++) {
		if ((s.pool[i].y >= 0) != s.pool[i].listed)
			relist = 1;
	}
	if (!relist)
		return;
	ids = malloc((size_t)(s.npool > 0 ? s.npool : 1) * sizeof(*ids));
	if (!ids)
		die("out of memory\n");
	for (i = 0, n = 0; i < s.npool; i++) {
		s.pool[i].listed = s.pool[i].y >= 0;
		if (s.pool[i].listed)
			ids[n++] = s.pool[i].id;
	}
	memset(&set, 0, sizeof(set));
	set.id = s.contentid;
	set.has_children = true;
	set.children.ids = ids;
	set.children.ids_count = (pb_size_t)n;
	vw_set_layer(&conn, &set);
	free(ids);
}

/* Where the cursor is and how it looks, from the render state and the
 * cell under it. */
static void
cursorof(const GhosttyRenderStateCursor *rc, const Look *under)
{
	Cursor *c = &s.cursor;
	uint32_t color;
	int x;

	memset(c, 0, sizeof(*c));
	if (!rc->visible || !rc->viewport_has_value || rc->viewport_y >= s.g.rows)
		return;
	x = rc->viewport_x;
	if (rc->wide_tail && x > 0)
		x--;
	if (x >= s.g.cols)
		x = s.g.cols - 1;
	c->visible = 1;
	c->blinking = rc->blinking;
	color = s.colors.cursor_has_value ? rgb(s.colors.cursor) : rgb(s.colors.foreground);
	c->bg = color;
	c->x = BORDER + x * s.g.cw;
	c->y = BORDER + rc->viewport_y * s.g.ch;
	c->w = s.g.cw;
	c->h = s.g.ch;
	switch (rc->visual_style) {
	case GHOSTTY_CURSOR_STYLE_BAR:
		c->w = s.g.cw >= 12 ? 2 : 1;
		break;
	case GHOSTTY_CURSOR_STYLE_UNDERLINE:
		c->h = s.g.ch >= 24 ? 2 : 1;
		c->y += s.g.ch - c->h;
		break;
	default:
		/* A block, and a hollow block, which the protocol has no
		 * border for: the character under it in the background's
		 * color. */
		if (under && under->width == 2)
			c->w = 2 * s.g.cw;
		if (under && under->ncp && under->first != ' ' && under->len <= CELL_TEXT) {
			memcpy(c->text, under->text, (size_t)under->len);
			c->text[under->len] = '\0';
			c->bold = under->bold;
			c->italic = under->italic;
		}
		c->fg = s.cursor_text_set ? s.cursor_text : rgb(s.colors.background);
		break;
	}
}

/* The cursor shows for BLINK_MS and then does not, again and again,
 * from now: an animation the display plays, which costs nothing more on
 * the wire. */
static void
blink(int on)
{
	viewwire_v1_Operation op = viewwire_v1_Operation_init_zero;
	viewwire_v1_Animate *a = &op.kind.animate;
	viewwire_v1_Keyframe frames[2];

	if (!on) {
		viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
		set.id = s.cursorid;
		set.has_properties = true;
		set.properties.has_opacity = true;
		set.properties.opacity = 1;
		vw_set_layer(&conn, &set);
		return;
	}
	memset(frames, 0, sizeof(frames));
	op.which_kind = viewwire_v1_Operation_animate_tag;
	a->layer_id = s.cursorid;
	a->has_from = true;
	a->from.has_opacity = true;
	a->from.opacity = 1;
	a->has_to = true;
	a->to.has_opacity = true;
	a->to.opacity = 0;
	a->duration_ms = 2 * BLINK_MS;
	a->repeat_forever = true;
	frames[0].offset = 0.5f;
	frames[0].has_values = true;
	frames[0].values.has_opacity = true;
	frames[0].values.opacity = 1;
	frames[1].offset = 0.501f;
	frames[1].has_values = true;
	frames[1].values.has_opacity = true;
	frames[1].values.opacity = 0;
	a->keyframes = frames;
	a->keyframes_count = 2;
	vw_operation(&conn, &op);
}

/* Sends what differs between the cursor and its layer. */
static void
sendcursor(void)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	viewwire_v1_LayerProperties *props = &set.properties;
	Cursor *c = &s.cursor, *sent = &s.sentcursor;
	int moved = 0;

	set.id = s.cursorid;
	set.has_properties = true;
	if (c->visible != sent->visible) {
		props->has_opacity = true;
		props->opacity = c->visible;
	}
	if (c->visible) {
		if (c->x != sent->x || c->y != sent->y || c->w != sent->w || c->h != sent->h) {
			props->has_frame = true;
			props->frame = rect(c->x, c->y, c->w, c->h);
			moved = 1;
		}
		if (strcmp(c->text, sent->text) ||
		    (c->text[0] && (c->bold != sent->bold || c->italic != sent->italic)))
			settext(props, c->text, c->bold, c->italic, 1);
		if (c->fg != sent->fg) {
			props->has_text_color = true;
			props->text_color = color(c->fg);
		}
		if (c->bg != sent->bg) {
			props->has_background_color = true;
			props->background_color = color(c->bg);
		}
	}
	if (props->has_opacity || props->has_frame || props->has_text || props->has_text_color ||
	    props->has_background_color)
		vw_set_layer(&conn, &set);
	/* A cursor that moves shows at once, as Ghostty's does while one
	 * types; one that appears starts its blinking, and one that stops
	 * blinking shows. */
	if (c->visible) {
		if (c->blinking && (moved || props->has_opacity || !sent->blinking))
			blink(1);
		else if (!c->blinking && sent->blinking)
			blink(0);
		*sent = *c;
	} else {
		/* A hidden cursor keeps the rest of what it had. */
		sent->visible = 0;
		sent->blinking = 0;
	}
}

void
screen_setup(GhosttyTerminal terminal, uint32_t overlay)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	uint32_t children[3];

	(void)terminal;
	if (ghostty_render_state_new(NULL, &s.state) != GHOSTTY_SUCCESS ||
	    ghostty_render_state_row_iterator_new(NULL, &s.rows) != GHOSTTY_SUCCESS ||
	    ghostty_render_state_row_cells_new(NULL, &s.cells) != GHOSTTY_SUCCESS)
		die("cannot make a render state\n");
	s.colors.size = sizeof(s.colors);

	s.rootid = newlayer();
	s.contentid = newlayer();
	s.cursorid = newlayer();

	set.id = s.contentid;
	vw_set_layer(&conn, &set);

	/* Hidden, with black text, as a layer is made, and a background
	 * that no color is equal to, so that the first is sent. */
	memset(&s.sentcursor, 0, sizeof(s.sentcursor));
	s.sentcursor.bg = UINT32_MAX;
	set.id = s.cursorid;
	set.has_properties = true;
	set.properties.has_opacity = true;
	set.properties.opacity = 0;
	vw_set_layer(&conn, &set);

	memset(&set, 0, sizeof(set));
	s.sentrootbg = s.rootbg = THEME_DEFAULT_BACKGROUND;
	children[0] = s.contentid;
	children[1] = s.cursorid;
	children[2] = overlay;
	set.id = s.rootid;
	set.has_properties = true;
	set.properties.has_background_color = true;
	set.properties.background_color = color(s.rootbg);
	set.has_children = true;
	set.children.ids = children;
	set.children.ids_count = overlay ? 3 : 2;
	vw_set_layer(&conn, &set);
	/* The wheel and the secondary button are the terminal's: a
	 * program may ask for them, and the wheel scrolls the scrollback. */
	memset(&set, 0, sizeof(set));
	set.id = s.rootid;
	set.has_properties = true;
	set.properties.has_wheel_events = true;
	set.properties.wheel_events = true;
	set.properties.has_suppress_context_menu = true;
	set.properties.suppress_context_menu = true;
	vw_set_layer(&conn, &set);
	vw_set_root(&conn, s.rootid);
	vw_set_keyboard_focus(&conn, s.rootid);
}

void
screen_resize(float width, float height, Grid g, int fixed, int boxes)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	Row **shown;
	Row *pool;

	s.w = width;
	s.h = height;
	set.id = s.rootid;
	set.has_properties = true;
	set.properties.has_frame = true;
	set.properties.frame = rect(0, 0, width, height);
	vw_set_layer(&conn, &set);

	if (g.cols == s.g.cols && g.rows == s.g.rows && g.cw == s.g.cw && g.ch == s.g.ch &&
	    g.size == s.g.size && fixed == s.fixed && boxes == s.boxes)
		return;

	/* Every row is laid out anew. */
	if (s.shown)
		dropgrid();
	s.g = g;
	s.fixed = fixed;
	s.boxes = boxes;
	s.cappool = 2 * g.rows;
	pool = realloc(s.pool, (size_t)s.cappool * sizeof(Row));
	shown = realloc(s.shown, (size_t)g.rows * sizeof(Row *));
	/* A row of nothing but underlined, struck, and overlined cells. */
	capfresh = 4 * g.cols;
	fresh = realloc(fresh, (size_t)capfresh * sizeof(Item));
	freshcap = (size_t)g.cols * (CELL_TEXT + 4) + 1;
	freshtext = realloc(freshtext, freshcap);
	if (!pool || !shown || !fresh || !freshtext)
		die("out of memory\n");
	s.pool = pool;
	s.shown = shown;
	memset(s.shown, 0, (size_t)g.rows * sizeof(Row *));

	set.id = s.contentid;
	set.properties.frame = rect(BORDER, BORDER, g.cols * g.cw, g.rows * g.ch);
	vw_set_layer(&conn, &set);
	/* The cursor's frame and text depend on the cell. */
	s.sentcursor.x = -1;
	s.sentcursor.text[0] = '\0';
	s.redraw = 1;
}

void
screen_draw(GhosttyTerminal terminal, int update)
{
	viewwire_v1_SetLayer set = viewwire_v1_SetLayer_init_zero;
	GhosttyRenderStateDirty dirty = GHOSTTY_RENDER_STATE_DIRTY_FULL;
	GhosttyRenderStateCursor rc;
	GhosttyRenderStateRowId keys[MAX_ROWS];
	char isdirty[MAX_ROWS];
	Row *at[MAX_ROWS];
	Look under;
	int y, i, n, rows = s.g.rows, got = 0;
	Row *r;
	bool d;

	if (update && ghostty_render_state_update(s.state, terminal) != GHOSTTY_SUCCESS)
		die("cannot update the render state\n");
	ghostty_render_state_get(s.state, GHOSTTY_RENDER_STATE_DATA_DIRTY, &dirty);
	s.colors.size = sizeof(s.colors);
	ghostty_render_state_get(s.state, GHOSTTY_RENDER_STATE_DATA_COLORS, &s.colors);
	s.rootbg = rgb(s.colors.background);
	memset(&rc, 0, sizeof(rc));
	rc.size = sizeof(rc);
	ghostty_render_state_get(s.state, GHOSTTY_RENDER_STATE_DATA_CURSOR, &rc);

	/* Too many layers: the rows that are not shown go first. */
	if (s.nlayers > LAYER_BUDGET) {
		for (i = 0; i < s.npool; i++) {
			if (s.pool[i].y < 0 && s.pool[i].id)
				rowclear(&s.pool[i]);
		}
	}

	/* Which row of the terminal is at each row of the screen, and
	 * which of them libghostty-vt says changed. */
	if (ghostty_render_state_get(s.state, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &s.rows) != GHOSTTY_SUCCESS)
		return;
	for (n = 0; n < rows && ghostty_render_state_row_iterator_next(s.rows); n++) {
		memset(&keys[n], 0, sizeof(keys[n]));
		ghostty_render_state_row_get(s.rows, GHOSTTY_RENDER_STATE_ROW_DATA_ID, &keys[n]);
		d = true;
		ghostty_render_state_row_get(s.rows, GHOSTTY_RENDER_STATE_ROW_DATA_DIRTY, &d);
		isdirty[n] = d || dirty == GHOSTTY_RENDER_STATE_DIRTY_FULL || s.redraw;
	}
	for (i = 0; i < s.npool; i++)
		s.pool[i].seen = 0;
	for (y = 0; y < n; y++) {
		at[y] = NULL;
		for (i = 0; i < s.npool; i++) {
			if (s.pool[i].id && !s.pool[i].seen && samekey(s.pool[i].key, keys[y])) {
				at[y] = &s.pool[i];
				at[y]->seen = 1;
				break;
			}
		}
	}
	for (y = 0; y < n; y++) {
		if (at[y])
			continue;
		at[y] = freerow(y);
		if (!at[y])
			continue;
		at[y]->seen = 1;
		at[y]->key = keys[y];
		isdirty[y] = 1;
	}
	for (i = 0; i < s.npool; i++) {
		if (!s.pool[i].seen)
			s.pool[i].y = -1;
	}
	for (y = 0; y < rows; y++)
		s.shown[y] = y < n ? at[y] : NULL;
	for (y = 0; y < n; y++) {
		if (at[y])
			at[y]->y = y;
	}

	/* What changed is drawn, and the cell under the cursor read. */
	ghostty_render_state_get(s.state, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &s.rows);
	memset(&under, 0, sizeof(under));
	for (y = 0; y < n && ghostty_render_state_row_iterator_next(s.rows); y++) {
		int cursorrow = rc.viewport_has_value && rc.viewport_y == y;
		r = at[y];
		if (!r || (!isdirty[y] && r->id && !cursorrow))
			continue;
		collect(cursorrow ? (rc.wide_tail && rc.viewport_x > 0 ? rc.viewport_x - 1 : rc.viewport_x) : -1,
		        cursorrow ? &under : NULL);
		if (cursorrow)
			got = 1;
		if (isdirty[y] || !r->id)
			fillrow(r);
	}
	s.redraw = 0;

	placerows();
	cursorof(&rc, got ? &under : NULL);
	sendcursor();
	if (s.rootbg != s.sentrootbg) {
		s.sentrootbg = s.rootbg;
		set.id = s.rootid;
		set.has_properties = true;
		set.properties.has_background_color = true;
		set.properties.background_color = color(s.rootbg);
		vw_set_layer(&conn, &set);
	}
	ghostty_render_state_clean(s.state);
}
