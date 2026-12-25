/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-search-escape-probe.c - presses Escape in find mode, from inside
   the program.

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

/* Preloaded into the real program by test-nemo-search-escape. Once the
 * window shows $NEMO_ESC_FOLDER it searches for "note" 3 times. The first
 * time Escape goes to the search box. The second time it goes to the
 * results with one selected: the first Escape clears the selection, the
 * second goes back to the folder. The third time F2 renames a result, and
 * Escape ends the rename and stays in the results. One "ok" or "FAIL" line
 * per check goes to $NEMO_ESC_OUT, and "done" at the end.
 *
 * No symbol of the program is used. Keys go to the window the way a key
 * press would, or through its shortcuts. */

#include <string.h>

#include <gtk/gtk.h>

#include "test-probe-search.h"
#include "test-probe-view.h"
#include "test-probe.h"

#define FOLDER_ITEMS 4
#define FOUND        2

static FILE      *out;
static char      *folder_name;
static GtkWidget *window;
static int        waited;
static int        step;

/* The widget with the items, whichever view is in front, or NULL. */
static GtkWidget *
pane (void)
{
	GtkWidget *list = test_probe_view (window, TRUE);

	return list != NULL ? list : test_probe_view (window, FALSE);
}

static int
item_count (void)
{
	GtkWidget *items = pane ();

	return items != NULL ? test_probe_item_count (items) : -1;
}

static int
selected_count (void)
{
	GtkWidget *items = pane ();

	if (items == NULL) {
		return -1;
	}
	if (GTK_IS_TREE_VIEW (items)) {
		return gtk_tree_selection_count_selected_rows (gtk_tree_view_get_selection (GTK_TREE_VIEW (items)));
	}
	return atk_selection_get_selection_count (ATK_SELECTION (gtk_widget_get_accessible (items)));
}

/* A failure says where the window was. */
static void
report (gboolean passed, const char *what)
{
	const char *title = gtk_window_get_title (GTK_WINDOW (window));
	g_autofree char *line = NULL;

	if (!passed) {
		line = g_strdup_printf ("%s (title \"%s\", %d items, %d selected)", what, title != NULL ? title : "", item_count (), selected_count ());
	}
	test_probe_report (out, passed, line != NULL ? line : what);
}

static gboolean
find_bar_shows (void)
{
	return test_probe_search_entry (window) != NULL;
}

static gboolean
search_box_focused (void)
{
	GtkEntry *entry = test_probe_search_entry (window);

	return entry != NULL && gtk_widget_has_focus (GTK_WIDGET (entry));
}

static gboolean
title_starts (const char *prefix)
{
	const char *title = gtk_window_get_title (GTK_WINDOW (window));

	return title != NULL && g_str_has_prefix (title, prefix);
}

/* The title is the query's own name, in quotes. */
static gboolean
in_search (void)
{
	const char *title = gtk_window_get_title (GTK_WINDOW (window));

	return title != NULL && strstr (title, "Search in") != NULL;
}

static gboolean
in_folder (void)
{
	return title_starts (folder_name) && item_count () == FOLDER_ITEMS && !find_bar_shows ();
}

static void
select_first (void)
{
	static const int first[] = { 0, -1 };
	GtkWidget *items = pane ();

	if (items != NULL) {
		gtk_widget_grab_focus (items);
		test_probe_select_items (items, first);
	}
}

/* A rename field in the view has the keys. */
static gboolean
renaming (void)
{
	GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (window));
	GtkWidget *items = pane ();

	return focus != NULL && items != NULL && GTK_IS_EDITABLE (focus) &&
	       gtk_widget_is_ancestor (focus, items);
}

static gboolean
shortcut (guint key, GdkModifierType mods)
{
	return gtk_accel_groups_activate (G_OBJECT (window), key, mods);
}

static void
press_escape (void)
{
	test_probe_key (window, GDK_KEY_PRESS, GDK_KEY_Escape, 0);
}

static gboolean
results_shown (void)
{
	return in_search () && item_count () == FOUND;
}

