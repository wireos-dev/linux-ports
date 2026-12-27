/*
 * Ghostty's theme files, as Ghostty installs them: the themes of
 * iTerm2-Color-Schemes, one file for each theme, named for it, in
 * THEME_DIR of the image.
 *
 * A file is lines of `key = value`, as Ghostty's configuration is:
 *
 *   background = #282a36
 *   palette = 1=#ff5555
 *
 * The keys read are background, foreground, cursor-color, cursor-text,
 * selection-background, selection-foreground, and palette, whose value
 * is an index from 0 to 255, '=', and a color. A color is #rrggbb or
 * #rgb, with or without the '#'. Any other key, any other value, and
 * any line that is too long or not of that form is passed over, as are
 * comments, which start with '#'.
 *
 * What is in a file is not trusted, nor are the names of the files: a
 * file is read only if it is a regular file of at most THEME_FILE_MAX
 * bytes, a name is listed only if it can be shown as a label of a menu,
 * and at most THEME_MAX are listed.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ghostty-vw.h"

static int
hexdigit(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

/* A color, #rrggbb or #rgb, the '#' optional: 0, or -1 if it is not. */
static int
color(const char *s, uint32_t *out)
{
	uint32_t value = 0;
	size_t n, i;
	int d;

	if (*s == '#')
		s++;
	n = strlen(s);
	if (n != 6 && n != 3)
		return -1;
	for (i = 0; i < n; i++) {
		if ((d = hexdigit((unsigned char)s[i])) < 0)
			return -1;
		value = n == 6 ? value << 4 | (uint32_t)d : value << 8 | (uint32_t)(d << 4 | d);
	}
	*out = value;
	return 0;
}

/* Spaces and tabs off both ends of s, in place. */
static char *
trim(char *s)
{
	char *end;

	while (*s == ' ' || *s == '\t')
		s++;
	end = s + strlen(s);
	while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
		*--end = '\0';
	return s;
}

/* One line, without its newline: 1 if it set a color, else 0. */
static int
line(char *text, ThemeColors *colors)
{
	static const struct {
		const char *key;
		unsigned bit;
	} keys[] = {
		{ "background", THEME_BACKGROUND },
		{ "foreground", THEME_FOREGROUND },
		{ "cursor-color", THEME_CURSOR },
		{ "cursor-text", THEME_CURSOR_TEXT },
		{ "selection-background", THEME_SELECTION_BACKGROUND },
		{ "selection-foreground", THEME_SELECTION_FOREGROUND },
	};
	uint32_t *fields[] = {
		&colors->background, &colors->foreground, &colors->cursor,
		&colors->cursor_text, &colors->selection_background, &colors->selection_foreground,
	};
	char *key, *value, *eq, *index;
	size_t n, i;
	uint32_t c;
	long slot;

	key = trim(text);
	if (!*key || *key == '#' || !(eq = strchr(key, '=')))
		return 0;
	*eq = '\0';
	key = trim(key);
	value = trim(eq + 1);
	/* A value may be quoted, as in Ghostty's configuration. */
	n = strlen(value);
	if (n >= 2 && value[0] == '"' && value[n - 1] == '"') {
		value[n - 1] = '\0';
		value++;
	}
	if (!strcmp(key, "palette")) {
		if (!(eq = strchr(value, '=')))
			return 0;
		*eq = '\0';
		index = trim(value);
		n = strlen(index);
		if (n < 1 || n > 3 || strspn(index, "0123456789") != n)
			return 0;
		slot = strtol(index, NULL, 10);
		if (slot > 255 || color(trim(eq + 1), &c) < 0)
			return 0;
		colors->palette[slot] = c;
		colors->palette_set[slot] = 1;
		return 1;
	}
	for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		if (!strcmp(key, keys[i].key)) {
			if (color(value, &c) < 0)
				return 0;
			*fields[i] = c;
			colors->has |= keys[i].bit;
			return 1;
		}
	}
	return 0;
}

int
theme_parse(const char *text, size_t len, ThemeColors *colors)
{
	char buf[THEME_LINE_MAX + 1];
	const char *p = text, *end = text + len, *nl;
	size_t n;
	int count = 0;

	memset(colors, 0, sizeof(*colors));
	while (p < end) {
		nl = memchr(p, '\n', (size_t)(end - p));
		n = (size_t)((nl ? nl : end) - p);
		/* A line too long, or with a NUL in it, is no setting. */
		if (n <= THEME_LINE_MAX && !memchr(p, '\0', n)) {
			memcpy(buf, p, n);
			buf[n] = '\0';
			count += line(buf, colors);
		}
		p += n + 1;
	}
	return count;
}

