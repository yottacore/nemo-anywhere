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

/* Preloaded into the real program by test-nemo-tree-keys, to press keys and click in the folder tree and look at what that did there, in the list view and on disk. The steps are in the table near the end. $NEMO_TREE_KEYS_FOLDER names the folder the window opens, which is in the home folder. One "ok" or "FAIL" line per check goes to $NEMO_TREE_KEYS_OUT, "# " lines with what was found, and "done" at the end. */

#include <stdio.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <glib/gstdio.h>

#include "test-probe-tree.h"
#include "test-probe-view.h"
#include "test-probe.h"

static FILE       *out;
static char       *folder_name;
static GtkWidget  *window;
static GtkTreeView *tree;
static guint       step;	/* in the table of them */
static int         changes;
static int         waited;	/* ticks, of this step */
static char       *title_before;

static void
report (gboolean passed, const char *what)
{
	test_probe_report (out, passed, what);
}

static gboolean
title_starts (const char *name)
{
	const char *title = gtk_window_get_title (GTK_WINDOW (window));

	return title != NULL && g_str_has_prefix (title, name);
}

/* The list view's rows, once the folder in the title has loaded. */
static GtkWidget *
list (void)
{
	return test_probe_view (window, TRUE);
}

static int
list_count (void)
{
	GtkWidget *view = list ();

	return view != NULL ? test_probe_item_count (view) : 0;
}

static int
list_selected (void)
{
	GtkWidget *view = list ();

	return view != NULL ? gtk_tree_selection_count_selected_rows (gtk_tree_view_get_selection (GTK_TREE_VIEW (view))) : -1;
}

static GtkTreePath *
tree_row (const char *name)
{
	return test_probe_tree_row (tree, name);
}

static gboolean
tree_selected_is (GtkTreePath *path)
{
	return test_probe_tree_selected (tree, path);
}

/* FALSE when it isn't in the tree. */
static gboolean
click_row (const char *name)
{
	GtkTreePath *path = tree_row (name);

	if (path == NULL) {
		return FALSE;
	}
	test_probe_click_tree (tree, path);
	gtk_tree_path_free (path);

	return TRUE;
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
key (guint keyval, GdkModifierType modifiers)
{
	test_probe_key (window, GDK_KEY_PRESS, keyval, modifiers);
	test_probe_key (window, GDK_KEY_RELEASE, keyval, modifiers);
}

/* Whether the clipboard has that one file and nothing else. It says what's there when not. */
static gboolean
clipboard_has (const char *path)
{
	g_auto (GStrv) uris = gtk_clipboard_wait_for_uris (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD));
	g_autoptr (GFile) wanted = g_file_new_for_path (path);
	g_autoptr (GFile) copied = uris != NULL && g_strv_length (uris) == 1 ? g_file_new_for_uri (uris[0]) : NULL;

	if (copied != NULL && g_file_equal (copied, wanted)) {
		return TRUE;
	}
	if (uris == NULL || uris[0] == NULL) {
		fprintf (out, "# no files on the clipboard, wanted %s\n", path);
	} else {
		g_autofree char *found = g_strjoinv (" ", uris);

		fprintf (out, "# the clipboard has %s, wanted %s\n", found, path);
	}
	return FALSE;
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
	return title_changed () && list_count () >= 4 && waited >= 15;
}

