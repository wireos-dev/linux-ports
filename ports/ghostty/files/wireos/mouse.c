/*
 * The display's pointer and wheel, as Ghostty's surface handles them:
 * reported to the program when it asked for mouse reporting, else a
 * selection by the primary button, and the wheel scrolling the
 * viewport through the scrollback, or sending the cursor keys in the
 * alternate screen.
 *
 * libghostty-vt does the work: its mouse encoder writes the reports in
 * the format and for the events that the terminal's modes say, its
 * selection gesture turns presses and drags into a selection of cells,
 * words, or lines, and the terminal scrolls its own viewport. What is
 * here maps the display's logical pixels onto the grid.
 *
 * Positions are given to libghostty-vt on a grid of whole pixels, one
 * cell being the cell's width and height rounded: the display's cell
 * may be a fraction of a pixel, and libghostty-vt takes whole ones.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ghostty-vw.h"
#include "input.h"

/* Logical pixels that a press must move before it drags a selection:
 * a finger moves a few during a tap, and a tap that crossed into the
 * next cell selected it. The display's own line for a finger's tap,
 * which brings up the keyboard, so that such a tap selects nothing;
 * TAP_SLOP_FALLBACK from a display that does not say. A mouse gets it
 * too, since the protocol does not say which pointer pressed; a
 * selection of one cell is then a drag across more than one. */
static float select_slop = TAP_SLOP_FALLBACK;

static GhosttyMouseEncoder encoder;
static GhosttyMouseEvent mouse;
static GhosttySelectionGesture gesture;
static GhosttySelectionGestureEvent press, drag, release;
/* Whether the primary button is selecting, from its press to its
 * release; and the wheel's lines not yet scrolled, below one. */
static int selecting;
static double pending_x, pending_y;
/* Where the selecting press went down, and whether it has moved past
 * select_slop since. */
static double press_x, press_y;
static int dragged;

void
mouse_capabilities(const viewwire_v1_Capabilities *caps)
{
	select_slop = vw_touch_tap_slop(caps, TAP_SLOP_FALLBACK);
}

float
mouse_slop(void)
{
	return select_slop;
}

void
mouse_setup(void)
{
	bool on = true;

	if (ghostty_mouse_encoder_new(NULL, &encoder) != GHOSTTY_SUCCESS ||
	    ghostty_mouse_event_new(NULL, &mouse) != GHOSTTY_SUCCESS ||
	    ghostty_selection_gesture_new(NULL, &gesture) != GHOSTTY_SUCCESS ||
	    ghostty_selection_gesture_event_new(NULL, &press, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS) != GHOSTTY_SUCCESS ||
	    ghostty_selection_gesture_event_new(NULL, &drag, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG) != GHOSTTY_SUCCESS ||
	    ghostty_selection_gesture_event_new(NULL, &release, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE) != GHOSTTY_SUCCESS)
		die("cannot make the mouse encoder\n");
	/* Motion within a cell is not reported, as xterm and Ghostty do. */
	ghostty_mouse_encoder_set(encoder, GHOSTTY_MOUSE_ENCODER_OPT_TRACK_LAST_CELL, &on);
}

/* A cell in whole pixels. */
static uint32_t
whole(float v)
{
	return v < 1 ? 1 : (uint32_t)(v + 0.5f);
}

/* The display's position on the grid of whole pixels, clamped to the
 * grid: a drag beyond its edge is at the edge. */
static GhosttySurfacePosition
surface(Grid g, float x, float y)
{
	GhosttySurfacePosition p;
	double w = (double)g.cols * whole(g.cw), h = (double)g.rows * whole(g.ch);

	p.x = (x - BORDER) / g.cw * whole(g.cw);
	p.y = (y - BORDER) / g.ch * whole(g.ch);
	p.x = p.x < 0 ? 0 : p.x > w - 0.5 ? w - 0.5 : p.x;
	p.y = p.y < 0 ? 0 : p.y > h - 0.5 ? h - 0.5 : p.y;
	return p;
}

/* The cell of the viewport under a position. */
static int
ref_at(GhosttyTerminal t, Grid g, GhosttySurfacePosition p, GhosttyGridRef *ref)
{
	GhosttyPoint point;

	memset(&point, 0, sizeof(point));
	memset(ref, 0, sizeof(*ref));
	point.tag = GHOSTTY_POINT_TAG_VIEWPORT;
	point.value.coordinate.x = (uint16_t)(p.x / whole(g.cw));
	point.value.coordinate.y = (uint32_t)(p.y / whole(g.ch));
	return ghostty_terminal_grid_ref(t, point, ref) == GHOSTTY_SUCCESS;
}

