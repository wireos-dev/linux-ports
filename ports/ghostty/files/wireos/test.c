/*
 * The tests of what the front end works out without a display or a
 * shell: the keys' names and sequences, the grid, the settings, the
 * theme files, the pointer and the wheel, and the row of keys above a
 * soft keyboard. Run by "make check"; the image tests of linux-ports test
 * the rest.
 */
#include <stdarg.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

#include "ghostty-vw.h"
#include "input.h"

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

/* What the terminal sent the shell, since sent() last read it. */
static char ptyout[4096];
static size_t ptylen;

void
pty_send(const void *data, size_t len)
{
	if (ptylen + len < sizeof(ptyout)) {
		memcpy(ptyout + ptylen, data, len);
		ptylen += len;
	}
}

static const char *
sent(void)
{
	ptyout[ptylen] = '\0';
	ptylen = 0;
	return ptyout;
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

/* Parses a literal, embedded NULs and all, into st. */
#define PARSE(text) settings_config_parse(&st, text, sizeof(text) - 1)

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
	/* The menu picks no theme: the Settings app chooses them. */
	CHECK(settings_pick(&st, "theme.3") == CHANGED_NOTHING && st.theme == 0);
	CHECK(settings_pick(&st, "theme.next") == CHANGED_NOTHING && st.theme == 0);
	CHECK(settings_pick(&st, "") == CHANGED_NOTHING && st.theme == 0);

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
	CHECK(PARSE("theme = \"Nord\"") == CHANGED_THEME && st.theme == 4);
	CHECK(settings_menu(&ch, &st) == 0);
	CHECK(read(pair[1], prefix, 4) == 4);
	len = (size_t)prefix[0] | (size_t)prefix[1] << 8;
	CHECK(len < sizeof(buf) && read(pair[1], buf, len) == (ssize_t)len);
	buf[len < sizeof(buf) ? len : 0] = '\0';
	CHECK(strstr(buf, "\"method\":\"menu.set\"") != NULL);
	CHECK(strstr(buf, "{\"label\":\"Font Size: 15\",\"radio\":false,") != NULL);
	/* At the default size, Default cannot be picked; each has its
	 * shortcuts, which the service picks it with. */
	CHECK(strstr(buf, "{\"id\":\"font.default\",\"label\":\"Default\",\"checked\":false,\"enabled\":false,"
	                  "\"shortcuts\":[\"0\"]}") != NULL);
	CHECK(strstr(buf, "\"label\":\"Larger\",\"checked\":false,\"enabled\":true,\"shortcuts\":[\"=\",\"+\"]}") != NULL);
	CHECK(strstr(buf, "\"label\":\"Smaller\",\"checked\":false,\"enabled\":true,\"shortcuts\":[\"-\"]}") != NULL);
	/* The menu is the font size alone: the themes are chosen in the
	 * Settings app, with a preview of each. */
	CHECK(strstr(buf, "heme") == NULL);
	CHECK(strstr(buf, "Nord") == NULL);
	close(pair[0]);
	close(pair[1]);
	ws_free(&ch);
}

/* What the launcher service writes, and what WireOS's settings say. */

