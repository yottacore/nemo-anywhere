/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tree-keys-probe.c - presses keys in the folder tree and changes
   folders there, from inside the program.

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

/* Preloaded into the real program by test-nemo-tree-keys. Once the window
 * shows $NEMO_TREE_KEYS_FOLDER in the list view, it selects everything there,
 * clicks the parent in the tree, and looks at the list's selection. Then it
 * goes back and up with Alt+Up, which still selects the folder just left. Last
 * it presses Right and Left on the folder's tree row, and a second Left to
 * go to its parent, then copies that row with Ctrl+C while the list has
 * everything selected. Then it opens the folder again and its row, and moves
 * the tree's focus with Ctrl+Up and Ctrl+Down, Escape, Ctrl+Space, Up, Ctrl+End
 * and Ctrl+Home, with a Ctrl+C after a Ctrl move. Last it opens beta and
 * renames it with F2, with a folder made above it while the name is open,
 * then alpha from the tree's menu. One "ok" or "FAIL" line per
 * check goes to $NEMO_TREE_KEYS_OUT, and "done" at the end. */

#include <stdio.h>
#include <string.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <glib/gstdio.h>

static FILE       *out;
static const char *folder_name;
static GtkWidget  *window;
static GtkTreeView *tree;
static int         step;
static int         changes;
static int         waited;
static guint32     stamp;
static char       *title_before;

static void
report (gboolean passed, const char *what)
{
	fprintf (out, "%s %s\n", passed ? "ok" : "FAIL", what);
	fflush (out);
}

static void
finish (void)
{
	fprintf (out, "done\n");
	fflush (out);
}

static gboolean
is_a (GtkWidget *widget, const char *type_name)
{
	GType type = g_type_from_name (type_name);

	return type != 0 && widget != NULL && g_type_is_a (G_OBJECT_TYPE (widget), type);
}

typedef struct {
	const char *type_name;
	GtkWidget  *found;
} Find;

static void
find_cb (GtkWidget *widget, gpointer data)
{
	Find *find = data;

	if (find->found != NULL) {
		return;
	}
	if (is_a (widget, find->type_name) && gtk_widget_get_mapped (widget)) {
		find->found = widget;
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_cb, data);
	}
}

static GtkWidget *
find_widget (GtkWidget *within, const char *type_name)
{
	Find find = { type_name, NULL };

	find_cb (within, &find);
	return find.found;
}

static GtkTreeView *
folder_tree (void)
{
	GtkWidget *side = find_widget (window, "FMTreeView");
	GtkWidget *found = side != NULL ? find_widget (side, "GtkTreeView") : NULL;

	return GTK_IS_TREE_VIEW (found) ? GTK_TREE_VIEW (found) : NULL;
}

/* The list view's rows, once the folder in the title has loaded. */
static GtkTreeView *
list (void)
{
	GtkWidget *view = find_widget (window, "NemoView");
	GtkWidget *child = view != NULL ? gtk_bin_get_child (GTK_BIN (view)) : NULL;

	return GTK_IS_TREE_VIEW (child) && gtk_widget_get_mapped (child) ? GTK_TREE_VIEW (child) : NULL;
}

static int
list_count (void)
{
	GtkTreeView *view = list ();
	GtkTreeModel *model = view != NULL ? gtk_tree_view_get_model (view) : NULL;

	return model != NULL ? gtk_tree_model_iter_n_children (model, NULL) : 0;
}

static int
list_selected (void)
{
	GtkTreeView *view = list ();

	return view != NULL ? gtk_tree_selection_count_selected_rows (gtk_tree_view_get_selection (view)) : -1;
}

/* The first row named so, depth first; the display name is column 0. */
static gboolean
find_row (GtkTreeModel *model, GtkTreeIter *parent, const char *name, GtkTreeIter *found)
{
	GtkTreeIter iter;
	gboolean more;

	for (more = gtk_tree_model_iter_children (model, &iter, parent); more;
	     more = gtk_tree_model_iter_next (model, &iter)) {
		char *text = NULL;
		gboolean match;

		gtk_tree_model_get (model, &iter, 0, &text, -1);
		match = g_strcmp0 (text, name) == 0;
		g_free (text);
		if (match) {
			*found = iter;
			return TRUE;
		}
		if (find_row (model, &iter, name, found)) {
			return TRUE;
		}
	}
	return FALSE;
}

