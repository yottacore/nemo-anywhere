/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-reset-sort-probe.c - sorts a folder by size, then resets the view,
   from inside the program.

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

/* Preloaded into the real program by test-nemo-reset-sort. Once the folder
 * shows, it sorts by Size, largest first in the list view, through the same
 * column header click or menu item a person would use. Then it picks "Reset
 * view to defaults" from the View menu and waits for the folder to come back
 * sorted by Name, smallest first. One "ok" or "FAIL" line per check goes to
 * $NEMO_RESET_OUT, and "done" at the end. */

#include <stdio.h>
#include <string.h>

#include <gtk/gtk.h>

#include "test-probe.h"
#include "test-probe-view.h"

static FILE       *out;
static gboolean    list_view;
static GtkWidget  *window;
static int         step;
static int         waited;
static int         steady;

static GtkTreeViewColumn *
column_titled (const char *title)
{
	GtkWidget *view = test_probe_view (window, TRUE);
	GtkTreeViewColumn *found = NULL;
	GList *columns, *l;

	if (view == NULL) {
		return NULL;
	}
	columns = gtk_tree_view_get_columns (GTK_TREE_VIEW (view));
	for (l = columns; l != NULL && found == NULL; l = l->next) {
		if (g_strcmp0 (gtk_tree_view_column_get_title (l->data), title) == 0) {
			found = l->data;
		}
	}
	g_list_free (columns);

	return found;
}

/* The column showing the sort arrow, as a person sees it. */
static gboolean
list_sorted_by (const char *title, GtkSortType order)
{
	GtkTreeViewColumn *column = column_titled (title);

	return column != NULL && gtk_tree_view_column_get_sort_indicator (column) &&
	       gtk_tree_view_column_get_sort_order (column) == order;
}

static gboolean
icon_sorted_by (const char *label)
{
	GtkWidget *item = test_probe_menu_item (label);

	return GTK_IS_CHECK_MENU_ITEM (item) && gtk_check_menu_item_get_active (GTK_CHECK_MENU_ITEM (item));
}

static gboolean
by_size (void)
{
	return list_view ? list_sorted_by ("Size", GTK_SORT_DESCENDING) : icon_sorted_by ("By _size");
}

static gboolean
by_name (void)
{
	return list_view ? list_sorted_by ("Name", GTK_SORT_ASCENDING) : icon_sorted_by ("By _name");
}

/* Each step waits for what the one before set going. Up to 10 seconds each, or more on a slow box, and 20 for the program to start. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	if (++waited > test_probe_limit (step == 0 ? 200 : 100)) {
		test_probe_report (out, FALSE, step == 2 ? "the reset goes back to Name" :
			step == 1 ? "sorted by Size" : "timed out waiting for the folder");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		if (window == NULL || test_probe_menu_item ("Reset view to _defaults") == NULL) {
			return G_SOURCE_CONTINUE;
		}
		if (list_view ? column_titled ("Size") == NULL : test_probe_menu_item ("By _size") == NULL) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, by_name (), "a new folder sorts by Name");
		if (list_view) {
			/* The first click sorts smallest first, the second turns it. */
			gtk_tree_view_column_clicked (column_titled ("Size"));
			gtk_tree_view_column_clicked (column_titled ("Size"));
		} else {
			gtk_menu_item_activate (GTK_MENU_ITEM (test_probe_menu_item ("By _size")));
		}
		break;
	case 1:
		if (!by_size ()) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, TRUE, "sorted by Size");
		gtk_menu_item_activate (GTK_MENU_ITEM (test_probe_menu_item ("Reset view to _defaults")));
		break;
	case 2:
		/* The reset reloads the folder, so it must stay that way rather than pass by. */
		steady = by_name () ? steady + 1 : 0;
		if (steady < 10) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, TRUE, "the reset goes back to Name");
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
	list_view = g_strcmp0 (g_getenv ("NEMO_RESET_VIEW"), "list-view") == 0;
	out = test_probe_open ("NEMO_RESET_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
