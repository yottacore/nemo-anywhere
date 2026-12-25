/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-pin-file-probe.c - Pin File and Unpin File from the menu.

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

/* Preloaded into the real program by test-nemo-acts-on-files, case "pin". In
 * the list view of a folder with a.txt, b.txt and c.txt it selects b.txt with
 * Select items matching, runs Pin File, then Unpin File. After each, the menu
 * has to offer the other one, and b.txt has to be the first row while pinned
 * and second after. One "ok" or "FAIL" line per check goes to
 * $NEMO_ACTSON_OUT, and "done" at the end. */

#define _GNU_SOURCE

#include <stdio.h>
#include <string.h>

#include <gtk/gtk.h>

#include "test-probe.h"
#include "test-probe-actions.h"
#include "test-probe-view.h"

static FILE      *out;
static GtkWidget *window;
static int        step;
static int        waited;

static gboolean
shown (const char *name)
{
	GtkAction *action = test_probe_action (name);
	gboolean visible;

	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	visible = action != NULL && gtk_action_get_visible (action);
	G_GNUC_END_IGNORE_DEPRECATIONS
	return visible;
}

static gboolean
select_by_pattern (const char *pattern)
{
	GtkWidget *dialog = test_probe_window ("GtkDialog");
	GtkWidget *entry;

	if (dialog == NULL) {
		return FALSE;
	}
	entry = g_object_get_data (G_OBJECT (dialog), "entry");
	if (entry == NULL) {
		return FALSE;
	}
	gtk_entry_set_text (GTK_ENTRY (entry), pattern);
	gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
	return TRUE;
}

/* Whether any text column of the row at index is name. The list model's columns are made at run time, so none is looked up by number. */
static gboolean
row_is (int index, const char *name)
{
	GtkWidget *list = test_probe_view (window, TRUE);
	GtkTreeModel *model = list != NULL ? gtk_tree_view_get_model (GTK_TREE_VIEW (list)) : NULL;
	GtkTreeIter iter;

	return model != NULL && gtk_tree_model_iter_nth_child (model, &iter, NULL, index) && test_probe_row_has_text (model, &iter, name);
}

static void
report (gboolean passed, const char *what, const char *how)
{
	char *line = g_strconcat (what, ": ", how, NULL);

	test_probe_report (out, passed, line);
	g_free (line);
}

static void
look (const char *what, gboolean pinned)
{
	gboolean pin = shown ("Pin File");
	gboolean unpin = shown ("Unpin File");
	gboolean first = row_is (0, "b.txt");
	gboolean second = row_is (1, "b.txt");
	char *how = g_strdup_printf ("Pin File shown %d, Unpin File shown %d, b.txt first %d, second %d", pin, unpin, first, second);

	report (pin == !pinned && unpin == pinned && (pinned ? first : second), what, how);
	g_free (how);
}

/* Steps: 1 select b.txt, 2 look, 3 pin, 4 look, 5 unpin, 6 look. Menus update from an idle, so each look waits a second. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	waited++;
	if (step == 0) {
		/* 30 s, as a sanitizer build on a busy box can take most of 10 to map */
		if (waited > test_probe_limit (300)) {
			report (FALSE, "start", "timed out waiting for the window");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		window = test_probe_window ("NemoWindow");
		if (window != NULL && waited >= 20) {
			step = 1;
			waited = 0;
		}
		return G_SOURCE_CONTINUE;
	}

	switch (step) {
	case 1:
		if (waited == 1 && !test_probe_activate ("Select Pattern")) {
			report (FALSE, "select", "no Select items matching action");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		if (waited < 5) {
			break;
		}
		if (!select_by_pattern ("b.txt")) {
			if (waited > test_probe_limit (50)) {
				report (FALSE, "select", "Select items matching never opened");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			break;
		}
		step++;
		waited = 0;
		break;
	case 2:
	case 4:
	case 6:
		if (waited < 10) {
			break;
		}
		look (step == 2 ? "before" : step == 4 ? "pinned" : "unpinned", step == 4);
		if (step == 6) {
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		step++;
		waited = 0;
		break;
	case 3:
	case 5:
		if (!test_probe_activate (step == 3 ? "Pin File" : "Unpin File")) {
			report (FALSE, step == 3 ? "pin" : "unpin", "no action, or not sensitive");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		step++;
		waited = 0;
		break;
	default:
		break;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	out = test_probe_open ("NEMO_ACTSON_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