static GtkTreePath *
tree_row (const char *name)
{
	GtkTreeModel *model = gtk_tree_view_get_model (tree);
	GtkTreeIter iter;

	if (model == NULL || !find_row (model, NULL, name, &iter)) {
		return NULL;
	}
	return gtk_tree_model_get_path (model, &iter);
}

static gboolean
tree_selected_is (GtkTreePath *path)
{
	return path != NULL && gtk_tree_selection_path_is_selected (gtk_tree_view_get_selection (tree), path);
}

static gboolean
tree_cursor_is (GtkTreePath *path)
{
	GtkTreePath *cursor = NULL;
	gboolean is;

	gtk_tree_view_get_cursor (tree, &cursor, NULL);
	is = path != NULL && cursor != NULL && gtk_tree_path_compare (path, cursor) == 0;
	gtk_tree_path_free (cursor);
	return is;
}

/* The row with the cursor is selected, and the cursor isn't outlined. */
static gboolean
focus_quiet_on (GtkTreePath *path)
{
	GtkStyleContext *context = gtk_widget_get_style_context (GTK_WIDGET (tree));

	return tree_cursor_is (path) && tree_selected_is (path) &&
	       gtk_style_context_has_class (context, "nemo-focus-quiet");
}

/* The last of the iter's siblings, from the iter on. */
static void
last_sibling (GtkTreeModel *model, GtkTreeIter *iter)
{
	GtkTreeIter next = *iter;

	while (gtk_tree_model_iter_next (model, &next)) {
		*iter = next;
	}
}

static GtkTreePath *
tree_last_row (void)
{
	GtkTreeModel *model = gtk_tree_view_get_model (tree);
	GtkTreeIter iter, child;
	GtkTreePath *path;

	if (model == NULL || !gtk_tree_model_get_iter_first (model, &iter)) {
		return NULL;
	}
	for (;;) {
		last_sibling (model, &iter);
		path = gtk_tree_model_get_path (model, &iter);
		if (!gtk_tree_view_row_expanded (tree, path) ||
		    !gtk_tree_model_iter_children (model, &child, &iter)) {
			return path;
		}
		gtk_tree_path_free (path);
		iter = child;
	}
}

static void
count_change (G_GNUC_UNUSED GtkTreeSelection *selection, G_GNUC_UNUSED gpointer data)
{
	changes++;
}

static void
send_key_event (GdkEventType type, guint keyval, guint modifiers)
{
	GdkDisplay *display = gtk_widget_get_display (window);
	GdkEvent *event = gdk_event_new (type);
	GdkKeymapKey *keys = NULL;
	gint n_keys = 0;

	stamp += 20;
	event->key.window = g_object_ref (gtk_widget_get_window (window));
	event->key.send_event = TRUE;
	event->key.time = stamp;
	event->key.keyval = keyval;
	event->key.state = modifiers;
	if (gdk_keymap_get_entries_for_keyval (gdk_keymap_get_for_display (display),
					       gdk_keyval_to_lower (keyval), &keys, &n_keys) && n_keys > 0) {
		event->key.hardware_keycode = keys[0].keycode;
		event->key.group = keys[0].group;
	}
	g_free (keys);
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (display)));

	gtk_main_do_event (event);
	gdk_event_free (event);
}

static void
key (guint keyval, guint modifiers)
{
	send_key_event (GDK_KEY_PRESS, keyval, modifiers);
	send_key_event (GDK_KEY_RELEASE, keyval, modifiers);
}

