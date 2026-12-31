/*
 * The ViewWire front end of libghostty-vt: what its three parts share.
 *
 *   main.c     the process: the environment, the shell on a PTY, the
 *              loop, the terminal's effects, and the display's events
 *   screen.c   the terminal's render state as layers of a scene graph
 *   keys.c     the display's key events as the bytes the shell reads
 *   settings.c the font size and the theme, and the app's menu, which
 *              sets the font size over WireOS's system channel
 *   theme.c    Ghostty's theme files
 *   mouse.c    the display's pointer and wheel: mouse reports, the
 *              selection, and scrolling through the scrollback
 *   keybar.c   the row of Esc, Ctrl, the arrows, and other keys above
 *              a soft keyboard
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

/* Makes the layers that are there from the start, and asks for keys;
 * overlay, if not 0, is a layer drawn over the rows and the cursor. */
void screen_setup(GhosttyTerminal terminal, uint32_t overlay);
/* Sets the viewport and the grid; every row is drawn anew if it changed.
 * With box_drawing, the display draws box drawing and Braille to the
 * edges of a cell as tall as a row, and text is given that height. */
void screen_resize(float width, float height, Grid grid, int fixed_pitch, int box_drawing);
/* Sends what changed in the terminal since the last call. */
void screen_draw(GhosttyTerminal terminal, int update);
/* Draws every row anew at the next screen_draw: the colors changed. */
void screen_recolor(void);

/* --- theme.c --- */

/* Where the image has Ghostty's theme files. */
#define THEME_DIR "/usr/share/ghostty/themes"
/* How many themes are listed, at most; the archive has some 1,250. */
#define THEME_MAX 4096
/* The longest name of a theme, in bytes, so that "Previous Letter: "
 * and the name fit in a label of 64 characters. */
#define THEME_NAME_MAX 46
/* The largest theme file read, and its longest line; a theme file has
 * some 600 bytes, in lines of under 40. */
#define THEME_FILE_MAX 16384
#define THEME_LINE_MAX 256

/* Ghostty's default colors, those of a theme that sets none. */
#define THEME_DEFAULT_BACKGROUND 0x282c34u
#define THEME_DEFAULT_FOREGROUND 0xffffffu

/* The colors a theme file sets; has and palette_set say which. */
enum {
	THEME_BACKGROUND = 1, THEME_FOREGROUND = 2, THEME_CURSOR = 4, THEME_CURSOR_TEXT = 8,
	THEME_SELECTION_BACKGROUND = 16, THEME_SELECTION_FOREGROUND = 32
};
typedef struct {
	unsigned has;
	uint32_t background, foreground, cursor, cursor_text;
	uint32_t selection_background, selection_foreground;
	uint32_t palette[256];
	uint8_t palette_set[256];
} ThemeColors;

/* Parses len bytes of a theme file, which need not end in a NUL, into
 * *colors. Returns the number of settings it took. */
int theme_parse(const char *text, size_t len, ThemeColors *colors);
/* Reads the theme name of dir: 0, or -1 if it cannot be read, with
 * *colors then empty. */
int theme_read(const char *dir, const char *name, ThemeColors *colors);
/* Whether a file's name can be a theme's, shown in a menu. */
int theme_name_ok(const char *name);

typedef struct {
	char (*names)[THEME_NAME_MAX + 1];
	int n;
} ThemeList;

/* Lists the themes of dir, A to Z whatever the case: 0, or -1 if there
 * is no such directory, with the list empty. */
int themes_list(const char *dir, ThemeList *list);
void themes_free(ThemeList *list);
/* The index of the theme name, or -1. */
int themes_find(const ThemeList *list, const char *name);

/* --- settings.c --- */

/* The font size, in logical pixels: what it is at first, and its
 * bounds. Ghostty's own default is 13 points; a point is a logical
 * pixel here, and 15 suits a screen that is read from further away. */
#define FONT_DEFAULT 15.0f
#define FONT_MIN 8.0f
#define FONT_MAX 32.0f

typedef struct {
	float font_size;
	/* 0 for Ghostty's default colors, which are no file, else 1 and
	 * the index of a theme file in the list. */
	int theme;
	ThemeColors colors;
} Settings;

/* What changed when a setting is picked. */
enum { CHANGED_NOTHING = 0, CHANGED_FONT = 1, CHANGED_THEME = 2 };

/* Lists the themes of dir, which the settings are chosen among. */
void settings_themes(const char *dir);
/* The settings at first. */
Settings settings_default(void);
/* Picks the menu item id, returning what changed. */
int settings_pick(Settings *settings, const char *id);
/*
 * Takes Ghostty's shortcuts for the font size, Ctrl with =, +, -, or 0,
 * for a terminal started without a system channel, which has no menu:
 * returns 1 if the key is one, whether it is pressed or let go, and the
 * shell is not to be sent it; *changed says what changed. With a system
 * channel, the menu's items have them, and the launcher service picks
 * the items with Ctrl, or Cmd on a Mac.
 */