static void
test_wireos_settings_are_read_and_set(void)
{
	Settings st = settings_default();
	ws_event event;
	ws_channel ch;
	char buf[4096];
	uint8_t prefix[4];
	int pair[2];
	size_t len;
	FILE *f;
	static const char config[] =
		"# Written by WireOS from the user's settings, which the Settings app changes.\n"
		"font-size = 18\n"
		"theme = \"Nord\"\n";

	CHECK(PARSE(config) == (CHANGED_FONT | CHANGED_THEME));
	CHECK(st.font_size == 18 && st.theme == 4);
	/* "" is Ghostty's default; a theme the list has not, a size out
	 * of bounds or not whole, and what is not of the form, nothing. */
	CHECK(PARSE("theme = \"\"") == CHANGED_THEME && st.theme == 0);
	CHECK(PARSE("theme = \"Missing\"\nfont-size = 33\n") == CHANGED_NOTHING);
	CHECK(PARSE("font-size = 7\nfont-size = 1.5\nfont-size = \"20\"\n") == CHANGED_NOTHING);
	CHECK(PARSE("theme = Nord\ntheme=\"Nord\"\ntheme = \"Nord\" x\n") == CHANGED_NOTHING);
	CHECK(PARSE("font-size = 0000000000000000020\n") == CHANGED_NOTHING);
	CHECK(st.font_size == 18 && st.theme == 0);
	/* Escapes, and a backslash before anything else is no value. */
	CHECK(PARSE("theme = \"No\\rd\"\n") == CHANGED_NOTHING);
	CHECK(PARSE("theme = \"Dr\\\"acula\"\n") == CHANGED_NOTHING);
	CHECK(PARSE("theme = \"Dracula\\\\\"\n") == CHANGED_NOTHING);
	CHECK(PARSE("theme = \"Zeta\"") == CHANGED_THEME && st.theme == 5);
	/* A NUL in a line, or the last line cut, is passed over. */
	CHECK(PARSE("theme = \"Nord\0\"\n") == CHANGED_NOTHING);

	/* From a file, not through a link. */
	f = fopen("config-test", "w");
	CHECK(f && fputs(config, f) >= 0 && fclose(f) == 0);
	st = settings_default();
	CHECK(settings_config(&st, "config-test") == 0 && st.font_size == 18 && st.theme == 4);
	CHECK(symlink("config-test", "config-link") == 0);
	st = settings_default();
	CHECK(settings_config(&st, "config-link") == -1 && st.font_size == FONT_DEFAULT);
	CHECK(settings_config(&st, "no-such-config") == -1);
	unlink("config-link");
	unlink("config-test");

	/* settings.changed, from the Settings app. */
	memset(&event, 0, sizeof(event));
	strcpy(event.method, "settings.changed");
	strcpy(event.key, "theme");
	event.value_kind = WS_VALUE_STRING;
	strcpy(event.text, "Dracula");
	CHECK(settings_changed(&st, &event) == CHANGED_THEME && st.theme == 3);
	CHECK(st.colors.background == 0x282a36);
	CHECK(settings_changed(&st, &event) == CHANGED_NOTHING);
	strcpy(event.key, "fontSize");
	CHECK(settings_changed(&st, &event) == CHANGED_NOTHING);
	event.value_kind = WS_VALUE_INTEGER;
	event.integer = 20;
	CHECK(settings_changed(&st, &event) == CHANGED_FONT && st.font_size == 20);
	event.integer = 40;
	CHECK(settings_changed(&st, &event) == CHANGED_NOTHING && st.font_size == 20);
	strcpy(event.method, "menu.picked");
	event.integer = 10;
	CHECK(settings_changed(&st, &event) == CHANGED_NOTHING);

	/* A pick in the menu sets the setting. */
	CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	CHECK(ws_open(&ch, pair[0]) == 0);
	CHECK(settings_publish(&ch, &st, CHANGED_FONT | CHANGED_THEME) == 0);
	CHECK(read(pair[1], prefix, 4) == 4);
	len = (size_t)prefix[0] | (size_t)prefix[1] << 8;
	CHECK(len < sizeof(buf) && read(pair[1], buf, len) == (ssize_t)len);
	buf[len < sizeof(buf) ? len : 0] = '\0';
	CHECK(strstr(buf, "\"method\":\"settings.set\",\"params\":{\"key\":\"fontSize\",\"value\":20}") != NULL);
	CHECK(read(pair[1], prefix, 4) == 4);
	len = (size_t)prefix[0] | (size_t)prefix[1] << 8;
	CHECK(len < sizeof(buf) && read(pair[1], buf, len) == (ssize_t)len);
	buf[len < sizeof(buf) ? len : 0] = '\0';
	CHECK(strstr(buf, "{\"key\":\"theme\",\"value\":\"Dracula\"}") != NULL);
	CHECK(PARSE("theme = \"\"") == CHANGED_THEME && st.theme == 0);
	CHECK(settings_publish(&ch, &st, CHANGED_THEME) == 0);
	CHECK(read(pair[1], prefix, 4) == 4);
	len = (size_t)prefix[0] | (size_t)prefix[1] << 8;
	CHECK(len < sizeof(buf) && read(pair[1], buf, len) == (ssize_t)len);
	buf[len < sizeof(buf) ? len : 0] = '\0';
	CHECK(strstr(buf, "{\"key\":\"theme\",\"value\":\"\"}") != NULL);
	close(pair[0]);
	close(pair[1]);
	ws_free(&ch);
}

/* A theme file as the archive has them, Dracula's. */
static const char dracula[] =
	"palette = 0=#21222c\n"
	"palette = 1=#ff5555\n"
	"palette = 15=#ffffff\n"
	"background = #282a36\n"
	"foreground = #f8f8f2\n"
	"cursor-color = #f8f8f2\n"
	"cursor-text = #282a36\n"
	"selection-background = #44475a\n"
	"selection-foreground = #ffffff\n";

/* A directory of theme files, made in the build directory, which is
 * writable where the image's file system is not. */
static char themes_dir[] = "themes-XXXXXX";

static void
write_file(const char *name, const char *text, size_t len)
{
	char path[256];
	FILE *f;

	snprintf(path, sizeof(path), "%s/%s", themes_dir, name);
	if (!(f = fopen(path, "w")) || fwrite(text, 1, len, f) != len || fclose(f))
		die("cannot write %s\n", path);
}

static void
write_text(const char *name, const char *text)
{
	write_file(name, text, strlen(text));
}

static void
make_themes(void)
{
	char path[256], *huge;

	if (!mkdtemp(themes_dir))
		die("cannot make a directory for themes\n");
	write_file("Dracula", dracula, strlen(dracula));
	write_text("Nord", "background = #2e3440\npalette = 4=#81a1c1\n");
	write_text("Alpha", "foreground = #abc\n");
	write_text("beta", "\x01\xff garbage = = =\n#\n");
	write_text("Zeta", "background=000000");
	/* What is not listed: hidden, a control character, a link, a
	 * directory, too large, and a name too long for a label. */
	write_file(".hidden", dracula, strlen(dracula));
	write_file("Bad\x01Name", dracula, strlen(dracula));
	write_file("Long Name Long Name Long Name Long Name Long Nam", dracula, strlen(dracula));
	snprintf(path, sizeof(path), "%s/Link", themes_dir);
	if (symlink("Dracula", path) < 0)
		die("cannot make a link\n");
	snprintf(path, sizeof(path), "%s/Dir", themes_dir);
	if (mkdir(path, 0700) < 0)
		die("cannot make a directory\n");
	if (!(huge = calloc(1, THEME_FILE_MAX + 1)))
		die("out of memory\n");
	memset(huge, '\n', THEME_FILE_MAX + 1);
	write_file("Huge", huge, THEME_FILE_MAX + 1);
	free(huge);
}

