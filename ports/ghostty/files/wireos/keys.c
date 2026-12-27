/*
 * The display's key events as the bytes the shell reads.
 *
 * ViewWire names keys as the web does: `code` is the physical key, a W3C
 * UI Events code such as "KeyA" or "ArrowUp", and `key` what it means
 * with the layout and the modifiers, a W3C key such as "a", "A", or
 * "Enter". libghostty-vt's key encoder takes the physical key by the
 * same W3C names, the text the key enters, the character it enters
 * without modifiers, and the modifiers, and writes the sequence that the
 * terminal's modes ask for: legacy xterm sequences, modifyOtherKeys, or
 * the Kitty keyboard protocol. So there is no table of sequences here,
 * as st has, only a table of names, and three keys that are sent as
 * xterm sends them while the program has not asked for the Kitty
 * keyboard protocol (key_legacy).
 */
#include <string.h>

#include "ghostty-vw.h"

static const struct {
	const char *name;
	GhosttyKey key;
} codes[] = {
	{ "Backquote", GHOSTTY_KEY_BACKQUOTE }, { "Backslash", GHOSTTY_KEY_BACKSLASH },
	{ "BracketLeft", GHOSTTY_KEY_BRACKET_LEFT }, { "BracketRight", GHOSTTY_KEY_BRACKET_RIGHT },
	{ "Comma", GHOSTTY_KEY_COMMA }, { "Equal", GHOSTTY_KEY_EQUAL },
	{ "IntlBackslash", GHOSTTY_KEY_INTL_BACKSLASH }, { "IntlRo", GHOSTTY_KEY_INTL_RO },
	{ "IntlYen", GHOSTTY_KEY_INTL_YEN }, { "Minus", GHOSTTY_KEY_MINUS },
	{ "Period", GHOSTTY_KEY_PERIOD }, { "Quote", GHOSTTY_KEY_QUOTE },
	{ "Semicolon", GHOSTTY_KEY_SEMICOLON }, { "Slash", GHOSTTY_KEY_SLASH },
	{ "AltLeft", GHOSTTY_KEY_ALT_LEFT }, { "AltRight", GHOSTTY_KEY_ALT_RIGHT },
	{ "Backspace", GHOSTTY_KEY_BACKSPACE }, { "CapsLock", GHOSTTY_KEY_CAPS_LOCK },
	{ "ContextMenu", GHOSTTY_KEY_CONTEXT_MENU }, { "ControlLeft", GHOSTTY_KEY_CONTROL_LEFT },
	{ "ControlRight", GHOSTTY_KEY_CONTROL_RIGHT }, { "Enter", GHOSTTY_KEY_ENTER },
	{ "MetaLeft", GHOSTTY_KEY_META_LEFT }, { "MetaRight", GHOSTTY_KEY_META_RIGHT },
	{ "ShiftLeft", GHOSTTY_KEY_SHIFT_LEFT }, { "ShiftRight", GHOSTTY_KEY_SHIFT_RIGHT },
	{ "Space", GHOSTTY_KEY_SPACE }, { "Tab", GHOSTTY_KEY_TAB },
	{ "Convert", GHOSTTY_KEY_CONVERT }, { "KanaMode", GHOSTTY_KEY_KANA_MODE },
	{ "NonConvert", GHOSTTY_KEY_NON_CONVERT }, { "Delete", GHOSTTY_KEY_DELETE },
	{ "End", GHOSTTY_KEY_END }, { "Help", GHOSTTY_KEY_HELP },
	{ "Home", GHOSTTY_KEY_HOME }, { "Insert", GHOSTTY_KEY_INSERT },
	{ "PageDown", GHOSTTY_KEY_PAGE_DOWN }, { "PageUp", GHOSTTY_KEY_PAGE_UP },
	{ "ArrowDown", GHOSTTY_KEY_ARROW_DOWN }, { "ArrowLeft", GHOSTTY_KEY_ARROW_LEFT },
	{ "ArrowRight", GHOSTTY_KEY_ARROW_RIGHT }, { "ArrowUp", GHOSTTY_KEY_ARROW_UP },
	{ "NumLock", GHOSTTY_KEY_NUM_LOCK }, { "NumpadAdd", GHOSTTY_KEY_NUMPAD_ADD },
	{ "NumpadBackspace", GHOSTTY_KEY_NUMPAD_BACKSPACE }, { "NumpadClear", GHOSTTY_KEY_NUMPAD_CLEAR },
	{ "NumpadComma", GHOSTTY_KEY_NUMPAD_COMMA }, { "NumpadDecimal", GHOSTTY_KEY_NUMPAD_DECIMAL },
	{ "NumpadDivide", GHOSTTY_KEY_NUMPAD_DIVIDE }, { "NumpadEnter", GHOSTTY_KEY_NUMPAD_ENTER },
	{ "NumpadEqual", GHOSTTY_KEY_NUMPAD_EQUAL }, { "NumpadMultiply", GHOSTTY_KEY_NUMPAD_MULTIPLY },
	{ "NumpadParenLeft", GHOSTTY_KEY_NUMPAD_PAREN_LEFT },
	{ "NumpadParenRight", GHOSTTY_KEY_NUMPAD_PAREN_RIGHT },
	{ "NumpadSubtract", GHOSTTY_KEY_NUMPAD_SUBTRACT },
	{ "NumpadSeparator", GHOSTTY_KEY_NUMPAD_SEPARATOR }, { "Escape", GHOSTTY_KEY_ESCAPE },
	{ "Fn", GHOSTTY_KEY_FN }, { "FnLock", GHOSTTY_KEY_FN_LOCK },
	{ "PrintScreen", GHOSTTY_KEY_PRINT_SCREEN }, { "ScrollLock", GHOSTTY_KEY_SCROLL_LOCK },
	{ "Pause", GHOSTTY_KEY_PAUSE },
};

