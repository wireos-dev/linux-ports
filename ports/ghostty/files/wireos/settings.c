/*
 * The font size and the theme, and the app's menu, which sets them.
 *
 * The menu is data that WireOS's system UI draws, sent over the system
 * channel; when the user picks an item, the launcher service says
 * which. Nothing is kept: the home is a tmpfs, and the next Terminal
 * starts with the defaults again.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ghostty-vw.h"

/*
 * The themes: Ghostty's default colors first, which are no file, then
 * Ghostty's theme files, A to Z. The menu shows a few that are widely
 * used, with the labels people know them by, and steps through all.
 * The system UI does not scroll a menu: with these, it is 15 items,
 * some 590 logical pixels high, which an iPad's screen holds.
 */
static ThemeList list;
static const char *themedir = THEME_DIR;

static const struct {
	const char *file, *label;
} popular[] = {
	{ "Dracula", "Dracula" },
	{ "Nord", "Nord" },
	{ "iTerm2 Solarized Dark", "Solarized Dark" },
	{ "iTerm2 Solarized Light", "Solarized Light" },
	{ "Catppuccin Mocha", "Catppuccin Mocha" },
	{ "Gruvbox Dark", "Gruvbox Dark" },
	{ "TokyoNight", "Tokyo Night" },
};
#define NPOPULAR ((int)(sizeof(popular) / sizeof(popular[0])))

void
settings_themes(const char *dir)
{
	themes_free(&list);
	themedir = dir;
	themes_list(dir, &list);
}

/* How many themes there are, Ghostty's default among them. */
static int
nthemes(void)
{
	return list.n + 1;
}

static const char *
theme_name(int i)
{
	return i == 0 ? "Ghostty" : list.names[i - 1];
}

/* What groups a theme under a letter: its first byte, whatever the case. */
static int
letter(int i)
{
	return i == 0 ? -1 : (unsigned char)tolower((unsigned char)list.names[i - 1][0]);
}

/* The first theme of the group that i is in. */
static int
group_start(int i)
{
	while (i > 0 && letter(i - 1) == letter(i))
		i--;
	return i;
}

static int
next_letter(int i)
{
	int n = nthemes(), j = (i + 1) % n;

	while (j != i && letter(j) == letter(i))
		j = (j + 1) % n;
	return j;
}

static int
previous_letter(int i)
{
	int n = nthemes();

	return group_start((group_start(i) - 1 + n) % n);
}

Settings
settings_default(void)
{
	Settings settings;

	memset(&settings, 0, sizeof(settings));
	settings.font_size = FONT_DEFAULT;
	return settings;
}

/* Makes theme i the one in use, reading its file. A file that cannot be
 * read, or that sets nothing, gives Ghostty's default colors. */
static int
theme(Settings *settings, int i)
{
	if (i < 0 || i >= nthemes() || i == settings->theme)
		return CHANGED_NOTHING;
	settings->theme = i;
	if (i == 0 || theme_read(themedir, theme_name(i), &settings->colors) < 0)
		memset(&settings->colors, 0, sizeof(settings->colors));
	return CHANGED_THEME;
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
	const char *n;
	int i = settings->theme, total = nthemes();

	if (!strcmp(id, "font.larger"))
		return font(settings, settings->font_size + 1);
	if (!strcmp(id, "font.smaller"))
		return font(settings, settings->font_size - 1);
	if (!strcmp(id, "font.default"))
		return font(settings, FONT_DEFAULT);
	if (!strcmp(id, "theme.next"))
		return theme(settings, (i + 1) % total);
	if (!strcmp(id, "theme.previous"))
		return theme(settings, (i - 1 + total) % total);
	if (!strcmp(id, "theme.next-letter"))
		return theme(settings, next_letter(i));
	if (!strcmp(id, "theme.previous-letter"))
		return theme(settings, previous_letter(i));
	/* theme.N, N in decimal with no leading zero. */
	if (strncmp(id, "theme.", 6))
		return CHANGED_NOTHING;
	n = id + 6;
	if (!*n || strlen(n) > 5 || strspn(n, "0123456789") != strlen(n) || (n[0] == '0' && n[1]))
		return CHANGED_NOTHING;
	return theme(settings, atoi(n));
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
	ws_entry sizes[3], looks[NPOPULAR + 1], steps[4], menu[3];
	char heading[32], current[80], position[48], ids[NPOPULAR + 1][24];
	char labels[4][80];
	int i, k, n = 0, cur = settings->theme, total = nthemes();
	static const char *const step_ids[4] = {
		"theme.next", "theme.previous", "theme.next-letter", "theme.previous-letter",
	};
	static const char *const step_labels[4] = { "Next", "Previous", "Next Letter", "Previous Letter" };
	int targets[4];

	memset(sizes, 0, sizeof(sizes));
	sizes[0].id = "font.larger";
	sizes[0].label = "Larger";
	sizes[0].enabled = settings->font_size < FONT_MAX;
	/* Picked by the service with Ctrl, or Cmd on a Mac, as in Ghostty. */
	sizes[0].shortcuts[0] = "=";
	sizes[0].shortcuts[1] = "+";
	sizes[1].id = "font.smaller";
	sizes[1].label = "Smaller";
	sizes[1].enabled = settings->font_size > FONT_MIN;
	sizes[1].shortcuts[0] = "-";
	sizes[2].id = "font.default";
	sizes[2].label = "Default";
	sizes[2].enabled = settings->font_size != FONT_DEFAULT;
	sizes[2].shortcuts[0] = "0";

	/* Ghostty's default, and the popular themes the image has. */
	memset(looks, 0, sizeof(looks));
	for (k = -1; k < NPOPULAR; k++) {
		i = k < 0 ? 0 : themes_find(&list, popular[k].file) + 1;
		if (k >= 0 && i == 0)
			continue;
		snprintf(ids[n], sizeof(ids[n]), "theme.%d", i);
		looks[n].id = ids[n];
		looks[n].label = k < 0 ? "Ghostty" : popular[k].label;
		looks[n].checked = cur == i;
		looks[n].enabled = 1;
		n++;
	}

	/* Every theme, a step at a time, each item naming where it goes. */
	targets[0] = (cur + 1) % total;
	targets[1] = (cur - 1 + total) % total;
	targets[2] = next_letter(cur);
	targets[3] = previous_letter(cur);
	memset(steps, 0, sizeof(steps));
	for (k = 0; k < 4; k++) {
		snprintf(labels[k], sizeof(labels[k]), "%s: %s", step_labels[k], theme_name(targets[k]));
		steps[k].id = step_ids[k];
		steps[k].label = labels[k];
		steps[k].enabled = 1;
	}

	memset(menu, 0, sizeof(menu));
	/* Its size is said in the heading, as a whole number. */
	snprintf(heading, sizeof(heading), "Font Size: %d", (int)settings->font_size);
	menu[0].label = heading;
	menu[0].items = sizes;
	menu[0].nitems = 3;
	snprintf(current, sizeof(current), "Theme: %s", theme_name(cur));
	menu[1].label = current;
	menu[1].radio = 1;
	menu[1].items = looks;
	menu[1].nitems = (size_t)n;
	snprintf(position, sizeof(position), "All Themes: %d of %d", cur + 1, total);
	menu[2].label = position;
	menu[2].items = steps;
	menu[2].nitems = 4;
	return ws_menu_set(ch, menu, total > 1 ? 3 : 2);
}
