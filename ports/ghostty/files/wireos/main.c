/*
 * The ViewWire front end of libghostty-vt: a terminal for WireOS.
 *
 * Standard input is the socket to the display. The program starts the
 * user's shell on a PTY, gives what the shell writes to libghostty-vt,
 * shows the terminal's screen as layers (screen.c), and gives the
 * display's keys to the shell as libghostty-vt encodes them (keys.c).
 * There is no window, no font, and no pixel here: the display draws the
 * text with its own fonts.
 */
#define _XOPEN_SOURCE 600
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "ghostty-vw.h"

/* What the terminal says it is to a program that asks (XTVERSION). */
#define NAME "ghostty-vw (libghostty-vt 1.1.0)"

/* Drawing waits this long for more of the shell's output, and at most
 * this long in all, in milliseconds, as st's minlatency and maxlatency. */
#define MIN_LATENCY 2
#define MAX_LATENCY 33
/* A program may hold the screen (synchronized output) this long. */
#define HOLD_MS 1000
/* Bytes that may wait for the display before drawing waits too. */
#define BACKLOG (256 * 1024)
/* Lines of scrollback that libghostty-vt keeps, about. */
#define SCROLLBACK_LINES 10000

vw_conn conn;

static void reap(void);

static GhosttyTerminal term;
static int ptyfd = -1;
static pid_t shell = -1;
static Grid grid;
static float vw, vh;           /* the viewport */
static int keyboard;           /* whether a soft keyboard is up below it */
static viewwire_v1_Capabilities caps;
static int hascaps;
/* The system channel, if the app was given one, and the settings that
 * its menu sets. */
static ws_channel sys;
static int hassys;
static Settings settings;

/* Bytes waiting for the PTY to take them. */
static uint8_t *ptyout;
static size_t ptylen, ptycap;

/* A render hold: the screen as it was when the program began one. */
static int held;
static struct timespec heldsince;

void
die(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	exit(1);
}

static double
since(struct timespec a, struct timespec b)
{
	return (b.tv_sec - a.tv_sec) * 1E3 + (b.tv_nsec - a.tv_nsec) / 1E6;
}

void
pty_send(const void *data, size_t len)
{
	uint8_t *grown;

	if (ptyfd < 0 || len == 0)
		return;
	/* A shell that reads nothing for megabytes loses what it did not
	 * read, rather than the terminal its memory. */
	if (ptylen + len > 16u * 1024 * 1024)
		return;
	if (ptylen + len > ptycap) {
		size_t want = ptycap ? ptycap : 4096;
		while (want < ptylen + len)
			want *= 2;
		grown = realloc(ptyout, want);
		if (!grown)
			die("out of memory\n");
		ptyout = grown;
		ptycap = want;
	}
	memcpy(ptyout + ptylen, data, len);
	ptylen += len;
}

static void
pty_flush(void)
{
	ssize_t n;

	while (ptylen > 0) {
		n = write(ptyfd, ptyout, ptylen);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno != EAGAIN && errno != EWOULDBLOCK)
				ptylen = 0;
			return;
		}
		memmove(ptyout, ptyout + n, ptylen - (size_t)n);
		ptylen -= (size_t)n;
	}
}

/* The display is gone, or the shell: the terminal ends, and with it
 * what the shell started. */
static void
finish(void)
{
	if (shell > 0) {
		kill(-shell, SIGHUP);
		kill(shell, SIGHUP);
	}
	exit(0);
}

