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

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

#include "test-probe-actions.h"
#include "test-probe-search.h"
#include "test-probe-view.h"
#include "test-probe.h"

static FILE      *out;
static GtkWidget *window;
static GtkWidget *pane;
static char      *folder;
static int        step;
static int        waited;

/* The grouped results, once the search has shown them. */
static gboolean
grouped (void)
{
	pane = test_probe_view (window, TRUE);
	return pane != NULL && test_probe_item_count (pane) >= 2;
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
key (guint keyval, GdkModifierType state)
{
	test_probe_key (window, GDK_KEY_PRESS, keyval, state);
	test_probe_key (window, GDK_KEY_RELEASE, keyval, state);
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
	g_autofree char *line = g_strdup_printf ("%s: %s", what, how);

	test_probe_report (out, passed, line);
}

static gboolean
finish (void)
{
	test_probe_finish (out);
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
	int headings, matches;
	char *how;

	waited++;
	switch (step) {
	case 0:
		if (waited > test_probe_limit (200)) {
			report (FALSE, "start", "timed out waiting for the window");
			return finish ();
		}
		window = test_probe_window ("NemoWindow");
		pane = window != NULL ? test_probe_view (window, TRUE) : NULL;
		/* Let the first load settle. */
		if (pane != NULL && waited >= 20) {
			gtk_widget_grab_focus (pane);
			gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_f, GDK_CONTROL_MASK);
			return next_step ();
		}
		break;
	case 1:
		if (test_probe_search_entry (window) == NULL) {
			if (waited > test_probe_limit (50)) {
				report (FALSE, "search", "no find box");
				return finish ();
			}
			break;
		}
		test_probe_search (window, "match");
		return next_step ();
	case 2:
		if (waited < 30 || !grouped ()) {
			if (waited > test_probe_limit (150)) {
				report (FALSE, "search", "no grouped results");
				return finish ();
			}
			break;
		}
		return next_step ();
	case 3:
		gtk_widget_grab_focus (pane);
		if (!test_probe_activate ("Select All")) {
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
		if (!test_probe_activate ("Invert Selection")) {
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
		test_probe_activate ("Select All");
		return next_step ();
	case 6:
		/* Selecting updates the menus, Delete's included, from an idle. */
		if (waited == 10) {
			key (GDK_KEY_Delete, GDK_SHIFT_MASK);
		}
		if (waited <= 10 || !test_probe_answer_delete ()) {
			if (waited > test_probe_limit (100)) {
				report (FALSE, "Delete", "no delete question came up");
				return finish ();
			}
			break;
		}
		return next_step ();
	case 7:
		/* The delete is a job of its own, so a slow box gets longer. */
		if (waited < 40 || (waited < test_probe_limit (100) && (on_disk ("sub1/x_match.txt") || on_disk ("sub2/y_match.txt")))) {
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
		if (test_probe_search_entry (window) == NULL) {
			report (FALSE, "Enter on a folder row", "no find box for the second search");
			return finish ();
		}
		test_probe_search (window, "keep");
		return next_step ();
	case 8:
		if (waited < 30 || !grouped ()) {
			if (waited > test_probe_limit (150)) {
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
			if (waited > test_probe_limit (100)) {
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
	folder = g_strdup (g_getenv ("NEMO_ACTSON_FOLDER"));
	out = test_probe_open ("NEMO_ACTSON_OUT");
	if (out == NULL || folder == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