int settings_shortcut(Settings *settings, const viewwire_v1_KeyEvent *event, int *changed);
/* Sends the menu of the settings as they are. */
int settings_menu(ws_channel *ch, const Settings *settings);

/*
 * WireOS's settings of the Terminal, fontSize and theme. The launcher
 * service writes them in the home as CONFIG_PATH, `name = value` lines
 * as Ghostty's configuration is, font-size and theme, which the
 * Terminal reads as it starts; a line longer than CONFIG_LINE_MAX, or a
 * file larger than CONFIG_FILE_MAX, is not read.
 */
#define CONFIG_PATH ".config/ghostty/config"
#define CONFIG_LINE_MAX 1100
#define CONFIG_FILE_MAX 4096
/* Takes the configuration of len bytes, which need not end in a NUL:
 * a font size within the bounds, and a theme the list has, or "" for
 * Ghostty's default. Returns what changed. */
int settings_config_parse(Settings *settings, const char *text, size_t len);
/* Reads the configuration at path: 0, or -1 if it is not a regular file
 * that can be read, which leaves the settings as they are. */
int settings_config(Settings *settings, const char *path);
/* Takes the event settings.changed, which may say that the user changed
 * fontSize or theme in the Settings app. Returns what changed. */
int settings_changed(Settings *settings, const ws_event *event);
/* Sets fontSize, theme, or both, as what says changed in the menu, with
 * settings.set. Returns 0, or -1 if a request could not be sent. */
int settings_publish(ws_channel *ch, const Settings *settings, int what);
/* Sets the terminal's default colors to those of a theme: what it does
 * not set is Ghostty's default, and libghostty-vt's palette. */
void theme_apply(GhosttyTerminal terminal, const ThemeColors *theme);

/* --- mouse.c --- */

void mouse_setup(void);
/* Takes how far a finger may move and still tap from the display's
 * capabilities, or NULL for none: the selection, and a drag of the row
 * of keys, start only past it. */
void mouse_capabilities(const viewwire_v1_Capabilities *caps);
/* That distance, in logical pixels: the display's, or input.h's
 * TAP_SLOP_FALLBACK. */
float mouse_slop(void);
/* Reports a pointer event to the program, if it asked for mouse
 * reports, or selects with it. Returns whether the screen changed. */
int mouse_pointer(GhosttyTerminal terminal, Grid grid, const viewwire_v1_PointerEvent *event);
/* Reports a wheel to the program, sends the cursor keys in the
 * alternate screen, or scrolls the viewport. Returns whether the
 * screen changed. */
int mouse_wheel(GhosttyTerminal terminal, Grid grid, const viewwire_v1_WheelEvent *event);
/* A key sent something to the shell: the selection goes, and the
 * viewport goes back to the bottom. Returns whether the screen changed. */
int mouse_typed(GhosttyTerminal terminal);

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

/* --- keybar.c --- */

/* The height of the row of keys: Apple's Human Interface Guidelines
 * ask for touch targets at least 44 points high. */
#define KEYBAR_HEIGHT 44.0f

/* The modifiers of the row. */
enum { KEYBAR_CTRL, KEYBAR_ALT, KEYBAR_SHIFT, KEYBAR_MODS };
/* What keybar_pointer returns for an event that is the terminal's. */
#define KEYBAR_NOT_MINE (-1)

/* Makes the row's layers, hidden; returns the layer to put over the
 * screen. */
uint32_t keybar_setup(void);
/* Shows the row at the bottom of a viewport of width and height while
 * shown says a soft keyboard is up, or hides it, which turns every
 * modifier off. Returns the height it takes from the grid. */
float keybar_place(float width, float height, int shown);
/* Sends what changed in the row since the last call. */
void keybar_draw(void);
/* Takes a pointer event on the row, at now in milliseconds: returns
 * KEYBAR_NOT_MINE for one that is the terminal's, else whether a key
 * was sent to the shell. */
int keybar_pointer(GhosttyTerminal terminal, const viewwire_v1_PointerEvent *e, double now);
/* Milliseconds until a held key repeats, or -1 if none is held. */
int keybar_timeout(double now);
/* Repeats a held key that is due; returns whether it sent anything. */
int keybar_tick(GhosttyTerminal terminal, double now);
/* Applies the modifiers that are on to a key event of the display's. */
void keybar_apply(viewwire_v1_KeyEvent *e);
/* Encodes key index of the row, with the modifiers that are on, and
 * its release: the number of bytes written, at most cap. */
size_t keybar_press(GhosttyTerminal terminal, int index, uint8_t *buf, size_t cap);
/* Taps a modifier, which turns it on or off; and whether it is on. */
void keybar_tap_modifier(int mod);
int keybar_modifier(int mod);
/* The index of the row's key labeled label, or -1. */
int keybar_find(const char *label);

#endif
