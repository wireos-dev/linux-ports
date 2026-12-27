/*
 * The ViewWire front end of libghostty-vt: what its three parts share.
 *
 *   main.c     the process: the environment, the shell on a PTY, the
 *              loop, the terminal's effects, and the display's events
 *   screen.c   the terminal's render state as layers of a scene graph
 *   keys.c     the display's key events as the bytes the shell reads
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

/* The connection to the display: standard input. */
extern vw_conn conn;

/* Stops the program with a message, as st's die() does. */
void die(const char *fmt, ...);

/* Bytes for the shell, queued and written when the PTY takes them. */
void pty_send(const void *data, size_t len);

/* --- screen.c --- */

/* The em size of the terminal's font, in logical pixels. */
#define FONT_SIZE 15.0f
/* The space around the grid, in logical pixels, as Ghostty's padding. */
#define BORDER 2.0f
/* The grid the display's viewport may give, at most. */
#define MAX_COLS 300
#define MAX_ROWS 120

typedef struct {
	int cols, rows;
	float cw, ch;            /* a cell, in logical pixels */
} Grid;

/*
 * The grid for a viewport, with the cell that the display's monospace
 * font gives, or 0.6 by 1.2 em when it gave no metrics. The cell is
 * rounded to whole pixels of the screen. Whether cell_width places text
 * on the grid is what fixed says.
 */
Grid grid_for(float width, float height, const viewwire_v1_Capabilities *caps);

/* Makes the layers that are there from the start, and asks for keys. */
void screen_setup(GhosttyTerminal terminal);
/* Sets the viewport and the grid; every row is drawn anew if it changed. */
void screen_resize(float width, float height, Grid grid, int fixed_pitch);
/* Sends what changed in the terminal since the last call. */
void screen_draw(GhosttyTerminal terminal, int update);
/* The palette of the theme, for the terminal's defaults. */
void theme_apply(GhosttyTerminal terminal);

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
