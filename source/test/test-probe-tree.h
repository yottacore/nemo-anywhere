/* The folder tree pane, for the preloaded probes. Paths are the tree view's own, in the order shown. */

#ifndef TEST_PROBE_TREE_H
#define TEST_PROBE_TREE_H

#include <gtk/gtk.h>

#include "test-probe.h"

/* The one in the side pane, or NULL while it isn't up. */
static inline GtkTreeView *
test_probe_folder_tree (GtkWidget *window)
{
	GtkWidget *side = test_probe_find (window, "FMTreeView", TRUE);
	GtkWidget *tree = side != NULL ? test_probe_find (side, "GtkTreeView", TRUE) : NULL;

	return GTK_IS_TREE_VIEW (tree) ? GTK_TREE_VIEW (tree) : NULL;
}

/* The first row named so, depth first; the display name is column 0. */
static inline gboolean
test_probe_tree_find (GtkTreeModel *model, GtkTreeIter *parent, const char *name, GtkTreeIter *found)
{
	GtkTreeIter iter;
	gboolean more;

	for (more = gtk_tree_model_iter_children (model, &iter, parent); more; more = gtk_tree_model_iter_next (model, &iter)) {
		g_autofree char *text = NULL;

		gtk_tree_model_get (model, &iter, 0, &text, -1);
		if (g_strcmp0 (text, name) == 0) {
			*found = iter;
			return TRUE;
		}
		if (test_probe_tree_find (model, &iter, name, found)) {
			return TRUE;
		}
	}

	return FALSE;
}

/* The row of the first folder with that name, or NULL. Returns: (transfer full) (nullable): free with gtk_tree_path_free */
static inline GtkTreePath *
test_probe_tree_row (GtkTreeView *tree, const char *name)
{
	GtkTreeModel *model = gtk_tree_view_get_model (tree);
	GtkTreeIter iter;

	if (model == NULL || !test_probe_tree_find (model, NULL, name, &iter)) {
		return NULL;
	}

	return gtk_tree_model_get_path (model, &iter);
}

/* path can be NULL, which isn't selected. */
static inline gboolean
test_probe_tree_selected (GtkTreeView *tree, GtkTreePath *path)
{
	return path != NULL && gtk_tree_selection_path_is_selected (gtk_tree_view_get_selection (tree), path);
}

/* Moves the pointer onto the row's name and clicks there. */
static inline void
test_probe_click_tree (GtkTreeView *tree, GtkTreePath *path)
{
	GdkWindow *bin = gtk_tree_view_get_bin_window (tree);
	GdkSeat *seat = gdk_display_get_default_seat (gdk_window_get_display (bin));
	GdkRectangle area;
	int origin_x, origin_y, x, y;

	gtk_tree_view_get_cell_area (tree, path, gtk_tree_view_get_expander_column (tree), &area);
	x = area.x + 30;
	y = area.y + area.height / 2;
	gdk_window_get_origin (bin, &origin_x, &origin_y);
	gdk_device_warp (gdk_seat_get_pointer (seat), gdk_window_get_screen (bin), origin_x + x, origin_y + y);
	test_probe_click (bin, GDK_BUTTON_PRESS, 1, x, y);
	test_probe_click (bin, GDK_BUTTON_RELEASE, 1, x, y);
}

#endif /* TEST_PROBE_TREE_H */
