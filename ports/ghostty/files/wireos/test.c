/*
 * The tests of what the front end works out without a display or a
 * shell: the keys' names and sequences, and the grid. Run by "make
 * check"; the image tests of linux-ports test the rest.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ghostty-vw.h"

vw_conn conn;
static int failures;

void
die(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	exit(1);
}

void
pty_send(const void *data, size_t len)
{
	(void)data;
	(void)len;
}

#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
			failures++; \
		} \
	} while (0)

static GhosttyTerminal term;

/* The bytes a key sends, as a string, with the modifiers named in mods:
 * s for Shift, c for Control, a for Alt. */
static const char *
press(const char *code, const char *key, const char *text, const char *mods)
{
	static char out[64];
	viewwire_v1_KeyEvent e = viewwire_v1_KeyEvent_init_zero;
	size_t n;

	e.phase = viewwire_v1_KeyEvent_Phase_PHASE_DOWN;
	e.layer_id = 1;
	strcpy(e.code, code);
	strcpy(e.key, key);
	strcpy(e.text, text);
	e.shift = strchr(mods, 's') != NULL;
	e.control = strchr(mods, 'c') != NULL;
	e.alt = strchr(mods, 'a') != NULL;
	n = key_encode(term, &e, (uint8_t *)out, sizeof(out) - 1);
	out[n] = '\0';
	return out;
}

static void
test_keys_are_named_as_the_web_names_them(void)
{
	CHECK(key_of("KeyA", "q") == GHOSTTY_KEY_A);
	CHECK(key_of("Digit7", "&") == GHOSTTY_KEY_DIGIT_7);
	CHECK(key_of("Numpad5", "5") == GHOSTTY_KEY_NUMPAD_5);
	CHECK(key_of("F12", "F12") == GHOSTTY_KEY_F12);
	CHECK(key_of("F25", "") == GHOSTTY_KEY_F25);
	CHECK(key_of("F26", "") == GHOSTTY_KEY_UNIDENTIFIED);
	CHECK(key_of("F0", "") == GHOSTTY_KEY_UNIDENTIFIED);
	CHECK(key_of("ArrowUp", "ArrowUp") == GHOSTTY_KEY_ARROW_UP);
	CHECK(key_of("NumpadEnter", "Enter") == GHOSTTY_KEY_NUMPAD_ENTER);
	CHECK(key_of("KeyAA", "a") == GHOSTTY_KEY_UNIDENTIFIED);
	/* Without a code, by what the key means. */
	CHECK(key_of("", "a") == GHOSTTY_KEY_A);
	CHECK(key_of("", "Z") == GHOSTTY_KEY_Z);
	CHECK(key_of("", "!") == GHOSTTY_KEY_DIGIT_1);
	CHECK(key_of("", "?") == GHOSTTY_KEY_SLASH);
	CHECK(key_of("", "\\") == GHOSTTY_KEY_BACKSLASH);
	CHECK(key_of("", "|") == GHOSTTY_KEY_BACKSLASH);
	CHECK(key_of("", " ") == GHOSTTY_KEY_SPACE);
	CHECK(key_of("", "Enter") == GHOSTTY_KEY_ENTER);
	CHECK(key_of("", "F5") == GHOSTTY_KEY_F5);
	CHECK(key_of("", "é") == GHOSTTY_KEY_UNIDENTIFIED);
	CHECK(key_of("", "Unidentified") == GHOSTTY_KEY_UNIDENTIFIED);
	CHECK(key_unshifted(GHOSTTY_KEY_A) == 'a');
	CHECK(key_unshifted(GHOSTTY_KEY_DIGIT_1) == '1');
	CHECK(key_unshifted(GHOSTTY_KEY_SLASH) == '/');
	CHECK(key_unshifted(GHOSTTY_KEY_INTL_BACKSLASH) == 0);
	CHECK(key_unshifted(GHOSTTY_KEY_ENTER) == 0);
}