static void
send (GdkWindow *window_for, GdkEventType type, double x, double y, guint state)
{
	GdkSeat *seat = gdk_display_get_default_seat (gdk_window_get_display (window_for));
	GdkEvent *event = gdk_event_new (type);
	int origin_x, origin_y;

	gdk_window_get_origin (window_for, &origin_x, &origin_y);
	gdk_device_warp (gdk_seat_get_pointer (seat), gdk_window_get_screen (window_for),
			 origin_x + (int) x, origin_y + (int) y);
	stamp += 20;
	event->button.window = g_object_ref (window_for);
	event->button.time = stamp;
	event->button.x = x;
	event->button.y = y;
	event->button.x_root = origin_x + x;
	event->button.y_root = origin_y + y;
	event->button.button = 1;
	event->button.state = state;
	gdk_event_set_device (event, gdk_seat_get_pointer (seat));
	gtk_main_do_event (event);
	gdk_event_free (event);
}

/* Frees path. */
static gboolean
click_tree_path (GtkTreePath *path)
{
	GdkWindow *bin = gtk_tree_view_get_bin_window (tree);
	GdkRectangle area;

	if (path == NULL) {
		return FALSE;
	}
	gtk_tree_view_get_cell_area (tree, path, gtk_tree_view_get_expander_column (tree), &area);
	gtk_tree_path_free (path);
	stamp += 1000;
	send (bin, GDK_BUTTON_PRESS, area.x + 30, area.y + area.height / 2, 0);
	send (bin, GDK_BUTTON_RELEASE, area.x + 30, area.y + area.height / 2, GDK_BUTTON1_MASK);
	return TRUE;
}

static void
note_title (void)
{
	g_free (title_before);
	title_before = g_strdup (gtk_window_get_title (GTK_WINDOW (window)));
}

/* The title can change more than once on the way, so it has to sit still. */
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

/* The folder just left is selected a moment after the list fills. */
static gboolean
home_settled (void)
{
	GtkTreeView *view = list ();
	GtkTreeModel *model = view != NULL ? gtk_tree_view_get_model (view) : NULL;

	return title_changed () && model != NULL && list_count () >= 4 && waited >= 15;
}

static gboolean
folder_row_selected (void)
{
	GtkTreeView *view = list ();
	GtkTreeModel *model = view != NULL ? gtk_tree_view_get_model (view) : NULL;
	GList *rows, *l;
	gboolean found = FALSE;

	if (model == NULL) {
		return FALSE;
	}
	rows = gtk_tree_selection_get_selected_rows (gtk_tree_view_get_selection (view), NULL);
	for (l = rows; l != NULL; l = l->next) {
		GtkTreeIter iter;
		GValue value = G_VALUE_INIT;

		if (gtk_tree_model_get_iter (model, &iter, l->data)) {
			/* The list model's own columns aren't ours to name; find
			   the display name among its strings. */
			int c;

			for (c = 0; c < gtk_tree_model_get_n_columns (model) && !found; c++) {
				if (gtk_tree_model_get_column_type (model, c) != G_TYPE_STRING) {
					continue;
				}
				gtk_tree_model_get_value (model, &iter, c, &value);
				found = G_VALUE_HOLDS_STRING (&value) &&
					g_strcmp0 (g_value_get_string (&value), folder_name) == 0;
				g_value_unset (&value);
			}
		}
	}
	g_list_free_full (rows, (GDestroyNotify) gtk_tree_path_free);
	return found && list_selected () == 1;
}

/* The folder's tree row, once its sub-folders have been found in the
   background. */
static GtkTreePath *
folder_row_ready (void)
{
	GtkTreePath *path = tree_row (folder_name);
	GtkTreeIter iter;

	if (!tree_selected_is (path) ||
	    !gtk_tree_model_get_iter (gtk_tree_view_get_model (tree), &iter, path) ||
	    !gtk_tree_model_iter_has_child (gtk_tree_view_get_model (tree), &iter)) {
		gtk_tree_path_free (path);
		return NULL;
	}
	return path;
}

