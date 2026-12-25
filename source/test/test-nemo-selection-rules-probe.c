/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-selection-rules-probe.c - clicks and keys in a folder view and
   the tree pane from inside the program, and checks what each does to the
   selection and the focus.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu).

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; version 2 of the
   License.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public
   License along with this program; if not, write to the
   Free Software Foundation, Inc., 51 Franklin Street, Suite 500,
   Boston, MA 02110-1335, USA.
*/

/* Preloaded into the real program by test-nemo-selection-rules. Once the
 * window shows $NEMO_SEL_FOLDER, it clicks and types in the folder view named
 * by $NEMO_SEL_VIEW through GTK's own event path, then in the folder tree,
 * then opens folders from home, and checks each rule of the selection model
 * in $NEMO_SEL_MODEL. Where the next item over depends on the layout, the icon views work it out from where
 * the icons are. Each list view check under Nemo Anywhere, and each icon view
 * check, also looks at the checkmarks. One "ok" or "FAIL" line per check goes to $NEMO_SEL_OUT, and
 * "done" at the end. Drags are left to test-nemo-drag-select. */

#include <stdarg.h>
#include <string.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <eel/eel-canvas.h>

#include "test-probe-icons.h"
#include "test-probe-view.h"
#include "test-probe.h"

#define BUTTON_MASK(b) (GDK_BUTTON1_MASK << ((b) - 1))

static FILE      *out;
static char      *folder_name;
static gboolean   list_mode;
static gboolean   compact_mode;
static gboolean   classic;
static gboolean   anywhere;
static GtkWidget *window;
static GtkWidget *pane;
static GdkWindow *bin;
static int        step;
static int        waited;
static guint32    stamp;
static char      *title_before;
static int        tabs_before;
static int        last_clicked = -1;
static int        home_item = -1;
static gboolean   menu_on_press;
static gboolean   primary_i_sent;
static gint64     last_click_time;
static guint      glib_handler;
static int        glib_criticals;

static void
report (gboolean passed, const char *what)
{
	test_probe_report (out, passed, what);
}

/* The tree's key delay once removed a timer that had already run (#2026102113191977). */
static void
count_glib_critical (const gchar *domain, GLogLevelFlags level, const gchar *message,
		     gpointer data)
{
	glib_criticals++;
	g_log_default_handler (domain, level, message, data);
}

/* The menu bar entry labeled `wanted`, mnemonic left out, or NULL. */
static GtkWidget *
menu_entry (const char *wanted)
{
	GtkWidget *bar = test_probe_find (window, "GtkMenuBar", FALSE);
	GtkWidget *found = NULL;
	GList *tops;
	GList *t;

	if (bar == NULL) {
		return NULL;
	}
	tops = gtk_container_get_children (GTK_CONTAINER (bar));
	for (t = tops; t != NULL && found == NULL; t = t->next) {
		GtkWidget *menu = GTK_IS_MENU_ITEM (t->data) ? gtk_menu_item_get_submenu (t->data) : NULL;
		GList *entries = menu != NULL ? gtk_container_get_children (GTK_CONTAINER (menu)) : NULL;
		GList *e;

		for (e = entries; e != NULL && found == NULL; e = e->next) {
			const char *label = GTK_IS_MENU_ITEM (e->data) ? gtk_menu_item_get_label (e->data) : NULL;
			char *plain = label != NULL ? g_strdup (label) : NULL;
			char *from;
			char *to;

			if (plain == NULL) {
				continue;
			}
			for (from = to = plain; *from != '\0'; from++) {
				if (*from != '_') {
					*to++ = *from;
				}
			}
			*to = '\0';
			if (strcmp (plain, wanted) == 0) {
				found = e->data;
			}
			g_free (plain);
		}
		g_list_free (entries);
	}
	g_list_free (tops);

	return found;
}

static gboolean
menu_entry_shown (const char *wanted)
{
	GtkWidget *entry = menu_entry (wanted);

	return entry != NULL && gtk_widget_get_visible (entry);
}

/* The status bar's text, which may be hidden, or "" for none. */
static const char *
status_text (void)
{
	GtkWidget *bar = test_probe_find (window, "GtkStatusbar", FALSE);
	GList *children;
	GList *l;
	const char *text = "";

	if (bar == NULL) {
		return text;
	}
	children = gtk_container_get_children (GTK_CONTAINER (gtk_statusbar_get_message_area (GTK_STATUSBAR (bar))));
	for (l = children; l != NULL; l = l->next) {
		if (GTK_IS_LABEL (l->data)) {
			text = gtk_label_get_text (l->data);
			break;
		}
	}
	g_list_free (children);

	return text;
}

static void
send (GdkWindow *window_for, GdkEventType type, guint button, double x, double y, guint state)
{
	GdkSeat *seat = gdk_display_get_default_seat (gdk_window_get_display (window_for));
	GdkEvent *event = gdk_event_new (type);
	int origin_x, origin_y;

	gdk_window_get_origin (window_for, &origin_x, &origin_y);
	gdk_device_warp (gdk_seat_get_pointer (seat), gdk_window_get_screen (window_for),
			 origin_x + (int) x, origin_y + (int) y);
	stamp += 20;
	if (type == GDK_MOTION_NOTIFY) {
		event->motion.window = g_object_ref (window_for);
		event->motion.time = stamp;
		event->motion.x = x;
		event->motion.y = y;
		event->motion.x_root = origin_x + x;
		event->motion.y_root = origin_y + y;
		event->motion.state = state;
	} else {
		event->button.window = g_object_ref (window_for);
		event->button.time = stamp;
		event->button.x = x;
		event->button.y = y;
		event->button.x_root = origin_x + x;
		event->button.y_root = origin_y + y;
		event->button.button = button;
		event->button.state = state;
	}
	gdk_event_set_device (event, gdk_seat_get_pointer (seat));
	gtk_main_do_event (event);
	gdk_event_free (event);
}

/* The icon view sends a press to the item the pointer last moved over. */
static void
press (GdkWindow *window_for, guint button, double x, double y, guint modifiers)
{
	send (window_for, GDK_MOTION_NOTIFY, 0, x, y, modifiers);
	send (window_for, GDK_BUTTON_PRESS, button, x, y, modifiers);
}

static void
press_release (GdkWindow *window_for, guint button, double x, double y, guint modifiers)
{
	press (window_for, button, x, y, modifiers);
	send (window_for, GDK_BUTTON_RELEASE, button, x, y, modifiers | BUTTON_MASK (button));
}

static void
key (guint keyval, GdkModifierType state)
{
	test_probe_key (window, GDK_KEY_PRESS, keyval, state);
	test_probe_key (window, GDK_KEY_RELEASE, keyval, state);
}

/* Notes whether the menu came with the press. */
static void
right_click (GdkWindow *window_for, double x, double y)
{
	stamp += 1000;
	press (window_for, 3, x, y, 0);
	menu_on_press = test_probe_shown_menu () != NULL;
	send (window_for, GDK_BUTTON_RELEASE, 3, x, y, GDK_BUTTON3_MASK);
}

static int
compare_ints (gconstpointer a, gconstpointer b)
{
	return *(const int *) a - *(const int *) b;
}

/* The items given, ending in -1, as test_probe_selection would put them. */
static char *
items (int first, ...)
{
	GArray *list = g_array_new (FALSE, FALSE, sizeof (int));
	GString *text = g_string_new (NULL);
	va_list args;
	guint i;
	int item;

	va_start (args, first);
	for (item = first; item >= 0; item = va_arg (args, int)) {
		g_array_append_val (list, item);
	}
	va_end (args);
	g_array_sort (list, compare_ints);
	for (i = 0; i < list->len; i++) {
		if (i == 0 || g_array_index (list, int, i) != g_array_index (list, int, i - 1)) {
			g_string_append_printf (text, "%s%d", text->len > 0 ? "," : "",
						g_array_index (list, int, i));
		}
	}
	g_array_free (list, TRUE);
	return g_string_free (text, FALSE);
}