/* Starts the user's shell on a new PTY of the grid's size. */
static void
spawn(void)
{
	struct winsize ws = { 0 };
	struct passwd *pw;
	const char *sh = "/bin/sh", *pts;
	int slave, flags;

	ws.ws_col = (unsigned short)grid.cols;
	ws.ws_row = (unsigned short)grid.rows;
	ws.ws_xpixel = (unsigned short)(grid.cols * grid.cw);
	ws.ws_ypixel = (unsigned short)(grid.rows * grid.ch);
	if ((ptyfd = posix_openpt(O_RDWR | O_NOCTTY)) < 0 || grantpt(ptyfd) < 0 ||
	    unlockpt(ptyfd) < 0 || !(pts = ptsname(ptyfd)))
		die("cannot open a PTY: %s\n", strerror(errno));
	if ((pw = getpwuid(getuid())) && pw->pw_shell[0])
		sh = pw->pw_shell;
	/* Opened here, not in the child: until a slave is open, reading
	 * the master fails with EIO, which is how the shell's end shows. */
	if ((slave = open(pts, O_RDWR | O_NOCTTY)) < 0)
		die("cannot open %s: %s\n", pts, strerror(errno));

	switch ((shell = fork())) {
	case -1:
		die("fork failed: %s\n", strerror(errno));
		break;
	case 0:
		/* The socket to the display is standard input, which the PTY
		 * takes the place of. */
		if (conn.fd > 2)
			close(conn.fd);
		if (hassys)
			close(sys.fd);
		setsid();
		ioctl(slave, TIOCSCTTY, 0);
		ioctl(slave, TIOCSWINSZ, &ws);
		dup2(slave, 0);
		dup2(slave, 1);
		dup2(slave, 2);
		if (slave > 2)
			close(slave);
		close(ptyfd);
		signal(SIGCHLD, SIG_DFL);
		signal(SIGHUP, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		signal(SIGQUIT, SIG_DFL);
		signal(SIGTERM, SIG_DFL);
		signal(SIGALRM, SIG_DFL);
		signal(SIGPIPE, SIG_DFL);
		if (pw) {
			setenv("USER", pw->pw_name, 1);
			setenv("LOGNAME", pw->pw_name, 1);
			setenv("HOME", pw->pw_dir, 1);
		}
		setenv("SHELL", sh, 1);
		setenv("TERM", "xterm-256color", 1);
		setenv("COLORTERM", "truecolor", 1);
		setenv("TERM_PROGRAM", "ghostty-vw", 1);
		unsetenv("COLUMNS");
		unsetenv("LINES");
		execl(sh, sh, (char *)NULL);
		perror(sh);
		_exit(1);
	}
	close(slave);
	flags = fcntl(ptyfd, F_GETFL);
	fcntl(ptyfd, F_SETFL, flags | O_NONBLOCK);
	fcntl(ptyfd, F_SETFD, FD_CLOEXEC);
}

/* Reads what the shell wrote; returns whether there was any. */
static int
pty_read(void)
{
	uint8_t buf[65536];
	ssize_t n;
	int got = 0, total = 0;

	/* A bounded amount at a time, so that keys are not kept waiting
	 * behind a program that writes without end. */
	while (total < 1024 * 1024) {
		n = read(ptyfd, buf, sizeof(buf));
		if (n > 0) {
			ghostty_terminal_vt_write(term, buf, (size_t)n);
			got = 1;
			total += (int)n;
			continue;
		}
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
			break;
		/* EIO: every program on the PTY has ended. */
		reap();
		finish();
	}
	return got;
}

/* Fits the grid to the viewport and to the display's font. */
static void
resize(void)
{
	struct winsize ws = { 0 };
	/* The row of keys above a soft keyboard takes the bottom. */
	float bar = keybar_place(vw, vh, keyboard);
	Grid g = grid_for(vw, vh - bar, settings.font_size, hascaps ? &caps : NULL);
	int fixed = hascaps && vw_has_feature(&caps, "fixed-pitch-text");
	int boxes = fixed && vw_has_feature(&caps, "box-drawing");

	screen_resize(vw, vh, g, fixed, boxes);
	if (g.cols == grid.cols && g.rows == grid.rows && g.cw == grid.cw && g.ch == grid.ch &&
	    g.size == grid.size)
		return;
	grid = g;
	ghostty_terminal_resize(term, (uint16_t)g.cols, (uint16_t)g.rows, (uint32_t)(g.cw + 0.5f),
	                        (uint32_t)(g.ch + 0.5f));
	if (ptyfd >= 0) {
		ws.ws_col = (unsigned short)g.cols;
		ws.ws_row = (unsigned short)g.rows;
		ws.ws_xpixel = (unsigned short)(g.cols * g.cw);
		ws.ws_ypixel = (unsigned short)(g.rows * g.ch);
		ioctl(ptyfd, TIOCSWINSZ, &ws);
	}
}

/* --- What libghostty-vt asks of a front end --- */

static void
on_write_pty(GhosttyTerminal t, void *userdata, const uint8_t *data, size_t len)
{
	(void)t;
	(void)userdata;
	pty_send(data, len);
}

static bool
on_size(GhosttyTerminal t, void *userdata, GhosttySizeReportSize *out)
{
	(void)t;
	(void)userdata;
	out->rows = (uint16_t)grid.rows;
	out->columns = (uint16_t)grid.cols;
	out->cell_width = (uint32_t)(grid.cw + 0.5f);
	out->cell_height = (uint32_t)(grid.ch + 0.5f);
	return true;
}

static GhosttyString
on_xtversion(GhosttyTerminal t, void *userdata)
{
	GhosttyString name = { (const uint8_t *)NAME, sizeof(NAME) - 1 };

	(void)t;
	(void)userdata;
	return name;
}

static void
on_render_hold(GhosttyTerminal t, void *userdata, bool on)
{
	(void)userdata;
	if (on) {
		/* The screen the program wants left as it is, meanwhile. */
		screen_draw(t, 1);
		clock_gettime(CLOCK_MONOTONIC, &heldsince);
	}
	held = on;
}

/* --- The settings --- */

/* Applies what changed in the settings; returns whether anything did. */
static int
changed(int what)
{
	if (what & CHANGED_FONT)
		resize();
	if (what & CHANGED_THEME) {
		/* Colors only: every row is compared, and what is sent is
		 * the colors that changed, not the text. */
		theme_apply(term, &settings.colors);
		screen_recolor();
	}
	if (what && hassys)
		settings_menu(&sys, &settings);
	return what != CHANGED_NOTHING;
}

/* Reads the system channel and handles its events; returns whether
 * any changed what is drawn. */
static int
system_receive(void)
{
	ws_event event;
	int got = 0, state, what;

	state = ws_read(&sys);
	while (ws_next_event(&sys, &event)) {
		if (!strcmp(event.method, "menu.picked")) {
			what = settings_pick(&settings, event.id);
			/* The user's settings are what the menu set, for the next
			 * Terminal and the Settings app. */
			settings_publish(&sys, &settings, what);
			got |= changed(what);
		} else {
			got |= changed(settings_changed(&settings, &event));
		}
	}
	if (state != 1) {
		/* The service is gone, or said what it does not say: the
		 * terminal goes on without a menu. */
		hassys = 0;
		close(sys.fd);
		ws_free(&sys);
	}
	return got;
}

/* --- The display's events --- */

/* Milliseconds on the monotonic clock, for the row of keys. */
static double
now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1E3 + t.tv_nsec / 1E6;
}