static void
remove_themes(void)
{
	static const char *const names[] = {
		"Dracula", "Nord", "Alpha", "beta", "Zeta", ".hidden", "Bad\x01Name",
		"Long Name Long Name Long Name Long Name Long Nam", "Link", "Dir", "Huge",
	};
	char path[256];
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		snprintf(path, sizeof(path), "%s/%s", themes_dir, names[i]);
		CHECK(remove(path) == 0);
	}
	CHECK(rmdir(themes_dir) == 0);
}

/* Parses text from a buffer of exactly its length, with no NUL after
 * it, so that AddressSanitizer sees a read past its end. */
static int
parse(const char *text, size_t len, ThemeColors *colors)
{
	char *copy = malloc(len ? len : 1);
	int n;

	if (!copy)
		die("out of memory\n");
	memcpy(copy, text, len);
	n = theme_parse(copy, len, colors);
	free(copy);
	return n;
}

static void
test_theme_files_are_parsed(void)
{
	static const char odd[] =
		"# a comment = #ffffff\r\n"
		"  background   =   \"#ABCDEF\"  \r\n"
		"foreground=123\n"
		"cursor-color = cell-foreground\n"
		"unknown-key = #ffffff\n"
		"palette = 255=#010203\n"
		"palette = 256=#ffffff\n"
		"palette = -1=#ffffff\n"
		"palette = 1=\n"
		"palette = =#ffffff\n"
		"palette = 0001=#ffffff\n"
		"palette 2=#ffffff\n"
		"palette = 3=#12345\n"
		"palette = 4=#1234567\n"
		"palette = 5=#gggggg\n"
		"= #ffffff\n"
		"selection-foreground\n"
		"palette = 7=#070707";
	char line[THEME_LINE_MAX + 40];
	ThemeColors c;
	int i, set;

	CHECK(parse(dracula, strlen(dracula), &c) == 9);
	CHECK(c.has == (THEME_BACKGROUND | THEME_FOREGROUND | THEME_CURSOR | THEME_CURSOR_TEXT |
	                THEME_SELECTION_BACKGROUND | THEME_SELECTION_FOREGROUND));
	CHECK(c.background == 0x282a36 && c.foreground == 0xf8f8f2 && c.cursor == 0xf8f8f2);
	CHECK(c.cursor_text == 0x282a36 && c.selection_background == 0x44475a);
	CHECK(c.palette_set[0] && c.palette[0] == 0x21222c && c.palette_set[15] && c.palette[15] == 0xffffff);
	for (set = 0, i = 0; i < 256; i++)
		set += c.palette_set[i];
	CHECK(set == 3);

	/* Quotes, spaces, CRLF, #rgb, a last line with no newline; the
	 * rest is passed over. */
	CHECK(parse(odd, strlen(odd), &c) == 4);
	CHECK(c.has == (THEME_BACKGROUND | THEME_FOREGROUND));
	CHECK(c.background == 0xabcdef && c.foreground == 0x112233);
	CHECK(c.palette_set[255] && c.palette[255] == 0x010203);
	CHECK(c.palette_set[7] && c.palette[7] == 0x070707);
	for (set = 0, i = 0; i < 256; i++)
		set += c.palette_set[i];
	CHECK(set == 2);

	/* Nothing, a NUL in a line, and a line too long. */
	CHECK(parse("", 0, &c) == 0 && c.has == 0);
	CHECK(parse("background = #000000\0\nforeground = #111111\n", 43, &c) == 1);
	CHECK(c.has == THEME_FOREGROUND && c.foreground == 0x111111);
	memset(line, ' ', sizeof(line));
	memcpy(line + sizeof(line) - 21, "background = #000000", 20);
	line[sizeof(line) - 1] = '\n';
	CHECK(parse(line, sizeof(line), &c) == 0);
}

/* Every prefix of a theme file, and random bytes: nothing is read past
 * the end, nothing crashes, and at most what is there is taken. */
static void
test_theme_parsing_is_bounded(void)
{
	char bytes[512];
	ThemeColors c;
	size_t n;
	unsigned seed = 1;
	int round, i;

	for (n = 0; n <= strlen(dracula); n++)
		CHECK(parse(dracula, n, &c) <= 9);
	for (round = 0; round < 2000; round++) {
		n = (size_t)(round % (int)sizeof(bytes));
		for (i = 0; i < (int)n; i++) {
			seed = seed * 1103515245u + 12345u;
			/* Mostly the bytes a theme file has. */
			bytes[i] = "#=\n 0123456789abcdefpalettebackground"[(seed >> 16) % 37];
			if ((seed >> 8) % 13 == 0)
				bytes[i] = (char)(seed >> 24);
		}
		CHECK(parse(bytes, n, &c) >= 0);
	}
}