static void
test_keys_are_encoded_by_the_terminal_s_modes(void)
{
	const char *app_cursor = "\033[?1h";

	CHECK(!strcmp(press("KeyA", "a", "a", ""), "a"));
	CHECK(!strcmp(press("KeyA", "A", "A", "s"), "A"));
	CHECK(!strcmp(press("", "é", "é", ""), "é"));
	CHECK(!strcmp(press("KeyC", "c", "", "c"), "\003"));
	CHECK(!strcmp(press("", "c", "", "c"), "\003"));
	CHECK(!strcmp(press("KeyA", "a", "a", "a"), "\033a"));
	/* Ghostty's, not xterm's: these are told apart from Escape, Tab,
	 * Enter, and Control and A. */
	CHECK(!strcmp(press("BracketLeft", "[", "", "c"), "\033[91;5u"));
	CHECK(!strcmp(press("KeyI", "i", "", "c"), "\033[105;5u"));
	CHECK(!strcmp(press("KeyM", "m", "", "c"), "\033[109;5u"));
	CHECK(!strcmp(press("KeyA", "A", "", "cs"), "\033[97;6u"));
	CHECK(!strcmp(press("Enter", "Enter", "", ""), "\r"));
	CHECK(!strcmp(press("Tab", "Tab", "", ""), "\t"));
	CHECK(!strcmp(press("Tab", "Tab", "", "s"), "\033[Z"));
	CHECK(!strcmp(press("Backspace", "Backspace", "", ""), "\177"));
	CHECK(!strcmp(press("Escape", "Escape", "", ""), "\033"));
	CHECK(!strcmp(press("ArrowUp", "ArrowUp", "", ""), "\033[A"));
	CHECK(!strcmp(press("ArrowLeft", "ArrowLeft", "", "c"), "\033[1;5D"));
	CHECK(!strcmp(press("Delete", "Delete", "", ""), "\033[3~"));
	CHECK(!strcmp(press("F1", "F1", "", ""), "\033OP"));
	CHECK(!strcmp(press("ShiftLeft", "Shift", "", "s"), ""));
	CHECK(!strcmp(press("", "Dead", "", ""), ""));
	/* In application cursor mode, which a program sets. */
	ghostty_terminal_vt_write(term, (const uint8_t *)app_cursor, strlen(app_cursor));
	CHECK(!strcmp(press("ArrowUp", "ArrowUp", "", ""), "\033OA"));
}

static void
test_the_grid_follows_the_display_s_font(void)
{
	viewwire_v1_Capabilities caps = viewwire_v1_Capabilities_init_zero;
	Grid g;

	/* No metrics: 0.6 by 1.2 em, as st assumes. */
	g = grid_for(724, 436, NULL);
	CHECK(g.cw == 9 && g.ch == 18 && g.cols == 80 && g.rows == 24);
	/* The display's monospace font, at two pixels of the screen for
	 * each logical pixel: the cell is in half pixels. */
	caps.screen_pixels_per_logical_pixel = 2;
	caps.fonts_count = 1;
	strcpy(caps.fonts[0].family, "monospace");
	caps.fonts[0].zero_advance = 0.6021f;
	caps.fonts[0].ascent = 0.76f;
	caps.fonts[0].descent = 0.24f;
	caps.fonts[0].line_height = 1.1641f;
	g = grid_for(724, 436, &caps);
	CHECK(g.cw == 9.0f && g.ch == 17.5f);
	CHECK(g.cols == 80 && g.rows == 24);
	/* Bounded either way. */
	g = grid_for(1000000, 1000000, &caps);
	CHECK(g.cols == MAX_COLS && g.rows == MAX_ROWS);
	g = grid_for(1, 1, &caps);
	CHECK(g.cols == 1 && g.rows == 1);
	/* Metrics that make no cell are not used. */
	caps.fonts[0].zero_advance = 0;
	g = grid_for(724, 436, &caps);
	CHECK(g.cw == 9 && g.ch == 18);
}

int
main(void)
{
	if (ghostty_terminal_new(NULL, &term, 80, 24) != GHOSTTY_SUCCESS)
		die("cannot make a terminal\n");
	test_keys_are_named_as_the_web_names_them();
	test_keys_are_encoded_by_the_terminal_s_modes();
	test_the_grid_follows_the_display_s_font();
	ghostty_terminal_free(term);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("ghostty-vw: all tests passed\n");
	return 0;
}