/* Each step waits for its own sign, with a limit. Without the folder or the find bar there's nothing for the later ones to go on, so the run ends there. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	waited++;
	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		if (window != NULL && title_starts (folder_name) && item_count () == FOLDER_ITEMS) {
			break;
		}
		if (waited < test_probe_limit (200)) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, FALSE, "timed out waiting for the folder");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	case 1:
		if (waited < 5) {
			return G_SOURCE_CONTINUE;
		}
		shortcut (GDK_KEY_f, GDK_CONTROL_MASK);
		break;
	case 2:
		if (!find_bar_shows () && waited < test_probe_limit (50)) {
			return G_SOURCE_CONTINUE;
		}
		report (find_bar_shows (), "Ctrl+F shows the find bar");
		if (!find_bar_shows ()) {
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		test_probe_search (window, "note");
		break;
	case 3:
		if (!results_shown () && waited < test_probe_limit (150)) {
			return G_SOURCE_CONTINUE;
		}
		report (results_shown (), "the search finds 2 files");
		report (search_box_focused (), "the search box has the keys");
		press_escape ();
		break;
	case 4:
		if (!in_folder () && waited < test_probe_limit (50)) {
			return G_SOURCE_CONTINUE;
		}
		report (title_starts (folder_name) && item_count () == FOLDER_ITEMS,
			"Escape in the search box goes back to the folder");
		report (!find_bar_shows (), "and the find bar closes");
		shortcut (GDK_KEY_f, GDK_CONTROL_MASK);
		break;
	case 5:
		if (!find_bar_shows () && waited < test_probe_limit (50)) {
			return G_SOURCE_CONTINUE;
		}
		if (!find_bar_shows ()) {
			report (FALSE, "Ctrl+F shows the find bar again");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		test_probe_search (window, "note");
		break;
	case 6:
		if (!results_shown () && waited < test_probe_limit (150)) {
			return G_SOURCE_CONTINUE;
		}
		select_first ();
		break;
	case 7:
		if (waited < 5) {
			return G_SOURCE_CONTINUE;
		}
		report (results_shown () && selected_count () == 1 &&
			gtk_widget_has_focus (pane ()), "a result is selected and the results have the keys");
		press_escape ();
		break;
	case 8:
		if (waited < 10) {
			return G_SOURCE_CONTINUE;
		}
		report (results_shown () && selected_count () == 0,
			"the first Escape in the results clears the selection and stays");
		press_escape ();
		break;
	case 9:
		if (!in_folder () && waited < test_probe_limit (50)) {
			return G_SOURCE_CONTINUE;
		}
		report (in_folder (),
			"the next Escape in the results goes back to the folder");
		shortcut (GDK_KEY_f, GDK_CONTROL_MASK);
		break;
	case 10:
		if (!find_bar_shows () && waited < test_probe_limit (50)) {
			return G_SOURCE_CONTINUE;
		}
		if (!find_bar_shows ()) {
			report (FALSE, "Ctrl+F shows the find bar again");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		test_probe_search (window, "note");
		break;
	case 11:
		if (!results_shown () && waited < test_probe_limit (150)) {
			return G_SOURCE_CONTINUE;
		}
		select_first ();
		break;
	case 12:
		/* Rename turns on from an idle after the selection changes. */
		if (waited < 5) {
			return G_SOURCE_CONTINUE;
		}
		shortcut (GDK_KEY_F2, 0);
		break;
	case 13:
		if (!renaming () && waited < test_probe_limit (30)) {
			return G_SOURCE_CONTINUE;
		}
		report (renaming (), "F2 renames a result");
		press_escape ();
		break;
	case 14:
		if (waited < 10) {
			return G_SOURCE_CONTINUE;
		}
		report (!renaming () && results_shown () && find_bar_shows (),
			"Escape ends the rename and stays in the results");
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
	folder_name = g_strdup (g_getenv ("NEMO_ESC_FOLDER"));
	out = test_probe_open ("NEMO_ESC_OUT");
	if (out == NULL || folder_name == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
