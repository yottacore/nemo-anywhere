/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-find-view-probe.c - goes into find mode from a folder in icon
   view, picks another view there, and comes back, from inside the program.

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

/* Preloaded into the real program by test-nemo-find-view. Everything goes
 * through the menu items and the search entry a person would use: the folder
 * goes to icon view, then find mode, then compact view for the results, then a
 * new query, then back to the folder. One "ok" or "FAIL" line per check goes
 * to $NEMO_FIND_VIEW_OUT, and "done" at the end. */

#include <string.h>

#include <gtk/gtk.h>

#include "test-probe-search.h"
#include "test-probe.h"

static FILE      *out;
static GtkWidget *window;
static int        step;
static int        waited;
static int        steady;
static guint      loads;
static guint      loads_before;

static void
report (gboolean passed, const char *what)
{
	test_probe_report (out, passed, what);
}

static void
pick (const char *label)
{
	gtk_menu_item_activate (GTK_MENU_ITEM (test_probe_menu_item (label)));
}

/* The view as the View menu shows it. */
static gboolean
showing (const char *label)
{
	GtkWidget *item = test_probe_menu_item (label);

	return GTK_IS_CHECK_MENU_ITEM (item) && gtk_check_menu_item_get_active (GTK_CHECK_MENU_ITEM (item));
}

static const char *
shown_view (void)
{
	return showing ("Icon view") ? "icons" : showing ("Detailed view") ? "list" :
	       showing ("Compact view") ? "compact" : "none";
}

static gboolean
finding (void)
{
	const char *title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;

	return title != NULL && strstr (title, "Search in") != NULL;
}

static void
query (const char *text)
{
	loads_before = loads;
	test_probe_search (window, text);
}

/* A load can switch views once it ends, so a view only counts once it stays put. */
static gboolean
settled (const char *view)
{
	static const char *last;

	steady = last == view ? steady + 1 : 0;
	last = view;
	return steady >= 10;
}

static void
check_view (const char *want, const char *what)
{
	const char *view = shown_view ();

	if (g_strcmp0 (view, want) == 0) {
		report (TRUE, what);
	} else {
		char *line = g_strdup_printf ("%s (shows %s)", what, view);

		report (FALSE, line);
		g_free (line);
	}
}

/* Each step waits for what the one before set going. Up to 10 seconds each. */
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

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		if (window == NULL || test_probe_menu_item ("_Search for files...") == NULL ||
		    !settled (shown_view ())) {
			return G_SOURCE_CONTINUE;
		}
		pick ("Icon view");
		break;
	case 1:
		if (!showing ("Icon view") || !settled (shown_view ())) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_count_loads (&loads);
		pick ("_Search for files...");
		break;
	case 2:
		if (test_probe_search_entry (window) == NULL) {
			return G_SOURCE_CONTINUE;
		}
		query ("apple");
		break;
	case 3:
		if (loads == loads_before || !finding () || !settled (shown_view ())) {
			return G_SOURCE_CONTINUE;
		}
		check_view ("list", "find results open in list view");
		pick ("Compact view");
		break;
	case 4:
		if (!showing ("Compact view")) {
			return G_SOURCE_CONTINUE;
		}
		query ("appl");
		break;
	case 5:
		if (loads == loads_before || !settled (shown_view ())) {
			return G_SOURCE_CONTINUE;
		}
		check_view ("compact", "a new query keeps the view picked for the results");
		loads_before = loads;
		pick ("_Search for files...");
		break;
	case 6:
		if (loads == loads_before || finding () || !settled (shown_view ())) {
			return G_SOURCE_CONTINUE;
		}
		check_view ("icons", "the folder gets its own view back");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	step++;
	waited = 0;
	steady = 0;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	out = test_probe_open ("NEMO_FIND_VIEW_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