/* What the keys of the main block enter on a US layout, unshifted and
 * shifted, in the order of GhosttyKey from BACKQUOTE to SLASH. */
static const char us_plain[] = "`\\[],0123456789=\\\\\\abcdefghijklmnopqrstuvwxyz-.';/";
static const char us_shift[] = "~|{}<)!@#$%^&*(+|||ABCDEFGHIJKLMNOPQRSTUVWXYZ_>\":?";

/* A number of decimal digits from 1 to n, or 0. */
static int
number(const char *s, int n)
{
	int value = 0, i;

	for (i = 0; s[i]; i++) {
		if (s[i] < '0' || s[i] > '9' || i == 2)
			return 0;
		value = value * 10 + (s[i] - '0');
	}
	return i > 0 && s[0] != '0' && value <= n ? value : 0;
}

GhosttyKey
key_of(const char *code, const char *key)
{
	size_t i;
	int n;
	const char *p;

	if (code[0]) {
		if (!strncmp(code, "Key", 3) && code[3] >= 'A' && code[3] <= 'Z' && !code[4])
			return GHOSTTY_KEY_A + (code[3] - 'A');
		if (!strncmp(code, "Digit", 5) && code[5] >= '0' && code[5] <= '9' && !code[6])
			return GHOSTTY_KEY_DIGIT_0 + (code[5] - '0');
		if (!strncmp(code, "Numpad", 6) && code[6] >= '0' && code[6] <= '9' && !code[7])
			return GHOSTTY_KEY_NUMPAD_0 + (code[6] - '0');
		if (code[0] == 'F' && (n = number(code + 1, 25)))
			return GHOSTTY_KEY_F1 + (n - 1);
		for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
			if (!strcmp(code, codes[i].name))
				return codes[i].key;
		}
		return GHOSTTY_KEY_UNIDENTIFIED;
	}
	/* No code: the key by its meaning. A named key is named as its
	 * code is, and a character is the key that enters it on a US
	 * layout. */
	if (key[0] && !key[1]) {
		if (key[0] >= 'a' && key[0] <= 'z')
			return GHOSTTY_KEY_A + (key[0] - 'a');
		if (key[0] >= 'A' && key[0] <= 'Z')
			return GHOSTTY_KEY_A + (key[0] - 'A');
		if (key[0] == ' ')
			return GHOSTTY_KEY_SPACE;
		if ((p = strchr(us_plain, key[0])) != NULL && *p != '\\')
			return GHOSTTY_KEY_BACKQUOTE + (GhosttyKey)(p - us_plain);
		if ((p = strchr(us_shift, key[0])) != NULL && *p != '|')
			return GHOSTTY_KEY_BACKQUOTE + (GhosttyKey)(p - us_shift);
		if (key[0] == '\\')
			return GHOSTTY_KEY_BACKSLASH;
		if (key[0] == '|')
			return GHOSTTY_KEY_BACKSLASH;
		return GHOSTTY_KEY_UNIDENTIFIED;
	}
	if (key[0] == 'F' && (n = number(key + 1, 25)))
		return GHOSTTY_KEY_F1 + (n - 1);
	for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
		if (!strcmp(key, codes[i].name))
			return codes[i].key;
	}
	return GHOSTTY_KEY_UNIDENTIFIED;
}