/* Returns whether the event may have changed what is to be drawn. */
static int
handle(const viewwire_v1_DisplayToApp *event)
{
	viewwire_v1_KeyEvent key;
	uint8_t buf[256];
	size_t n;
	int what, mine;

	switch (event->which_body) {
	case viewwire_v1_DisplayToApp_viewport_tag:
		if (event->body.viewport.width < 1 || event->body.viewport.height < 1)
			return 0;
		vw = event->body.viewport.width;
		vh = event->body.viewport.height;
		keyboard = event->body.viewport.soft_keyboard;
		resize();
		return 1;
	case viewwire_v1_DisplayToApp_capabilities_tag:
		caps = event->body.capabilities;
		hascaps = 1;
		mouse_capabilities(&caps);
		if (vw >= 1)
			resize();
		return 1;
	case viewwire_v1_DisplayToApp_key_tag:
		/* With a system channel the service takes the shortcuts of
		 * the menu, with the modifier of the display's platform. */
		if (!hassys && settings_shortcut(&settings, &event->body.key, &what))
			return changed(what);
		/* With the modifiers of the row of keys that are on. */
		key = event->body.key;
		keybar_apply(&key);
		n = key_encode(term, &key, buf, sizeof(buf));
		if (n) {
			pty_send(buf, n);
			mouse_typed(term);
		}
		return n > 0;
	case viewwire_v1_DisplayToApp_pointer_tag:
		mine = keybar_pointer(term, &event->body.pointer, now_ms());
		if (mine != KEYBAR_NOT_MINE)
			return mine;
		return mouse_pointer(term, grid, &event->body.pointer);
	case viewwire_v1_DisplayToApp_wheel_tag:
		return mouse_wheel(term, grid, &event->body.wheel);
	default:
		return 0;
	}
}