/* And nothing else is. */
static gboolean
folder_row_selected (void)
{
	GtkWidget *view = list ();
	GtkTreeModel *model = view != NULL ? gtk_tree_view_get_model (GTK_TREE_VIEW (view)) : NULL;
	GList *rows, *l;
	gboolean found = FALSE;

	if (model == NULL) {
		return FALSE;
	}
	rows = gtk_tree_selection_get_selected_rows (gtk_tree_view_get_selection (GTK_TREE_VIEW (view)), NULL);
	for (l = rows; l != NULL && !found; l = l->next) {
		GtkTreeIter iter;

		/* The list model's own columns aren't ours to name. */
		found = gtk_tree_model_get_iter (model, &iter, l->data) && test_probe_row_has_text (model, &iter, folder_name);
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
		GtkWidget *menu = gtk_widget_get_mapped (l->data) ? test_probe_find (l->data, "GtkMenu", TRUE) : NULL;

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

/* A path in the folder the program opened. Returns: (transfer full): free with g_free */
static char *
in_folder (const char *name)
{
	return g_build_filename (g_get_home_dir (), folder_name, name, NULL);
}

static gboolean
was_renamed (const char *from, const char *to)
{
	g_autofree char *old_path = in_folder (from);
	g_autofree char *new_path = in_folder (to);

	return g_file_test (new_path, G_FILE_TEST_IS_DIR) && !g_file_test (old_path, G_FILE_TEST_EXISTS);
}

/* What a step came to. WAIT has it called again on the next tick. */
typedef enum { WAIT, NEXT, END } Outcome;

/* The folder and its parent. */

static Outcome
open_parent (void)
{
	GtkTreePath *path;

	window = test_probe_window ("NemoWindow");
	if (window == NULL || !title_starts (folder_name) || list_count () < 3 ||
	    (tree = test_probe_folder_tree (window)) == NULL || waited < 10 || (path = folder_row_ready ()) == NULL) {
		return WAIT;
	}
	gtk_tree_selection_select_all (gtk_tree_view_get_selection (GTK_TREE_VIEW (list ())));
	report (list_selected () == list_count (), "everything in the folder is selected");
	note_title ();
	gtk_tree_path_up (path);
	test_probe_click_tree (tree, path);
	gtk_tree_path_free (path);
	return NEXT;
}

static Outcome
back_to_folder (void)
{
	if (!home_settled ()) {
		return WAIT;
	}
	report (list_selected () == 0, "a click on its parent in the tree leaves nothing selected in the content view");
	note_title ();
	if (!click_row (folder_name)) {
		report (FALSE, "the folder is in the tree");
	}
	return NEXT;
}

static Outcome
alt_up (void)
{
	if (!title_changed () || list_count () < 3) {
		return WAIT;
	}
	gtk_widget_grab_focus (list ());
	note_title ();
	key (GDK_KEY_Up, GDK_MOD1_MASK);
	return NEXT;
}

static Outcome
folder_left_is_selected (void)
{
	if (!home_settled () || (!folder_row_selected () && waited < 30)) {
		return WAIT;
	}
	report (folder_row_selected (), "Alt+Up still selects the folder just left");
	note_title ();
	click_row (folder_name);
	return NEXT;
}

static Outcome
right_and_left (void)
{
	GtkTreePath *path, *parent;

	if (!title_changed () || list_count () < 3 || waited < 10 || (path = folder_row_ready ()) == NULL) {
		return WAIT;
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
	return NEXT;
}

static Outcome
parent_shown (void)
{
	if (!home_settled ()) {
		return WAIT;
	}
	report (list_selected () == 0, "which leaves nothing selected in the content view either");
	gtk_tree_selection_select_all (gtk_tree_view_get_selection (GTK_TREE_VIEW (list ())));
	gtk_widget_grab_focus (GTK_WIDGET (tree));
	return NEXT;
}

/* The tree's own keys. */

static Outcome
copy_parent (void)
{
	/* The content view turns Copy on in an idle after its selection changes, and only then could it take the key from the tree. */
	if (waited < 5) {
		return WAIT;
	}
	key (GDK_KEY_c, GDK_CONTROL_MASK);
	return NEXT;
}

static Outcome
check_copied_parent (void)
{
	report (clipboard_has (g_get_home_dir ()), "Ctrl+C in the tree copies its folder, not the content view's selection");
	note_title ();
	if (!click_row (folder_name)) {
		report (FALSE, "the folder is in the tree again");
	}
	return NEXT;
}

static Outcome
open_row (void)
{
	GtkTreePath *path;

	if (!title_changed () || list_count () < 3 || waited < 10 || (path = folder_row_ready ()) == NULL) {
		return WAIT;
	}
	gtk_tree_view_expand_row (tree, path, FALSE);
	gtk_tree_path_free (path);
	return NEXT;
}

/* Ctrl+Down twice and Ctrl+Up leave the focus on alpha, the folder's first sub-folder. */
static Outcome
ctrl_moves (void)
{
	GtkStyleContext *context = gtk_widget_get_style_context (GTK_WIDGET (tree));
	GtkTreePath *alpha = tree_row ("alpha");
	GtkTreePath *beta = tree_row ("beta");
	gboolean listed = alpha != NULL && beta != NULL;
	GtkTreePath *path;

	gtk_tree_path_free (beta);
	if (!listed || waited < 5) {
		gtk_tree_path_free (alpha);
		return WAIT;
	}
	gtk_widget_grab_focus (GTK_WIDGET (tree));
	g_signal_connect (gtk_tree_view_get_selection (tree), "changed", G_CALLBACK (count_change), NULL);
	path = tree_row (folder_name);
	note_title ();
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_Up, GDK_CONTROL_MASK);
	report (tree_cursor_is (alpha) && tree_selected_is (path) && !tree_selected_is (alpha), "Ctrl+Down and Ctrl+Up in the tree move the focus alone");
	report (!gtk_style_context_has_class (context, "nemo-focus-quiet"), "the focus outline shows while the focus is off the selected row");
	gtk_tree_path_free (alpha);
	gtk_tree_path_free (path);
	return NEXT;
}

static Outcome
escape_and_ctrl_move (void)
{
	GtkTreePath *path;

	if (waited < 8) {
		return WAIT;
	}
	report (changes == 0 && g_strcmp0 (gtk_window_get_title (GTK_WINDOW (window)), title_before) == 0, "and open nothing");
	path = tree_row (folder_name);
	key (GDK_KEY_Escape, 0);
	report (focus_quiet_on (path) && changes == 0, "Escape takes the focus back to the selected row, and hides the outline");
	gtk_tree_path_free (path);
	key (GDK_KEY_Down, GDK_CONTROL_MASK);
	key (GDK_KEY_c, GDK_CONTROL_MASK);
	return NEXT;
}

static Outcome
ctrl_space (void)
{
	g_autofree char *folder = in_folder (NULL);
	GtkTreePath *alpha;

	report (clipboard_has (folder), "Ctrl+C after a Ctrl move copies the selected folder, not the focused one");
	note_title ();
	key (GDK_KEY_space, GDK_CONTROL_MASK);
	alpha = tree_row ("alpha");
	report (focus_quiet_on (alpha), "Ctrl+Space selects the focused row");
	gtk_tree_path_free (alpha);
	return NEXT;
}

static Outcome
up_and_ends (void)
{
	GtkTreePath *path, *above;

	if (!title_changed ()) {
		return WAIT;
	}
	report (title_starts ("alpha"), "which opens it");
	/* From the focus on the folder, Up selects the row above it. From the selection it would select the folder. */
	path = tree_row (folder_name);
	above = gtk_tree_path_copy (path);
	if (gtk_tree_path_prev (above)) {
		gtk_tree_view_collapse_row (tree, above);
	} else {
		gtk_tree_path_up (above);
	}
	key (GDK_KEY_Up, GDK_CONTROL_MASK);
	key (GDK_KEY_Up, 0);
	report (focus_quiet_on (above) && !tree_selected_is (path), "after a Ctrl move Up counts from the focus");
	gtk_tree_path_free (above);
	gtk_tree_path_free (path);
	/* Each key restarts the wait before a folder opens, so only the first row opens. */
	key (GDK_KEY_End, GDK_CONTROL_MASK);
	path = tree_last_row ();
	report (focus_quiet_on (path), "Ctrl+End selects the last row, as End does");
	gtk_tree_path_free (path);
	key (GDK_KEY_Home, GDK_CONTROL_MASK);
	path = gtk_tree_path_new_first ();
	report (focus_quiet_on (path), "Ctrl+Home selects the first row, as Home does");
	gtk_tree_path_free (path);
	return NEXT;
}

/* Rename by F2. */

static Outcome
pick_beta (void)
{
	GtkTreePath *path = tree_row ("beta");

	if (!title_changed () || path == NULL) {
		gtk_tree_path_free (path);
		return WAIT;
	}
	note_title ();
	gtk_tree_view_expand_to_path (tree, path);
	test_probe_click_tree (tree, path);
	gtk_tree_path_free (path);
	return NEXT;
}

static Outcome
f2_on_beta (void)
{
	g_autofree char *beta = in_folder ("beta");
	g_autofree char *aardvark = in_folder ("aardvark");
	GtkTreePath *path = tree_row ("beta");
	gboolean ready = title_changed () && tree_selected_is (path);
	int start = -1, end = -1;
	GtkWidget *focus;

	gtk_tree_path_free (path);
	if (!ready) {
		return WAIT;
	}
	gtk_widget_grab_focus (GTK_WIDGET (tree));
	key (GDK_KEY_F2, 0);
	focus = gtk_window_get_focus (GTK_WINDOW (window));
	if (GTK_IS_ENTRY (focus)) {
		gtk_editable_get_selection_bounds (GTK_EDITABLE (focus), &start, &end);
	}
	report (GTK_IS_ENTRY (focus) && gtk_widget_is_ancestor (focus, GTK_WIDGET (tree)) &&
		g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (focus)), "beta") == 0 && start == 0 && end == 4,
		"F2 in the tree edits its folder's name, picked whole");
	if (!GTK_IS_ENTRY (focus)) {
		return NEXT;
	}
	key (GDK_KEY_Delete, 0);
	report (gtk_entry_get_text (GTK_ENTRY (focus))[0] == '\0' && g_file_test (beta, G_FILE_TEST_IS_DIR), "Delete there edits the name and leaves the folder alone");
	/* Sorts above beta, so beta's row moves down while its name is open. */
	g_mkdir (aardvark, 0700);
	return NEXT;
}

