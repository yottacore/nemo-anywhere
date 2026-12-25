/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tree-scroll-probe.c - looks at the folder tree's sideways scroll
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

/* Preloaded into the real program by test-nemo-tree-scroll. Once the window
 * shows the deep folder n6 selected in the tree, it opens n6's row and checks
 * that n6's name and its child's are inside the pane's visible width. Then it
 * clicks top, near the left, and checks the pane went back to the left edge.
 * One "ok" or "FAIL" line per check goes to $NEMO_TREE_SCROLL_OUT, and "done"
 * at the end. */

#include <stdio.h>

#include <gtk/gtk.h>

#include "test-probe-tree.h"
#include "test-probe.h"

static FILE        *out;
static GtkWidget   *window;
static GtkTreeView *tree;
static int          step;
static int          waited;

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

/* The row's icon and name sit inside what the pane shows. The name's width is
   measured apart from the tree, and the icon given its usual 16 and padding. */
static gboolean
in_view (const char *name)
{
	GtkAdjustment *adjustment = gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (tree));
	GtkTreePath *path = test_probe_tree_row (tree, name);
	PangoLayout *layout;
	GdkRectangle area;
	double value = gtk_adjustment_get_value (adjustment);
	double page = gtk_adjustment_get_page_size (adjustment);
	int width;
	gboolean inside;

	if (path == NULL) {
		return FALSE;
	}
	gtk_tree_view_get_cell_area (tree, path, gtk_tree_view_get_expander_column (tree), &area);
	gtk_tree_path_free (path);
	layout = gtk_widget_create_pango_layout (GTK_WIDGET (tree), name);
	pango_layout_get_pixel_size (layout, &width, NULL);
	g_object_unref (layout);
	inside = area.x >= value && area.x + 20 + width <= value + page;
	if (!inside) {
		fprintf (out, "# %s from %d to %d, the pane shows %.0f to %.0f\n",
			 name, area.x, area.x + 20 + width, value, value + page);
	}
	return inside;
}

static void
click_row (const char *name)
{
	GtkTreePath *path = test_probe_tree_row (tree, name);

	if (path != NULL) {
		test_probe_click_tree (tree, path);
	}
	gtk_tree_path_free (path);
}

static gboolean
steps (void)
{
	GtkAdjustment *adjustment;
	GtkTreePath *path;

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		if (window == NULL || !title_starts ("n6") || (tree = test_probe_folder_tree (window)) == NULL || waited < 10) {
			return FALSE;
		}
		path = test_probe_tree_row (tree, "n6");
		if (!test_probe_tree_selected (tree, path)) {
			gtk_tree_path_free (path);
			return FALSE;
		}
		gtk_tree_view_expand_row (tree, path, FALSE);
		gtk_tree_path_free (path);
		break;
	case 1:
		/* The child turns up in the background, then the layout. */
		path = test_probe_tree_row (tree, "the-child-folder");
		if (path == NULL || waited < 15) {
			gtk_tree_path_free (path);
			return FALSE;
		}
		gtk_tree_path_free (path);
		report (in_view ("n6"), "the deep selected folder's name is in view");
		report (in_view ("the-child-folder"), "and so is its child's");
		click_row ("top");
		break;
	case 2:
		path = test_probe_tree_row (tree, "top");
		if (!test_probe_tree_selected (tree, path) || !title_starts ("top") || waited < 15) {
			gtk_tree_path_free (path);
			return FALSE;
		}
		gtk_tree_path_free (path);
		adjustment = gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (tree));
		report (gtk_adjustment_get_value (adjustment) == 0 && in_view ("n1"),
			"selecting a shallow folder scrolls the tree back to its left edge");
		break;
	}
	return TRUE;
}

/* Each step waits on what the one before set going, up to 10 seconds. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	if (++waited > test_probe_limit (100)) {
		char *line = g_strdup_printf ("timed out at step %d", step);

		report (FALSE, line);
		g_free (line);
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	if (!steps ()) {
		return G_SOURCE_CONTINUE;
	}
	if (step == 2) {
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
	out = test_probe_open ("NEMO_TREE_SCROLL_OUT");
	if (out != NULL) {
		g_timeout_add (100, tick, NULL);
	}
}
