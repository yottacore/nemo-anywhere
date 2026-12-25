/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-sort-views-probe.c - one sort for the list and icon views, from
   inside the program.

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

/* Preloaded into the real program by test-nemo-sort-views. The folder opens
 * in the list view, and the probe sorts it by Size, largest first. Then:
 *
 * - It opens the picture folder inside, which switches itself to icons. Those
 *   are sorted by size, reversed, whether the window has the sort or the
 *   picture folder takes the parent's settings.
 * - There it sorts by type and goes back. With per-folder settings off the
 *   window's sort follows, so the list is by Type. With them on the parent
 *   keeps its own, by Size.
 * - It switches the parent to icons by hand, which keep that sort.
 *
 * $NEMO_SORTSW_REMEMBER says which. One "ok" or "FAIL" line per check goes to
 * $NEMO_SORTSW_OUT, and "done" at the end.
 *
 * No symbol of the program is used. */

#include <string.h>

#include <gtk/gtk.h>

#include "test-probe-view.h"
#include "test-probe.h"

static FILE       *out;
static gboolean    remember;
static GtkWidget  *window;
static int         step;
static int         waited;
static int         settled;

/* The list view, or NULL while the icons show. */
static GtkWidget *
list (void)
{
	return test_probe_view (window, TRUE);
}

static gboolean
showing_icons (void)
{
	return test_probe_view (window, FALSE) != NULL;
}

static gboolean
pick (const char *label)
{
	GtkWidget *item = test_probe_menu_item (label);

	if (item == NULL) {
		return FALSE;
	}
	gtk_menu_item_activate (GTK_MENU_ITEM (item));
	return TRUE;
}

static gboolean
icons_sorted_by (const char *label)
{
	return showing_icons () && test_probe_ticked (label) && test_probe_ticked ("Re_versed order");
}

static gboolean
in_folder (const char *name)
{
	const char *title = gtk_window_get_title (GTK_WINDOW (window));

	return title != NULL && g_str_has_prefix (title, name) && title[strlen (name)] == ' ';
}

/* A view settles a moment after it shows, so a check has to pass for a second
   before it counts. Gives up after 10. */
static gboolean
holds (gboolean now)
{
	settled = now ? settled + 1 : 0;
	return settled >= 10;
}

static gboolean
open_first_row (void)
{
	GtkWidget *view = list ();
	GtkTreeView *tree;
	GtkTreePath *path;

	if (view == NULL) {
		return FALSE;
	}
	tree = GTK_TREE_VIEW (view);
	path = gtk_tree_path_new_first ();
	gtk_tree_view_set_cursor (tree, path, NULL, FALSE);
	gtk_tree_view_row_activated (tree, path, gtk_tree_view_get_column (tree, 0));
	gtk_tree_path_free (path);
	return TRUE;
}

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	static const char *const timeouts[] = {
		"timed out waiting for the folder",
		"the list sorts by Size, largest first",
		"the picture folder shows icons by size, reversed",
		"icons pick by type",
		"back in the list, the sort is the one expected",
		"icons picked by hand keep the list's sort",
	};
	gboolean ready;

	if (++waited > test_probe_limit (step == 0 ? 200 : 100)) {
		test_probe_report (out, FALSE, timeouts[step]);
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		if (window == NULL || !in_folder ("sortme") || test_probe_column_titled (list (), "Size") == NULL) {
			return G_SOURCE_CONTINUE;
		}
		/* The first click sorts smallest first, the second turns it. */
		gtk_tree_view_column_clicked (test_probe_column_titled (list (), "Size"));
		gtk_tree_view_column_clicked (test_probe_column_titled (list (), "Size"));
		break;
	case 1:
		if (!holds (test_probe_sorted_by (list (), "Size", GTK_SORT_DESCENDING))) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, TRUE, timeouts[step]);
		/* Folders come first, and there is one. */
		open_first_row ();
		break;
	case 2:
		ready = in_folder ("pics") && showing_icons ();
		if (!ready) {
			settled = 0;
			return G_SOURCE_CONTINUE;
		}
		if (!holds (icons_sorted_by ("By _size")) && waited < test_probe_limit (100)) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, icons_sorted_by ("By _size"), timeouts[step]);
		pick ("By _type");
		break;
	case 3:
		if (!holds (icons_sorted_by ("By _type"))) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, TRUE, timeouts[step]);
		pick ("_Back");
		break;
	case 4:
		ready = in_folder ("sortme") && list () != NULL;
		if (!ready) {
			settled = 0;
			return G_SOURCE_CONTINUE;
		}
		if (!holds (test_probe_sorted_by (list (), remember ? "Size" : "Type", GTK_SORT_DESCENDING)) && waited < test_probe_limit (100)) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, test_probe_sorted_by (list (), remember ? "Size" : "Type", GTK_SORT_DESCENDING),
			remember ? "back in the list, the parent keeps Size, largest first" :
				   "back in the list, the window's sort is Type, largest first");
		pick ("Icon view");
		break;
	case 5:
		if (!showing_icons ()) {
			settled = 0;
			return G_SOURCE_CONTINUE;
		}
		if (!holds (icons_sorted_by (remember ? "By _size" : "By _type")) && waited < test_probe_limit (100)) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, icons_sorted_by (remember ? "By _size" : "By _type"), timeouts[step]);
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	step++;
	waited = 0;
	settled = 0;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	remember = g_strcmp0 (g_getenv ("NEMO_SORTSW_REMEMBER"), "true") == 0;
	out = test_probe_open ("NEMO_SORTSW_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
