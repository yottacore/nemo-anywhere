/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-search-group-select-probe.c - Select All and Delete in search
   results grouped by folder.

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

/* Preloaded into the real program by test-nemo-acts-on-files, case "group".
 * It searches $NEMO_ACTSON_FOLDER for "match" with results grouped by folder,
 * then checks that Select All takes the 2 matches and no folder row, that
 * Invert Selection leaves the folder rows out too, and that Select All and
 * Shift+Delete leave the files that didn't match. Then a folder row with the
 * cursor on it has to open its folder on Enter, though it can't be selected.
 * One "ok" or "FAIL" line per check goes to $NEMO_ACTSON_OUT, and "done" at
 * the end. */

#define _GNU_SOURCE

#include <dlfcn.h>
#include <stdio.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

static FILE       *out;
static GList      *managers;
static GtkWidget  *window;
static GtkWidget  *pane;
static const char *folder;
static guint32     stamp = 1000;
static int         step;
static int         waited;

typedef GtkUIManager *(*UiManagerNewFunc) (void);

static void
manager_gone_cb (G_GNUC_UNUSED gpointer data, GObject *gone)
{
	managers = g_list_remove (managers, gone);
}

GtkUIManager *
gtk_ui_manager_new (void)
{
	static UiManagerNewFunc real;
	GtkUIManager *manager;

	if (real == NULL) {
		*(void **) &real = dlsym (RTLD_NEXT, "gtk_ui_manager_new");
	}
	manager = real ();
	managers = g_list_prepend (managers, manager);
	g_object_weak_ref (G_OBJECT (manager), manager_gone_cb, NULL);
	return manager;
}

static gboolean
activate (const char *name)
{
	GList *m, *g;

	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	for (m = managers; m != NULL; m = m->next) {
		for (g = gtk_ui_manager_get_action_groups (m->data); g != NULL; g = g->next) {
			GtkAction *action = gtk_action_group_get_action (g->data, name);

			if (action != NULL && gtk_action_is_sensitive (action)) {
				gtk_action_activate (action);
				return TRUE;
			}
		}
	}
	G_GNUC_END_IGNORE_DEPRECATIONS
	return FALSE;
}

static gboolean
is_a (gpointer object, const char *type_name)
{
	GType type = g_type_from_name (type_name);

	return type != 0 && object != NULL && g_type_is_a (G_OBJECT_TYPE (object), type);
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

static GtkWidget *
query_entry (void)
{
	GtkWidget *editor = find_widget (window, "NemoQueryEditor");

	return editor != NULL ? find_widget (editor, "GtkEntry") : NULL;
}

static gboolean
find_pane (void)
{
	GtkWidget *view = find_widget (window, "NemoListView");
	GtkWidget *child = view != NULL ? gtk_bin_get_child (GTK_BIN (view)) : NULL;

	if (child == NULL || !GTK_IS_TREE_VIEW (child) || !gtk_widget_get_mapped (child)) {
		return FALSE;
	}
	pane = child;
	return TRUE;
}

static int
top_rows (void)
{
	GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (pane));

	return model != NULL ? gtk_tree_model_iter_n_children (model, NULL) : 0;
}

/* Selected folder rows, and selected matches under them. */
static void
count_selected (int *headings, int *matches)
{
	GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (pane));
	GtkTreeSelection *selection = gtk_tree_view_get_selection (GTK_TREE_VIEW (pane));
	GtkTreeIter iter, child;
	gboolean ok, has;

	*headings = 0;
	*matches = 0;
	for (ok = gtk_tree_model_get_iter_first (model, &iter); ok; ok = gtk_tree_model_iter_next (model, &iter)) {
		if (gtk_tree_selection_iter_is_selected (selection, &iter)) {
			(*headings)++;
		}
		for (has = gtk_tree_model_iter_children (model, &child, &iter); has; has = gtk_tree_model_iter_next (model, &child)) {
			if (gtk_tree_selection_iter_is_selected (selection, &child)) {
				(*matches)++;
			}
		}
	}
}