/* Reads the socket and handles its events; returns whether any was. */
static int
receive(void)
{
	viewwire_v1_DisplayToApp event;
	int got = 0, state;

	state = vw_read(&conn);
	while (vw_next_event(&conn, &event))
		got |= handle(&event);
	if (state != 1 || vw_failed(&conn))
		finish();
	return got;
}

/* The shell ended: poll is interrupted, and the loop finds out. */
static void
sigchld(int sig)
{
	(void)sig;
}

static void
reap(void)
{
	if (shell > 0 && waitpid(shell, NULL, WNOHANG) == shell) {
		/* What the shell left running goes with it, as with st. */
		kill(-shell, SIGHUP);
		shell = -1;
		finish();
	}
}

static void
setup(void)
{
	size_t lines = SCROLLBACK_LINES;
	GhosttyTerminalModeConfig blinking;

	if (ghostty_terminal_new(NULL, &term, 80, 24) != GHOSTTY_SUCCESS)
		die("cannot make a terminal\n");
	ghostty_terminal_set(term, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, &lines);
	ghostty_terminal_set(term, GHOSTTY_TERMINAL_OPT_WRITE_PTY, (const void *)on_write_pty);
	ghostty_terminal_set(term, GHOSTTY_TERMINAL_OPT_SIZE, (const void *)on_size);
	ghostty_terminal_set(term, GHOSTTY_TERMINAL_OPT_XTVERSION, (const void *)on_xtversion);
	ghostty_terminal_set(term, GHOSTTY_TERMINAL_OPT_RENDER_HOLD, (const void *)on_render_hold);
	theme_apply(term, &settings.colors);
	/* The cursor blinks until a program says otherwise, as Ghostty's
	 * does when cursor-style-blink is not set. */
	blinking.mode = GHOSTTY_MODE_CURSOR_BLINKING;
	blinking.value = true;
	ghostty_terminal_set(term, GHOSTTY_TERMINAL_OPT_MODE, &blinking);
}