int
theme_read(const char *dir, const char *name, ThemeColors *colors)
{
	char path[4096], *text;
	struct stat st;
	ssize_t got = 0;
	size_t len = 0;
	int fd;

	memset(colors, 0, sizeof(*colors));
	if (!theme_name_ok(name) || snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path))
		return -1;
	if ((fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)) < 0)
		return -1;
	if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size > THEME_FILE_MAX ||
	    !(text = malloc(THEME_FILE_MAX + 1))) {
		close(fd);
		return -1;
	}
	/* One byte more than may be read, to know a file that grew. */
	while (len <= THEME_FILE_MAX) {
		got = read(fd, text + len, THEME_FILE_MAX + 1 - len);
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			break;
		len += (size_t)got;
	}
	close(fd);
	if (len > THEME_FILE_MAX || got < 0) {
		free(text);
		return -1;
	}
	theme_parse(text, len, colors);
	free(text);
	return 0;
}

/*
 * Whether a name can be shown as it is: valid UTF-8 of at most
 * THEME_NAME_MAX bytes, not hidden, with no '/', no control character,
 * and none that reorders the text around it, which the launcher service
 * refuses in a label.
 */
int
theme_name_ok(const char *name)
{
	const unsigned char *p = (const unsigned char *)name;
	size_t n = strlen(name), i = 0;
	uint32_t c;
	int more, k;

	if (n < 1 || n > THEME_NAME_MAX || name[0] == '.' || strchr(name, '/'))
		return 0;
	while (i < n) {
		if (p[i] < 0x80) {
			c = p[i];
			more = 0;
		} else if ((p[i] & 0xe0) == 0xc0) {
			c = p[i] & 0x1f;
			more = 1;
		} else if ((p[i] & 0xf0) == 0xe0) {
			c = p[i] & 0x0f;
			more = 2;
		} else if ((p[i] & 0xf8) == 0xf0) {
			c = p[i] & 0x07;
			more = 3;
		} else {
			return 0;
		}
		if (i + (size_t)more >= n)
			return 0;
		for (k = 1; k <= more; k++) {
			if ((p[i + k] & 0xc0) != 0x80)
				return 0;
			c = c << 6 | (p[i + k] & 0x3f);
		}
		/* Overlong, a surrogate, or beyond Unicode. */
		if ((more == 1 && c < 0x80) || (more == 2 && c < 0x800) || (more == 3 && c < 0x10000) ||
		    (c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff)
			return 0;
		if (c < 0x20 || (c >= 0x7f && c <= 0x9f) || c == 0x200e || c == 0x200f ||
		    (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069))
			return 0;
		i += (size_t)more + 1;
	}
	return 1;
}

static int
byname(const void *a, const void *b)
{
	int d = strcasecmp(a, b);

	return d ? d : strcmp(a, b);
}

int
themes_list(const char *dir, ThemeList *list)
{
	DIR *d;
	struct dirent *e;
	struct stat st;
	void *grown;
	int cap = 0;

	list->names = NULL;
	list->n = 0;
	if (!(d = opendir(dir)))
		return -1;
	while ((e = readdir(d)) != NULL && list->n < THEME_MAX) {
		if (!theme_name_ok(e->d_name) || fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) < 0 ||
		    !S_ISREG(st.st_mode) || st.st_size > THEME_FILE_MAX)
			continue;
		if (list->n == cap) {
			cap = cap ? 2 * cap : 256;
			if (!(grown = realloc(list->names, (size_t)cap * sizeof(*list->names))))
				break;
			list->names = grown;
		}
		strcpy(list->names[list->n++], e->d_name);
	}
	closedir(d);
	if (list->n)
		qsort(list->names, (size_t)list->n, sizeof(*list->names), byname);
	return 0;
}

void
themes_free(ThemeList *list)
{
	free(list->names);
	list->names = NULL;
	list->n = 0;
}

int
themes_find(const ThemeList *list, const char *name)
{
	int i;

	for (i = 0; i < list->n; i++) {
		if (!strcmp(list->names[i], name))
			return i;
	}
	return -1;
}