static void
key (guint keyval, guint modifiers)
{
	GdkDisplay *display = gtk_widget_get_display (window);
	GdkKeymapKey *keys = NULL;
	gint n_keys = 0;
	int i;

	for (i = 0; i < 2; i++) {
		GdkEvent *event = gdk_event_new (i == 0 ? GDK_KEY_PRESS : GDK_KEY_RELEASE);

		stamp += 20;
		event->key.window = g_object_ref (gtk_widget_get_window (window));
		event->key.send_event = TRUE;
		event->key.time = stamp;
		event->key.keyval = keyval;
		event->key.state = modifiers;
		if (gdk_keymap_get_entries_for_keyval (gdk_keymap_get_for_display (display),
						       gdk_keyval_to_lower (keyval), &keys, &n_keys) && n_keys > 0) {
			event->key.hardware_keycode = (guint16) keys[0].keycode;
			event->key.group = (guint8) keys[0].group;
		}
		g_free (keys);
		keys = NULL;
		gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (display)));
		gtk_main_do_event (event);
		gdk_event_free (event);
	}
}

static gboolean
answer_delete_question (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l, *buttons;
	GtkWidget *dialog = NULL;
	char *text = NULL;
	gboolean asked;

	for (l = toplevels; l != NULL; l = l->next) {
		if (GTK_IS_MESSAGE_DIALOG (l->data) && gtk_widget_get_mapped (l->data)) {
			dialog = l->data;
		}
	}
	g_list_free (toplevels);
	if (dialog == NULL) {
		return FALSE;
	}
	g_object_get (dialog, "text", &text, NULL);
	asked = text != NULL && g_str_has_prefix (text, "Are you sure you want to permanently delete");
	g_free (text);
	if (!asked) {
		return FALSE;
	}
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	buttons = gtk_container_get_children (GTK_CONTAINER (gtk_dialog_get_action_area (GTK_DIALOG (dialog))));
	G_GNUC_END_IGNORE_DEPRECATIONS
	if (buttons != NULL) {
		gtk_button_clicked (GTK_BUTTON (g_list_last (buttons)->data));
	}
	g_list_free (buttons);
	return TRUE;
}

static gboolean
on_disk (const char *relative)
{
	char *path = g_build_filename (folder, relative, NULL);
	gboolean there = g_file_test (path, G_FILE_TEST_EXISTS);

	g_free (path);
	return there;
}

static void
report (gboolean passed, const char *what, const char *how)
{
	fprintf (out, "%s %s: %s\n", passed ? "ok" : "FAIL", what, how);
	fflush (out);
}

static gboolean
finish (void)
{
	fprintf (out, "done\n");
	fflush (out);
	return G_SOURCE_REMOVE;
}

static gboolean
next_step (void)
{
	step++;
	waited = 0;
	return G_SOURCE_CONTINUE;
}

