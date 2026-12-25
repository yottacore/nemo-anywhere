/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-places-bookmarks-heading-probe.c - reads the rows of "Places"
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

/* Preloaded into the real program by test-nemo-places-bookmarks-heading.
 * Once Places lists Desktop it checks for a Bookmarks heading and writes
 * "ready" to $NEMO_BMHEAD_OUT. The driver then edits the settings file so
 * Desktop goes away. Reload handlers run together, so once Desktop is gone
 * every one of them has run, and the heading is checked again. */

#include <stdio.h>

#include <gtk/gtk.h>

#include "test-probe.h"

static FILE      *out;
static GtkWidget *places;
static int        step;
static int        waited;

/* On a row the view has, whatever its column. */
static gboolean
shown (const char *text, gboolean top_level_only)
{
	GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (places));
	GtkTreeIter heading, child;
	gboolean more, more_children;

	if (model == NULL) {
		return FALSE;
	}
	for (more = gtk_tree_model_get_iter_first (model, &heading); more;
	     more = gtk_tree_model_iter_next (model, &heading)) {
		if (test_probe_row_has_text (model, &heading, text)) {
			return TRUE;
		}
		if (top_level_only) {
			continue;
		}
		for (more_children = gtk_tree_model_iter_children (model, &child, &heading); more_children;
		     more_children = gtk_tree_model_iter_next (model, &child)) {
			if (test_probe_row_has_text (model, &child, text)) {
				return TRUE;
			}
		}
	}
	return FALSE;
}

/* Up to 15 seconds a step, or more on a slow box; the driver waits on the settings save. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	GtkWidget *window;

	if (++waited > test_probe_limit (150)) {
		test_probe_report (out, FALSE, "timed out waiting");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		places = window != NULL ? test_probe_find (window, "NemoPlacesTreeView", TRUE) : NULL;
		if (places == NULL || !shown ("Desktop", FALSE)) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, !shown ("Bookmarks", TRUE), "no Bookmarks heading with no bookmarks");
		fprintf (out, "ready\n");
		fflush (out);
		break;
	case 1:
		if (shown ("Desktop", FALSE)) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, TRUE, "the settings edit was read back");
		test_probe_report (out, !shown ("Bookmarks", TRUE), "still none after the settings file changed");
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
	out = test_probe_open ("NEMO_BMHEAD_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
