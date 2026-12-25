/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-edit-keys-probe.c - what a delete leaves selected, and where
   Ctrl+Shift+V pastes, from inside the program.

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

/* Preloaded into the program, which opens a folder containing sub/, a.txt,
   b.txt, bx.txt, c.txt and cx.txt. sub/ has a file in it, so it stays expanded. Deleting bx.txt and cx.txt for good together must leave b.txt, the one before the first, selected. Then deleting b.txt for good must leave a.txt, the one before it,
   selected, in the list view and in the icon view (NEMO_EDITKEYS_VIEW). In
   the list view it then copies c.txt, selects sub and expands it, and checks
   that Ctrl+V goes into sub while Ctrl+Shift+V goes into the viewed folder.
   Under the macOS/Dolphin target (NEMO_EDITKEYS_TARGET) Ctrl+V goes into the
   viewed folder instead, and Ctrl+Shift+V into sub once it's selected again.
   Under Nemo Classic Ctrl+Shift+V does nothing.
   Writes "ok"/"FAIL" lines and "done" to NEMO_EDITKEYS_OUT. */

#include <gtk/gtk.h>

#include "test-probe-view.h"
#include "test-probe.h"

static FILE       *out;
static char       *folder_path;
static gboolean    list_mode;
static gboolean    dolphin;
static gboolean    classic;
static gboolean    reselected;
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

/* The list view's cursor goes where it's put; the icon view takes keys. */
static void
put_cursor (int item)
{
	if (list_mode) {
		GtkTreePath *path = gtk_tree_path_new_from_indices (item, -1);

		gtk_tree_view_set_cursor (GTK_TREE_VIEW (pane), path, NULL, FALSE);
		gtk_tree_path_free (path);
	} else {
		int i;

		key (GDK_KEY_Home, 0);
		for (i = 0; i < item; i++) {
			key (GDK_KEY_Right, 0);
		}
	}
}

static gboolean
row_expanded (int item)
{
	GtkTreePath *path = gtk_tree_path_new_from_indices (item, -1);
	gboolean expanded = gtk_tree_view_row_expanded (GTK_TREE_VIEW (pane), path);

	gtk_tree_path_free (path);
	return expanded;
}

static int
entries_in (const char *dir)
{
	GDir *d = g_dir_open (dir, 0, NULL);
	int n = 0;

	if (d == NULL) {
		return -1;
	}
	while (g_dir_read_name (d) != NULL) {
		n++;
	}
	g_dir_close (d);
	return n;
}

static gboolean
in_folder (const char *name)
{
	char *path = g_build_filename (folder_path, name, NULL);
	gboolean there = g_file_test (path, G_FILE_TEST_EXISTS);

	g_free (path);
	return there;
}

/* The delete question, once asked, answered with its last button. */
static gboolean
answer_delete_question (void)
{
	GtkWidget *dialog = test_probe_window ("GtkMessageDialog");
	GtkWidget *area;
	GList *buttons;
	char *text = NULL;
	gboolean asked;

	if (dialog == NULL) {
		return FALSE;
	}
	g_object_get (dialog, "text", &text, NULL);
	asked = text != NULL && g_str_has_prefix (text, "Are you sure you want to permanently delete");
	g_free (text);
	if (!asked) {
		return FALSE;
	}
	area = gtk_dialog_get_action_area (GTK_DIALOG (dialog));
	buttons = gtk_container_get_children (GTK_CONTAINER (area));
	if (buttons != NULL) {
		gtk_button_clicked (GTK_BUTTON (g_list_last (buttons)->data));
	}
	g_list_free (buttons);
	return TRUE;
}