static void
run(void)
{
	viewwire_v1_DisplayToApp event;
	struct pollfd fds[3];
	struct timespec now, trigger = { 0, 0 };
	int state, drawing = 0, timeout = -1, xev, input, wait, repeat;

	/* Waiting for the viewport, which the display sends first, and
	 * the capabilities, which it sends right after. */
	for (state = 1; vw < 1 || !hascaps;) {
		while (vw_next_event(&conn, &event)) {
			if (event.which_body == viewwire_v1_DisplayToApp_viewport_tag &&
			    event.body.viewport.width >= 1 && event.body.viewport.height >= 1) {
				vw = event.body.viewport.width;
				vh = event.body.viewport.height;
				keyboard = event.body.viewport.soft_keyboard;
			} else if (event.which_body == viewwire_v1_DisplayToApp_capabilities_tag) {
				caps = event.body.capabilities;
				hascaps = 1;
			}
		}
		if (state != 1 || vw_failed(&conn))
			exit(state == 0 ? 0 : 1);
		if (vw >= 1 && hascaps)
			break;
		fds[0].fd = conn.fd;
		fds[0].events = POLLIN;
		/* A display older than capabilities sends none: the viewport
		 * alone will do after a moment. */
		if (poll(fds, 1, vw >= 1 ? 200 : -1) == 0)
			break;
		state = vw_read(&conn);
	}

	setup();
	mouse_setup();
	mouse_capabilities(hascaps ? &caps : NULL);
	screen_setup(term, keybar_setup());
	resize();
	spawn();
	screen_draw(term, 1);
	if (hassys)
		settings_menu(&sys, &settings);

	for (;;) {
		keybar_draw();
		vw_commit(&conn);
		if (vw_flush(&conn) < 0)
			finish();
		pty_flush();
		if (hassys && ws_flush(&sys) < 0) {
			hassys = 0;
			close(sys.fd);
			ws_free(&sys);
		}
		fds[0].fd = conn.fd;
		fds[0].events = POLLIN | (vw_pending(&conn) ? POLLOUT : 0);
		fds[1].fd = ptyfd;
		fds[1].events = POLLIN | (ptylen ? POLLOUT : 0);
		/* A negative descriptor is not polled. */
		fds[2].fd = hassys ? sys.fd : -1;
		fds[2].events = POLLIN | (hassys && ws_pending(&sys) ? POLLOUT : 0);
		fds[2].revents = 0;
		/* A key of the row that is held repeats. */
		wait = timeout;
		repeat = keybar_timeout(now_ms());
		if (repeat >= 0 && (wait < 0 || repeat < wait))
			wait = repeat;
		if (poll(fds, 3, wait) < 0) {
			if (errno != EINTR)
				die("poll failed: %s\n", strerror(errno));
			reap();
			continue;
		}
		clock_gettime(CLOCK_MONOTONIC, &now);

		input = 0;
		if (fds[1].revents & (POLLIN | POLLHUP | POLLERR))
			input = pty_read();
		xev = 0;
		if (fds[0].revents & (POLLIN | POLLHUP | POLLERR))
			xev = receive();
		if ((fds[0].revents & POLLOUT) && vw_flush(&conn) < 0)
			finish();
		if (hassys && (fds[2].revents & (POLLIN | POLLHUP | POLLERR)))
			xev |= system_receive();
		xev |= keybar_tick(term, now_ms());

		/* As st does: wait a little for more, so that what arrives
		 * together is drawn once, but never longer than MAX_LATENCY. */
		if (input || xev) {
			if (!drawing) {
				trigger = now;
				drawing = 1;
			}
			timeout = (int)((MAX_LATENCY - since(trigger, now)) / MAX_LATENCY * MIN_LATENCY);
			if (timeout > 0)
				continue;
		}
		if (!drawing) {
			timeout = -1;
			continue;
		}
		/* A display that is behind is not sent more: the terminal goes
		 * on, and what it shows by then is drawn once. */
		if (vw_pending(&conn) > BACKLOG) {
			timeout = MAX_LATENCY;
			continue;
		}
		if (held && since(heldsince, now) >= HOLD_MS) {
			GhosttyTerminalModeConfig off;
			off.mode = GHOSTTY_MODE_SYNCHRONIZED_OUTPUT;
			off.value = false;
			ghostty_terminal_set(term, GHOSTTY_TERMINAL_OPT_MODE, &off);
			held = 0;
		}
		screen_draw(term, !held);
		if (vw_commit(&conn) < 0)
			die("the display does not take what is drawn\n");
		drawing = 0;
		timeout = held ? HOLD_MS : -1;
	}
}

int
main(int argc, char *argv[])
{
	struct passwd *pw;
	struct sigaction sa;

	if (argc > 1 && !strcmp(argv[1], "-v")) {
		fprintf(stderr, "%s\n", NAME);
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = sigchld;
	sigaction(SIGCHLD, &sa, NULL);

	/*
	 * The sandbox starts an app with no environment. What a shell and
	 * its programs expect is set here, unless it is set already.
	 */
	setenv("LANG", "C.UTF-8", 0);
	setenv("PATH", "/usr/local/bin:/usr/bin:/bin", 0);
	if ((pw = getpwuid(getuid())) && pw->pw_dir[0]) {
		/* The home is all that can be written. */
		setenv("TMPDIR", pw->pw_dir, 0);
		if (chdir(pw->pw_dir) < 0)
			fprintf(stderr, "%s: %s: %s\n", argv[0], pw->pw_dir, strerror(errno));
	}

	vw_init(&conn, STDIN_FILENO);
	/* Descriptor 3 is the system channel when WireOS gave the app a
	 * permission; otherwise it is closed, or something else of the
	 * program that started this one, and is left alone. */
	settings_themes(THEME_DIR);
	settings = settings_default();
	/* The user's settings, in the home, where WireOS put them. */
	settings_config(&settings, CONFIG_PATH);
	hassys = ws_open(&sys, WS_DESCRIPTOR) == 0;
	run();
	return 0;
}