static void
test_theme_names_must_be_labels(void)
{
	CHECK(theme_name_ok("Dracula"));
	CHECK(theme_name_ok("Dracula+"));
	CHECK(theme_name_ok("Catppuccin Mocha"));
	CHECK(theme_name_ok("Condo \xe2\x80\x94 Lost at Sea"));
	CHECK(theme_name_ok("Long Name Long Name Long Name Long Name Long N"));
	CHECK(!theme_name_ok("Long Name Long Name Long Name Long Name Long Na"));
	CHECK(!theme_name_ok(""));
	CHECK(!theme_name_ok(".hidden"));
	CHECK(!theme_name_ok("a/b"));
	CHECK(!theme_name_ok("tab\there"));
	CHECK(!theme_name_ok("del\x7f"));
	CHECK(!theme_name_ok("c1 \xc2\x85"));
	/* Overlong, a surrogate, a lone continuation, a cut sequence. */
	CHECK(!theme_name_ok("\xc0\xaf"));
	CHECK(!theme_name_ok("\xed\xa0\x80"));
	CHECK(!theme_name_ok("\x80"));
	CHECK(!theme_name_ok("cut \xe2\x80"));
	CHECK(!theme_name_ok("\xf4\x90\x80\x80"));
	/* Characters that reorder the text around them. */
	CHECK(!theme_name_ok("rtl \xe2\x80\x8f"));
	CHECK(!theme_name_ok("override \xe2\x80\xae"));
	CHECK(!theme_name_ok("isolate \xe2\x81\xa6"));
}

static void
test_theme_files_are_listed_and_read(void)
{
	ThemeList list;
	ThemeColors c;

	CHECK(themes_list(themes_dir, &list) == 0);
	CHECK(list.n == 5);
	if (list.n == 5) {
		/* A to Z, whatever the case. */
		CHECK(!strcmp(list.names[0], "Alpha") && !strcmp(list.names[1], "beta"));
		CHECK(!strcmp(list.names[2], "Dracula") && !strcmp(list.names[3], "Nord"));
		CHECK(!strcmp(list.names[4], "Zeta"));
	}
	CHECK(themes_find(&list, "Nord") == 3 && themes_find(&list, "Link") == -1);
	themes_free(&list);
	CHECK(themes_list("no-such-directory", &list) == -1 && list.n == 0);

	CHECK(theme_read(themes_dir, "Dracula", &c) == 0 && c.background == 0x282a36);
	CHECK(theme_read(themes_dir, "beta", &c) == 0 && c.has == 0);
	CHECK(theme_read(themes_dir, "Zeta", &c) == 0 && c.background == 0);
	/* Not through a link, not a directory, not too large, no path. */
	CHECK(theme_read(themes_dir, "Link", &c) == -1 && c.has == 0);
	CHECK(theme_read(themes_dir, "Dir", &c) == -1);
	CHECK(theme_read(themes_dir, "Huge", &c) == -1);
	CHECK(theme_read(themes_dir, "../Dracula", &c) == -1);
	CHECK(theme_read(themes_dir, "Missing", &c) == -1);
}

/* A theme sets the terminal's default colors and the colors of the
 * palette it names, and leaves the rest as libghostty-vt has them. */
static void
test_a_theme_sets_the_default_colors(void)
{
	GhosttyColorRgb c, builtin[256], palette[256];
	ThemeColors none, theme;

	memset(&none, 0, sizeof(none));
	theme_apply(term, &none);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, builtin) == GHOSTTY_SUCCESS);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND_DEFAULT, &c) == GHOSTTY_SUCCESS);
	CHECK(c.r == 0x28 && c.g == 0x2c && c.b == 0x34);
	CHECK(theme_read(themes_dir, "Dracula", &theme) == 0);
	theme_apply(term, &theme);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND_DEFAULT, &c) == GHOSTTY_SUCCESS);
	CHECK(c.r == 0x28 && c.g == 0x2a && c.b == 0x36);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, palette) == GHOSTTY_SUCCESS);
	CHECK(palette[1].r == 0xff && palette[1].g == 0x55 && palette[1].b == 0x55);
	CHECK(!memcmp(&palette[2], &builtin[2], sizeof(GhosttyColorRgb)));
	CHECK(!memcmp(palette + 16, builtin + 16, 240 * sizeof(GhosttyColorRgb)));
	/* A theme that sets only the foreground has Ghostty's background. */
	CHECK(theme_read(themes_dir, "Alpha", &theme) == 0);
	theme_apply(term, &theme);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND_DEFAULT, &c) == GHOSTTY_SUCCESS);
	CHECK(c.r == 0x28 && c.g == 0x2c && c.b == 0x34);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_FOREGROUND_DEFAULT, &c) == GHOSTTY_SUCCESS);
	CHECK(c.r == 0xaa && c.g == 0xbb && c.b == 0xcc);
	theme_apply(term, &none);
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, palette) == GHOSTTY_SUCCESS);
	CHECK(!memcmp(palette, builtin, sizeof(palette)));
}

/* --- The pointer and the wheel --- */

/* The grid of the tests: 80 by 24 cells of 9 by 18. */
static const Grid G = { 80, 24, 9, 18, 15 };

static void
vt(const char *text)
{
	ghostty_terminal_vt_write(term, (const uint8_t *)text, strlen(text));
}

