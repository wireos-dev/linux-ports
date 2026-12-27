/*
 * The font size and the theme, and the app's menu, which sets them.
 *
 * The menu is data that WireOS's system UI draws, sent over the system
 * channel; when the user picks an item, the launcher service says
 * which. Nothing is kept: the home is a tmpfs, and the next Terminal
 * starts with the defaults again.
 */
#include <stdio.h>
#include <string.h>

#include "ghostty-vw.h"

/* Palettes as their authors give them, the 16 colors of the ANSI
 * palette in order: black, red, green, yellow, blue, magenta, cyan,
 * white, then the bright ones. */
static const uint32_t dracula[16] = {
	0x21222c, 0xff5555, 0x50fa7b, 0xf1fa8c, 0xbd93f9, 0xff79c6, 0x8be9fd, 0xf8f8f2,
	0x6272a4, 0xff6e6e, 0x69ff94, 0xffffa5, 0xd6acff, 0xff92df, 0xa4ffff, 0xffffff,
};
static const uint32_t nord[16] = {
	0x3b4252, 0xbf616a, 0xa3be8c, 0xebcb8b, 0x81a1c1, 0xb48ead, 0x88c0d0, 0xe5e9f0,
	0x4c566a, 0xbf616a, 0xa3be8c, 0xebcb8b, 0x81a1c1, 0xb48ead, 0x8fbcbb, 0xeceff4,
};
static const uint32_t solarized[16] = {
	0x073642, 0xdc322f, 0x859900, 0xb58900, 0x268bd2, 0xd33682, 0x2aa198, 0xeee8d5,
	0x002b36, 0xcb4b16, 0x586e75, 0x657b83, 0x839496, 0x6c71c4, 0x93a1a1, 0xfdf6e3,
};

const Theme themes[] = {
	/* Ghostty's default colors, and libghostty-vt's palette. */
	{ "theme.ghostty", "Ghostty", 0x282c34, 0xffffff, 0xffffff, NULL },
	{ "theme.dracula", "Dracula", 0x282a36, 0xf8f8f2, 0xf8f8f2, dracula },
	{ "theme.nord", "Nord", 0x2e3440, 0xd8dee9, 0xd8dee9, nord },
	{ "theme.solarized-dark", "Solarized Dark", 0x002b36, 0x839496, 0x93a1a1, solarized },
	{ "theme.solarized-light", "Solarized Light", 0xfdf6e3, 0x657b83, 0x586e75, solarized },
};
const int nthemes = sizeof(themes) / sizeof(themes[0]);

Settings
settings_default(void)
{
	Settings settings = { FONT_DEFAULT, 0 };

	return settings;
}

static int
font(Settings *settings, float size)
{
	size = size < FONT_MIN ? FONT_MIN : size > FONT_MAX ? FONT_MAX : size;
	if (size == settings->font_size)
		return CHANGED_NOTHING;
	settings->font_size = size;
	return CHANGED_FONT;
}

int
settings_pick(Settings *settings, const char *id)
{
	int i;

	if (!strcmp(id, "font.larger"))
		return font(settings, settings->font_size + 1);
	if (!strcmp(id, "font.smaller"))
		return font(settings, settings->font_size - 1);
	if (!strcmp(id, "font.default"))
		return font(settings, FONT_DEFAULT);
	for (i = 0; i < nthemes; i++) {
		if (!strcmp(id, themes[i].id)) {
			if (settings->theme == i)
				return CHANGED_NOTHING;
			settings->theme = i;
			return CHANGED_THEME;
		}
	}
	return CHANGED_NOTHING;
}

int
settings_shortcut(Settings *settings, const viewwire_v1_KeyEvent *event, int *changed)
{
	const char *key = event->key, *code = event->code;
	const char *id;

	*changed = CHANGED_NOTHING;
	if (!event->control || event->alt || event->meta)
		return 0;
	if (!strcmp(key, "=") || !strcmp(key, "+") || !strcmp(code, "NumpadAdd"))
		id = "font.larger";
	else if (!strcmp(key, "-") || !strcmp(code, "NumpadSubtract"))
		id = "font.smaller";
	else if (!strcmp(key, "0") || !strcmp(code, "Numpad0"))
		id = "font.default";
	else
		return 0;
	if (event->phase == viewwire_v1_KeyEvent_Phase_PHASE_DOWN)
		*changed = settings_pick(settings, id);
	return 1;
}

int
settings_menu(ws_channel *ch, const Settings *settings)
{
	ws_entry sizes[3], looks[sizeof(themes) / sizeof(themes[0])], menu[2];
	char heading[32];
	int i;

	memset(sizes, 0, sizeof(sizes));
	sizes[0].id = "font.larger";
	sizes[0].label = "Larger";
	sizes[0].enabled = settings->font_size < FONT_MAX;
	sizes[1].id = "font.smaller";
	sizes[1].label = "Smaller";
	sizes[1].enabled = settings->font_size > FONT_MIN;
	sizes[2].id = "font.default";
	sizes[2].label = "Default";
	sizes[2].enabled = settings->font_size != FONT_DEFAULT;
	memset(looks, 0, sizeof(looks));
	for (i = 0; i < nthemes; i++) {
		looks[i].id = themes[i].id;
		looks[i].label = themes[i].name;
		looks[i].checked = settings->theme == i;
		looks[i].enabled = 1;
	}
	memset(menu, 0, sizeof(menu));
	/* Its size is said in the heading, as a whole number. */
	snprintf(heading, sizeof(heading), "Font Size: %d", (int)settings->font_size);
	menu[0].label = heading;
	menu[0].items = sizes;
	menu[0].nitems = 3;
	menu[1].label = "Theme";
	menu[1].radio = 1;
	menu[1].items = looks;
	menu[1].nitems = (size_t)nthemes;
	return ws_menu_set(ch, menu, 2);
}
