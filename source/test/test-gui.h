/* The main loop and the keyboard, for a test with a window. */

#ifndef TEST_GUI_H
#define TEST_GUI_H

#include <gtk/gtk.h>

static inline void
test_pump (void)
{
	while (gtk_events_pending ()) {
		gtk_main_iteration ();
	}
}

/* For when nothing more should happen, which has no event to wait on. */
static inline void
test_settle (void)
{
	int i;

	for (i = 0; i < 20; i++) {
		test_pump ();
		g_usleep (10000);
	}
}

/* Ask the display for the keyboard and wait for it, up to 5 seconds. A
 * display that isn't busy hands it over on the first look.
 *
 * Any check on Tab needs it. With the keyboard in another window,
 * GtkContainer's focus handler re-grabs the widget that is already the window's
 * focus widget, because it looks at has-focus, which an unfocused toplevel
 * clears. It then reports that as a move, the traversal stops there, and the
 * check reads as a failure no key press could ever produce - a real Shift+Tab
 * goes to whichever window does have the keyboard.
 *
 * lint-c.bash knows a test that takes the foreground by this name. */
static inline gboolean
test_take_keyboard (GtkWidget *window)
{
	/* A session that never gives it, such as another user's locked console, would otherwise cost 5 s a try. */
	static gboolean ever_had, never_will;
	int i;

	gtk_window_present (GTK_WINDOW (window));
	for (i = 0; i < 500 && !never_will && !gtk_window_has_toplevel_focus (GTK_WINDOW (window)); i++) {
		/* With no window manager the first ask comes before the window is on screen and X drops it, so keep asking. */
		if (i % 10 == 0 && gtk_widget_get_mapped (window)) {
			gdk_window_focus (gtk_widget_get_window (window), GDK_CURRENT_TIME);
		}
		g_usleep (10000);
		test_pump ();
	}
	if (gtk_window_has_toplevel_focus (GTK_WINDOW (window))) {
		ever_had = TRUE;
	} else if (!ever_had) {
		never_will = TRUE;
	}

	return gtk_window_has_toplevel_focus (GTK_WINDOW (window));
}

#endif /* TEST_GUI_H */