/* A pointer event at the middle of the cell (col, row), with the
 * button and the buttons held after it. */
static int
pointer(viewwire_v1_PointerEvent_Phase phase, int col, int row, uint32_t button, uint32_t buttons,
        int shift)
{
	viewwire_v1_PointerEvent e = viewwire_v1_PointerEvent_init_zero;

	e.phase = phase;
	e.pointer_id = 1;
	e.x = BORDER + col * G.cw + 4;
	e.y = BORDER + row * G.ch + 9;
	e.layer_id = 1;
	e.button = button;
	e.buttons = buttons;
	e.shift = shift;
	return mouse_pointer(term, G, &e);
}

static int
wheel(float dy, viewwire_v1_WheelEvent_DeltaMode delta_mode)
{
	viewwire_v1_WheelEvent e = viewwire_v1_WheelEvent_init_zero;

	e.layer_id = 1;
	e.x = BORDER + 4;
	e.y = BORDER + 9;
	e.delta_y = dy;
	e.delta_mode = delta_mode;
	return mouse_wheel(term, G, &e);
}

static int
at_bottom(void)
{
	bool active = false;

	ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_VIEWPORT_ACTIVE, &active);
	return active;
}

static int
selection(void)
{
	GhosttySelection sel;

	memset(&sel, 0, sizeof(sel));
	return ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_SELECTION, &sel) == GHOSTTY_SUCCESS;
}

/* Without mouse reports, the wheel scrolls through the scrollback, by
 * lines, by rows of pixels with the fraction kept, and by pages; a key
 * that is typed goes back to the bottom. */
static void
test_the_wheel_scrolls_the_scrollback(void)
{
	GhosttyTerminalScrollbar bar;
	int i;

	ghostty_terminal_reset(term);
	for (i = 0; i < 100; i++)
		vt("line\r\n");
	CHECK(at_bottom());
	CHECK(!wheel(1, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_LINE));
	CHECK(wheel(-3, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_LINE));
	CHECK(!at_bottom());
	memset(&bar, 0, sizeof(bar));
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar) == GHOSTTY_SUCCESS);
	CHECK(bar.total - bar.offset - bar.len == 3);
	/* Half a row, twice, is a row. */
	CHECK(!wheel(9, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_PIXEL));
	CHECK(wheel(9, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_PIXEL));
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar) == GHOSTTY_SUCCESS);
	CHECK(bar.total - bar.offset - bar.len == 2);
	CHECK(wheel(-1, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_PAGE));
	CHECK(ghostty_terminal_get(term, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar) == GHOSTTY_SUCCESS);
	CHECK(bar.total - bar.offset - bar.len == 26);
	CHECK(mouse_typed(term));
	CHECK(at_bottom());
	CHECK(!strcmp(sent(), ""));
}

/* In the alternate screen, without mouse reports, the wheel is the
 * cursor keys, as the modes have them; with mode 1007 off, nothing. */
static void
test_the_wheel_is_the_cursor_keys_in_the_alternate_screen(void)
{
	ghostty_terminal_reset(term);
	vt("\033[?1049h");
	wheel(2, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_LINE);
	CHECK(!strcmp(sent(), "\033[B\033[B"));
	vt("\033[?1h");
	wheel(-1, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_LINE);
	CHECK(!strcmp(sent(), "\033OA"));
	vt("\033[?1007l");
	wheel(-1, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_LINE);
	CHECK(!strcmp(sent(), ""));
	vt("\033[?1049l");
}

/* A program that asks for mouse reports gets presses, releases, drags,
 * and the wheel, with the modifiers, in the format it asked for. */
static void
test_a_program_that_asks_gets_mouse_reports(void)
{
	viewwire_v1_PointerEvent_Phase down = viewwire_v1_PointerEvent_Phase_PHASE_DOWN;
	viewwire_v1_PointerEvent_Phase up = viewwire_v1_PointerEvent_Phase_PHASE_UP;
	viewwire_v1_PointerEvent_Phase move = viewwire_v1_PointerEvent_Phase_PHASE_MOVE;

	ghostty_terminal_reset(term);
	vt("\033[?1000h\033[?1006h");
	pointer(down, 2, 3, 0, 1, 0);
	pointer(up, 2, 3, 0, 0, 0);
	CHECK(!strcmp(sent(), "\033[<0;3;4M\033[<0;3;4m"));
	/* The secondary button. */
	pointer(viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_DOWN, 0, 0, 2, 4, 0);
	pointer(viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_UP, 0, 0, 2, 0, 0);
	CHECK(!strcmp(sent(), "\033[<2;1;1M\033[<2;1;1m"));
	/* Normal tracking reports no motion; button tracking a drag, once
	 * for each cell; any-event tracking motion too. */
	pointer(move, 5, 5, 0, 0, 0);
	CHECK(!strcmp(sent(), ""));
	vt("\033[?1002h");
	pointer(down, 1, 1, 0, 1, 0);
	pointer(move, 2, 1, 0, 1, 0);
	pointer(move, 2, 1, 0, 1, 0);
	pointer(move, 3, 1, 0, 0, 0);
	CHECK(!strcmp(sent(), "\033[<0;2;2M\033[<32;3;2M"));
	pointer(up, 3, 1, 0, 0, 0);
	vt("\033[?1003h");
	sent();
	pointer(move, 6, 0, 0, 0, 0);
	CHECK(!strcmp(sent(), "\033[<35;7;1M"));
	/* The wheel: 64 up, 65 down, once for each line. */
	wheel(-1, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_LINE);
	wheel(2, viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_LINE);
	CHECK(!strcmp(sent(), "\033[<64;1;1M\033[<65;1;1M\033[<65;1;1M"));
	/* Shift is the user's: it selects, and nothing is reported. */
	pointer(down, 0, 2, 0, 1, 1);
	pointer(move, 4, 2, 0, 1, 1);
	pointer(up, 4, 2, 0, 0, 1);
	CHECK(selection());
	CHECK(!strcmp(sent(), ""));
	/* A press reported to the program takes the selection away. */
	pointer(down, 0, 0, 0, 1, 0);
	pointer(up, 0, 0, 0, 0, 0);
	CHECK(!selection());
	sent();
	vt("\033[?1003l\033[?1002l\033[?1000l\033[?1006l");
}

