/*
 * The numbers that tell one kind of input from another, in one place.
 *
 * Where the display draws the line, the Terminal asks it: how far a
 * pointer may move and still be a tap comes in the display's
 * capabilities (ViewWire's design decision 39), and the number here is
 * only the fallback for a display that does not send it. The rest are
 * the Terminal's own.
 */
#ifndef INPUT_H
#define INPUT_H

/* Logical pixels that a finger may move and still tap, when the display
 * does not say (vw_touch_tap_slop): ViewWire's web display's
 * TOUCH_TAP_SLOP, in its crates/viewwire-display/src/input_thresholds.rs,
 * which is in CSS pixels, logical pixels on a phone and a tablet. The
 * platforms' touch slops are near it: Android's ViewConfiguration, 8 dp,
 * and UIKit's pan, which starts after about 10 points. Used for the
 * selection, which a press that the display took for a tap must not
 * start, and for a drag of the row of keys. */
#define TAP_SLOP_FALLBACK 10.0f

/* Two presses this close in time, and in pixels, are a double click:
 * 500 ms is Windows' default double-click time (GetDoubleClickTime);
 * the distance was picked, a little more than GTK's default
 * gtk-double-click-distance of 5 pixels. */
#define REPEAT_NS 500000000ull
#define REPEAT_PX 6.0

/* A held key of the row repeats after REPEAT_DELAY_MS, every
 * REPEAT_INTERVAL_MS: the X server's default autorepeat, 660 ms and 25
 * a second, as `xset q` shows it. */
#define REPEAT_DELAY_MS 660.0
#define REPEAT_INTERVAL_MS 40.0

#endif