static Outcome
folder_above (void)
{
	GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (window));
	GtkTreePath *path = tree_row ("aardvark");
	gboolean listed = path != NULL;

	gtk_tree_path_free (path);
	if (!listed && waited < 60) {
		return WAIT;
	}
	report (listed && GTK_IS_ENTRY (focus) && gtk_widget_is_ancestor (focus, GTK_WIDGET (tree)), "a folder made above it while the name is open leaves the name open");
	if (GTK_IS_ENTRY (focus)) {
		gtk_entry_set_text (GTK_ENTRY (focus), "gamma");
		key (GDK_KEY_Return, 0);
	}
	return NEXT;
}

/* Rename from the menu. */

/* The menu on alpha, which isn't selected. */
static void
menu_on_alpha (void)
{
	GtkTreePath *alpha = tree_row ("alpha");

	gtk_tree_view_collapse_row (tree, alpha);
	gtk_widget_grab_focus (GTK_WIDGET (tree));
	key (GDK_KEY_Escape, 0);
	key (GDK_KEY_Up, GDK_CONTROL_MASK);
	report (tree_cursor_is (alpha) && !tree_selected_is (alpha), "Ctrl+Up puts the focus on alpha");
	gtk_tree_path_free (alpha);
	note_title ();
	key (GDK_KEY_F10, GDK_SHIFT_MASK);
}

