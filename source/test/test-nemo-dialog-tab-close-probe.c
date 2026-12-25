/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-dialog-tab-close-probe.c - closes a tab while one of its dialogs
   is up.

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

/* Preloaded into the real program by test-nemo-dialog-tab-close. For Move to,
 * Copy to and Select items matching in turn, it opens a tab, selects all,
 * opens the dialog there, and closes the tab. The dialog has to go with it.
 * Then Move to is opened in the first tab, and closing another tab has to
 * leave it up. Actions are found by name through every GtkUIManager the
 * program makes. One "ok" or "FAIL" line per check goes to $NEMO_DLGTAB_OUT,
 * and "done" at the end. */

#define _GNU_SOURCE

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

#include "test-probe-actions.h"
#include "test-probe.h"

typedef struct {
	const char *action;
	const char *what;
	gboolean    keep;	/* opened in the first tab, and another tab closes */
} Case;

static const Case cases[] = {
	{ "BrowseMoveTo", "Move to", FALSE },
	{ "BrowseCopyTo", "Copy to", FALSE },
	{ "Select Pattern", "Select items matching", FALSE },
	{ "BrowseMoveTo", "Move to in another tab", TRUE },
};

static FILE      *out;
static GtkWidget *window;
static GList     *before;
static GtkWidget *dialog;
static guint      which;
static int        step;
static int        waited;

static int
tabs (void)
{
	GtkWidget *notebook = test_probe_find (window, "NemoNotebook", FALSE);

	return notebook != NULL ? gtk_notebook_get_n_pages (GTK_NOTEBOOK (notebook)) : 0;
}

static GtkWidget *
new_dialog (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l;
	GtkWidget *found = NULL;

	for (l = toplevels; l != NULL && found == NULL; l = l->next) {
		if (GTK_IS_DIALOG (l->data) && gtk_widget_get_visible (l->data) &&
		    g_list_find (before, l->data) == NULL) {
			found = l->data;
		}
	}
	g_list_free (toplevels);
	return found;
}

static void
report (gboolean passed, const char *what, const char *how)
{
	g_autofree char *line = g_strdup_printf ("%s: %s", what, how);

	test_probe_report (out, passed, line);
}

static void
next_case (void)
{
	if (dialog != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
		gtk_widget_destroy (dialog);
		dialog = NULL;
	}
	which++;
	step = 1;
	waited = 0;
}

/* Steps per case: 1 a new tab, 2 select all and the dialog, 3 the dialog up,
   4 for a kept one, a second tab to close, 5 the tab closed. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const Case *c;

	waited++;
	if (step == 0) {
		if (waited > test_probe_limit (100)) {
			report (FALSE, "start", "timed out waiting for the window");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		window = test_probe_window ("NemoWindow");
		/* Let the first load settle. */
		if (window != NULL && waited >= 20) {
			step = 1;
			waited = 0;
		}
		return G_SOURCE_CONTINUE;
	}

	if (which >= G_N_ELEMENTS (cases)) {
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	c = &cases[which];

	switch (step) {
	case 1:
		if (!c->keep && !test_probe_activate ("New Tab")) {
			report (FALSE, c->what, "no New Tab action");
			next_case ();
			break;
		}
		step = 2;
		waited = 0;
		break;
	case 2:
		/* a slow box can take past 15 ticks to show the new tab */
		if (waited < 15 || (tabs () != (c->keep ? 1 : 2) && waited < test_probe_limit (50))) {
			break;
		}
		if (tabs () != (c->keep ? 1 : 2)) {
			report (FALSE, c->what, "the tab count is off before the dialog");
			next_case ();
			break;
		}
		gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_a, GDK_CONTROL_MASK);
		g_list_free (before);
		before = gtk_window_list_toplevels ();
		step = 3;
		waited = 0;
		break;
	case 3:
		/* Selecting updates the menus from an idle. */
		if (waited < 5) {
			break;
		}
		if (waited == 5 && !test_probe_activate (c->action)) {
			report (FALSE, c->what, "no action, or not sensitive");
			next_case ();
			break;
		}
		dialog = new_dialog ();
		if (dialog == NULL) {
			if (waited > test_probe_limit (50)) {
				report (FALSE, c->what, "the dialog never opened");
				next_case ();
			}
			break;
		}
		g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
		step = c->keep ? 4 : 5;
		waited = 0;
		if (!c->keep) {
			test_probe_activate ("Close");
		}
		break;
	case 4:
		/* Close only once the second tab is there, or it takes the dialog's own tab */
		if (waited == 1) {
			test_probe_activate ("New Tab");
		} else if (waited >= 15 && tabs () == 2) {
			test_probe_activate ("Close");
			step = 5;
			waited = 0;
		} else if (waited > test_probe_limit (50)) {
			report (FALSE, c->what, "the second tab never opened");
			next_case ();
		}
		break;
	case 5:
		if (waited < 20 || tabs () != 1) {
			if (waited > test_probe_limit (50)) {
				report (FALSE, c->what, "the tab never closed");
				next_case ();
			}
			break;
		}
		if (c->keep) {
			gboolean up = dialog != NULL && gtk_widget_get_visible (dialog);

			/* the weak pointer clears only at finalize, so a hidden or destroyed dialog that still has a ref would pass */
			report (up, c->what, up ? "the dialog stays up" : "the dialog closed with another tab");
		} else {
			report (dialog == NULL, c->what, dialog == NULL ? "the dialog closed with its tab" : "the dialog stays up after its tab closed");
		}
		next_case ();
		break;
	default:
		break;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	out = test_probe_open ("NEMO_DLGTAB_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