/* lo to hi, both included, leaving out skip. */
static char *
run_of (int lo, int hi, int skip)
{
	GString *text = g_string_new (NULL);
	int i;

	for (i = MIN (lo, hi); i <= MAX (lo, hi); i++) {
		if (i != skip) {
			g_string_append_printf (text, "%s%d", text->len > 0 ? "," : "", i);
		}
	}
	return g_string_free (text, FALSE);
}

/* Under Nemo Anywhere the marks are part of every check in all 3 views, and
   under the other models the icon and compact views have none. */
static char *
marks (void)
{
	if (list_mode) {
		return anywhere ? test_probe_marked_rows (pane) : NULL;
	}
	return test_probe_marked_icons (pane);
}

static void
want (char *wanted, const char *what)
{
	char *got = test_probe_selection (pane);
	char *marked = marks ();
	char *line = marked != NULL ?
		g_strdup_printf ("%s (selected %s, marked %s, want %s)", what, got, marked, wanted) :
		g_strdup_printf ("%s (selected %s, want %s)", what, got, wanted);

	report (strcmp (got, wanted) == 0 &&
		(marked == NULL || strcmp (marked, anywhere ? got : "") == 0), line);
	g_free (line);
	g_free (marked);
	g_free (got);
	g_free (wanted);
}

static double
row_y (int row)
{
	GtkTreePath *path = gtk_tree_path_new_from_indices (row, -1);
	GdkRectangle area;

	gtk_tree_view_get_background_area (GTK_TREE_VIEW (pane), path, NULL, &area);
	gtk_tree_path_free (path);
	return area.y + area.height / 2;
}

/* The name an item shows: the name column's text in the list view, and the
   accessible name of the icon otherwise. */
static char *
item_name (int item)
{
	char *name = NULL;

	if (list_mode) {
		GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (pane));
		/* The name column, which isn't the first one under Nemo Anywhere. */
		GtkTreeViewColumn *column = gtk_tree_view_get_expander_column (GTK_TREE_VIEW (pane));
		GtkTreePath *path = gtk_tree_path_new_from_indices (item, -1);
		GtkTreeIter iter;
		GList *cells, *l;

		if (gtk_tree_model_get_iter (model, &iter, path)) {
			gtk_tree_view_column_cell_set_cell_data (column, model, &iter, FALSE, FALSE);
			cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (column));
			for (l = cells; l != NULL && name == NULL; l = l->next) {
				if (GTK_IS_CELL_RENDERER_TEXT (l->data)) {
					g_object_get (l->data, "text", &name, NULL);
				}
			}
			g_list_free (cells);
		}
		gtk_tree_path_free (path);
	} else {
		AtkObject *child = atk_object_ref_accessible_child (gtk_widget_get_accessible (pane), item);

		name = g_strdup (atk_object_get_name (child));
		g_object_unref (child);
	}
	return name;
}

/* The item with this name, or -1. What else is in the home folder depends
   on the box, so its folders are found by name (#2026102821124143). */
static int
item_named (const char *wanted)
{
	int i;

	for (i = 0; i < test_probe_item_count (pane); i++) {
		char *name = item_name (i);
		gboolean found = name != NULL && strcmp (name, wanted) == 0;

		g_free (name);
		if (found) {
			return i;
		}
	}
	return -1;
}

static void
item_point (int item, double *x, double *y)
{
	EelCanvasItem *canvas;

	if (list_mode) {
		*x = 40;
		*y = row_y (item);
		return;
	}
	canvas = test_probe_icon_item (pane, item);
	*x = (canvas->x1 + canvas->x2) / 2;
	*y = (canvas->y1 + canvas->y2) / 2;
}

/* Rows line up by their tops. Icon view centers each column, and compact
   view lines each one up on the left. */
static double
column_of (EelCanvasItem *canvas)
{
	return compact_mode ? canvas->x1 : (canvas->x1 + canvas->x2) / 2;
}

/* The nearest item one step over, by where the icons are, or -1. dx and dy
   are -1, 0 or 1, one of them 0. */
static int
next_item (int item, int dx, int dy)
{
	EelCanvasItem *from;
	double best = -1;
	int found = -1;
	int i;

	if (list_mode) {
		i = item + dy;
		return dx == 0 && i >= 0 && i < test_probe_item_count (pane) ? i : -1;
	}

	from = test_probe_icon_item (pane, item);
	for (i = 0; i < test_probe_item_count (pane); i++) {
		EelCanvasItem *other = test_probe_icon_item (pane, i);
		double across = dy != 0 ? column_of (other) - column_of (from) : other->y1 - from->y1;
		double along = dy != 0 ? (other->y1 - from->y1) * dy : (column_of (other) - column_of (from)) * dx;

		if (i == item || ABS (across) > 4 || along < 4) {
			continue;
		}
		if (best < 0 || along < best) {
			best = along;
			found = i;
		}
	}
	return found;
}

static void
click (int item, guint modifiers)
{
	double x, y;

	item_point (item, &x, &y);
	/* The views time a double click by the clock, not by the event, so a
	   second click on one item waits it out. */
	if (item == last_clicked && g_get_monotonic_time () - last_click_time < 800 * 1000) {
		g_usleep ((gulong) (800 * 1000 - (g_get_monotonic_time () - last_click_time)));
	}
	stamp += 1000;
	press_release (bin, 1, x, y, modifiers);
	last_clicked = item;
	last_click_time = g_get_monotonic_time ();
}

static gboolean
click_blank (guint modifiers)
{
	double x = 0, y = 0;

	if (list_mode) {
		GtkTreePath *path = gtk_tree_path_new_from_indices (test_probe_item_count (pane) - 1, -1);
		GdkRectangle area;

		gtk_tree_view_get_background_area (GTK_TREE_VIEW (pane), path, NULL, &area);
		gtk_tree_path_free (path);
		x = 40;
		y = area.y + area.height + 20;
		if (y >= gdk_window_get_height (bin)) {
			return FALSE;
		}
	} else {
		double near_x, near_y;

		item_point (test_probe_item_count (pane) - 1, &near_x, &near_y);
		if (!test_probe_icon_blank (pane, 8, near_x, near_y, &x, &y)) {
			return FALSE;
		}
	}
	stamp += 1000;
	press_release (bin, 1, x, y, modifiers);
	return TRUE;
}

static gboolean
find_pane (void)
{
	GtkWidget *view = test_probe_view (window, list_mode);

	if (view == NULL) {
		return FALSE;
	}
	pane = view;
	bin = list_mode ? gtk_tree_view_get_bin_window (GTK_TREE_VIEW (pane))
			: gtk_layout_get_bin_window (GTK_LAYOUT (pane));
	return TRUE;
}

static GtkTreeView *
folder_tree (void)
{
	GtkWidget *side = test_probe_find (window, "FMTreeView", TRUE);
	GtkWidget *tree = side != NULL ? test_probe_find (side, "GtkTreeView", TRUE) : NULL;

	return GTK_IS_TREE_VIEW (tree) ? GTK_TREE_VIEW (tree) : NULL;
}

/* "0:2", or "" with nothing selected. */
static char *
tree_selected (GtkTreeView *tree)
{
	GtkTreeModel *model;
	GtkTreeIter iter;

	if (!gtk_tree_selection_get_selected (gtk_tree_view_get_selection (tree), &model, &iter)) {
		return g_strdup ("");
	}
	return gtk_tree_model_get_string_from_iter (model, &iter);
}

