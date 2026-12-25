/* A tab dropped outside its own window goes to the window of ours under the
 * pointer, if that one is on top there. Popups, the drag icon among them, are
 * looked through; anything else on top means no window of ours. Checked with
 * the window manager's stacking list and without one. X11 only.
 */

#include <config.h>

#include <stdlib.h>
#include <gtk/gtk.h>
#include <gdk/gdkx.h>

#include "nemo-window-at-point.h"
#include "test-check.h"
#include "test-scratch.h"
#include "test-x11-window.h"

typedef struct {
	Display   *display;
	GtkWidget *low, *high, *hidden, *foreign, *popup;
	guint64    candidates[3];	/* low, high and hidden */
} Windows;

static GtkWidget *
window_at (GtkWindowType type, int x, int y, int width, int height)
{
	GtkWidget *window = gtk_window_new (type);

	gtk_window_set_decorated (GTK_WINDOW (window), FALSE);
	gtk_window_set_default_size (GTK_WINDOW (window), width, height);
	gtk_window_move (GTK_WINDOW (window), x, y);
	gtk_widget_show (window);

	return window;
}

static void
settle (Display *xdisplay)
{
	int i;

	for (i = 0; i < 50; i++) {
		XSync (xdisplay, False);
		while (gtk_events_pending ()) {
			gtk_main_iteration ();
		}
		g_usleep (10 * 1000);
	}
}

static int
at (Display *xdisplay, int x, int y, const guint64 *candidates, int n)
{
	XWarpPointer (xdisplay, None, DefaultRootWindow (xdisplay), 0, 0, 0, 0, x, y);
	XSync (xdisplay, False);

	return nemo_window_at_pointer (gdk_display_get_default (), candidates, n);
}

static guint64
xid (GtkWidget *window)
{
	return (guint64) gdk_x11_window_get_xid (gtk_widget_get_window (window));
}

static void
expect (const Windows *w, int x, int y, int n, int want, const char *what)
{
	int got = at (w->display, x, y, w->candidates, n);

	if (got != want) {
		g_printerr ("FAIL %s: at %d,%d got %d, wanted %d\n", what, x, y, got, want);
		failures++;
	}
}

static void
make_windows (Windows *w)
{
	/* Mapped in this order, so each is above the one before. */
	w->low = window_at (GTK_WINDOW_TOPLEVEL, 0, 0, 200, 200);
	w->high = window_at (GTK_WINDOW_TOPLEVEL, 100, 100, 200, 200);
	w->hidden = window_at (GTK_WINDOW_TOPLEVEL, 400, 0, 100, 100);
	w->foreign = window_at (GTK_WINDOW_TOPLEVEL, 20, 20, 50, 50);
	w->popup = window_at (GTK_WINDOW_POPUP, 140, 140, 120, 120);
	settle (w->display);
	gtk_widget_hide (w->hidden);
	settle (w->display);

	w->candidates[0] = xid (w->low);
	w->candidates[1] = xid (w->high);
	w->candidates[2] = xid (w->hidden);

	check (nemo_window_native_handle (GTK_WINDOW (w->low)) == w->candidates[0]);
	check (w->candidates[0] != 0 && w->candidates[1] != 0 && w->candidates[0] != w->candidates[1]);
}

/* With no window manager, by the server's own order. */
static void
check_by_server (const Windows *w)
{
	expect (w, 50, 150, 3, 0, "only the low window");
	expect (w, 150, 120, 3, 1, "both, the high one on top");
	expect (w, 150, 150, 3, 1, "under a popup");
	expect (w, 250, 250, 3, 1, "only the high window, under a popup");
	expect (w, 30, 30, 3, -1, "another window on top");
	expect (w, 450, 50, 3, -1, "a hidden window");
	expect (w, 600, 450, 3, -1, "nothing there");
	expect (w, 50, 150, 0, -1, "no candidates");

	gdk_window_raise (gtk_widget_get_window (w->low));
	settle (w->display);
	expect (w, 150, 120, 3, 0, "the low window raised");
}

/* A window manager's list, bottom first, is believed over the server's own order, which it can't see past frames and overlays in. */
static void
check_by_list (const Windows *w)
{
	Atom stacking = XInternAtom (w->display, "_NET_CLIENT_LIST_STACKING", False);
	Window order[] = { (Window) w->candidates[0], (Window) w->candidates[1], (Window) xid (w->foreign) };

	XChangeProperty (w->display, DefaultRootWindow (w->display), stacking, XA_WINDOW, 32, PropModeReplace, (unsigned char *) order, G_N_ELEMENTS (order));
	XSync (w->display, False);

	expect (w, 150, 120, 3, 1, "listed above");
	expect (w, 50, 150, 3, 0, "listed, alone there");
	expect (w, 30, 30, 3, -1, "listed, another on top");
	expect (w, 600, 450, 3, -1, "listed, nothing there");

	XDeleteProperty (w->display, DefaultRootWindow (w->display), stacking);
	XSync (w->display, False);
}

int
main (int argc, char **argv)
{
	Windows w;

	/* Another test's window on top of these would be a right answer to the wrong question. */
	test_own_display (argc, argv, "640x480x24");

	if (!gtk_init_check (&argc, &argv) || !GDK_IS_X11_DISPLAY (gdk_display_get_default ())) {
		g_print ("SKIP: no X11 display\n");
		return 77;
	}
	w.display = GDK_DISPLAY_XDISPLAY (gdk_display_get_default ());

	/* A window manager would get in the way of placing these, and check_by_list pretends to be one. */
	if (test_x11_has_window_manager (w.display)) {
		g_print ("SKIP: a window manager is running\n");
		return 77;
	}

	make_windows (&w);
	check_by_server (&w);
	check_by_list (&w);

	gtk_widget_destroy (w.popup);
	gtk_widget_destroy (w.foreign);
	gtk_widget_destroy (w.hidden);
	gtk_widget_destroy (w.high);
	gtk_widget_destroy (w.low);

	if (failures == 0) {
		g_print ("nemo-window-at-point: all checks passed\n");
	}

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