/* Steps: 0 the window, 1 the find box, 2 the search, 3 grouped results and
   Select All, 4 its checks and Invert, 5 Invert's check and Select All, 6
   Shift+Delete and the question, 7 what's left on disk and a search for the
   files kept, 8 the cursor on a folder row and Enter, 9 its folder open. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	GtkWidget *entry;
	int headings, matches;
	char *how;

	waited++;
	switch (step) {
	case 0: {
		GList *toplevels, *l;

		if (waited > 150) {
			report (FALSE, "start", "timed out waiting for the window");
			return finish ();
		}
		toplevels = gtk_window_list_toplevels ();
		for (l = toplevels; l != NULL; l = l->next) {
			if (is_a (l->data, "NemoWindow") && gtk_widget_get_mapped (l->data)) {
				window = l->data;
			}
		}
		g_list_free (toplevels);
		/* Let the first load settle. */
		if (window != NULL && waited >= 20 && find_pane ()) {
			gtk_widget_grab_focus (pane);
			gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_f, GDK_CONTROL_MASK);
			return next_step ();
		}
		break;
	}
	case 1:
		entry = query_entry ();
		if (entry == NULL) {
			if (waited > 50) {
				report (FALSE, "search", "no find box");
				return finish ();
			}
			break;
		}
		gtk_entry_set_text (GTK_ENTRY (entry), "match");
		g_signal_emit_by_name (entry, "activate");
		return next_step ();
	case 2:
		if (waited < 30 || !find_pane () || top_rows () < 2) {
			if (waited > 150) {
				report (FALSE, "search", "no grouped results");
				return finish ();
			}
			break;
		}
		return next_step ();
	case 3:
		gtk_widget_grab_focus (pane);
		if (!activate ("Select All")) {
			report (FALSE, "Select All", "no Select All action");
			return finish ();
		}
		return next_step ();
	case 4:
		if (waited < 10) {
			break;
		}
		count_selected (&headings, &matches);
		how = g_strdup_printf ("%d folder rows and %d matches selected", headings, matches);
		report (headings == 0, "Select All takes no folder row", how);
		report (matches == 2, "Select All takes both matches", how);
		g_free (how);
		if (!activate ("Invert Selection")) {
			report (FALSE, "Invert Selection", "no Invert Selection action");
			return finish ();
		}
		return next_step ();
	case 5:
		if (waited < 10) {
			break;
		}
		count_selected (&headings, &matches);
		how = g_strdup_printf ("%d folder rows and %d matches selected", headings, matches);
		report (headings == 0 && matches == 0, "Invert Selection of everything selects nothing", how);
		g_free (how);
		gtk_widget_grab_focus (pane);
		activate ("Select All");
		return next_step ();
	case 6:
		/* Selecting updates the menus, Delete's included, from an idle. */
		if (waited == 10) {
			key (GDK_KEY_Delete, GDK_SHIFT_MASK);
		}
		if (waited <= 10 || !answer_delete_question ()) {
			if (waited > 100) {
				report (FALSE, "Delete", "no delete question came up");
				return finish ();
			}
			break;
		}
		return next_step ();
	case 7:
		/* The delete is a job of its own, so a slow box gets longer. */
		if (waited < 40 || (waited < 100 && (on_disk ("sub1/x_match.txt") || on_disk ("sub2/y_match.txt")))) {
			break;
		}
		how = g_strdup_printf ("x_match %d, y_match %d, keep1 %d, keep2 %d, top_other %d",
				       on_disk ("sub1/x_match.txt"), on_disk ("sub2/y_match.txt"),
				       on_disk ("sub1/keep1.txt"), on_disk ("sub2/keep2.txt"),
				       on_disk ("top_other.txt"));
		report (!on_disk ("sub1/x_match.txt") && !on_disk ("sub2/y_match.txt") &&
			on_disk ("sub1/keep1.txt") && on_disk ("sub2/keep2.txt") && on_disk ("top_other.txt"),
			"Select All and Delete take the matches alone", how);
		g_free (how);
		entry = query_entry ();
		if (entry == NULL) {
			report (FALSE, "Enter on a folder row", "no find box for the second search");
			return finish ();
		}
		gtk_entry_set_text (GTK_ENTRY (entry), "keep");
		g_signal_emit_by_name (entry, "activate");
		return next_step ();
	case 8:
		if (waited < 30 || !find_pane () || top_rows () < 2) {
			if (waited > 150) {
				report (FALSE, "Enter on a folder row", "no grouped results for the second search");
				return finish ();
			}
			break;
		}
		{
			GtkTreePath *first = gtk_tree_path_new_first ();

			gtk_widget_grab_focus (pane);
			gtk_tree_view_set_cursor (GTK_TREE_VIEW (pane), first, NULL, FALSE);
			gtk_tree_path_free (first);
		}
		count_selected (&headings, &matches);
		how = g_strdup_printf ("%d folder rows and %d matches selected", headings, matches);
		report (headings == 0 && matches == 0, "the cursor on a folder row selects nothing", how);
		g_free (how);
		key (GDK_KEY_Return, 0);
		return next_step ();
	case 9: {
		const char *title = gtk_window_get_title (GTK_WINDOW (window));

		if (title == NULL || !g_str_has_prefix (title, "sub1")) {
			if (waited > 100) {
				how = g_strdup_printf ("the window shows '%s'", title != NULL ? title : "");
				report (FALSE, "Enter on a folder row opens its folder", how);
				g_free (how);
				return finish ();
			}
			break;
		}
		report (TRUE, "Enter on a folder row opens its folder", title);
		return finish ();
	}
	default:
		return finish ();
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *path = g_getenv ("NEMO_ACTSON_OUT");

	folder = g_getenv ("NEMO_ACTSON_FOLDER");
	if (path == NULL || folder == NULL) {
		return;
	}
	/* Not into what the program starts, which would run this too. */
	g_unsetenv ("LD_PRELOAD");
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "a");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
