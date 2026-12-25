/* The probes that rename in a folder of pictures. */

#ifndef TEST_PROBE_RENAME_H
#define TEST_PROBE_RENAME_H

#include <gtk/gtk.h>

#include "test-probe.h"
#include "test-probe-icons.h"
#include "test-probe-view.h"

/* The icon view, once the window shows that folder at the picture size, 320 pixels, which it moves to when it has loaded. NULL until then. */
static inline GtkWidget *
test_probe_pictures_shown (const char *folder_name, GtkWidget **window)
{
	const char *title;
	GtkWidget *view;
	EelCanvasItem *first;

	*window = test_probe_window ("NemoWindow");
	title = *window != NULL ? gtk_window_get_title (GTK_WINDOW (*window)) : NULL;
	if (title == NULL || !g_str_has_prefix (title, folder_name)) {
		return NULL;
	}
	view = test_probe_view (*window, FALSE);
	first = view != NULL ? test_probe_icon_item (view, 0) : NULL;

	/* Picture and name. */
	return first != NULL && (int) (first->y2 - first->y1) >= 300 ? view : NULL;
}

/* The box a name is typed in, or NULL when no rename is open. */
static inline GtkWidget *
test_probe_rename_field (GtkWidget *view)
{
	return test_probe_find (view, "EelEditableLabel", TRUE);
}

/* Straight to the view, which ends the rename. */
static inline void
test_probe_rename_escape (GtkWidget *view)
{
	GdkEvent *event = gdk_event_new (GDK_KEY_PRESS);

	event->key.window = g_object_ref (gtk_widget_get_window (view));
	event->key.send_event = TRUE;
	event->key.time = GDK_CURRENT_TIME;
	event->key.keyval = GDK_KEY_Escape;
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (gdk_display_get_default ())));
	gtk_widget_event (view, event);
	gdk_event_free (event);
}

#endif /* TEST_PROBE_RENAME_H */
