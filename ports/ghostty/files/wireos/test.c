/*
 * The tests of what the front end works out without a display or a
 * shell: the keys' names and sequences, the grid, and the settings. Run by "make
 * check"; the image tests of linux-ports test the rest.
 */
#include <stdarg.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>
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
	/* xterm's, not Ghostty's, while the program has not asked for the
	 * Kitty keyboard protocol: Control and [ is the Escape of a
	 * keyboard without one. Control, Shift, and a letter is Ghostty's,
	 * told apart from Control and the letter. */
	CHECK(!strcmp(press("BracketLeft", "[", "", "c"), "\033"));
	CHECK(!strcmp(press("KeyI", "i", "", "c"), "\t"));
	CHECK(!strcmp(press("KeyM", "m", "", "c"), "\r"));
	CHECK(!strcmp(press("", "[", "", "c"), "\033"));
	CHECK(!strcmp(press("KeyA", "A", "", "cs"), "\033[97;6u"));
	/* With another modifier, or let go, they are the encoder's. */
	CHECK(strcmp(press("BracketLeft", "{", "", "cs"), "\033") != 0);
	CHECK(!strcmp(press("KeyM", "m", "", "ca"), "\033[109;7u"));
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

/* Under the Kitty keyboard protocol, with any of its flags, the three
 * keys are the encoder's CSI u, and they are xterm's again once the
 * program gives the protocol up. */
static void
test_kitty_keyboard_protocol_takes_the_three_keys(void)
{
	static const char *const modes[] = { "\033[>1u", "\033[>8u", "\033[>2u" };
	const char *pop = "\033[<u";
	size_t i;

	for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		ghostty_terminal_vt_write(term, (const uint8_t *)modes[i], strlen(modes[i]));
		CHECK(strcmp(press("BracketLeft", "[", "", "c"), "\033") != 0);
		CHECK(strcmp(press("KeyI", "i", "", "c"), "\t") != 0);
		CHECK(strcmp(press("KeyM", "m", "", "c"), "\r") != 0);
		ghostty_terminal_vt_write(term, (const uint8_t *)pop, strlen(pop));
	}
	ghostty_terminal_vt_write(term, (const uint8_t *)modes[0], strlen(modes[0]));
	CHECK(!strcmp(press("BracketLeft", "[", "", "c"), "\033[91;5u"));
	CHECK(!strcmp(press("KeyI", "i", "", "c"), "\033[105;5u"));
	CHECK(!strcmp(press("KeyM", "m", "", "c"), "\033[109;5u"));
	CHECK(!strcmp(press("KeyA", "A", "", "cs"), "\033[97;6u"));
	CHECK(!strcmp(press("Escape", "Escape", "", ""), "\033[27u"));
	ghostty_terminal_vt_write(term, (const uint8_t *)pop, strlen(pop));
	CHECK(!strcmp(press("BracketLeft", "[", "", "c"), "\033"));
	CHECK(!strcmp(press("Escape", "Escape", "", ""), "\033"));
}

static void
test_the_grid_follows_the_display_s_font(void)
{
	viewwire_v1_Capabilities caps = viewwire_v1_Capabilities_init_zero;
	Grid g;

	/* No metrics: 0.6 by 1.2 em, as st assumes. */
	g = grid_for(724, 436, 15, NULL);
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
	g = grid_for(724, 436, 15, &caps);
	CHECK(g.cw == 9.0f && g.ch == 17.5f);
	CHECK(g.cols == 80 && g.rows == 24);
	/* Bounded either way. */
	g = grid_for(1000000, 1000000, 15, &caps);
	CHECK(g.cols == MAX_COLS && g.rows == MAX_ROWS);
	g = grid_for(1, 1, 15, &caps);
	CHECK(g.cols == 1 && g.rows == 1);
	/* Metrics that make no cell are not used. */
	caps.fonts[0].zero_advance = 0;
	g = grid_for(724, 436, 15, &caps);
	CHECK(g.cw == 9 && g.ch == 18);
	/* A larger font, a larger cell and fewer of them. */
	caps.fonts[0].zero_advance = 0.6021f;
	g = grid_for(724, 436, 17, &caps);
	CHECK(g.size == 17 && g.cw == 10.0f && g.ch == 20.0f);
	CHECK(g.cols == 72 && g.rows == 21);
}