/* An item of the menu that's up, by its action's name. */
static GtkWidget *
menu_item (const char *action_name)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l, *items, *i;
	GtkWidget *found = NULL;

	for (l = toplevels; l != NULL && found == NULL; l = l->next) {
		GtkWidget *menu = gtk_widget_get_mapped (l->data) ? find_widget (l->data, "GtkMenu") : NULL;

		if (menu == NULL) {
			continue;
		}
		items = gtk_container_get_children (GTK_CONTAINER (menu));
		for (i = items; i != NULL && found == NULL; i = i->next) {
			GtkAction *action = GTK_IS_ACTIVATABLE (i->data) ?
				gtk_activatable_get_related_action (GTK_ACTIVATABLE (i->data)) : NULL;

			if (action != NULL && g_strcmp0 (gtk_action_get_name (action), action_name) == 0) {
				found = i->data;
			}
		}
		g_list_free (items);
	}
	g_list_free (toplevels);
	return found;
}

static gboolean
steps (void)
{
	GtkTreePath *path, *parent, *alpha, *beta;
	GtkStyleContext *context;

	switch (step) {
	case 0: {
		GList *toplevels = gtk_window_list_toplevels ();
		GList *l;
		const char *title;

		for (l = toplevels; l != NULL; l = l->next) {
			if (is_a (l->data, "NemoWindow") && gtk_widget_get_mapped (l->data)) {
				window = l->data;
			}
		}
		g_list_free (toplevels);
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		if (title == NULL || !g_str_has_prefix (title, folder_name) || list_count () < 3 ||
		    (tree = folder_tree ()) == NULL || waited < 10 || (path = folder_row_ready ()) == NULL) {
			return FALSE;
		}
		gtk_tree_selection_select_all (gtk_tree_view_get_selection (list ()));
		report (list_selected () == list_count (), "everything in the folder is selected");
		note_title ();
		gtk_tree_path_up (path);
		click_tree_path (path);
		break;
	}
	case 1:
		if (!home_settled ()) {
			return FALSE;
		}
		report (list_selected () == 0,
			"a click on its parent in the tree leaves nothing selected in the content view");
		note_title ();
		if (!click_tree_path (tree_row (folder_name))) {
			report (FALSE, "the folder is in the tree");
		}
		break;
	case 2:
		if (!title_changed () || list_count () < 3) {
			return FALSE;
		}
		gtk_widget_grab_focus (GTK_WIDGET (list ()));
		note_title ();
		key (GDK_KEY_Up, GDK_MOD1_MASK);
		break;
	case 3:
		if (!home_settled () || (!folder_row_selected () && waited < 30)) {
			return FALSE;
		}
		report (folder_row_selected (), "Alt+Up still selects the folder just left");
		note_title ();
		click_tree_path (tree_row (folder_name));
		break;
	case 4:
		if (!title_changed () || list_count () < 3 || waited < 10 ||
		    (path = folder_row_ready ()) == NULL) {
			return FALSE;
		}
		gtk_widget_grab_focus (GTK_WIDGET (tree));
		gtk_tree_view_collapse_row (tree, path);
		gtk_tree_view_set_cursor (tree, path, NULL, FALSE);
		key (GDK_KEY_Right, 0);
		report (gtk_tree_view_row_expanded (tree, path), "Right in the tree opens the folder's row");
		key (GDK_KEY_Left, 0);
		report (!gtk_tree_view_row_expanded (tree, path), "Left closes it");
		note_title ();
		key (GDK_KEY_Left, 0);
		parent = gtk_tree_path_copy (path);
		gtk_tree_path_up (parent);
		report (tree_selected_is (parent), "and Left on a closed row goes to its parent");
		gtk_tree_path_free (parent);
		gtk_tree_path_free (path);
		break;
	case 5:
		if (!home_settled ()) {
			return FALSE;
		}
		report (list_selected () == 0, "which leaves nothing selected in the content view either");
		gtk_tree_selection_select_all (gtk_tree_view_get_selection (list ()));
		gtk_widget_grab_focus (GTK_WIDGET (tree));
		break;
	case 6:
		/* The content view turns Copy on in an idle after its selection
		   changes, and only then could it take the key from the tree. */
		if (waited < 5) {
			return FALSE;
		}
		key (GDK_KEY_c, GDK_CONTROL_MASK);
		break;
	case 7: {
		gchar **uris = gtk_clipboard_wait_for_uris (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD));
		GFile *home = g_file_new_for_path (g_get_home_dir ());
		GFile *copied = uris != NULL && g_strv_length (uris) == 1 ? g_file_new_for_uri (uris[0]) : NULL;

		report (copied != NULL && g_file_equal (copied, home),
			"Ctrl+C in the tree copies its folder, not the content view's selection");
		g_clear_object (&copied);
		g_object_unref (home);
		g_strfreev (uris);
		note_title ();
		if (!click_tree_path (tree_row (folder_name))) {
			report (FALSE, "the folder is in the tree again");
		}
		break;
	}
	case 8:
		if (!title_changed () || list_count () < 3 || waited < 10 ||
		    (path = folder_row_ready ()) == NULL) {
			return FALSE;
		}
		gtk_tree_view_expand_row (tree, path, FALSE);
		gtk_tree_path_free (path);
		break;
	case 9:
		/* Ctrl+Down twice and Ctrl+Up leave the focus on alpha, the
		   folder's first sub-folder. */
		alpha = tree_row ("alpha");
		beta = tree_row ("beta");
		if (alpha == NULL || beta == NULL || waited < 5) {
			gtk_tree_path_free (alpha);
			gtk_tree_path_free (beta);
			return FALSE;
		}
		gtk_widget_grab_focus (GTK_WIDGET (tree));
		g_signal_connect (gtk_tree_view_get_selection (tree), "changed", G_CALLBACK (count_change), NULL);
		path = tree_row (folder_name);
		note_title ();
		key (GDK_KEY_Down, GDK_CONTROL_MASK);
		key (GDK_KEY_Down, GDK_CONTROL_MASK);
		key (GDK_KEY_Up, GDK_CONTROL_MASK);
		context = gtk_widget_get_style_context (GTK_WIDGET (tree));
		report (tree_cursor_is (alpha) && tree_selected_is (path) && !tree_selected_is (alpha),
			"Ctrl+Down and Ctrl+Up in the tree move the focus alone");
		report (!gtk_style_context_has_class (context, "nemo-focus-quiet"),
			"the focus outline shows while the focus is off the selected row");
		gtk_tree_path_free (alpha);
		gtk_tree_path_free (beta);
		gtk_tree_path_free (path);
		break;
	case 10:
		if (waited < 8) {
			return FALSE;
		}
		report (changes == 0 && g_strcmp0 (gtk_window_get_title (GTK_WINDOW (window)), title_before) == 0,
			"and open nothing");
		path = tree_row (folder_name);
		key (GDK_KEY_Escape, 0);
		report (focus_quiet_on (path) && changes == 0,
			"Escape takes the focus back to the selected row, and hides the outline");
		gtk_tree_path_free (path);
		key (GDK_KEY_Down, GDK_CONTROL_MASK);
		key (GDK_KEY_c, GDK_CONTROL_MASK);
		break;
	case 11: {
		gchar **uris = gtk_clipboard_wait_for_uris (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD));
		char *top = g_build_filename (g_get_home_dir (), folder_name, NULL);
		GFile *wanted = g_file_new_for_path (top);
		GFile *copied = uris != NULL && g_strv_length (uris) == 1 ? g_file_new_for_uri (uris[0]) : NULL;

		report (copied != NULL && g_file_equal (copied, wanted),
			"Ctrl+C after a Ctrl move copies the selected folder, not the focused one");
		g_clear_object (&copied);
		g_object_unref (wanted);
		g_free (top);
		g_strfreev (uris);
		note_title ();
		key (GDK_KEY_space, GDK_CONTROL_MASK);
		alpha = tree_row ("alpha");
		report (focus_quiet_on (alpha), "Ctrl+Space selects the focused row");
		gtk_tree_path_free (alpha);
		break;
	}
	case 12:
		if (!title_changed ()) {
			return FALSE;
		}
		report (g_str_has_prefix (gtk_window_get_title (GTK_WINDOW (window)), "alpha"), "which opens it");
		/* From the focus on the folder, Up selects the row above it.
		   From the selection it would select the folder. */
		path = tree_row (folder_name);
		parent = gtk_tree_path_copy (path);
		if (gtk_tree_path_prev (parent)) {
			gtk_tree_view_collapse_row (tree, parent);
		} else {
			gtk_tree_path_up (parent);
		}
		key (GDK_KEY_Up, GDK_CONTROL_MASK);
		key (GDK_KEY_Up, 0);
		report (focus_quiet_on (parent) && !tree_selected_is (path),
			"after a Ctrl move Up counts from the focus");
		gtk_tree_path_free (parent);
		gtk_tree_path_free (path);
		/* Each key restarts the wait before a folder opens, so only the
		   first row opens. */
		key (GDK_KEY_End, GDK_CONTROL_MASK);
		path = tree_last_row ();
		report (focus_quiet_on (path), "Ctrl+End selects the last row, as End does");
		gtk_tree_path_free (path);
		key (GDK_KEY_Home, GDK_CONTROL_MASK);
		path = gtk_tree_path_new_first ();
		report (focus_quiet_on (path), "Ctrl+Home selects the first row, as Home does");
		gtk_tree_path_free (path);
		break;
	case 13:
		path = tree_row ("beta");
		if (!title_changed () || path == NULL) {
			gtk_tree_path_free (path);
			return FALSE;
		}
		note_title ();
		gtk_tree_view_expand_to_path (tree, path);
		click_tree_path (path);
		break;
	case 14: {
		GtkWidget *focus;
		int start = -1, end = -1;
		char *old_path;

		path = tree_row ("beta");
		if (!title_changed () || !tree_selected_is (path)) {
			gtk_tree_path_free (path);
			return FALSE;
		}
		gtk_tree_path_free (path);
		gtk_widget_grab_focus (GTK_WIDGET (tree));
		key (GDK_KEY_F2, 0);
		focus = gtk_window_get_focus (GTK_WINDOW (window));
		if (GTK_IS_ENTRY (focus)) {
			gtk_editable_get_selection_bounds (GTK_EDITABLE (focus), &start, &end);
		}
		report (GTK_IS_ENTRY (focus) && gtk_widget_is_ancestor (focus, GTK_WIDGET (tree)) &&
			g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (focus)), "beta") == 0 &&
			start == 0 && end == 4,
			"F2 in the tree edits its folder's name, picked whole");
		if (!GTK_IS_ENTRY (focus)) {
			return TRUE;
		}
		key (GDK_KEY_Delete, 0);
		old_path = g_build_filename (g_get_home_dir (), folder_name, "beta", NULL);
		report (gtk_entry_get_text (GTK_ENTRY (focus))[0] == '\0' &&
			g_file_test (old_path, G_FILE_TEST_IS_DIR),
			"Delete there edits the name and leaves the folder alone");
		g_free (old_path);
		/* Sorts above beta, so beta's row moves down while its name is open. */
		old_path = g_build_filename (g_get_home_dir (), folder_name, "aardvark", NULL);
		g_mkdir (old_path, 0700);
		g_free (old_path);
		break;
	}
	case 15: {
		GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (window));

		path = tree_row ("aardvark");
		if (path == NULL && waited < 60) {
			return FALSE;
		}
		report (path != NULL && GTK_IS_ENTRY (focus) && gtk_widget_is_ancestor (focus, GTK_WIDGET (tree)),
			"a folder made above it while the name is open leaves the name open");
		gtk_tree_path_free (path);
		if (!GTK_IS_ENTRY (focus)) {
			return TRUE;
		}
		gtk_entry_set_text (GTK_ENTRY (focus), "gamma");
		key (GDK_KEY_Return, 0);
		break;
	}
	case 16: {
		char *old_path = g_build_filename (g_get_home_dir (), folder_name, "beta", NULL);
		char *new_path = g_build_filename (g_get_home_dir (), folder_name, "gamma", NULL);
		gboolean renamed = g_file_test (new_path, G_FILE_TEST_IS_DIR) && !g_file_test (old_path, G_FILE_TEST_EXISTS);

		g_free (old_path);
		g_free (new_path);
		if ((!renamed || !title_changed ()) && waited < 60) {
			return FALSE;
		}
		report (renamed && g_str_has_prefix (gtk_window_get_title (GTK_WINDOW (window)), "gamma"),
			"Enter renames it, and the window follows");
		old_path = g_build_filename (g_get_home_dir (), folder_name, "alpha", NULL);
		new_path = g_build_filename (g_get_home_dir (), folder_name, "aardvark", NULL);
		report (g_file_test (old_path, G_FILE_TEST_IS_DIR) && g_file_test (new_path, G_FILE_TEST_IS_DIR),
			"and the folders above it keep their names");
		g_free (old_path);
		g_free (new_path);
		/* The menu on alpha, which isn't selected. */
		alpha = tree_row ("alpha");
		gtk_tree_view_collapse_row (tree, alpha);
		gtk_widget_grab_focus (GTK_WIDGET (tree));
		key (GDK_KEY_Escape, 0);
		key (GDK_KEY_Up, GDK_CONTROL_MASK);
		report (tree_cursor_is (alpha) && !tree_selected_is (alpha), "Ctrl+Up puts the focus on alpha");
		gtk_tree_path_free (alpha);
		note_title ();
		key (GDK_KEY_F10, GDK_SHIFT_MASK);
		break;
	}
	case 17: {
		GtkWidget *item = menu_item ("Rename");
		GtkWidget *focus;

		if (item == NULL && waited < 30) {
			return FALSE;
		}
		if (item == NULL || !gtk_widget_get_visible (item) || !gtk_widget_get_sensitive (item)) {
			report (FALSE, "the tree's menu has Rename");
			return TRUE;
		}
		gtk_menu_shell_activate_item (GTK_MENU_SHELL (gtk_widget_get_parent (item)), item, TRUE);
		focus = gtk_window_get_focus (GTK_WINDOW (window));
		report (GTK_IS_ENTRY (focus) && g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (focus)), "alpha") == 0,
			"the tree's menu has Rename, which edits that row's name");
		break;
	}
	case 18: {
		/* Past the wait before a tree pick opens the folder. */
		GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (window));

		if (waited < 10) {
			return FALSE;
		}
		path = tree_row ("alpha");
		report (GTK_IS_ENTRY (focus) && !tree_selected_is (path) && tree_cursor_is (path) &&
			g_strcmp0 (gtk_window_get_title (GTK_WINDOW (window)), title_before) == 0,
			"and leaves the selection and the open folder alone");
		gtk_tree_path_free (path);
		if (GTK_IS_ENTRY (focus)) {
			gtk_entry_set_text (GTK_ENTRY (focus), "delta");
			key (GDK_KEY_Return, 0);
		}
		break;
	}
	case 19: {
		char *old_path = g_build_filename (g_get_home_dir (), folder_name, "alpha", "inner", NULL);
		char *new_path = g_build_filename (g_get_home_dir (), folder_name, "delta", "inner", NULL);
		gboolean renamed = g_file_test (new_path, G_FILE_TEST_IS_DIR) && !g_file_test (old_path, G_FILE_TEST_EXISTS);

		g_free (old_path);
		g_free (new_path);
		if (!renamed && waited < 60) {
			return FALSE;
		}
		report (renamed, "and Enter renames it");
		return TRUE;
	}
	}
	return TRUE;
}

/* Each step waits on what the one before set going, up to 10 seconds. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	if (++waited > 100) {
		char *line = g_strdup_printf ("timed out at step %d", step);

		report (FALSE, line);
		g_free (line);
		finish ();
		return G_SOURCE_REMOVE;
	}
	if (!steps ()) {
		return G_SOURCE_CONTINUE;
	}
	if (step == 19) {
		finish ();
		return G_SOURCE_REMOVE;
	}
	step++;
	waited = 0;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *path = g_getenv ("NEMO_TREE_KEYS_OUT");

	folder_name = g_getenv ("NEMO_TREE_KEYS_FOLDER");
	if (path == NULL || folder_name == NULL) {
		return;
	}
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "w");
	if (out == NULL) {
		return;
	}
	/* a helper the program starts would load this again and empty the file */
	g_unsetenv ("NEMO_TREE_KEYS_OUT");
	g_unsetenv ("LD_PRELOAD");
	g_timeout_add (100, tick, NULL);
}