/* Without mouse reports, the primary button selects: a drag selects
 * cells, a click takes the selection away, and a double click selects
 * a word. Other buttons select nothing. */
static void
test_the_primary_button_selects(void)
{
	viewwire_v1_PointerEvent_Phase down = viewwire_v1_PointerEvent_Phase_PHASE_DOWN;
	viewwire_v1_PointerEvent_Phase up = viewwire_v1_PointerEvent_Phase_PHASE_UP;
	viewwire_v1_PointerEvent_Phase move = viewwire_v1_PointerEvent_Phase_PHASE_MOVE;

	ghostty_terminal_reset(term);
	vt("hello world\r\nsecond line");
	CHECK(!pointer(down, 0, 0, 0, 1, 0));
	CHECK(pointer(move, 4, 0, 0, 1, 0));
	pointer(up, 4, 0, 0, 0, 0);
	CHECK(selection());
	/* A drag ends at its release. */
	CHECK(!pointer(move, 8, 1, 0, 0, 0));
	CHECK(pointer(down, 8, 1, 0, 1, 0));
	CHECK(!selection());
	pointer(up, 8, 1, 0, 0, 0);
	/* A double click selects "second". */
	pointer(down, 2, 1, 0, 1, 0);
	pointer(up, 2, 1, 0, 0, 0);
	CHECK(!selection());
	CHECK(pointer(down, 2, 1, 0, 1, 0));
	pointer(up, 2, 1, 0, 0, 0);
	CHECK(selection());
	CHECK(mouse_typed(term));
	CHECK(!selection());
	pointer(viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_DOWN, 0, 0, 2, 4, 0);
	pointer(viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_UP, 4, 0, 2, 0, 0);
	CHECK(!selection());
	CHECK(!strcmp(sent(), ""));
}

/* Whether a press of the primary button in row, moved dx logical
 * pixels to the right, drags a selection. Each row is a press far from
 * the last, so that none is a double click. */
static int
drags(int row, float dx)
{
	viewwire_v1_PointerEvent e = viewwire_v1_PointerEvent_init_zero;
	int dragged;

	e.pointer_id = 1;
	e.layer_id = 1;
	e.x = BORDER + 4;
	e.y = BORDER + row * G.ch + 9;
	e.phase = viewwire_v1_PointerEvent_Phase_PHASE_DOWN;
	e.buttons = 1;
	mouse_pointer(term, G, &e);
	e.phase = viewwire_v1_PointerEvent_Phase_PHASE_MOVE;
	e.x += dx;
	dragged = mouse_pointer(term, G, &e);
	e.phase = viewwire_v1_PointerEvent_Phase_PHASE_UP;
	e.buttons = 0;
	mouse_pointer(term, G, &e);
	mouse_typed(term);
	return dragged;
}

/* A press selects only once it has moved past the display's line for a
 * finger's tap, or past input.h's fallback from a display that does not
 * say, or from one that tells touches apart no differently, past its
 * line for any pointer. */
static void
test_a_selection_starts_past_the_display_s_tap_slop(void)
{
	viewwire_v1_Capabilities caps = viewwire_v1_Capabilities_init_zero;

	ghostty_terminal_reset(term);
	vt("one\r\ntwo\r\nthree\r\nfour\r\nfive\r\nsix\r\nseven");
	mouse_capabilities(NULL);
	CHECK(mouse_slop() == TAP_SLOP_FALLBACK);
	CHECK(!drags(0, TAP_SLOP_FALLBACK));
	CHECK(drags(1, TAP_SLOP_FALLBACK + 1));
	caps.screen_pixels_per_logical_pixel = 2;
	caps.has_tap_slop = true;
	caps.tap_slop = 4;
	caps.has_touch_tap_slop = true;
	caps.touch_tap_slop = 20;
	mouse_capabilities(&caps);
	CHECK(!drags(2, 15));
	CHECK(drags(3, 21));
	caps.has_touch_tap_slop = false;
	mouse_capabilities(&caps);
	CHECK(drags(4, 6));
	caps.has_tap_slop = false;
	mouse_capabilities(&caps);
	CHECK(!drags(5, 6));
	mouse_capabilities(NULL);
}

