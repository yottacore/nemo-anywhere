/* The main loop, the keyboard, and message dialogs, for a test with a window. */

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

/* The first widget with that name at or below widget, or NULL. The name set with gtk_widget_set_name, not a builder id. */
static inline GtkWidget *
test_find_named (GtkWidget *widget, const char *name)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (g_strcmp0 (gtk_widget_get_name (widget), name) == 0) {
		return widget;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return NULL;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = test_find_named (l->data, name);
	}
	g_list_free (children);

	return found;
}

/* The same by the id a widget has in its layout file. */
static inline GtkWidget *
test_find_built (GtkWidget *widget, const char *id)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (g_strcmp0 (gtk_buildable_get_name (GTK_BUILDABLE (widget)), id) == 0) {
		return widget;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return NULL;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = test_find_built (l->data, id);
	}
	g_list_free (children);

	return found;
}

/* What the message dialogs left up said, closed as they are read. Returns: (transfer full): free with g_free */
static inline char *
test_take_messages (void)
{
	GString *said = g_string_new (NULL);
	GList *windows, *l;

	test_pump ();

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		char *text = NULL;

		if (!GTK_IS_MESSAGE_DIALOG (l->data)) {
			continue;
		}
		g_object_get (l->data, "secondary-text", &text, NULL);
		g_string_append_printf (said, "%s\n", text != NULL ? text : "");
		g_free (text);
		gtk_widget_destroy (GTK_WIDGET (l->data));
	}
	g_list_free (windows);

	return g_string_free (said, FALSE);
}

#endif /* TEST_GUI_H */