static GhosttyMods
mods(bool shift, bool control, bool alt, bool meta)
{
	return (shift ? GHOSTTY_MODS_SHIFT : 0) | (control ? GHOSTTY_MODS_CTRL : 0) |
	       (alt ? GHOSTTY_MODS_ALT : 0) | (meta ? GHOSTTY_MODS_SUPER : 0);
}

static int
get_bool(GhosttyTerminal t, GhosttyTerminalData what, bool fallback)
{
	bool value = fallback;

	if (ghostty_terminal_get(t, what, &value) != GHOSTTY_SUCCESS)
		return fallback;
	return value;
}

static int
mode(GhosttyTerminal t, GhosttyMode which)
{
	GhosttyTerminalModeConfig m;

	m.mode = which;
	m.value = false;
	ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_MODE, &m);
	return m.value;
}

/* Whether the program asked for mouse reports. */
static int
reporting(GhosttyTerminal t)
{
	return get_bool(t, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, false);
}

static int
has_selection(GhosttyTerminal t)
{
	GhosttySelection sel;

	memset(&sel, 0, sizeof(sel));
	return ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_SELECTION, &sel) == GHOSTTY_SUCCESS;
}

/* Takes the selection away; returns whether there was one. */
static int
unselect(GhosttyTerminal t)
{
	if (!has_selection(t))
		return 0;
	ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_SELECTION, NULL);
	screen_recolor();
	return 1;
}

static void
select_(GhosttyTerminal t, const GhosttySelection *sel)
{
	ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_SELECTION, sel);
	screen_recolor();
}

/* Writes the report of one mouse event, if the modes ask for one. */
static void
report(GhosttyTerminal t, Grid g, GhosttyMouseAction action, GhosttyMouseButton button,
       GhosttyMods m, int held, float x, float y)
{
	GhosttyMouseEncoderSize size;
	GhosttySurfacePosition p = surface(g, x, y);
	GhosttyMousePosition at;
	bool any = held != 0;
	uint8_t buf[128];
	size_t n = 0;

	memset(&size, 0, sizeof(size));
	size.size = sizeof(size);
	size.cell_width = whole(g.cw);
	size.cell_height = whole(g.ch);
	size.screen_width = (uint32_t)g.cols * size.cell_width;
	size.screen_height = (uint32_t)g.rows * size.cell_height;
	ghostty_mouse_encoder_set_from_terminal(encoder, t);
	ghostty_mouse_encoder_set(encoder, GHOSTTY_MOUSE_ENCODER_OPT_SIZE, &size);
	ghostty_mouse_encoder_set(encoder, GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &any);
	ghostty_mouse_event_set_action(mouse, action);
	if (button == GHOSTTY_MOUSE_BUTTON_UNKNOWN)
		ghostty_mouse_event_clear_button(mouse);
	else
		ghostty_mouse_event_set_button(mouse, button);
	ghostty_mouse_event_set_mods(mouse, m);
	at.x = (float)p.x;
	at.y = (float)p.y;
	ghostty_mouse_event_set_position(mouse, at);
	if (ghostty_mouse_encoder_encode(encoder, mouse, buf, sizeof(buf), &n) == GHOSTTY_SUCCESS && n)
		pty_send(buf, n);
}

/* The button of the terminal for a button of the display, numbered as
 * W3C numbers them: xterm's 8 and 9 are back and forward. */
static GhosttyMouseButton
button_of(uint32_t button)
{
	switch (button) {
	case 0: return GHOSTTY_MOUSE_BUTTON_LEFT;
	case 1: return GHOSTTY_MOUSE_BUTTON_MIDDLE;
	case 2: return GHOSTTY_MOUSE_BUTTON_RIGHT;
	case 3: return GHOSTTY_MOUSE_BUTTON_EIGHT;
	case 4: return GHOSTTY_MOUSE_BUTTON_NINE;
	default: return GHOSTTY_MOUSE_BUTTON_UNKNOWN;
	}
}