uint32_t
key_unshifted(GhosttyKey key)
{
	if (key >= GHOSTTY_KEY_BACKQUOTE && key <= GHOSTTY_KEY_SLASH) {
		char c = us_plain[key - GHOSTTY_KEY_BACKQUOTE];
		/* The keys of other layouts that a US keyboard does not have. */
		if (key == GHOSTTY_KEY_INTL_BACKSLASH || key == GHOSTTY_KEY_INTL_RO ||
		    key == GHOSTTY_KEY_INTL_YEN)
			return 0;
		return (unsigned char)c;
	}
	if (key == GHOSTTY_KEY_SPACE)
		return ' ';
	if (key >= GHOSTTY_KEY_NUMPAD_0 && key <= GHOSTTY_KEY_NUMPAD_9)
		return '0' + (key - GHOSTTY_KEY_NUMPAD_0);
	return 0;
}

/* The one code point of a UTF-8 string, or 0 if it has more or none. */
static uint32_t
single(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	uint32_t c;
	int more, i;

	if (p[0] < 0x80)
		return p[0] && !p[1] ? p[0] : 0;
	if ((p[0] & 0xe0) == 0xc0) {
		c = p[0] & 0x1f;
		more = 1;
	} else if ((p[0] & 0xf0) == 0xe0) {
		c = p[0] & 0x0f;
		more = 2;
	} else if ((p[0] & 0xf8) == 0xf0) {
		c = p[0] & 0x07;
		more = 3;
	} else {
		return 0;
	}
	for (i = 1; i <= more; i++) {
		if ((p[i] & 0xc0) != 0x80)
			return 0;
		c = c << 6 | (p[i] & 0x3f);
	}
	return p[more + 1] ? 0 : c;
}

/*
 * Control with [, I, or M, as st and xterm send them, while the program
 * has not asked for the Kitty keyboard protocol: ESC, Tab, and CR. An
 * iPad's keyboard, such as Logitech's Combo Touch, has no Escape key,
 * and Control and [ is its Escape. Ghostty sends CSI u for these in
 * every mode; with the Kitty keyboard protocol, under any of its flags,
 * so does this terminal, since the program then reads them. Returns the
 * number of bytes written, or 0 for any other key.
 */
