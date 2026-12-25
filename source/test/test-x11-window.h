/* Finding, reading and closing a started program's window through X. */

#ifndef TEST_X11_WINDOW_H
#define TEST_X11_WINDOW_H

#include <string.h>

#include <glib.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>

/* For XSetErrorHandler. A window from the list can be gone before it is read, and Xlib's default handler exits on that BadWindow. */
static inline int
test_x11_ignore_error (G_GNUC_UNUSED Display *display, G_GNUC_UNUSED XErrorEvent *event)
{
	return 0;
}

static inline gboolean
test_x11_owns (Display *display, Window window, Atom pid_atom, GPid pid)
{
	XWindowAttributes attributes;
	Atom type;
	int format;
	unsigned long count, after;
	unsigned char *data = NULL;
	gboolean ours = FALSE;

	if (XGetWindowProperty (display, window, pid_atom, 0, 1, False, XA_CARDINAL,
				&type, &format, &count, &after, &data) == Success &&
	    data != NULL && count == 1 && format == 32) {
		ours = (GPid) *(unsigned long *) data == pid;
	}
	if (data != NULL) {
		XFree (data);
	}

	return ours && XGetWindowAttributes (display, window, &attributes) &&
	       attributes.map_state == IsViewable;
}

/* How many mapped top-level windows pid has, a menu on show among them. first gets the first of them, and can be NULL. */
static inline int
test_x11_windows_of (Display *display, GPid pid, Window *first)
{
	Window root, parent, *children = NULL;
	Atom pid_atom = XInternAtom (display, "_NET_WM_PID", False);
	unsigned int n = 0, i;
	int found = 0;

	XSync (display, False);
	if (XQueryTree (display, DefaultRootWindow (display), &root, &parent, &children, &n)) {
		for (i = 0; i < n; i++) {
			if (test_x11_owns (display, children[i], pid_atom, pid)) {
				if (found == 0 && first != NULL) {
					*first = children[i];
				}
				found++;
			}
		}
		if (children != NULL) {
			XFree (children);
		}
	}

	return found;
}

/* The mapped top-level window pid owns, or None. */
static inline Window
test_x11_window_of (Display *display, GPid pid)
{
	Window found = None;

	test_x11_windows_of (display, pid, &found);
	return found;
}

/* The window's title, or NULL. Returns: (transfer full) (nullable): free with g_free */
static inline char *
test_x11_title (Display *display, Window window)
{
	Atom type;
	int format;
	unsigned long count, after;
	unsigned char *data = NULL;
	char *title = NULL;

	if (XGetWindowProperty (display, window, XInternAtom (display, "_NET_WM_NAME", False), 0, 1024, False, XInternAtom (display, "UTF8_STRING", False),
				&type, &format, &count, &after, &data) == Success && data != NULL) {
		title = g_strndup ((const char *) data, count);
	}
	if (data != NULL) {
		XFree (data);
	}

	return title;
}

static inline gboolean
test_x11_has_window_manager (Display *display)
{
	Atom type;
	int format;
	unsigned long count, after;
	unsigned char *data = NULL;
	gboolean found;

	found = XGetWindowProperty (display, DefaultRootWindow (display), XInternAtom (display, "_NET_SUPPORTING_WM_CHECK", False), 0, 1, False, XA_WINDOW,
				    &type, &format, &count, &after, &data) == Success && data != NULL && count == 1;
	if (data != NULL) {
		XFree (data);
	}

	return found;
}

/* What the window manager sends when the close button is clicked. */
static inline gboolean
test_x11_close (Display *display, GPid pid)
{
	Window window = test_x11_window_of (display, pid);
	XEvent event;

	if (window == None) {
		return FALSE;
	}

	memset (&event, 0, sizeof (event));
	event.xclient.type = ClientMessage;
	event.xclient.window = window;
	event.xclient.message_type = XInternAtom (display, "WM_PROTOCOLS", False);
	event.xclient.format = 32;
	event.xclient.data.l[0] = (long) XInternAtom (display, "WM_DELETE_WINDOW", False);
	event.xclient.data.l[1] = CurrentTime;

	XSendEvent (display, window, False, NoEventMask, &event);
	XFlush (display);

	return TRUE;
}

#endif /* TEST_X11_WINDOW_H */
