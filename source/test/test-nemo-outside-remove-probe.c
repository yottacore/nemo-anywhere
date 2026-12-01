/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-outside-remove-probe.c - what a removal by another program leaves
   selected and focused, from inside the program.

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

/* Preloaded into the program, which opens a folder of f01 to f12. With f03, f06 and f09 selected, f06 is unlinked and then f09, the list view's cursor row, is moved out of the folder. Neither may change what else is selected (2026112815520015). In the icon view it then selects f01 alone, with no focus, and unlinks f12: no outline may show on f11, and Right must go to f02 (2026112815520055). The removals reach the view through the file monitor, as another program's would. NEMO_OUTREMOVE_VIEW names the view. Writes "ok"/"FAIL" lines and "done" to NEMO_OUTREMOVE_OUT. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

static FILE       *out;
static const char *folder_path;
static gboolean    list_mode;
static GtkWidget  *window;
static GtkWidget  *pane;
static int         waited;
static int         step;
static int         step_at;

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
find_toplevel (const char *type_name)
{
	GList *toplevels, *l;
	GtkWidget *found = NULL;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL; l = l->next) {
		if (is_a (l->data, type_name) && gtk_widget_get_mapped (l->data)) {
			found = l->data;
		}
	}
	g_list_free (toplevels);

	return found;
}

static void
send_key_event (GdkEventType type, guint keyval, GdkModifierType state)
{
	GdkDisplay *display = gtk_widget_get_display (window);
	GdkKeymapKey *keys = NULL;
	gint n_keys = 0;
	GdkEvent *event;

	event = gdk_event_new (type);
	event->key.window = g_object_ref (gtk_widget_get_window (window));
	event->key.send_event = TRUE;
	event->key.time = GDK_CURRENT_TIME;
	event->key.keyval = keyval;
	event->key.state = state;
	if (gdk_keymap_get_entries_for_keyval (gdk_keymap_get_for_display (display), keyval,
					       &keys, &n_keys) && n_keys > 0) {
		event->key.hardware_keycode = (guint16) keys[0].keycode;
		event->key.group = (guint8) keys[0].group;
	}
	g_free (keys);
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (display)));
	gtk_main_do_event (event);
	gdk_event_free (event);
}

static void
key (guint keyval, GdkModifierType state)
{
	send_key_event (GDK_KEY_PRESS, keyval, state);
	send_key_event (GDK_KEY_RELEASE, keyval, state);
}

static gboolean
find_pane (void)
{
	GtkWidget *view = find_widget (window, "NemoView");
	GtkWidget *child = view != NULL ? gtk_bin_get_child (GTK_BIN (view)) : NULL;

	if (child == NULL || !gtk_widget_get_mapped (child)) {
		return FALSE;
	}
	if (list_mode ? !GTK_IS_TREE_VIEW (child) : !is_a (child, "NemoIconContainer")) {
		return FALSE;
	}
	pane = child;
	return TRUE;
}

static int
item_count (void)
{
	if (list_mode) {
		GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (pane));

		return model != NULL ? gtk_tree_model_iter_n_children (model, NULL) : 0;
	}
	return atk_object_get_n_accessible_children (gtk_widget_get_accessible (pane));
}

static gboolean
is_selected (int item)
{
	if (list_mode) {
		GtkTreePath *path = gtk_tree_path_new_from_indices (item, -1);
		gboolean selected = gtk_tree_selection_path_is_selected
			(gtk_tree_view_get_selection (GTK_TREE_VIEW (pane)), path);

		gtk_tree_path_free (path);
		return selected;
	}
	return atk_selection_is_child_selected (ATK_SELECTION (gtk_widget_get_accessible (pane)), item);
}

static int
selected_count (void)
{
	int i, n = 0;

	for (i = 0; i < item_count (); i++) {
		n += is_selected (i) ? 1 : 0;
	}
	return n;
}

/* The icon an outline or a lone selection marks, per its accessible. */
static gboolean
is_focused (int item)
{
	AtkObject *child = atk_object_ref_accessible_child (gtk_widget_get_accessible (pane), item);
	AtkStateSet *states;
	gboolean focused;

	if (child == NULL) {
		return FALSE;
	}
	states = atk_object_ref_state_set (child);
	focused = atk_state_set_contains_state (states, ATK_STATE_FOCUSED);
	g_object_unref (states);
	g_object_unref (child);
	return focused;
}

