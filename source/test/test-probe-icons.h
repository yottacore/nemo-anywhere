/* Places in the icon and compact views, read from the canvas items behind their accessible children. Only the struct is used, since a probe links nothing of ours. */

#ifndef TEST_PROBE_ICONS_H
#define TEST_PROBE_ICONS_H

#include <gtk/gtk.h>

#include <eel/eel-canvas.h>

#include "test-probe.h"

/* The canvas item of an icon, by its number in the view, or NULL. */
static inline EelCanvasItem *
test_probe_icon_item (GtkWidget *view, int item)
{
	AtkObject *accessible = gtk_widget_get_accessible (view);
	AtkObject *child = item < atk_object_get_n_accessible_children (accessible) ? atk_object_ref_accessible_child (accessible, item) : NULL;
	GObject *object = ATK_IS_GOBJECT_ACCESSIBLE (child) ? atk_gobject_accessible_get_object (ATK_GOBJECT_ACCESSIBLE (child)) : NULL;

	g_clear_object (&child);

	return test_probe_is_a (object, "EelCanvasItem") ? (EelCanvasItem *) object : NULL;
}

/* The icons with a checkmark, as test_probe_selection puts them. Returns: (transfer full): free with g_free */
static inline char *
test_probe_marked_icons (GtkWidget *view)
{
	int n = atk_object_get_n_accessible_children (gtk_widget_get_accessible (view));
	GString *list = g_string_new (NULL);
	int i;

	for (i = 0; i < n; i++) {
		EelCanvasItem *item = test_probe_icon_item (view, i);
		gboolean marked = FALSE;

		if (item != NULL) {
			g_object_get (item, "dim-checkmark", &marked, NULL);
		}
		if (marked) {
			g_string_append_printf (list, "%s%d", list->len > 0 ? "," : "", i);
		}
	}

	return g_string_free (list, FALSE);
}

/* The spot in sight nearest to (near_x, near_y) that no icon is within margin of. FALSE when there is none. */
static inline gboolean
test_probe_icon_blank (GtkWidget *view, int margin, double near_x, double near_y, double *x, double *y)
{
	AtkObject *accessible = gtk_widget_get_accessible (view);
	int n = atk_object_get_n_accessible_children (accessible);
	int left = (int) gtk_adjustment_get_value (gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (view)));
	int top = (int) gtk_adjustment_get_value (gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (view)));
	int width = gtk_widget_get_allocated_width (view);
	int height = gtk_widget_get_allocated_height (view);
	double best = -1;
	int px, py, i;

	for (py = top + 8; py < top + height - 8; py += 8) {
		for (px = left + 8; px < left + width - 8; px += 8) {
			gboolean clear = TRUE;
			double distance;

			for (i = 0; i < n && clear; i++) {
				AtkObject *child = atk_object_ref_accessible_child (accessible, i);
				EelCanvasItem *item = (EelCanvasItem *) atk_gobject_accessible_get_object (ATK_GOBJECT_ACCESSIBLE (child));

				clear = px < item->x1 - margin || px > item->x2 + margin || py < item->y1 - margin || py > item->y2 + margin;
				g_object_unref (child);
			}
			distance = (px - near_x) * (px - near_x) + (py - near_y) * (py - near_y);
			if (clear && (best < 0 || distance < best)) {
				best = distance;
				*x = px;
				*y = py;
			}
		}
	}

	return best >= 0;
}

#endif /* TEST_PROBE_ICONS_H */