static void
test_the_menu_and_the_shortcuts_set_the_settings(void)
{
	Settings st = settings_default();
	viewwire_v1_KeyEvent e = viewwire_v1_KeyEvent_init_zero;
	int what, i;

	CHECK(st.font_size == FONT_DEFAULT && st.theme == 0);
	CHECK(settings_pick(&st, "font.larger") == CHANGED_FONT && st.font_size == FONT_DEFAULT + 1);
	CHECK(settings_pick(&st, "font.smaller") == CHANGED_FONT && st.font_size == FONT_DEFAULT);
	CHECK(settings_pick(&st, "font.default") == CHANGED_NOTHING);
	/* Bounded either way. */
	for (i = 0; i < 100; i++)
		settings_pick(&st, "font.larger");
	CHECK(st.font_size == FONT_MAX && settings_pick(&st, "font.larger") == CHANGED_NOTHING);
	for (i = 0; i < 100; i++)
		settings_pick(&st, "font.smaller");
	CHECK(st.font_size == FONT_MIN);
	CHECK(settings_pick(&st, "font.default") == CHANGED_FONT && st.font_size == FONT_DEFAULT);
	CHECK(settings_pick(&st, "theme.dracula") == CHANGED_THEME && !strcmp(themes[st.theme].name, "Dracula"));
	CHECK(settings_pick(&st, "theme.dracula") == CHANGED_NOTHING);
	CHECK(settings_pick(&st, "theme.unknown") == CHANGED_NOTHING && st.theme == 1);
	CHECK(settings_pick(&st, "") == CHANGED_NOTHING);

	/* Ctrl with =, +, -, and 0, as Ghostty has them. */
	st = settings_default();
	e.phase = viewwire_v1_KeyEvent_Phase_PHASE_DOWN;
	e.control = true;
	strcpy(e.code, "Equal");
	strcpy(e.key, "=");
	CHECK(settings_shortcut(&st, &e, &what) && what == CHANGED_FONT && st.font_size == 16);
	e.shift = true;
	strcpy(e.key, "+");
	CHECK(settings_shortcut(&st, &e, &what) && st.font_size == 17);
	/* Let go: taken from the shell, and nothing changes. */
	e.phase = viewwire_v1_KeyEvent_Phase_PHASE_UP;
	CHECK(settings_shortcut(&st, &e, &what) && what == CHANGED_NOTHING && st.font_size == 17);
	e.phase = viewwire_v1_KeyEvent_Phase_PHASE_DOWN;
	e.shift = false;
	strcpy(e.code, "Minus");
	strcpy(e.key, "-");
	CHECK(settings_shortcut(&st, &e, &what) && st.font_size == 16);
	strcpy(e.code, "Digit0");
	strcpy(e.key, "0");
	CHECK(settings_shortcut(&st, &e, &what) && st.font_size == FONT_DEFAULT);
	/* Not without Control, nor with Alt or Meta, nor another key. */
	e.control = false;
	CHECK(!settings_shortcut(&st, &e, &what));
	e.control = true;
	e.alt = true;
	CHECK(!settings_shortcut(&st, &e, &what));
	e.alt = false;
	e.meta = true;
	CHECK(!settings_shortcut(&st, &e, &what));
	e.meta = false;
	strcpy(e.code, "KeyC");
	strcpy(e.key, "c");
	CHECK(!settings_shortcut(&st, &e, &what));
}

static void
test_the_menu_is_sent_as_the_settings_are(void)
{
	Settings st = settings_default();
	ws_channel ch;
	char buf[4096];
	uint8_t prefix[4];
	int pair[2];
	size_t len;

	CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	CHECK(ws_open(&ch, pair[0]) == 0);
	settings_pick(&st, "theme.nord");
	CHECK(settings_menu(&ch, &st) == 0);
	CHECK(read(pair[1], prefix, 4) == 4);
	len = (size_t)prefix[0] | (size_t)prefix[1] << 8;
	CHECK(len < sizeof(buf) && read(pair[1], buf, len) == (ssize_t)len);
	buf[len < sizeof(buf) ? len : 0] = '\0';
	CHECK(strstr(buf, "\"method\":\"menu.set\"") != NULL);
	CHECK(strstr(buf, "{\"label\":\"Font Size: 15\",\"radio\":false,") != NULL);
	/* At the default size, Default cannot be picked. */
	CHECK(strstr(buf, "{\"id\":\"font.default\",\"label\":\"Default\",\"checked\":false,\"enabled\":false}") !=
	      NULL);
	CHECK(strstr(buf, "{\"label\":\"Theme\",\"radio\":true,") != NULL);
	CHECK(strstr(buf, "{\"id\":\"theme.nord\",\"label\":\"Nord\",\"checked\":true,") != NULL);
	CHECK(strstr(buf, "{\"id\":\"theme.ghostty\",\"label\":\"Ghostty\",\"checked\":false,") != NULL);
	close(pair[0]);
	close(pair[1]);
	ws_free(&ch);
}

/* A theme sets the terminal's default colors and its palette's first
 * 16, and leaves the 240 after them as libghostty-vt has them. */
static void
test_a_theme_sets_the_default_colors(void)
{
	GhosttyColorRgb c, builtin[256], palette[256];

	theme_apply(term, &themes[0]);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, builtin) == GHOSTTY_SUCCESS);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND_DEFAULT, &c) == GHOSTTY_SUCCESS);
	CHECK(c.r == 0x28 && c.g == 0x2c && c.b == 0x34);
	theme_apply(term, &themes[1]);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND_DEFAULT, &c) == GHOSTTY_SUCCESS);
	CHECK(c.r == 0x28 && c.g == 0x2a && c.b == 0x36);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, palette) == GHOSTTY_SUCCESS);
	CHECK(palette[1].r == 0xff && palette[1].g == 0x55 && palette[1].b == 0x55);
	CHECK(!memcmp(palette + 16, builtin + 16, 240 * sizeof(GhosttyColorRgb)));
	theme_apply(term, &themes[0]);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, palette) == GHOSTTY_SUCCESS);
	CHECK(!memcmp(palette, builtin, sizeof(palette)));
}

int
main(void)
{
	if (ghostty_terminal_new(NULL, &term, 80, 24) != GHOSTTY_SUCCESS)
		die("cannot make a terminal\n");
	test_keys_are_named_as_the_web_names_them();
	test_keys_are_encoded_by_the_terminal_s_modes();
	test_kitty_keyboard_protocol_takes_the_three_keys();
	test_the_grid_follows_the_display_s_font();
	test_the_menu_and_the_shortcuts_set_the_settings();
	test_the_menu_is_sent_as_the_settings_are();
	test_a_theme_sets_the_default_colors();
	ghostty_terminal_free(term);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("ghostty-vw: all tests passed\n");
	return 0;
}