/* --- The row of keys above a soft keyboard --- */

/* A phone's viewport, upright, with a soft keyboard below it: the
 * height is picked for the test, the width an iPhone 15's. */
#define PHONE_W 390.0f
#define PHONE_H 420.0f

/* The bytes key label of the row sends, as a string. */
static const char *
bar_key(const char *label)
{
	static char out[64];
	size_t n = keybar_press(term, keybar_find(label), (uint8_t *)out, sizeof(out) - 1);

	out[n] = '\0';
	return out;
}

/* The bytes a character typed on the soft keyboard sends, with the
 * row's modifiers, as the display reports it: no code. */
static const char *
typed(const char *c)
{
	static char out[64];
	viewwire_v1_KeyEvent e = viewwire_v1_KeyEvent_init_zero;
	size_t n;

	e.phase = viewwire_v1_KeyEvent_Phase_PHASE_DOWN;
	strcpy(e.key, c);
	strcpy(e.text, c);
	keybar_apply(&e);
	n = key_encode(term, &e, (uint8_t *)out, sizeof(out) - 1);
	out[n] = '\0';
	return out;
}

/* A finger on the row, at the middle of key index unscrolled. */
static int
finger(int phase, float x, double now)
{
	viewwire_v1_PointerEvent e = viewwire_v1_PointerEvent_init_zero;

	e.phase = phase;
	e.pointer_id = 7;
	e.x = x;
	e.y = PHONE_H - KEYBAR_HEIGHT / 2;
	return keybar_pointer(term, &e, now);
}

static float
key_x(const char *label)
{
	/* 48 points a key, from the left edge where the row is wider
	 * than the phone, as keybar.c's KEY_WIDTH. */
	return keybar_find(label) * 48.0f + 24.0f;
}

static void
test_the_row_is_there_only_with_a_soft_keyboard(void)
{
	CHECK(keybar_place(PHONE_W, PHONE_H, 0) == 0);
	CHECK(finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, key_x("Esc"), 0) == KEYBAR_NOT_MINE);
	CHECK(keybar_place(PHONE_W, PHONE_H, 1) == KEYBAR_HEIGHT);
	/* The grid ends above it. */
	CHECK(grid_for(PHONE_W, PHONE_H - KEYBAR_HEIGHT, 15, NULL).rows == 20);
	/* A press above the row is the terminal's. */
	{
		viewwire_v1_PointerEvent e = viewwire_v1_PointerEvent_init_zero;
		e.phase = viewwire_v1_PointerEvent_Phase_PHASE_DOWN;
		e.x = 10;
		e.y = PHONE_H - KEYBAR_HEIGHT - 1;
		CHECK(keybar_pointer(term, &e, 0) == KEYBAR_NOT_MINE);
	}
}

static void
test_the_row_s_keys_are_encoded_by_the_terminal_s_modes(void)
{
	const char *normal = "\033[?1l", *app_cursor = "\033[?1h";

	keybar_place(PHONE_W, PHONE_H, 1);
	ghostty_terminal_vt_write(term, (const uint8_t *)normal, strlen(normal));
	CHECK(!strcmp(bar_key("Esc"), "\033"));
	CHECK(!strcmp(bar_key("Tab"), "\t"));
	CHECK(!strcmp(bar_key("\xe2\x86\x91"), "\033[A"));
	CHECK(!strcmp(bar_key("\xe2\x86\x90"), "\033[D"));
	CHECK(!strcmp(bar_key("Home"), "\033[H"));
	CHECK(!strcmp(bar_key("PgDn"), "\033[6~"));
	CHECK(!strcmp(bar_key("|"), "|"));
	CHECK(!strcmp(bar_key("~"), "~"));
	CHECK(!strcmp(bar_key("Ctrl"), ""));
	ghostty_terminal_vt_write(term, (const uint8_t *)app_cursor, strlen(app_cursor));
	CHECK(!strcmp(bar_key("\xe2\x86\x91"), "\033OA"));
	ghostty_terminal_vt_write(term, (const uint8_t *)normal, strlen(normal));
}

static void
test_a_modifier_stays_on_until_it_is_tapped_again(void)
{
	keybar_place(PHONE_W, PHONE_H, 1);
	CHECK(!keybar_modifier(KEYBAR_CTRL));
	keybar_tap_modifier(KEYBAR_CTRL);
	CHECK(keybar_modifier(KEYBAR_CTRL));
	/* Every key that follows, until Ctrl is tapped again. */
	CHECK(!strcmp(typed("c"), "\003"));
	CHECK(!strcmp(typed("d"), "\004"));
	CHECK(!strcmp(bar_key("\xe2\x86\x90"), "\033[1;5D"));
	CHECK(keybar_modifier(KEYBAR_CTRL));
	keybar_tap_modifier(KEYBAR_CTRL);
	CHECK(!keybar_modifier(KEYBAR_CTRL));
	CHECK(!strcmp(typed("c"), "c"));

	keybar_tap_modifier(KEYBAR_ALT);
	CHECK(!strcmp(typed("b"), "\033b"));
	keybar_tap_modifier(KEYBAR_ALT);
	keybar_tap_modifier(KEYBAR_SHIFT);
	CHECK(!strcmp(typed("a"), "A"));
	CHECK(!strcmp(bar_key("Tab"), "\033[Z"));
	keybar_tap_modifier(KEYBAR_SHIFT);
	CHECK(!strcmp(typed("a"), "a"));

	/* The row going away with the keyboard turns them off. */
	keybar_tap_modifier(KEYBAR_CTRL);
	keybar_place(PHONE_W, PHONE_H + 300, 0);
	CHECK(!keybar_modifier(KEYBAR_CTRL));
	CHECK(!strcmp(typed("c"), "c"));
}

