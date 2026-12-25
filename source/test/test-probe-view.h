/* A folder view as a preloaded probe sees it, whether it's the list or the icons. Items go by number in view order, top level only: rows in the list, accessible children in the icons. */

#ifndef TEST_PROBE_VIEW_H
#define TEST_PROBE_VIEW_H

#include <gtk/gtk.h>

#include "test-probe.h"

/* The widget with the items in the window's first folder view, or NULL until it's up and of the kind asked for. */
static inline GtkWidget *
test_probe_view (GtkWidget *window, gboolean list)
{
	GtkWidget *view = test_probe_find (window, "NemoView", TRUE);
	GtkWidget *child = view != NULL ? gtk_bin_get_child (GTK_BIN (view)) : NULL;

	if (child == NULL || !gtk_widget_get_mapped (child)) {
		return NULL;
	}

	return (list ? GTK_IS_TREE_VIEW (child) : test_probe_is_a (child, "NemoIconContainer")) ? child : NULL;
}

/* How tall what's laid out in the icon view is, which grows with the icons, and 0 when no icon view is up. */
static inline guint
test_probe_laid_out_height (GtkWidget *window)
{
	GtkWidget *icons = test_probe_view (window, FALSE);
	guint height = 0;

	if (icons != NULL) {
		gtk_layout_get_size (GTK_LAYOUT (icons), NULL, &height);
	}

	return height;
}

static inline int
test_probe_item_count (GtkWidget *view)
{
	if (GTK_IS_TREE_VIEW (view)) {
		GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (view));

		return model != NULL ? gtk_tree_model_iter_n_children (model, NULL) : 0;
	}

	return atk_object_get_n_accessible_children (gtk_widget_get_accessible (view));
}

static inline gboolean
test_probe_is_selected (GtkWidget *view, int item)
{
	if (GTK_IS_TREE_VIEW (view)) {
		GtkTreePath *path = gtk_tree_path_new_from_indices (item, -1);
		gboolean selected = gtk_tree_selection_path_is_selected (gtk_tree_view_get_selection (GTK_TREE_VIEW (view)), path);

		gtk_tree_path_free (path);
		return selected;
	}

	return atk_selection_is_child_selected (ATK_SELECTION (gtk_widget_get_accessible (view)), item);
}

/* Selects these and nothing else. The list ends with -1. */
static inline void
test_probe_select_items (GtkWidget *view, const int *items)
{
	if (GTK_IS_TREE_VIEW (view)) {
		GtkTreeSelection *selection = gtk_tree_view_get_selection (GTK_TREE_VIEW (view));

		gtk_tree_selection_unselect_all (selection);
		for (; *items >= 0; items++) {
			GtkTreePath *path = gtk_tree_path_new_from_indices (*items, -1);

			gtk_tree_selection_select_path (selection, path);
			gtk_tree_path_free (path);
		}
	} else {
		AtkSelection *selection = ATK_SELECTION (gtk_widget_get_accessible (view));

		atk_selection_clear_selection (selection);
		for (; *items >= 0; items++) {
			atk_selection_add_selection (selection, *items);
		}
	}
}

/* The list view's column with that title, or NULL. view can be NULL. */
static inline GtkTreeViewColumn *
test_probe_column_titled (GtkWidget *view, const char *title)
{
	GtkTreeViewColumn *column;
	int i;

	for (i = 0; view != NULL && (column = gtk_tree_view_get_column (GTK_TREE_VIEW (view), i)) != NULL; i++) {
		if (g_strcmp0 (gtk_tree_view_column_get_title (column), title) == 0) {
			return column;
		}
	}

	return NULL;
}

/* Whether that column shows the sort arrow, as a person sees it, and which way. */
static inline gboolean
test_probe_sorted_by (GtkWidget *view, const char *title, GtkSortType order)
{
	GtkTreeViewColumn *column = test_probe_column_titled (view, title);

	return column != NULL && gtk_tree_view_column_get_sort_indicator (column) && gtk_tree_view_column_get_sort_order (column) == order;
}

/* Nemo Anywhere's checkmarks are the list view's first column, the one with no column-id. NULL when it isn't there. */
static inline GtkTreeViewColumn *
test_probe_checkmark_column (GtkWidget *view)
{
	GtkTreeViewColumn *first = gtk_tree_view_get_column (GTK_TREE_VIEW (view), 0);

	return first != NULL && g_object_get_data (G_OBJECT (first), "column-id") == NULL ? first : NULL;
}