static Outcome
enter_renames (void)
{
	g_autofree char *alpha = in_folder ("alpha");
	g_autofree char *aardvark = in_folder ("aardvark");
	gboolean renamed = was_renamed ("beta", "gamma");

	if ((!renamed || !title_changed ()) && waited < 60) {
		return WAIT;
	}
	report (renamed && title_starts ("gamma"), "Enter renames it, and the window follows");
	report (g_file_test (alpha, G_FILE_TEST_IS_DIR) && g_file_test (aardvark, G_FILE_TEST_IS_DIR), "and the folders above it keep their names");
	menu_on_alpha ();
	return NEXT;
}

static Outcome
pick_rename (void)
{
	GtkWidget *item = menu_item ("Rename");
	GtkWidget *focus;

	if (item == NULL && waited < 30) {
		return WAIT;
	}
	if (item == NULL || !gtk_widget_get_visible (item) || !gtk_widget_get_sensitive (item)) {
		report (FALSE, "the tree's menu has Rename");
		return NEXT;
	}
	gtk_menu_shell_activate_item (GTK_MENU_SHELL (gtk_widget_get_parent (item)), item, TRUE);
	focus = gtk_window_get_focus (GTK_WINDOW (window));
	report (GTK_IS_ENTRY (focus) && g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (focus)), "alpha") == 0, "the tree's menu has Rename, which edits that row's name");
	return NEXT;
}

static Outcome
rename_leaves_rest (void)
{
	GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (window));
	GtkTreePath *path;

	/* Past the wait before a tree pick opens the folder. */
	if (waited < 10) {
		return WAIT;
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
	return NEXT;
}

static Outcome
renamed_from_menu (void)
{
	gboolean renamed = was_renamed ("alpha" G_DIR_SEPARATOR_S "inner", "delta" G_DIR_SEPARATOR_S "inner");

	if (!renamed && waited < 60) {
		return WAIT;
	}
	report (renamed, "and Enter renames it");
	return END;
}

static const struct {
	const char *name;
	Outcome   (*run) (void);
} steps[] = {
	{ "open parent", open_parent },
	{ "back to folder", back_to_folder },
	{ "Alt+Up", alt_up },
	{ "folder left is selected", folder_left_is_selected },
	{ "Right and Left", right_and_left },
	{ "parent shown", parent_shown },
	{ "copy parent", copy_parent },
	{ "check copied parent", check_copied_parent },
	{ "open row", open_row },
	{ "Ctrl moves", ctrl_moves },
	{ "Escape and Ctrl move", escape_and_ctrl_move },
	{ "Ctrl+Space", ctrl_space },
	{ "Up, Ctrl+End and Ctrl+Home", up_and_ends },
	{ "pick beta", pick_beta },
	{ "F2 on beta", f2_on_beta },
	{ "folder above", folder_above },
	{ "Enter renames", enter_renames },
	{ "pick Rename", pick_rename },
	{ "rename leaves the rest", rename_leaves_rest },
	{ "renamed from the menu", renamed_from_menu },
};

/* Each step waits on what the one before set going, up to 10 seconds. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	Outcome outcome;

	if (++waited > test_probe_limit (100)) {
		g_autofree char *line = g_strdup_printf ("timed out at \"%s\"", steps[step].name);

		report (FALSE, line);
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	outcome = steps[step].run ();
	if (outcome == WAIT) {
		return G_SOURCE_CONTINUE;
	}
	step++;
	waited = 0;
	if (outcome == END || step == G_N_ELEMENTS (steps)) {
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	folder_name = g_strdup (g_getenv ("NEMO_TREE_KEYS_FOLDER"));
	if (folder_name == NULL) {
		return;
	}
	out = test_probe_open ("NEMO_TREE_KEYS_OUT");
	if (out != NULL) {
		g_timeout_add (100, tick, NULL);
	}
}