/* The button that a motion is reported with: the first held. */
static GhosttyMouseButton
held_button(uint32_t buttons)
{
	if (buttons & 1)
		return GHOSTTY_MOUSE_BUTTON_LEFT;
	if (buttons & 2)
		return GHOSTTY_MOUSE_BUTTON_MIDDLE;
	if (buttons & 4)
		return GHOSTTY_MOUSE_BUTTON_RIGHT;
	return GHOSTTY_MOUSE_BUTTON_UNKNOWN;
}

/* The primary button selects: a press, a drag, and a release. */
static int
selection_event(GhosttyTerminal t, Grid g, const viewwire_v1_PointerEvent *e)
{
	GhosttySelectionGestureGeometry geometry;
	GhosttySurfacePosition p = surface(g, e->x, e->y);
	GhosttySelection sel;
	GhosttyGridRef ref;
	struct timespec now;
	uint64_t ns, interval = REPEAT_NS;
	double distance = REPEAT_PX;

	if (!ref_at(t, g, p, &ref))
		return 0;
	memset(&sel, 0, sizeof(sel));
	switch (e->phase) {
	case viewwire_v1_PointerEvent_Phase_PHASE_DOWN:
		clock_gettime(CLOCK_MONOTONIC, &now);
		ns = (uint64_t)now.tv_sec * 1000000000ull + (uint64_t)now.tv_nsec;
		ghostty_selection_gesture_event_set(press, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
		ghostty_selection_gesture_event_set(press, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &p);
		ghostty_selection_gesture_event_set(press, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_TIME_NS, &ns);
		ghostty_selection_gesture_event_set(press, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_INTERVAL_NS,
		                                    &interval);
		ghostty_selection_gesture_event_set(press, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REPEAT_DISTANCE,
		                                    &distance);
		selecting = 1;
		dragged = 0;
		press_x = e->x;
		press_y = e->y;
		/* A double click selects a word, a triple a line; a single
		 * press takes the selection away, until it drags. */
		if (ghostty_selection_gesture_event(gesture, t, press, &sel) == GHOSTTY_SUCCESS) {
			select_(t, &sel);
			return 1;
		}
		return unselect(t);
	case viewwire_v1_PointerEvent_Phase_PHASE_MOVE:
		if (!selecting)
			return 0;
		if (!dragged && hypot(e->x - press_x, e->y - press_y) <= select_slop)
			return 0;
		dragged = 1;
		memset(&geometry, 0, sizeof(geometry));
		geometry.columns = (uint32_t)g.cols;
		geometry.cell_width = whole(g.cw);
		geometry.screen_height = (uint32_t)g.rows * whole(g.ch);
		ghostty_selection_gesture_event_set(drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
		ghostty_selection_gesture_event_set(drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &p);
		ghostty_selection_gesture_event_set(drag, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &geometry);
		if (ghostty_selection_gesture_event(gesture, t, drag, &sel) != GHOSTTY_SUCCESS)
			return 0;
		select_(t, &sel);
		return 1;
	case viewwire_v1_PointerEvent_Phase_PHASE_UP:
	case viewwire_v1_PointerEvent_Phase_PHASE_CANCEL:
		if (!selecting)
			return 0;
		selecting = 0;
		ghostty_selection_gesture_event_set(release, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref);
		ghostty_selection_gesture_event(gesture, t, release, NULL);
		return 0;
	default:
		return 0;
	}
}

int
mouse_pointer(GhosttyTerminal t, Grid g, const viewwire_v1_PointerEvent *e)
{
	GhosttyMods m = mods(e->shift, e->control, e->alt, e->meta);
	int shift_bypass = e->shift && !get_bool(t, GHOSTTY_TERMINAL_DATA_MOUSE_SHIFT_CAPTURE, false);
	int changed;

	/* A press that began as a selection stays one to its release. */
	if (reporting(t) && !shift_bypass && !selecting) {
		changed = unselect(t);
		switch (e->phase) {
		case viewwire_v1_PointerEvent_Phase_PHASE_DOWN:
		case viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_DOWN:
			if (button_of(e->button) != GHOSTTY_MOUSE_BUTTON_UNKNOWN)
				report(t, g, GHOSTTY_MOUSE_ACTION_PRESS, button_of(e->button), m, 1, e->x, e->y);
			break;
		case viewwire_v1_PointerEvent_Phase_PHASE_UP:
		case viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_UP:
			if (button_of(e->button) != GHOSTTY_MOUSE_BUTTON_UNKNOWN)
				report(t, g, GHOSTTY_MOUSE_ACTION_RELEASE, button_of(e->button), m,
				       e->buttons != 0, e->x, e->y);
			break;
		case viewwire_v1_PointerEvent_Phase_PHASE_MOVE:
			report(t, g, GHOSTTY_MOUSE_ACTION_MOTION, held_button(e->buttons), m,
			       e->buttons != 0, e->x, e->y);
			break;
		default:
			break;
		}
		return changed;
	}
	/* Only the primary button selects. */
	if (e->phase == viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_DOWN ||
	    e->phase == viewwire_v1_PointerEvent_Phase_PHASE_BUTTON_UP)
		return 0;
	return selection_event(t, g, e);
}

/* Takes the whole lines of *pending after adding delta to it. */
static long
lines_of(double *pending, double delta)
{
	double whole_lines;

	*pending += delta;
	whole_lines = trunc(*pending);
	*pending -= whole_lines;
	if (fabs(whole_lines) > 10000)
		whole_lines = whole_lines < 0 ? -10000 : 10000;
	return (long)whole_lines;
}

int
mouse_wheel(GhosttyTerminal t, Grid g, const viewwire_v1_WheelEvent *e)
{
	GhosttyTerminalScrollViewport scroll;
	GhosttyTerminalScrollbar before, after;
	GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
	GhosttyMods m = mods(e->shift, e->control, e->alt, e->meta);
	double unit_y = 1, unit_x = 1;
	const char *seq;
	long y, x, i;

	/* Lines as they come; pixels in rows and columns, the fraction kept
	 * for the next turn; pages of the screen's rows. */
	if (e->delta_mode == viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_PIXEL) {
		unit_y = 1.0 / g.ch;
		unit_x = 1.0 / g.cw;
	} else if (e->delta_mode == viewwire_v1_WheelEvent_DeltaMode_DELTA_MODE_PAGE) {
		unit_y = g.rows;
		unit_x = g.cols;
	}
	y = lines_of(&pending_y, e->delta_y * unit_y);
	x = lines_of(&pending_x, e->delta_x * unit_x);

	ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen);
	if (screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE && !reporting(t) &&
	    mode(t, GHOSTTY_MODE_MOUSE_ALTERNATE_SCROLL)) {
		/* As Ghostty: the alternate screen has no scrollback, and a
		 * pager or an editor scrolls by the cursor keys. */
		if (y == 0)
			return 0;
		if (mode(t, GHOSTTY_MODE_CURSOR_KEYS))
			seq = y < 0 ? "\033OA" : "\033OB";
		else
			seq = y < 0 ? "\033[A" : "\033[B";
		for (i = 0; i < labs(y); i++)
			pty_send(seq, 3);
		return unselect(t);
	}
	if (reporting(t)) {
		for (i = 0; i < labs(y); i++)
			report(t, g, GHOSTTY_MOUSE_ACTION_PRESS,
			       y < 0 ? GHOSTTY_MOUSE_BUTTON_FOUR : GHOSTTY_MOUSE_BUTTON_FIVE, m, 0, e->x, e->y);
		for (i = 0; i < labs(x); i++)
			report(t, g, GHOSTTY_MOUSE_ACTION_PRESS,
			       x < 0 ? GHOSTTY_MOUSE_BUTTON_SIX : GHOSTTY_MOUSE_BUTTON_SEVEN, m, 0, e->x, e->y);
		return unselect(t);
	}
	if (y == 0)
		return 0;
	memset(&scroll, 0, sizeof(scroll));
	scroll.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA;
	scroll.value.delta = (intptr_t)y;
	memset(&before, 0, sizeof(before));
	memset(&after, 0, sizeof(after));
	ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &before);
	ghostty_terminal_scroll_viewport(t, scroll);
	ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &after);
	/* Beyond either end, nothing moved. */
	return before.offset != after.offset;
}

int
mouse_typed(GhosttyTerminal t)
{
	GhosttyTerminalScrollViewport scroll;
	int changed = unselect(t);

	/* As Ghostty's scroll-to-bottom on a keystroke, and its
	 * selection-clear-on-typing. */
	if (!get_bool(t, GHOSTTY_TERMINAL_DATA_VIEWPORT_ACTIVE, true)) {
		memset(&scroll, 0, sizeof(scroll));
		scroll.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM;
		ghostty_terminal_scroll_viewport(t, scroll);
		changed = 1;
	}
	return changed;
}