/* Adds each marked row under parent to marked, as tree_selected names it. */
static void
tree_marked_rows (GtkTreeModel *model, GtkTreeViewColumn *column, GtkTreeIter *parent, GString *marked)
{
	GtkTreeIter iter;
	gboolean more;

	for (more = gtk_tree_model_iter_children (model, &iter, parent); more;
	     more = gtk_tree_model_iter_next (model, &iter)) {
		GList *cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (column));
		char *text = NULL;

		gtk_tree_view_column_cell_set_cell_data (column, model, &iter, FALSE, FALSE);
		if (cells != NULL) {
			g_object_get (cells->data, "text", &text, NULL);
		}
		g_list_free (cells);
		if (text != NULL && text[0] != '\0') {
			char *row = gtk_tree_model_get_string_from_iter (model, &iter);

			g_string_append_printf (marked, "%s%s", marked->len > 0 ? " " : "", row);
			g_free (row);
		}
		g_free (text);
		tree_marked_rows (model, column, &iter, marked);
	}
}

/* Under Nemo Anywhere the tree's first column has the dim checkmark, on the
   selected row only (#2026111013031711). The other models have no column for it. */
static gboolean
tree_marks_follow (GtkTreeView *tree, const char *selected)
{
	GtkTreeViewColumn *column = gtk_tree_view_get_column (tree, 0);
	GString *marked;
	gboolean right;

	if (!anywhere) {
		return gtk_tree_view_get_n_columns (tree) == 1;
	}
	if (gtk_tree_view_get_n_columns (tree) != 2 || column == gtk_tree_view_get_expander_column (tree) ||
	    gtk_tree_view_column_get_width (column) <= 0 || gtk_tree_view_column_get_width (column) >= 40) {
		return FALSE;
	}
	marked = g_string_new (NULL);
	tree_marked_rows (gtk_tree_view_get_model (tree), column, NULL, marked);
	right = strcmp (marked->str, selected) == 0;
	if (!right) {
		fprintf (out, "# tree marks on \"%s\", selected \"%s\"\n", marked->str, selected);
	}
	g_string_free (marked, TRUE);
	return right;
}

static void
want_tree (GtkTreeView *tree, const char *wanted, const char *what)
{
	char *got = tree_selected (tree);
	char *line = g_strdup_printf ("%s (tree row %s, want %s)", what, got, wanted);

	report (strcmp (got, wanted) == 0 && tree_marks_follow (tree, got), line);
	g_free (line);
	g_free (got);
}

static void
tree_row_point (GtkTreeView *tree, const char *row, double *x, double *y)
{
	GtkTreePath *path = gtk_tree_path_new_from_string (row);
	GdkRectangle area;

	gtk_tree_view_get_cell_area (tree, path, gtk_tree_view_get_expander_column (tree), &area);
	gtk_tree_path_free (path);
	*x = area.x + 30;
	*y = area.y + area.height / 2;
}

static void
click_tree_row (GtkTreeView *tree, const char *row, guint modifiers)
{
	double x, y;

	tree_row_point (tree, row, &x, &y);
	stamp += 1000;
	press_release (gtk_tree_view_get_bin_window (tree), 1, x, y, modifiers);
}

static int
tab_count (void)
{
	GtkWidget *notebook = test_probe_find (window, "GtkNotebook", TRUE);

	return notebook != NULL ? gtk_notebook_get_n_pages (GTK_NOTEBOOK (notebook)) : -1;
}

/* The title can change more than once on the way to a folder, and a key in
   the tree opens its row a moment later, so it has to sit still a while. */
static gboolean
title_changed (void)
{
	static char *seen;
	static gint64 seen_at;
	const char *title = gtk_window_get_title (GTK_WINDOW (window));

	if (g_strcmp0 (title, seen) != 0) {
		g_free (seen);
		seen = g_strdup (title);
		seen_at = g_get_monotonic_time ();
		return FALSE;
	}
	return g_get_monotonic_time () - seen_at > 800 * 1000 &&
	       g_strcmp0 (title, title_before) != 0;
}

static void
note_title (void)
{
	g_free (title_before);
	title_before = g_strdup (gtk_window_get_title (GTK_WINDOW (window)));
}

/* The list hides its cursor's outline with these, and an icon says whether
   it draws one. */
static gboolean
outline_shown (void)
{
	GtkStyleContext *context = gtk_widget_get_style_context (pane);
	int i;

	if (list_mode) {
		return !gtk_style_context_has_class (context, "nemo-focus-quiet") &&
		       !gtk_style_context_has_class (context, "nemo-cursor-forgotten");
	}
	for (i = 0; i < test_probe_item_count (pane); i++) {
		gboolean outlined = FALSE;

		g_object_get (test_probe_icon_item (pane, i), "focus-outline", &outlined, NULL);
		if (outlined) {
			return TRUE;
		}
	}
	return FALSE;
}

/* The icon views' type-ahead is a popup window of its own. */
static gboolean
typeahead_shown (void)
{
	GList *toplevels, *l;
	gboolean shown = FALSE;

	if (list_mode) {
		GtkEntry *entry = gtk_tree_view_get_search_entry (GTK_TREE_VIEW (pane));

		return entry != NULL && gtk_widget_get_mapped (GTK_WIDGET (entry));
	}
	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL && !shown; l = l->next) {
		shown = gtk_window_get_window_type (l->data) == GTK_WINDOW_POPUP &&
			test_probe_find (l->data, "GtkEntry", TRUE) != NULL;
	}
	g_list_free (toplevels);
	return shown;
}

/* The far end of an item's column, or of its row in the compact view, which
   scrolls sideways. */
static int
page_end (int item, int toward)
{
	int next;

	while ((next = next_item (item, compact_mode ? toward : 0, compact_mode ? 0 : toward)) >= 0) {
		item = next;
	}
	return item;
}

/* The item one step over, or the same one at an edge. */
static int
step_or_stay (int item, int dx, int dy)
{
	int next = next_item (item, dx, dy);

	return next >= 0 ? next : item;
}

/* Nemo Anywhere's own icon view keys (#2026102412041969). The compact view
   shares them, in its own layout, below. */