/* The list view's rows with a checkmark, as test_probe_selection puts them. Returns: (transfer full): free with g_free */
static inline char *
test_probe_marked_rows (GtkWidget *view)
{
	GtkTreeViewColumn *column = test_probe_checkmark_column (view);
	GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (view));
	GString *list = g_string_new (NULL);
	GtkTreeIter iter;
	GList *cells;
	int row = 0;

	if (column == NULL || model == NULL || !gtk_tree_model_get_iter_first (model, &iter)) {
		return g_string_free (list, FALSE);
	}
	cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (column));
	do {
		char *text = NULL;

		gtk_tree_view_column_cell_set_cell_data (column, model, &iter, FALSE, FALSE);
		g_object_get (cells->data, "text", &text, NULL);
		if (text != NULL && text[0] != '\0') {
			g_string_append_printf (list, "%s%d", list->len > 0 ? "," : "", row);
		}
		g_free (text);
		row++;
	} while (gtk_tree_model_iter_next (model, &iter));
	g_list_free (cells);

	return g_string_free (list, FALSE);
}

typedef struct {
	const char  *uri;
	GtkTreePath *path;
} TestProbePlace;

static inline gboolean
test_probe_place_cb (GtkTreeModel *model, GtkTreePath *path, GtkTreeIter *iter, gpointer data)
{
	TestProbePlace *place = data;

	if (!test_probe_row_has_text (model, iter, place->uri)) {
		return FALSE;
	}
	place->path = gtk_tree_path_copy (path);

	return TRUE;
}

/* Where to click a place in the Places list, in its bin window. FALSE when it isn't listed. */
static inline gboolean
test_probe_place_point (GtkWidget *places, const char *uri, int *x, int *y)
{
	TestProbePlace place = { uri, NULL };
	GdkRectangle area;

	gtk_tree_model_foreach (gtk_tree_view_get_model (GTK_TREE_VIEW (places)), test_probe_place_cb, &place);
	if (place.path == NULL) {
		return FALSE;
	}
	gtk_tree_view_get_cell_area (GTK_TREE_VIEW (places), place.path, NULL, &area);
	gtk_tree_path_free (place.path);

	/* Mid-row, clear of the eject column at the right edge. */
	*x = gtk_widget_get_allocated_width (places) / 3;
	*y = area.y + area.height / 2;

	return TRUE;
}

/* The menu that's up, or NULL. */
static inline GtkWidget *
test_probe_shown_menu (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GtkWidget *found = NULL;
	GList *l;

	for (l = toplevels; l != NULL && found == NULL; l = l->next) {
		GtkWidget *child = gtk_bin_get_child (GTK_BIN (l->data));

		if (GTK_IS_MENU (child) && gtk_widget_get_mapped (child)) {
			found = child;
		}
	}
	g_list_free (toplevels);

	return found;
}

static inline void
test_probe_close_menu (void)
{
	GtkWidget *menu = test_probe_shown_menu ();

	if (menu != NULL) {
		gtk_menu_shell_deactivate (GTK_MENU_SHELL (menu));
	}
}

/* The selected items, as "1,3,4". Returns: (transfer full): free with g_free */
static inline char *
test_probe_selection (GtkWidget *view)
{
	GString *list = g_string_new (NULL);
	int i;

	for (i = 0; i < test_probe_item_count (view); i++) {
		if (test_probe_is_selected (view, i)) {
			g_string_append_printf (list, "%s%d", list->len > 0 ? "," : "", i);
		}
	}
	return g_string_free (list, FALSE);
}

/* GDK keeps a closed menu's grab on record until the X server has processed the ungrab, and until then GTK sends each click to the menu's window, not the view (#2026102413432024, #2026102509541191). With a button down there's a grab of its own, which lasts from one step to the next and sends nothing elsewhere, so it's left alone (#2026102507531487). */
static inline gboolean
test_probe_grab_held (GtkWidget *window, gboolean button_down)
{
	GdkDisplay *display = gtk_widget_get_display (window);
	GdkSeat *seat = gdk_display_get_default_seat (display);

	return gtk_grab_get_current () != NULL ||
	       (!button_down &&
		(gdk_display_device_is_grabbed (display, gdk_seat_get_pointer (seat)) ||
		 gdk_display_device_is_grabbed (display, gdk_seat_get_keyboard (seat))));
}

#endif /* TEST_PROBE_VIEW_H */
