/* Typing through the X server, as a person would, for a display of the test's own. Needs libXtst. */

#ifndef TEST_XTEST_H
#define TEST_XTEST_H

#include <glib.h>
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>

/* One key, with modifier held down unless it's NoSymbol, and a moment for the program to act on it. */
static inline void
test_xtest_press (Display *display, KeySym modifier, KeySym key)
{
	KeyCode mod_code = modifier != NoSymbol ? XKeysymToKeycode (display, modifier) : 0;
	KeyCode key_code = XKeysymToKeycode (display, key);

	if (mod_code != 0) {
		XTestFakeKeyEvent (display, mod_code, True, CurrentTime);
	}
	XTestFakeKeyEvent (display, key_code, True, CurrentTime);
	XTestFakeKeyEvent (display, key_code, False, CurrentTime);
	if (mod_code != 0) {
		XTestFakeKeyEvent (display, mod_code, False, CurrentTime);
	}
	XFlush (display);
	g_usleep (300 * 1000);
}

#endif /* TEST_XTEST_H */