static void
test_a_finger_taps_drags_and_holds_the_row(void)
{
	keybar_place(PHONE_W, PHONE_H, 1);
	(void)sent();
	/* A tap types when the finger is lifted. */
	CHECK(finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, key_x("Esc"), 0) == 0);
	CHECK(!strcmp(sent(), ""));
	CHECK(finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, key_x("Esc"), 100) == 1);
	CHECK(!strcmp(sent(), "\033"));
	/* A tap on Ctrl turns it on, and another off. */
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, key_x("Ctrl"), 200);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, key_x("Ctrl"), 250);
	CHECK(keybar_modifier(KEYBAR_CTRL));
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, key_x("Ctrl"), 300);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, key_x("Ctrl"), 350);
	CHECK(!keybar_modifier(KEYBAR_CTRL));
	/* A drag moves the row, which is wider than the phone, and types
	 * nothing: then the key at the left edge is a later one, the left
	 * arrow, the fifth, for a drag of 200 points. */
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, 300, 400);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_MOVE, 100, 420);
	CHECK(finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, 100, 440) == 0);
	CHECK(!strcmp(sent(), ""));
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, 24, 500);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, 24, 520);
	CHECK(!strcmp(sent(), "\033[D"));
	/* Dragged back; an arrow held repeats, after a delay, and types no
	 * more when it is lifted. */
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, 24, 600);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_MOVE, 600, 620);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, 600, 640);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, key_x("\xe2\x86\x91"), 1000);
	CHECK(keybar_timeout(1000) > 0);
	CHECK(keybar_tick(term, 1100) == 0);
	CHECK(keybar_tick(term, 1700) == 1);
	CHECK(!strcmp(sent(), "\033[A"));
	CHECK(keybar_tick(term, 1745) == 1);
	CHECK(!strcmp(sent(), "\033[A"));
	CHECK(finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, key_x("\xe2\x86\x91"), 1750) == 0);
	CHECK(!strcmp(sent(), ""));
	CHECK(keybar_timeout(1800) == -1);
	/* Esc does not repeat. */
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, key_x("Esc"), 2000);
	CHECK(keybar_timeout(2000) == -1);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_CANCEL, key_x("Esc"), 2100);
	CHECK(!strcmp(sent(), ""));
	keybar_place(PHONE_W, PHONE_H, 0);
}

/* A finger that moves less than the display's tap slop taps a key of
 * the row; past it, the row is dragged. */
static void
test_the_row_is_dragged_past_the_display_s_tap_slop(void)
{
	viewwire_v1_Capabilities caps = viewwire_v1_Capabilities_init_zero;
	float esc = key_x("Esc");

	keybar_place(PHONE_W, PHONE_H, 1);
	(void)sent();
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, esc, 0);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_MOVE, esc + 15, 20);
	CHECK(finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, esc + 15, 40) == 0);
	CHECK(!strcmp(sent(), ""));
	caps.screen_pixels_per_logical_pixel = 2;
	caps.has_touch_tap_slop = true;
	caps.touch_tap_slop = 20;
	mouse_capabilities(&caps);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_DOWN, esc, 100);
	finger(viewwire_v1_PointerEvent_Phase_PHASE_MOVE, esc + 15, 120);
	CHECK(finger(viewwire_v1_PointerEvent_Phase_PHASE_UP, esc + 15, 140) == 1);
	CHECK(!strcmp(sent(), "\033"));
	mouse_capabilities(NULL);
	keybar_place(PHONE_W, PHONE_H, 0);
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
	make_themes();
	test_theme_files_are_parsed();
	test_theme_parsing_is_bounded();
	test_theme_names_must_be_labels();
	test_theme_files_are_listed_and_read();
	settings_themes(themes_dir);
	test_the_menu_and_the_shortcuts_set_the_settings();
	test_the_menu_is_sent_as_the_settings_are();
	test_wireos_settings_are_read_and_set();
	test_a_theme_sets_the_default_colors();
	remove_themes();
	mouse_setup();
	test_the_wheel_scrolls_the_scrollback();
	test_the_wheel_is_the_cursor_keys_in_the_alternate_screen();
	test_a_program_that_asks_gets_mouse_reports();
	test_the_primary_button_selects();
	test_a_selection_starts_past_the_display_s_tap_slop();
	test_the_row_is_there_only_with_a_soft_keyboard();
	test_the_row_s_keys_are_encoded_by_the_terminal_s_modes();
	test_a_modifier_stays_on_until_it_is_tapped_again();
	test_a_finger_taps_drags_and_holds_the_row();
	test_the_row_is_dragged_past_the_display_s_tap_slop();
	ghostty_terminal_free(term);
	if (failures) {
		fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	printf("ghostty-vw: all tests passed\n");
	return 0;
}
