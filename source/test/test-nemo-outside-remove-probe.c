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

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include "test-probe-view.h"
#include "test-probe.h"

static FILE       *out;
static char       *folder_path;
static gboolean    list_mode;
static GtkWidget  *window;
static GtkWidget  *pane;
static int         waited;
static int         step;
static int         step_at;

static void
report (gboolean passed, const char *what)
{
	test_probe_report (out, passed, what);
}

static void
key (guint keyval, GdkModifierType state)
{
	test_probe_key (window, GDK_KEY_PRESS, keyval, state);
	test_probe_key (window, GDK_KEY_RELEASE, keyval, state);
}

static int
selected_count (void)
{
	int i, n = 0;

	for (i = 0; i < test_probe_item_count (pane); i++) {
		n += test_probe_is_selected (pane, i) ? 1 : 0;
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

/* The icon view's focus goes first, so the selection comes without one, as a click leaves it. */
static void
select_alone (int item)
{
	key (GDK_KEY_Escape, 0);
	atk_selection_add_selection (ATK_SELECTION (gtk_widget_get_accessible (pane)), item);
}

/* What a step came to. */
typedef enum { WAIT, NEXT, END } Outcome;

/* The file by that name went, which leaves count items. */
static Outcome
left_view (int count, const char *name)
{
	g_autofree char *what = g_strdup_printf ("%s left the view", name);
	gboolean left = test_probe_item_count (pane) == count;

	if (!left && waited - step_at <= test_probe_limit (100)) {
		return WAIT;
	}
	report (left, what);
	return left ? NEXT : END;
}

static Outcome
window_step (void)
{
	g_autofree char *base = g_path_get_basename (folder_path);
	const char *title;

	window = test_probe_window ("NemoWindow");
	title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;

	return title != NULL && g_str_has_prefix (title, base) ? NEXT : WAIT;
}

/* 2 of the 3 selected go, one by one. */
static Outcome
removal_step (void)
{
	g_autofree char *from = g_build_filename (folder_path, "f09", NULL);
	g_autofree char *parent = g_path_get_dirname (folder_path);
	g_autofree char *to = g_build_filename (parent, "f09", NULL);

	switch (step) {
	case 1:
		pane = test_probe_view (window, list_mode);
		if (waited - step_at < 20 || pane == NULL || test_probe_item_count (pane) < 12) {
			if (waited - step_at > test_probe_limit (200)) {
				report (FALSE, "the folder listed its 12 files");
				return END;
			}
			return WAIT;
		}
		report (TRUE, "the folder listed its 12 files");
		gtk_widget_grab_focus (pane);
		select_three ();
		return NEXT;
	case 2:
		if (waited - step_at < 5) {
			return WAIT;
		}
		report (selected_count () == 3 && test_probe_is_selected (pane, 2) && test_probe_is_selected (pane, 5) && test_probe_is_selected (pane, 8), "f03, f06 and f09 are selected");
		unlink_in_folder ("f06");
		return NEXT;
	case 3:
		return left_view (11, "f06");
	case 4:
		/* A handoff would come at the end of the change, so give it time. */
		if (waited - step_at < 10) {
			return WAIT;
		}
		report (selected_count () == 2 && test_probe_is_selected (pane, 2) && test_probe_is_selected (pane, 7), "f03 and f09 are still selected, and nothing else is");
		/* Moved out, which the monitor reports as another kind of removal. */
		report (g_rename (from, to) == 0, "f09 moved out");
		return NEXT;
	case 5:
		return left_view (10, "f09");
	default:
		if (waited - step_at < 10) {
			return WAIT;
		}
		report (selected_count () == 1 && test_probe_is_selected (pane, 2), "f03 is still selected alone after the cursor's file went");
		if (list_mode) {
			return END;
		}
		select_alone (0);
		return NEXT;
	}
}

/* The icon view's: f01 is selected alone when f12 goes. */
static Outcome
outline_step (void)
{
	switch (step) {
	case 7:
		if (waited - step_at < 5) {
			return WAIT;
		}
		report (selected_count () == 1 && test_probe_is_selected (pane, 0), "f01 is selected alone");
		unlink_in_folder ("f12");
		return NEXT;
	case 8:
		return left_view (9, "f12");
	case 9:
		if (waited - step_at < 10) {
			return WAIT;
		}
		/* f01 f02 f03 f04 f05 f07 f08 f10 f11: f11 is the last. */
		report (!is_focused (8) && is_focused (0), "no outline went to f11, the neighbor of f12");
		key (GDK_KEY_Right, 0);
		return NEXT;
	default:
		if (waited - step_at < 5) {
			return WAIT;
		}
		report (selected_count () == 1 && test_probe_is_selected (pane, 1), "Right went from f01 to f02");
		return END;
	}
}

/* Up to 90 seconds in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	Outcome outcome;

	if (++waited > test_probe_limit (900)) {
		report (FALSE, "the steps finished in time");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	outcome = step == 0 ? window_step () : step <= 6 ? removal_step () : outline_step ();
	if (outcome == END) {
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	if (outcome == NEXT) {
		step++;
		step_at = waited;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
start (void)
{
	if (g_getenv ("NEMO_OUTREMOVE_FOLDER") == NULL) {
		return;
	}
	folder_path = g_strdup (g_getenv ("NEMO_OUTREMOVE_FOLDER"));
	list_mode = g_strcmp0 (g_getenv ("NEMO_OUTREMOVE_VIEW"), "icon-view") != 0;
	out = test_probe_open ("NEMO_OUTREMOVE_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