static void
anywhere_icon_keys (void)
{
	int b1 = next_item (1, 0, 1);
	int b2 = next_item (2, 0, 1);
	int c1 = next_item (b1, 0, 1);
	int r2 = next_item (1, 1, 0);
	int r3 = next_item (r2, 1, 0);
	int r4 = next_item (r3, 1, 0);
	char *run;

	if (b1 < 0 || b2 < 0 || c1 < 0 || r4 < 0) {
		report (FALSE, "there are 3 rows of 5 icons or more");
		return;
	}
	click (2, 0);
	report (!outline_shown (), "a click shows no focus outline");
	click (b1, 0);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	report (!outline_shown (), "nor does Shift+Down");
	key (GDK_KEY_Up, 0);
	want (items (1, -1), "Up counts from the first item of a run");
	click (b1, 0);
	key (GDK_KEY_Up, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, 0);
	want (items (c1, -1), "and Down from the last");
	click (r3, 0);
	key (GDK_KEY_Left, GDK_SHIFT_MASK);
	key (GDK_KEY_Right, 0);
	want (items (r4, -1), "Right counts from the last item of a run");
	click (r2, 0);
	key (GDK_KEY_Right, GDK_SHIFT_MASK);
	key (GDK_KEY_Left, 0);
	want (items (1, -1), "and Left from the first");
	click (b2, 0);
	key (GDK_KEY_Left, GDK_SHIFT_MASK);
	key (GDK_KEY_Page_Down, 0);
	want (items (page_end (b2, 1), -1), "Page Down counts from the last item of a run");
	click (b1, 0);
	key (GDK_KEY_Right, GDK_SHIFT_MASK);
	key (GDK_KEY_Page_Up, 0);
	want (items (1, -1), "and Page Up from the first");

	click (1, 0);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	want (items (1, -1), "Ctrl+Down twice leaves the selection alone");
	report (outline_shown (), "and the focus outline shows on the icon it went to");
	key (GDK_KEY_Down, 0);
	want (items (step_or_stay (c1, 0, 1), -1), "Down then counts from the focus");
	report (!outline_shown (), "and the outline goes");

	click (1, 0);
	key (GDK_KEY_Right, GDK_CONTROL_MASK);
	report (outline_shown (), "Ctrl+Right shows the focus outline");
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	report (!outline_shown (), "and it goes once Ctrl+Space selects the focused icon");
	key (GDK_KEY_Right, GDK_CONTROL_MASK);
	key (GDK_KEY_Right, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	want (items (1, r2, r3, r4, -1), "Ctrl+Shift+Right adds the run from the Ctrl+Space icon and keeps the rest");
	key (GDK_KEY_Down, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	want (run_of (1, next_item (r4, 0, 1), -1), "and Ctrl+Shift+Down runs on from it to the row below");

	/* #2026111019540326 */
	click (1, 0);
	key (GDK_KEY_Right, GDK_CONTROL_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	key (GDK_KEY_Right, GDK_SHIFT_MASK);
	want (run_of (r2, r3, -1), "Shift+Right after Ctrl+Space took an icon out runs from that icon");
	click (2, 0);
	click (4, GDK_CONTROL_MASK);
	click (2, GDK_CONTROL_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (items (2, 4, -1), "Ctrl+Space after a Ctrl+click took an icon out puts it back");

	/* #2026112815520054 */
	click (c1, 0);
	click (1, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	want (run_of (b1, c1, -1), "Shift+Down after a Shift+click runs from the anchor to the icon below the one clicked");
	click (c1, 0);
	click (1, GDK_SHIFT_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (run_of (1, c1, 1), "Ctrl+Space after a Shift+click takes the icon clicked out");
	click (1, 0);
	click (c1, GDK_CONTROL_MASK);
	click (2, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	run = run_of (2, b2, -1);
	want (g_strdup_printf ("1,%s,%d", run, c1), "Ctrl+Shift+Down after a Ctrl+click adds the run from the icon clicked");
	g_free (run);
	/* #2026112815520053 */
	click (1, 0);
	key (GDK_KEY_Right, GDK_SHIFT_MASK);
	key (GDK_KEY_Right, GDK_SHIFT_MASK);
	click (1, 0);
	key (GDK_KEY_Right, GDK_SHIFT_MASK);
	want (run_of (1, r2, -1), "a click on an icon of a run moves the focus there, for Shift+Right");

	key (GDK_KEY_Escape, 0);
	want (g_strdup (""), "Escape clears the selection");
	report (!outline_shown (), "and shows no focus outline");
	key (GDK_KEY_Escape, 0);
	want (g_strdup (""), "a second Escape changes nothing");
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (g_strdup (""), "nor does Ctrl+Space with no focus");
	report (!outline_shown (), "and it shows no outline");
	key (GDK_KEY_Right, 0);
	want (items (0, -1), "and Right then starts at the first item");

	click (3, 0);
	key (GDK_KEY_space, 0);
	want (items (3, -1), "Space leaves the selection alone");
	report (!typeahead_shown (), "and starts no type-ahead");
}

/* The icon view's keys in the compact view (#2026102412041971). Items run
   down each column, so a run is in that order: Up and Down step through it,
   and Left, Right and the page keys go a column across. */
static void
anywhere_compact_keys (void)
{
	int r2 = next_item (1, 1, 0);
	int r3 = r2 >= 0 ? next_item (r2, 1, 0) : -1;
	int d1 = r2 >= 0 ? next_item (r2, 0, 1) : -1;
	int d2 = d1 >= 0 ? next_item (d1, 0, 1) : -1;
	int e2 = d2 >= 0 ? next_item (d2, 1, 0) : -1;
	int head = next_item (0, 1, 0);
	int foot = 0, next;
	char *run;

	while ((next = next_item (foot, 0, 1)) >= 0) {
		foot = next;
	}
	/* The first column's foot is the item just before the next one's head. */
	if (r3 < 0 || e2 < 0 || foot < 4 || head != foot + 1) {
		report (FALSE, "there are 3 columns of 5 items or more");
		return;
	}
	click (2, 0);
	report (!outline_shown (), "a click shows no focus outline");
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	report (!outline_shown (), "nor does Shift+Down");
	key (GDK_KEY_Up, 0);
	want (items (1, -1), "Up counts from the first item of a run");
	click (2, 0);
	key (GDK_KEY_Up, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, 0);
	want (items (3, -1), "and Down from the last");
	click (foot - 1, 0);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, 0);
	want (items (head, -1), "Down from the last item of a run at a column's foot goes on to the next column's head");
	click (head, 0);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	key (GDK_KEY_Up, 0);
	want (items (foot, -1), "and Up from the first back to the foot");
	click (r2, 0);
	key (GDK_KEY_Left, GDK_SHIFT_MASK);
	key (GDK_KEY_Right, 0);
	want (items (r3, -1), "Right counts from the last item of a run");
	click (r2, 0);
	key (GDK_KEY_Right, GDK_SHIFT_MASK);
	key (GDK_KEY_Left, 0);
	want (items (1, -1), "and Left from the first");
	click (3, 0);
	key (GDK_KEY_Up, GDK_SHIFT_MASK);
	key (GDK_KEY_Page_Down, 0);
	want (items (page_end (3, 1), -1), "Page Down counts from the last item of a run");
	click (r2, 0);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	key (GDK_KEY_Page_Up, 0);
	want (items (page_end (r2, -1), -1), "and Page Up from the first");

	click (1, 0);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	want (items (1, -1), "Ctrl+Down twice leaves the selection alone");
	report (outline_shown (), "and the focus outline shows on the item it went to");
	key (GDK_KEY_Down, 0);
	want (items (4, -1), "Down then counts from the focus");
	report (!outline_shown (), "and the outline goes");

	click (1, 0);
	key (GDK_KEY_Right, GDK_CONTROL_MASK);
	report (outline_shown (), "Ctrl+Right shows the focus outline");
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	report (!outline_shown (), "and it goes once Ctrl+Space selects the focused item");
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	want (items (1, r2, d1, d2, -1), "Ctrl+Shift+Down adds the run from the Ctrl+Space item and keeps the rest");
	key (GDK_KEY_Right, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	run = run_of (r2, e2, -1);
	want (g_strdup_printf ("1,%s", run), "and Ctrl+Shift+Right runs on from it to the next column");
	g_free (run);

	/* #2026111019540326 */
	click (1, 0);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	want (run_of (2, 3, -1), "Shift+Down after Ctrl+Space took an item out runs from that item");
	click (2, 0);
	click (4, GDK_CONTROL_MASK);
	click (2, GDK_CONTROL_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (items (2, 4, -1), "Ctrl+Space after a Ctrl+click took an item out puts it back");

	/* #2026112815520054 */
	click (3, 0);
	click (1, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	want (run_of (2, 3, -1), "Shift+Down after a Shift+click runs from the anchor to the item below the one clicked");

	key (GDK_KEY_Escape, 0);
	want (g_strdup (""), "Escape clears the selection");
	report (!outline_shown (), "and shows no focus outline");
	key (GDK_KEY_Escape, 0);
	want (g_strdup (""), "a second Escape changes nothing");
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (g_strdup (""), "nor does Ctrl+Space with no focus");
	report (!outline_shown (), "and it shows no outline");
	key (GDK_KEY_Down, 0);
	want (items (0, -1), "and Down then starts at the first item");

	click (3, 0);
	key (GDK_KEY_space, 0);
	want (items (3, -1), "Space leaves the selection alone");
	report (!typeahead_shown (), "and starts no type-ahead");
}

/* Nemo Anywhere's own list keys (#2026102412041967). */
static void
anywhere_list_keys (void)
{
	click (2, 0);
	report (!outline_shown (), "a click shows no focus outline");
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	key (GDK_KEY_Up, 0);
	want (items (1, -1), "Up counts from the first item of a run");
	click (4, 0);
	key (GDK_KEY_Up, GDK_SHIFT_MASK);
	key (GDK_KEY_Up, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, 0);
	want (items (5, -1), "and Down from the last");

	click (2, 0);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	want (items (2, -1), "Ctrl+Down twice leaves the selection alone");
	report (outline_shown (), "and the focus outline shows on the row it went to");
	key (GDK_KEY_Down, 0);
	want (items (5, -1), "Down then counts from the focus");
	report (!outline_shown (), "and the outline goes");

	click (5, 0);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	report (!outline_shown (), "the outline goes once Ctrl+Space selects the focused row");
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	want (items (5, 6, 7, 8, -1), "Ctrl+Shift+Down adds the run from the Ctrl+Space row and keeps the rest");
	click (3, GDK_SHIFT_MASK);
	want (run_of (3, 6, -1), "and a Shift+click then runs from that row too");

	/* #2026111012592994 */
	click (2, 0);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	click (6, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	want (run_of (2, 6, -1), "a Ctrl+Shift+click after Ctrl+Down runs from the anchor, not the focus");
	click (0, GDK_SHIFT_MASK);
	want (run_of (0, 2, -1), "and the anchor stays");
	click (2, 0);
	click (4, GDK_CONTROL_MASK);
	click (2, GDK_CONTROL_MASK);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (items (2, 4, -1), "a Ctrl+click that takes a row out moves the focus there, for Ctrl+Space");

	/* #2026112815520053 */
	click (1, 0);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	click (1, 0);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	want (run_of (1, 2, -1), "a click on a row of a run moves the focus there, for Shift+Down");
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	click (1, 0);
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (g_strdup (""), "and for Ctrl+Space");
	/* #2026112815520054 */
	click (7, 0);
	click (1, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	want (run_of (2, 7, -1), "Shift+Down after a Shift+click runs from the anchor to the row below the one clicked");
	click (1, 0);
	click (7, GDK_CONTROL_MASK);
	click (2, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	want (items (1, 2, 3, 7, -1), "Ctrl+Shift+Down after a Ctrl+click adds the run from the row clicked");

	key (GDK_KEY_Escape, 0);
	want (g_strdup (""), "Escape clears the selection");
	report (!outline_shown (), "and shows no focus outline");
	key (GDK_KEY_Escape, 0);
	want (g_strdup (""), "a second Escape changes nothing");
	key (GDK_KEY_Down, 0);
	want (items (0, -1), "and Down then starts at the first item");

	click (3, 0);
	key (GDK_KEY_space, 0);
	want (items (3, -1), "Space leaves the selection alone");
	report (!typeahead_shown (), "and starts no type-ahead");
}

static int
last_item (void)
{
	return test_probe_item_count (pane) - 1;
}

/* What a step came to. WAIT has it called again on the next tick. */
typedef enum { WAIT, NEXT, END } Outcome;

/* The mouse. */

static void
check_checkmark_column (void)
{
	GtkTreeViewColumn *column = test_probe_checkmark_column (pane);
	int width = column != NULL ? gtk_tree_view_column_get_width (column) : 0;
	gboolean thin = column == NULL || (gtk_tree_view_get_expander_column (GTK_TREE_VIEW (pane)) != column && width > 0 && width < 40);
	char *line = g_strdup_printf ("%s (%d px)",
		anywhere ? "the checkmark column is first and thin, with no expanders in it" :
		"there is no checkmark column", width);

	report ((column != NULL) == anywhere && thin, line);
	g_free (line);
}

static Outcome
plain_click (void)
{
	if (list_mode) {
		check_checkmark_column ();
	}
	click (1, 0);
	want (items (1, -1), "a click selects the item alone");
	return NEXT;
}

static Outcome
ctrl_click_adds (void)
{
	click (3, GDK_CONTROL_MASK);
	want (items (1, 3, -1), "Ctrl+click adds the item");
	return NEXT;
}

static Outcome
ctrl_click_takes_out (void)
{
	click (1, GDK_CONTROL_MASK);
	want (items (3, -1), "Ctrl+click on a selected item takes it out");
	return NEXT;
}

static Outcome
shift_click (void)
{
	click (2, 0);
	click (5, GDK_SHIFT_MASK);
	want (run_of (2, 5, -1), "Shift+click selects the run from the last click, in place of the selection");
	return NEXT;
}

static Outcome
second_shift_click (void)
{
	click (0, GDK_SHIFT_MASK);
	want (run_of (0, 2, -1), "a second Shift+click runs from the same item");
	return NEXT;
}

static Outcome
ctrl_shift_click (void)
{
	click (6, 0);
	click (2, GDK_CONTROL_MASK);
	click (4, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	want (items (2, 3, 4, 6, -1), "Ctrl+Shift+click adds the run from the last Ctrl+click");
	if (anywhere) {
		/* #2026111012335173 */
		click (0, GDK_SHIFT_MASK);
		want (run_of (0, 2, -1), "and a Shift+click then runs from the same item");
		click (6, 0);
		click (2, GDK_CONTROL_MASK);
		click (4, GDK_SHIFT_MASK);
		want (run_of (2, 4, -1), "a Shift+click after a Ctrl+click runs from the Ctrl+clicked item");
		/* #2026111019540326 */
		click (2, 0);
		click (4, GDK_CONTROL_MASK);
		click (2, GDK_CONTROL_MASK);
		click (5, GDK_SHIFT_MASK);
		want (run_of (2, 5, -1), "a Shift+click after a Ctrl+click took an item out runs from that item");
		/* #2026111019540307 */
		click (2, 0);
		click (6, GDK_CONTROL_MASK);
		click (3, GDK_CONTROL_MASK);
		click (6, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		want (run_of (2, 6, -1), "a Ctrl+Shift+click on a selected item adds the run from the anchor");
		click (0, GDK_SHIFT_MASK);
		want (run_of (0, 3, -1), "and the anchor stays");
	}
	return NEXT;
}

static Outcome
blank_clicks (void)
{
	if (!click_blank (0)) {
		report (FALSE, "there is a spot clear of the items");
		return NEXT;
	}
	want (g_strdup (""), "a click on empty space clears the selection");
	/* Upstream's list clears it even with Ctrl, and its icon views keep
	   it with Shift too. */
	click (1, 0);
	click_blank (GDK_CONTROL_MASK);
	if (list_mode && classic) {
		want (g_strdup (""), "and so does a Ctrl+click there");
	} else {
		want (items (1, -1), "a Ctrl+click there keeps it");
	}
	click (1, 0);
	click_blank (GDK_SHIFT_MASK);
	if (!list_mode && classic) {
		want (items (1, -1), "a Shift+click there keeps it");
	} else {
		want (g_strdup (""), "a Shift+click there clears it");
	}
	return NEXT;
}

static Outcome
right_click_selected (void)
{
	double x, y;

	test_probe_close_menu ();
	click (1, 0);
	click (2, GDK_CONTROL_MASK);
	item_point (2, &x, &y);
	right_click (bin, x, y);
	return NEXT;
}

static Outcome
selected_item_menu (void)
{
	if (test_probe_shown_menu () == NULL) {
		return WAIT;
	}
	report (TRUE, "a right-click on a selected item opens the menu");
	report (menu_on_press == classic, classic ? "on the press" : "on the release");
	want (items (1, 2, -1), "and keeps the selection");
	test_probe_close_menu ();
	return NEXT;
}

static Outcome
right_click_unselected (void)
{
	double x, y;

	item_point (4, &x, &y);
	right_click (bin, x, y);
	return NEXT;
}

static Outcome
unselected_item_menu (void)
{
	if (test_probe_shown_menu () == NULL) {
		return WAIT;
	}
	want (items (4, -1), "a right-click on an item not selected selects it alone first");
	test_probe_close_menu ();
	return NEXT;
}

/* The keys. */

static Outcome
key_down (void)
{
	click (2, 0);
	key (GDK_KEY_Down, 0);
	want (items (next_item (2, 0, 1), -1), "Down selects the next item down alone");
	return NEXT;
}

static Outcome
key_up (void)
{
	key (GDK_KEY_Up, 0);
	want (items (2, -1), "Up selects the next item up alone");
	return NEXT;
}

static Outcome
key_right (void)
{
	key (GDK_KEY_Right, 0);
	want (items (list_mode ? 2 : next_item (2, 1, 0), -1),
	      list_mode ? "Right on a file row changes nothing" : "Right selects the next item over alone");
	return NEXT;
}

static Outcome
key_left (void)
{
	key (GDK_KEY_Left, 0);
	want (items (2, -1), list_mode ? "nor does Left" : "Left selects the next item back alone");
	return NEXT;
}

static Outcome
key_end (void)
{
	key (GDK_KEY_End, 0);
	want (items (last_item (), -1), "End selects the last item alone");
	return NEXT;
}

static Outcome
key_home (void)
{
	key (GDK_KEY_Home, 0);
	want (items (0, -1), "Home selects the first item alone");
	return NEXT;
}

static Outcome
shift_down (void)
{
	click (2, 0);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	want (run_of (2, next_item (next_item (2, 0, 1), 0, 1), -1),
	      "Shift+Down twice selects the run from the clicked item");
	return NEXT;
}

static Outcome
shift_up (void)
{
	key (GDK_KEY_Up, GDK_SHIFT_MASK);
	want (run_of (2, next_item (2, 0, 1), -1), "Shift+Up takes the run back one");
	return NEXT;
}

static Outcome
ctrl_down (void)
{
	click (5, 0);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	want (items (5, -1), "Ctrl+Down leaves the selection alone");
	return NEXT;
}

static Outcome
ctrl_space_adds (void)
{
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (items (5, next_item (5, 0, 1), -1), "Ctrl+Space then adds the item Ctrl+Down went to");
	return NEXT;
}

static Outcome
ctrl_space_takes_out (void)
{
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (items (5, -1), "and a second Ctrl+Space takes it out");
	return NEXT;
}

static Outcome
click_in_run (void)
{
	click (1, 0);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	click (1, 0);
	want (items (1, -1), "a click on one item of a selection selects it alone");
	key (GDK_KEY_Down, 0);
	/* v1's list keeps its keyboard cursor on the row Shift+Down reached.
	   Nemo Anywhere counts from the selection. */
	want (items (list_mode && !anywhere ? 4 : next_item (1, 0, 1), -1),
	      list_mode && !anywhere ? "and Down then counts from where Shift+Down left the cursor" :
				       "and Down then counts from the clicked item");
	return NEXT;
}

static Outcome
select_all (void)
{
	key (GDK_KEY_a, GDK_CONTROL_MASK);
	want (run_of (0, last_item (), -1), "Ctrl+A selects everything");
	if (!anywhere) {
		report (menu_entry_shown ("Select all") && menu_entry_shown ("Invert selection") &&
			!menu_entry_shown ("Select none"),
			"the Edit menu has Select all and Invert selection, and no Select none");
		return NEXT;
	}
	report (menu_entry_shown ("Select all") && menu_entry_shown ("Select none") &&
		menu_entry_shown ("Invert selection"),
		"the Edit menu has Select all, Select none and Invert selection");
	if (menu_entry ("Select none") != NULL) {
		gtk_menu_item_activate (GTK_MENU_ITEM (menu_entry ("Select none")));
	}
	want (g_strdup (""), "Select none clears the selection");
	key (GDK_KEY_a, GDK_CONTROL_MASK);
	want (run_of (0, last_item (), -1), "and Ctrl+A then selects everything again");
	return NEXT;
}

/* With everything selected, since Ctrl+A. The line is written at idle, so it may not be there yet. */
static Outcome
status_line (void)
{
	gboolean selected = strstr (status_text (), " selected") != NULL;
	gboolean acts_on = g_str_has_prefix (status_text (), "Ready to act on ") &&
			   strstr (status_text (), ";  Free space: ") != NULL;
	char *line;

	if ((!selected || acts_on != anywhere) && waited < test_probe_limit (20)) {
		return WAIT;
	}
	line = g_strdup_printf ("%s (\"%s\")",
		anywhere ? "the status bar says what a command would act on" :
			   "the status bar gives the selected count without \"Ready to act on\"",
		status_text ());
	report (selected && acts_on == anywhere, line);
	g_free (line);
	return NEXT;
}

static void
invert (void)
{
	click (2, 0);
	key (GDK_KEY_I, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	want (run_of (0, last_item (), 2), "Ctrl+Shift+I inverts the selection");
	key (GDK_KEY_i, GDK_CONTROL_MASK);
}

/* Nemo Anywhere v1 and Nemo Classic keep Ctrl+I for Properties. */
static Outcome
status_line_and_ctrl_i (void)
{
	GtkWidget *properties;

	if (!primary_i_sent) {
		if (status_line () == WAIT) {
			return WAIT;
		}
		invert ();
		primary_i_sent = TRUE;
	}
	if (anywhere) {
		want (items (2, -1), "Ctrl+I inverts it too");
		key (GDK_KEY_i, GDK_CONTROL_MASK);
		want (run_of (0, last_item (), 2), "and a second Ctrl+I inverts it back");
		return NEXT;
	}
	properties = test_probe_window ("NemoPropertiesWindow");
	if (properties == NULL && waited < test_probe_limit (50)) {
		return WAIT;
	}
	report (properties != NULL, "Ctrl+I opens Properties");
	if (properties != NULL) {
		gtk_widget_destroy (properties);
	}
	want (run_of (0, last_item (), 2), "and leaves the selection alone");
	return NEXT;
}

static void
escape_and_ends (void)
{
	key (GDK_KEY_Escape, 0);
	if (classic) {
		want (run_of (0, last_item (), 2), "Escape leaves the selection alone");
	} else {
		want (g_strdup (""), "Escape clears the selection");
	}
	click (0, 0);
	key (GDK_KEY_End, GDK_SHIFT_MASK);
	want (run_of (0, last_item (), -1), "Shift+End selects the run to the last item");
	key (GDK_KEY_Home, GDK_SHIFT_MASK);
	want (items (0, -1), "and Shift+Home takes it back to the first");
}

static void
ctrl_end (void)
{
	click (3, 0);
	key (GDK_KEY_End, GDK_CONTROL_MASK);
	if (anywhere) {
		want (items (last_item (), -1), "Ctrl+End selects the last item alone, as End does");
		key (GDK_KEY_space, GDK_CONTROL_MASK);
		want (g_strdup (""), "and Ctrl+Space then takes it out");
	} else {
		want (items (3, -1), "Ctrl+End leaves the selection alone");
		key (GDK_KEY_space, GDK_CONTROL_MASK);
		want (items (3, last_item (), -1), "and Ctrl+Space then adds the last item");
	}
}

static void
ctrl_shift_down (void)
{
	click (1, 0);
	key (GDK_KEY_Down, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	/* Upstream's keyboard band flips what it crosses against what
	   was selected when the last mouse band began, item 1 here
	   (the Shift+click on empty space). */
	if (list_mode && !anywhere) {
		want (items (1, -1), "Ctrl+Shift+Down leaves the list's selection alone");
	} else if (classic) {
		want (items (next_item (1, 0, 1), -1),
		      "Ctrl+Shift+Down flips the clicked item out and the next one down in");
	} else if (anywhere) {
		want (run_of (1, next_item (1, 0, 1), -1), "Ctrl+Shift+Down adds the run to the next item down");
	} else {
		want (items (1, next_item (1, 0, 1), -1), "Ctrl+Shift+Down adds the next item down");
	}
}

/* Every row is in sight, and v1's icon views don't take the key. */
static void
page_down (void)
{
	click (0, 0);
	key (GDK_KEY_Page_Down, 0);
	if (list_mode) {
		want (items (last_item (), -1), "Page Down selects the last row in sight alone");
	} else if (anywhere) {
		want (items (page_end (0, 1), -1), "Page Down selects the farthest item a page on alone");
	} else {
		want (items (0, -1), "Page Down leaves the selection alone");
	}
}

static void
ctrl_home (void)
{
	click (3, 0);
	key (GDK_KEY_Home, GDK_CONTROL_MASK);
	if (anywhere) {
		want (items (0, -1), "Ctrl+Home selects the first item alone, as Home does");
		key (GDK_KEY_space, GDK_CONTROL_MASK);
		want (g_strdup (""), "and Ctrl+Space then takes it out");
	} else {
		want (items (3, -1), "Ctrl+Home leaves the selection alone");
		key (GDK_KEY_space, GDK_CONTROL_MASK);
		want (items (0, 3, -1), "and Ctrl+Space then adds the first item");
	}
}

static void
ctrl_right (void)
{
	click (2, 0);
	key (GDK_KEY_Right, GDK_CONTROL_MASK);
	want (items (2, -1), "Ctrl+Right leaves the selection alone");
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	want (items (2, next_item (2, 1, 0), -1), "and Ctrl+Space then adds the next item over");
}

static void
page_up (void)
{
	int last = last_item ();

	click (last, 0);
	key (GDK_KEY_Page_Up, 0);
	if (list_mode) {
		want (items (0, -1), "Page Up selects the first row in sight alone");
	} else if (anywhere) {
		want (items (page_end (last, -1), -1), "Page Up selects the farthest item a page back alone");
	} else {
		want (items (last, -1), "Page Up leaves the selection alone");
	}
}

static void
tab_out (void)
{
	click (2, 0);
	key (GDK_KEY_Tab, 0);
	want (items (2, -1), "Tab leaves the selection alone");
	/* Upstream's Tab leaves the focus in the view, since its tab
	   notebook's Ctrl+Tab handler takes every focus move. Ours lets it
	   through in every model (#2026102016594200). */
	report (!gtk_widget_has_focus (pane), "and takes the keyboard focus out of the view");
	gtk_widget_grab_focus (pane);
}

static void
shift_sideways (void)
{
	click (2, 0);
	key (GDK_KEY_Right, GDK_SHIFT_MASK);
	want (run_of (2, next_item (2, 1, 0), -1), "Shift+Right selects the run to the next item over");
	key (GDK_KEY_Left, GDK_SHIFT_MASK);
	want (items (2, -1), "and Shift+Left takes it back");
}

/* All in one tick, so nothing of the program's runs in between. */
static Outcome
more_keys (void)
{
	escape_and_ends ();
	ctrl_end ();
	ctrl_shift_down ();
	page_down ();
	ctrl_home ();
	if (!list_mode) {
		ctrl_right ();
	}
	page_up ();
	tab_out ();
	if (!list_mode) {
		shift_sideways ();
	}
	if (anywhere && list_mode) {
		anywhere_list_keys ();
	} else if (anywhere && compact_mode) {
		anywhere_compact_keys ();
	} else if (anywhere) {
		anywhere_icon_keys ();
	}
	return NEXT;
}

static Outcome
type_a_name (void)
{
	static const char typed[] = "file-07";
	int i;

	click (0, 0);
	for (i = 0; typed[i] != '\0'; i++) {
		key (gdk_unicode_to_keyval ((guint32) typed[i]), 0);
	}
	return NEXT;
}

static Outcome
typed_name_selected (void)
{
	if (!test_probe_is_selected (pane, 7) && waited < test_probe_limit (20)) {
		return WAIT;
	}
	want (items (7, -1), "typing a name selects the first item it matches alone");
	key (GDK_KEY_Escape, 0);
	return NEXT;
}

/* Focus, then the folder tree. */

static Outcome
focus_from_tree (void)
{
	GtkTreeView *tree = folder_tree ();

	if (tree == NULL) {
		report (FALSE, "the folder tree is showing");
		return END;
	}
	gtk_widget_grab_focus (GTK_WIDGET (tree));
	click (1, 0);
	report (gtk_widget_has_focus (pane), "a click in the view takes the keyboard focus from the tree");
	want (items (1, -1), "and selects as usual");
	return NEXT;
}

static Outcome
tree_click (void)
{
	GtkTreeView *tree = folder_tree ();

	glib_handler = g_log_set_handler ("GLib", G_LOG_LEVEL_CRITICAL, count_glib_critical, NULL);
	note_title ();
	click_tree_row (tree, "0", 0);
	report (gtk_widget_has_focus (GTK_WIDGET (tree)), "a click in the tree takes the keyboard focus");
	want_tree (tree, "0", "and selects the row");
	return NEXT;
}

static Outcome
tree_down (void)
{
	if (!title_changed ()) {
		return WAIT;
	}
	report (TRUE, "and opens its folder");
	note_title ();
	key (GDK_KEY_Down, 0);
	want_tree (folder_tree (), "0:0", "Down in the tree selects the next row");
	return NEXT;
}

static Outcome
tree_up (void)
{
	if (!title_changed ()) {
		return WAIT;
	}
	report (TRUE, "and opens its folder");
	note_title ();
	key (GDK_KEY_Up, 0);
	want_tree (folder_tree (), "0", "Up in the tree selects the row above");
	return NEXT;
}

static Outcome
tree_shift_down (void)
{
	if (!title_changed ()) {
		return WAIT;
	}
	report (TRUE, "and opens its folder");
	note_title ();
	key (GDK_KEY_Down, GDK_SHIFT_MASK);
	want_tree (folder_tree (), "0:0", "Shift+Down in the tree moves the one selected row");
	return NEXT;
}

static Outcome
tree_ctrl_click (void)
{
	GtkTreeView *tree = folder_tree ();

	if (!title_changed ()) {
		return WAIT;
	}
	report (TRUE, "and opens its folder");
	click_tree_row (tree, "0:0", GDK_CONTROL_MASK);
	want_tree (tree, "", "Ctrl+click on the selected tree row unselects it");
	return NEXT;
}

static Outcome
back_to_home (void)
{
	note_title ();
	click_tree_row (folder_tree (), "0", 0);
	return NEXT;
}

static void
tree_menu (GtkTreeView *tree)
{
	double x, y;

	tree_row_point (tree, "0", &x, &y);
	right_click (gtk_tree_view_get_bin_window (tree), x, y);
	report (test_probe_shown_menu () != NULL, "a right-click in the tree opens its menu");
	report (menu_on_press == classic, classic ? "on the press" : "on the release");
	test_probe_close_menu ();
	want_tree (tree, "0", "and leaves the row selected");
}

/* The tree has one column, so Left and Right have nowhere to go,
   but Nemo Anywhere's close and open the row (#2026102018234900). */
static Outcome
tree_sideways_and_menu (void)
{
	GtkTreeView *tree = folder_tree ();
	GtkTreePath *home;

	if (!title_changed ()) {
		return WAIT;
	}
	home = gtk_tree_path_new_from_string ("0");
	key (GDK_KEY_Left, 0);
	want_tree (tree, "0", anywhere ? "Left in the tree keeps the row selected" :
		   "Left in the tree changes nothing");
	report (gtk_tree_view_row_expanded (tree, home) != anywhere,
		anywhere ? "and closes it" : "and leaves the row open");
	key (GDK_KEY_Right, 0);
	want_tree (tree, "0", anywhere ? "and Right opens it again" : "nor does Right");
	key (GDK_KEY_Escape, 0);
	want_tree (tree, "0", "nor Escape");
	report (gtk_tree_view_row_expanded (tree, home), "and the row is still open");
	gtk_tree_path_free (home);
	tree_menu (tree);
	g_log_remove_handler ("GLib", glib_handler);
	/* Upstream's do, the timer bug Nemo Classic doesn't keep. */
	report (glib_criticals == 0, "the tree steps log no GLib criticals");
	return NEXT;
}

/* Opening, in the home folder: the config, data and cache folders the
   test makes, the test folder, whatever else the box adds, then the
   probe's own output file. A new folder can mean a new view, so pane is
   the old one until find_pane has found it. */

/* The tree still has the focus, on the viewed folder, so every
   item takes the mark (#2026111013031729). */
static void
check_all_marked (void)
{
	char *all = run_of (0, last_item (), -1);
	char *marked = marks ();
	char *line = g_strdup_printf ("with the tree focused on the viewed folder, every item is marked "
				      "(marked %s, want %s)", marked, all);

	report (gtk_widget_has_focus (GTK_WIDGET (folder_tree ())) && strcmp (marked, all) == 0, line);
	g_free (line);
	g_free (marked);
	g_free (all);
}

static Outcome
enter_on_folder (void)
{
	if (!find_pane () || item_named ("data") < 0 || item_named (folder_name) < 0) {
		return WAIT;
	}
	if (anywhere) {
		check_all_marked ();
	}
	note_title ();
	click (item_named ("data"), 0);
	if (anywhere) {
		want (items (item_named ("data"), -1), "a click in the view takes the marks back to its selection");
	}
	gtk_widget_grab_focus (pane);
	key (GDK_KEY_Return, 0);
	return NEXT;
}

static Outcome
go_back (void)
{
	if (!title_changed ()) {
		return WAIT;
	}
	report (g_str_has_prefix (gtk_window_get_title (GTK_WINDOW (window)), "data"),
		"Enter opens the selected folder");
	note_title ();
	/* Nemo Anywhere's tree leaves nothing selected (#2026102018234901),
	   so there the way back is Up. */
	if (anywhere) {
		key (GDK_KEY_Up, GDK_MOD1_MASK);
	} else {
		click_tree_row (folder_tree (), "0", 0);
	}
	return NEXT;
}

static Outcome
middle_click_folder (void)
{
	double x, y;

	if (!title_changed () || !find_pane () || (home_item = item_named ("data")) < 0) {
		return WAIT;
	}
	if (!test_probe_is_selected (pane, home_item) && waited < test_probe_limit (30)) {
		return WAIT;
	}
	want (items (home_item, -1), "coming back selects the folder just left");
	tabs_before = tab_count ();
	item_point (home_item, &x, &y);
	stamp += 1000;
	press_release (bin, 2, x, y, 0);
	return NEXT;
}

static Outcome
shift_enter_on_folder (void)
{
	/* Nothing may come, so give it time to. */
	if (waited < 15) {
		return WAIT;
	}
	report (tab_count () == tabs_before + (list_mode ? 0 : 1),
		list_mode ? "a middle click on a folder opens no tab, that takes two" :
			    "a middle click on a folder opens it in a new tab");
	want (items (home_item, -1), "and leaves it selected");
	click (item_named ("config"), 0);
	tabs_before = tab_count ();
	key (GDK_KEY_Return, GDK_SHIFT_MASK);
	return NEXT;
}

static Outcome
shift_space_on_folder (void)
{
	if (tab_count () != tabs_before + 1) {
		return WAIT;
	}
	report (TRUE, "Shift+Enter opens the selected folder in a new tab");
	click (0, 0);
	key (GDK_KEY_space, 0);
	want (items (0, -1), "Space leaves the selection alone");
	tabs_before = tab_count ();
	key (GDK_KEY_space, GDK_SHIFT_MASK);
	return NEXT;
}

static Outcome
double_click_folder (void)
{
	double x, y;

	if (tab_count () != tabs_before + 1) {
		return WAIT;
	}
	report (TRUE, "Shift+Space opens it in a new tab too");
	report (g_str_has_prefix (gtk_window_get_title (GTK_WINDOW (window)), "Home"),
		"and new tabs open behind this one");
	note_title ();
	item_point (item_named (folder_name), &x, &y);
	stamp += 1000;
	press_release (bin, 1, x, y, 0);
	press_release (bin, 1, x, y, 0);
	return NEXT;
}

static Outcome
double_click_opened (void)
{
	if (!title_changed ()) {
		return WAIT;
	}
	report (g_str_has_prefix (gtk_window_get_title (GTK_WINDOW (window)), folder_name),
		"a double-click opens the folder");
	return END;
}

/* Icons are placed a moment after they are listed, so give it a second. */
static Outcome
folder_shown (void)
{
	const char *title;

	window = test_probe_window ("NemoWindow");
	title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
	if (title == NULL || !g_str_has_prefix (title, folder_name)) {
		return WAIT;
	}
	if (!find_pane () || test_probe_item_count (pane) < 8 || waited < 10) {
		return WAIT;
	}
	gtk_widget_grab_focus (pane);
	return NEXT;
}

/* Each step waits on what the one before set going, up to 10 seconds, and 20 for the program to start. The name is for one that times out. */
static const struct {
	const char *name;
	Outcome   (*run) (void);
} steps[] = {
	{ "the folder showing", folder_shown },

	{ "a click", plain_click },
	{ "Ctrl+click", ctrl_click_adds },
	{ "Ctrl+click on a selected item", ctrl_click_takes_out },
	{ "Shift+click", shift_click },
	{ "a second Shift+click", second_shift_click },
	{ "Ctrl+Shift+click", ctrl_shift_click },
	{ "clicks on empty space", blank_clicks },
	{ "a right-click on a selected item", right_click_selected },
	{ "the menu of a selected item", selected_item_menu },
	{ "a right-click on an item not selected", right_click_unselected },
	{ "the menu of an item not selected", unselected_item_menu },

	{ "Down", key_down },
	{ "Up", key_up },
	{ "Right", key_right },
	{ "Left", key_left },
	{ "End", key_end },
	{ "Home", key_home },
	{ "Shift+Down", shift_down },
	{ "Shift+Up", shift_up },
	{ "Ctrl+Down", ctrl_down },
	{ "Ctrl+Space", ctrl_space_adds },
	{ "a second Ctrl+Space", ctrl_space_takes_out },
	{ "a click in a run", click_in_run },
	{ "Ctrl+A", select_all },
	{ "the status bar and Ctrl+I", status_line_and_ctrl_i },
	{ "the rest of the keys", more_keys },
	{ "typing a name", type_a_name },
	{ "the typed name selected", typed_name_selected },

	{ "the focus from the tree", focus_from_tree },
	{ "a click in the tree", tree_click },
	{ "Down in the tree", tree_down },
	{ "Up in the tree", tree_up },
	{ "Shift+Down in the tree", tree_shift_down },
	{ "Ctrl+click in the tree", tree_ctrl_click },
	{ "back to the home folder", back_to_home },
	{ "Left, Right and the menu in the tree", tree_sideways_and_menu },

	{ "Enter on a folder", enter_on_folder },
	{ "the way back", go_back },
	{ "a middle click on a folder", middle_click_folder },
	{ "Shift+Enter on a folder", shift_enter_on_folder },
	{ "Shift+Space on a folder", shift_space_on_folder },
	{ "a double-click on a folder", double_click_folder },
	{ "the double-clicked folder open", double_click_opened },
};

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	Outcome outcome;

	if (++waited > test_probe_limit (step == 0 ? 200 : 100)) {
		g_autofree char *line = g_strdup_printf ("timed out at %s", steps[step].name);

		report (FALSE, line);
		test_probe_close_menu ();
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	if (step > 0 && test_probe_shown_menu () == NULL && test_probe_grab_held (window, FALSE)) {
		return G_SOURCE_CONTINUE;
	}

	outcome = steps[step].run ();
	if (outcome == WAIT) {
		return G_SOURCE_CONTINUE;
	}
	if (outcome == END) {
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	step++;
	waited = 0;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *view = g_getenv ("NEMO_SEL_VIEW");

	folder_name = g_strdup (g_getenv ("NEMO_SEL_FOLDER"));
	if (view == NULL || folder_name == NULL) {
		return;
	}
	list_mode = g_strcmp0 (view, "list-view") == 0;
	compact_mode = g_strcmp0 (view, "compact-view") == 0;
	classic = g_strcmp0 (g_getenv ("NEMO_SEL_MODEL"), "nemo-classic") == 0;
	anywhere = g_strcmp0 (g_getenv ("NEMO_SEL_MODEL"), "nemo-anywhere") == 0;
	out = test_probe_open ("NEMO_SEL_OUT");
	if (out == NULL) {
		return;
	}
	stamp = (guint32) (g_get_monotonic_time () / 1000);
	g_timeout_add (100, tick, NULL);
}
