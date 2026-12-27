/*
 * The ViewWire front end of libghostty-vt: what its three parts share.
 *
 *   main.c     the process: the environment, the shell on a PTY, the
 *              loop, the terminal's effects, and the display's events
 *   screen.c   the terminal's render state as layers of a scene graph
 *   keys.c     the display's key events as the bytes the shell reads
 *   settings.c the font size and the theme, and the app's menu, which
 *              sets them over WireOS's system channel
 *
 * libghostty-vt is the terminal: it parses what the shell writes and
 * keeps the screen, the scrollback, the styles, and the modes. It draws
 * nothing and has no PTY: both are here.
 */
#ifndef GHOSTTY_VW_H
#define GHOSTTY_VW_H

#include <stddef.h>
#include <stdint.h>

#include <ghostty/vt.h>

#include "viewwire.h"
#include "wireos.h"

/* The connection to the display: standard input. */
extern vw_conn conn;

/* Stops the program with a message, as st's die() does. */
void die(const char *fmt, ...);

/* Bytes for the shell, queued and written when the PTY takes them. */
void pty_send(const void *data, size_t len);

/* --- screen.c --- */

/* The space around the grid, in logical pixels, as Ghostty's padding. */
#define BORDER 2.0f
/* The grid the display's viewport may give, at most. */
#define MAX_COLS 300
#define MAX_ROWS 120

typedef struct {
	int cols, rows;
	float cw, ch;            /* a cell, in logical pixels */
	float size;              /* the em size of the font, in logical pixels */
} Grid;

/*
 * The grid for a viewport and a font of size logical pixels, with the
 * cell that the display's monospace font gives, or 0.6 by 1.2 em when
 * it gave no metrics. The cell is rounded to whole pixels of the
 * screen. Whether cell_width places text on the grid is what fixed
 * says.
 */
Grid grid_for(float width, float height, float size, const viewwire_v1_Capabilities *caps);

/* Makes the layers that are there from the start, and asks for keys. */
void screen_setup(GhosttyTerminal terminal);
/* Sets the viewport and the grid; every row is drawn anew if it changed. */
void screen_resize(float width, float height, Grid grid, int fixed_pitch);
/* Sends what changed in the terminal since the last call. */
void screen_draw(GhosttyTerminal terminal, int update);
/* Draws every row anew at the next screen_draw: the colors changed. */
void screen_recolor(void);

/* --- settings.c --- */

/* The font size, in logical pixels: what it is at first, and its
 * bounds. Ghostty's own default is 13 points; a point is a logical
 * pixel here, and 15 suits a screen that is read from further away. */
#define FONT_DEFAULT 15.0f
#define FONT_MIN 8.0f
#define FONT_MAX 32.0f

typedef struct {
	const char *id, *name;
	uint32_t background, foreground, cursor;
	/* The 16 colors of the ANSI palette, or NULL for libghostty-vt's
	 * own; the 240 after them are always its own. */
	const uint32_t *ansi;
} Theme;

/* The themes, the first Ghostty's default. */
extern const Theme themes[];
extern const int nthemes;

typedef struct {
	float font_size;
	int theme;
} Settings;

/* What changed when a setting is picked. */
enum { CHANGED_NOTHING = 0, CHANGED_FONT = 1, CHANGED_THEME = 2 };

/* The settings at first. */
Settings settings_default(void);
/* Picks the menu item id, returning what changed. */
int settings_pick(Settings *settings, const char *id);
/*
 * Takes Ghostty's shortcuts for the font size, Ctrl with =, +, -, or 0:
 * returns 1 if the key is one, whether it is pressed or let go, and the
 * shell is not to be sent it; *changed says what changed.
 */
int settings_shortcut(Settings *settings, const viewwire_v1_KeyEvent *event, int *changed);
/* Sends the menu of the settings as they are. */
int settings_menu(ws_channel *ch, const Settings *settings);
/* Sets the terminal's default colors to those of a theme. */
void theme_apply(GhosttyTerminal terminal, const Theme *theme);

/* --- keys.c --- */

/*
 * Encodes a key event of the display for the terminal in its current
 * modes. Returns the number of bytes written to buf, at most cap, or 0
 * for a key that sends nothing.
 */
size_t key_encode(GhosttyTerminal terminal, const viewwire_v1_KeyEvent *event, uint8_t *buf,
                  size_t cap);
/* The physical key of a W3C code, or of a W3C key when the code is empty. */
GhosttyKey key_of(const char *code, const char *key);
/* The character a key enters without modifiers on a US layout, or 0. */
uint32_t key_unshifted(GhosttyKey key);

#endif