/* Up to ninety seconds in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const char *title;
	char *base, *sub;
	gboolean found;

	if (++waited > test_probe_limit (900)) {
		report (FALSE, "the steps finished in time");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		base = g_path_get_basename (folder_path);
		found = title != NULL && g_str_has_prefix (title, base);
		g_free (base);
		if (!found) {
			return G_SOURCE_CONTINUE;
		}
		break;
	case 1:
		/* The window's own first second, and the 6 items listed. */
		pane = test_probe_view (window, list_mode);
		if (waited - step_at < 20 || pane == NULL || test_probe_item_count (pane) < 6) {
			if (waited - step_at > test_probe_limit (200)) {
				report (FALSE, "the folder listed its 6 items");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "the folder listed its 6 items");
		gtk_widget_grab_focus (pane);
		break;
	case 2:
		/* sub, a.txt, b.txt, bx.txt, c.txt, cx.txt. bx.txt and cx.txt, with the focus on cx.txt, as a click then a Ctrl+click leave it (2026112815520052). */
		if (list_mode) {
			GtkTreePath *path = gtk_tree_path_new_from_indices (3, -1);

			put_cursor (5);
			gtk_tree_selection_select_path (gtk_tree_view_get_selection (GTK_TREE_VIEW (pane)), path);
			gtk_tree_path_free (path);
		} else {
			put_cursor (3);
			atk_selection_add_selection (ATK_SELECTION (gtk_widget_get_accessible (pane)), 5);
		}
		break;
	case 3:
		if (waited - step_at < 5) {
			return G_SOURCE_CONTINUE;
		}
		report (test_probe_is_selected (pane, 3) && test_probe_is_selected (pane, 5) && selected_count () == 2, "bx.txt and cx.txt are selected");
		key (GDK_KEY_Delete, GDK_SHIFT_MASK);
		break;
	case 4:
		if (!answer_delete_question ()) {
			if (waited - step_at > test_probe_limit (50)) {
				report (FALSE, "Shift+Delete asks about both");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		break;
	case 5:
		if (test_probe_item_count (pane) != 4) {
			if (waited - step_at > test_probe_limit (100)) {
				report (FALSE, "bx.txt and cx.txt left the view");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		/* A moment for the view to finish the change, longer if it's slow to. */
		if (waited - step_at < 5 || (!(test_probe_is_selected (pane, 2) && selected_count () == 1) && waited - step_at < test_probe_limit (50))) {
			return G_SOURCE_CONTINUE;
		}
		report (test_probe_is_selected (pane, 2) && selected_count () == 1,
			"deleting 2 apart left b.txt, the item before the first, selected");
		break;
	case 6:
		/* sub, a.txt, b.txt, c.txt: folders first, so b.txt is third. */
		put_cursor (2);
		break;
	case 7:
		if (waited - step_at < 5) {
			return G_SOURCE_CONTINUE;
		}
		report (test_probe_is_selected (pane, 2) && selected_count () == 1, "b.txt is selected");
		key (GDK_KEY_Delete, GDK_SHIFT_MASK);
		break;
	case 8:
		if (!answer_delete_question ()) {
			if (waited - step_at > test_probe_limit (50)) {
				report (FALSE, "Shift+Delete asks the delete question");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "Shift+Delete asks the delete question");
		break;
	case 9:
		if (test_probe_item_count (pane) != 3) {
			if (waited - step_at > test_probe_limit (100)) {
				report (FALSE, "b.txt left the view");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "b.txt left the view");
		break;
	case 10:
		/* A moment for the view to finish the change, longer if it's slow to. */
		if (waited - step_at < 5 || (!(test_probe_is_selected (pane, 1) && selected_count () == 1) && waited - step_at < test_probe_limit (50))) {
			return G_SOURCE_CONTINUE;
		}
		report (test_probe_is_selected (pane, 1) && selected_count () == 1,
			"the delete left a.txt, the item before it, selected");
		if (!list_mode) {
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		/* Copy c.txt, then select sub and expand it, so a plain paste
		   has somewhere other than the viewed folder to go. */
		key (GDK_KEY_End, 0);
		break;
	case 11:
		if (waited - step_at < 5) {
			return G_SOURCE_CONTINUE;
		}
		report (test_probe_is_selected (pane, 2), "End selects c.txt");
		report (gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_c, GDK_CONTROL_MASK),
			"Ctrl+C copies it");
		put_cursor (0);
		key (GDK_KEY_Right, 0);
		break;
	case 12:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		report (test_probe_is_selected (pane, 0) && row_expanded (0), "sub is selected and Right expands it");
		report (gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_v, GDK_CONTROL_MASK),
			"Ctrl+V is bound");
		break;
	case 13:
		if (dolphin) {
			if (entries_in (folder_path) < 4) {
				if (waited - step_at > test_probe_limit (100)) {
					report (FALSE, "Ctrl+V pasted into the viewed folder");
					test_probe_finish (out);
					return G_SOURCE_REMOVE;
				}
				return G_SOURCE_CONTINUE;
			}
			report (TRUE, "Ctrl+V pasted into the viewed folder");
			sub = g_build_filename (folder_path, "sub", NULL);
			report (entries_in (sub) == 1, "Ctrl+V left the selected expanded folder alone");
			g_free (sub);
			break;
		}
		if (!in_folder ("sub/c.txt")) {
			if (waited - step_at > test_probe_limit (100)) {
				report (FALSE, "Ctrl+V pasted into the selected expanded folder");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "Ctrl+V pasted into the selected expanded folder");
		break;
	case 14:
		/* The paste left its copy selected, inside sub, so the plain
		   target is still sub. */
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		/* That paste selected its copy, so sub is picked again first. */
		if (dolphin && !reselected) {
			put_cursor (0);
			reselected = TRUE;
			step_at = waited;
			return G_SOURCE_CONTINUE;
		}
		if (dolphin) {
			report (test_probe_is_selected (pane, 0) && selected_count () == 1, "sub is selected again");
		}
		if (classic) {
			report (!gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_v,
							    GDK_CONTROL_MASK | GDK_SHIFT_MASK),
				"Ctrl+Shift+V does nothing under Nemo Classic");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		report (gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_v,
						   GDK_CONTROL_MASK | GDK_SHIFT_MASK),
			"Ctrl+Shift+V is bound");
		break;
	case 15:
		if (dolphin) {
			if (!in_folder ("sub/c.txt")) {
				if (waited - step_at > test_probe_limit (100)) {
					report (FALSE, "Ctrl+Shift+V pasted into the selected folder");
					test_probe_finish (out);
					return G_SOURCE_REMOVE;
				}
				return G_SOURCE_CONTINUE;
			}
			report (TRUE, "Ctrl+Shift+V pasted into the selected folder");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		if (entries_in (folder_path) < 4) {
			if (waited - step_at > test_probe_limit (100)) {
				report (FALSE, "Ctrl+Shift+V pasted into the viewed folder");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "Ctrl+Shift+V pasted into the viewed folder");
		sub = g_build_filename (folder_path, "sub", NULL);
		report (entries_in (sub) == 2, "Ctrl+Shift+V left sub alone");
		g_free (sub);
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	step++;
	step_at = waited;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
start (void)
{
	if (g_getenv ("NEMO_EDITKEYS_FOLDER") == NULL) {
		return;
	}
	folder_path = g_strdup (g_getenv ("NEMO_EDITKEYS_FOLDER"));
	list_mode = g_strcmp0 (g_getenv ("NEMO_EDITKEYS_VIEW"), "icon-view") != 0;
	dolphin = g_strcmp0 (g_getenv ("NEMO_EDITKEYS_TARGET"), "macos-dolphin") == 0;
	classic = g_strcmp0 (g_getenv ("NEMO_EDITKEYS_TARGET"), "nemo-classic") == 0;
	out = test_probe_open ("NEMO_EDITKEYS_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