static size_t
key_legacy(GhosttyTerminal terminal, const viewwire_v1_KeyEvent *e, GhosttyKey key, uint8_t *buf,
           size_t cap)
{
	GhosttyKittyKeyFlags flags = 0;
	uint8_t byte;

	if (!e->control || e->shift || e->alt || e->meta || cap < 1 ||
	    e->phase != viewwire_v1_KeyEvent_Phase_PHASE_DOWN)
		return 0;
	if (key == GHOSTTY_KEY_BRACKET_LEFT)
		byte = 0x1b;
	else if (key == GHOSTTY_KEY_I)
		byte = 0x09;
	else if (key == GHOSTTY_KEY_M)
		byte = 0x0d;
	else
		return 0;
	if (ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_KITTY_KEYBOARD_FLAGS, &flags) !=
	        GHOSTTY_SUCCESS ||
	    flags != GHOSTTY_KITTY_KEY_DISABLED)
		return 0;
	buf[0] = byte;
	return 1;
}

size_t
key_encode(GhosttyTerminal terminal, const viewwire_v1_KeyEvent *e, uint8_t *buf, size_t cap)
{
	static GhosttyKeyEncoder encoder;
	static GhosttyKeyEvent event;
	GhosttyKey key;
	GhosttyMods mods = 0;
	GhosttyString text = { NULL, 0 };
	uint32_t unshifted, c;
	size_t written = 0;

	if (!encoder && (ghostty_key_encoder_new(NULL, &encoder) != GHOSTTY_SUCCESS ||
	                 ghostty_key_event_new(NULL, &event) != GHOSTTY_SUCCESS))
		die("cannot make a key encoder\n");
	/* The modes the program in the terminal asked for. */
	ghostty_key_encoder_set_from_terminal(encoder, terminal);

	key = key_of(e->code, e->key);
	if ((written = key_legacy(terminal, e, key, buf, cap)))
		return written;
	if (e->shift)
		mods |= GHOSTTY_MODS_SHIFT;
	if (e->control)
		mods |= GHOSTTY_MODS_CTRL;
	if (e->alt)
		mods |= GHOSTTY_MODS_ALT;
	if (e->meta)
		mods |= GHOSTTY_MODS_SUPER;
	/* A digit from the keypad is one that Num Lock lets through. */
	if (key >= GHOSTTY_KEY_NUMPAD_0 && key <= GHOSTTY_KEY_NUMPAD_DECIMAL && e->text[0])
		mods |= GHOSTTY_MODS_NUM_LOCK;

	/*
	 * The text the key enters, before Control or Meta change it. The
	 * display sends none while Control or Meta is held, so the key's
	 * character is the text then, as X11 or a toolkit would give it.
	 */
	if (e->text[0]) {
		text.ptr = (const uint8_t *)e->text;
		text.len = strlen(e->text);
	} else if ((e->control || e->meta) && (c = single(e->key)) >= 0x20 && c != 0x7f) {
		text.ptr = (const uint8_t *)e->key;
		text.len = strlen(e->key);
	}
	unshifted = key_unshifted(key);
	if (!unshifted && (c = single(e->key)) >= 0x20 && c != 0x7f)
		unshifted = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;

	ghostty_key_event_set_key(event, key);
	ghostty_key_event_set_action(event,
		e->phase == viewwire_v1_KeyEvent_Phase_PHASE_UP ? GHOSTTY_KEY_ACTION_RELEASE :
		e->repeat ? GHOSTTY_KEY_ACTION_REPEAT : GHOSTTY_KEY_ACTION_PRESS);
	ghostty_key_event_set_mods(event, mods);
	/* Shift is what made a character of the text that is not the
	 * unshifted one: the layout took it. */
	ghostty_key_event_set_consumed_mods(event,
		text.len && e->shift && single(e->text) != unshifted ? GHOSTTY_MODS_SHIFT : 0);
	ghostty_key_event_set_utf8(event, text);
	ghostty_key_event_set_unshifted_codepoint(event, unshifted);

	if (ghostty_key_encoder_encode(encoder, event, buf, cap, &written) != GHOSTTY_SUCCESS)
		return 0;
	return written;
}