/* f03, f06 and f09, with the list view's cursor on f09 as a Ctrl+click leaves it. The icon view's selection comes with no focus, as clicks leave it. */
static void
select_three (void)
{
	if (list_mode) {
		GtkTreeSelection *selection = gtk_tree_view_get_selection (GTK_TREE_VIEW (pane));
		GtkTreePath *path = gtk_tree_path_new_from_indices (8, -1);

		gtk_tree_view_set_cursor (GTK_TREE_VIEW (pane), path, NULL, FALSE);
		gtk_tree_path_free (path);
		path = gtk_tree_path_new_from_indices (2, -1);
		gtk_tree_selection_select_path (selection, path);
		gtk_tree_path_free (path);
		path = gtk_tree_path_new_from_indices (5, -1);
		gtk_tree_selection_select_path (selection, path);
		gtk_tree_path_free (path);
	} else {
		AtkSelection *selection = ATK_SELECTION (gtk_widget_get_accessible (pane));

		key (GDK_KEY_Escape, 0);
		atk_selection_add_selection (selection, 2);
		atk_selection_add_selection (selection, 5);
		atk_selection_add_selection (selection, 8);
	}
}

static void
unlink_in_folder (const char *name)
{
	char *path = g_build_filename (folder_path, name, NULL);

	report (g_unlink (path) == 0, name);
	g_free (path);
}

/* Up to ninety seconds in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const char *title;
	char *base, *from, *to;
	gboolean found;

	if (++waited > 900) {
		report (FALSE, "the steps finished in time");
		finish ();
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = find_toplevel ("NemoWindow");
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		base = g_path_get_basename (folder_path);
		found = title != NULL && g_str_has_prefix (title, base);
		g_free (base);
		if (!found) {
			return G_SOURCE_CONTINUE;
		}
		break;
	case 1:
		if (waited - step_at < 20 || !find_pane () || item_count () < 12) {
			if (waited - step_at > 200) {
				report (FALSE, "the folder listed its 12 files");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "the folder listed its 12 files");
		gtk_widget_grab_focus (pane);
		select_three ();
		break;
	case 2:
		if (waited - step_at < 5) {
			return G_SOURCE_CONTINUE;
		}
		report (selected_count () == 3 && is_selected (2) && is_selected (5) && is_selected (8),
			"f03, f06 and f09 are selected");
		unlink_in_folder ("f06");
		break;
	case 3:
		if (item_count () != 11) {
			if (waited - step_at > 100) {
				report (FALSE, "f06 left the view");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "f06 left the view");
		break;
	case 4:
		/* A handoff would come at the end of the change, so give it time. */
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		report (selected_count () == 2 && is_selected (2) && is_selected (7),
			"f03 and f09 are still selected, and nothing else is");
		/* Moved out, which the monitor reports as another kind of removal. */
		from = g_build_filename (folder_path, "f09", NULL);
		base = g_path_get_dirname (folder_path);
		to = g_build_filename (base, "f09", NULL);
		report (g_rename (from, to) == 0, "f09 moved out");
		g_free (to);
		g_free (base);
		g_free (from);
		break;
	case 5:
		if (item_count () != 10) {
			if (waited - step_at > 100) {
				report (FALSE, "f09 left the view");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "f09 left the view");
		break;
	case 6:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		report (selected_count () == 1 && is_selected (2),
			"f03 is still selected alone after the cursor's file went");
		if (list_mode) {
			finish ();
			return G_SOURCE_REMOVE;
		}
		/* f01 alone, with no focus, as a click leaves it. */
		key (GDK_KEY_Escape, 0);
		atk_selection_add_selection (ATK_SELECTION (gtk_widget_get_accessible (pane)), 0);
		break;
	case 7:
		if (waited - step_at < 5) {
			return G_SOURCE_CONTINUE;
		}
		report (selected_count () == 1 && is_selected (0), "f01 is selected alone");
		unlink_in_folder ("f12");
		break;
	case 8:
		if (item_count () != 9) {
			if (waited - step_at > 100) {
				report (FALSE, "f12 left the view");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "f12 left the view");
		break;
	case 9:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		/* f01 f02 f03 f04 f05 f07 f08 f10 f11: f11 is the last. */
		report (!is_focused (8) && is_focused (0), "no outline went to f11, the neighbor of f12");
		key (GDK_KEY_Right, 0);
		break;
	case 10:
		if (waited - step_at < 5) {
			return G_SOURCE_CONTINUE;
		}
		report (selected_count () == 1 && is_selected (1), "Right went from f01 to f02");
		finish ();
		return G_SOURCE_REMOVE;
	}

	step++;
	step_at = waited;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
start (void)
{
	const char *path = g_getenv ("NEMO_OUTREMOVE_OUT");

	folder_path = g_getenv ("NEMO_OUTREMOVE_FOLDER");
	if (path == NULL || folder_path == NULL) {
		return;
	}
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "w");
	if (out == NULL) {
		return;
	}
	list_mode = g_strcmp0 (g_getenv ("NEMO_OUTREMOVE_VIEW"), "icon-view") != 0;
	g_timeout_add (100, tick, NULL);
}
