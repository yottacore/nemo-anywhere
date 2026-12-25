/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-find-history-probe.c - goes back and forth over a search in the
   history, from inside the program.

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

/* Preloaded into the real program by test-nemo-find-history. It searches the
 * folder, goes Back and Forward, leaves find mode, goes Back into the search,
 * leaves again, searches for something else, and goes from that search to the
 * first through the Back button's history menu. What the window shows after
 * each step is one "ok" or "FAIL" line in $NEMO_FIND_HISTORY_OUT, and "done"
 * goes at the end. */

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
static guint      glib_handler;
static int        glib_criticals;

static void
report (gboolean passed, const char *what)
{
	test_probe_report (out, passed, what);
}

static GtkWidget *
find_in (GtkWidget *top, const char *type_name)
{
	return top != NULL ? test_probe_find (top, type_name, TRUE) : NULL;
}

static void
pick (const char *label)
{
	loads_before = loads;
	gtk_menu_item_activate (GTK_MENU_ITEM (test_probe_menu_item (label)));
}

static const char *
title (void)
{
	const char *text = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;

	return text != NULL ? text : "";
}

static gboolean
finding (void)
{
	return strstr (title (), "Search") != NULL;
}

/* Rows in the list view, or -1 with none showing. */
static int
rows (void)
{
	GtkWidget *tree = find_in (find_in (window, "NemoListView"), "GtkTreeView");
	GtkTreeModel *model = tree != NULL ? gtk_tree_view_get_model (GTK_TREE_VIEW (tree)) : NULL;

	return model != NULL ? gtk_tree_model_iter_n_children (model, NULL) : -1;
}

static char *
state (void)
{
	GtkEntry *entry = test_probe_search_entry (window);

	return g_strdup_printf ("title \"%s\", %d rows, query \"%s\"", title (), rows (),
				entry != NULL ? gtk_entry_get_text (entry) : "");
}

/* Searches fill in as they go, so what shows only counts once it stays put. */
static gboolean
settled (void)
{
	static char *last;
	char *now = state ();

	steady = g_strcmp0 (last, now) == 0 ? steady + 1 : 0;
	g_free (last);
	last = now;
	return steady >= 10;
}

static void
query (const char *text)
{
	loads_before = loads;
	test_probe_search (window, text);
}

static void
check (gboolean passed, const char *what)
{
	char *now = state ();
	char *line = g_strdup_printf ("%s (%s)", what, now);

	report (passed, passed ? what : line);
	g_free (line);
	g_free (now);
}

/* What a step waits to see, and what it does next. */
typedef struct {
	const char *query;	/* NULL for the folder, out of find mode */
	int         rows;
	const char *what;
	const char *next;	/* the menu item, or NULL */
} Shown;

static gboolean
shows (const Shown *shown)
{
	GtkEntry *entry = test_probe_search_entry (window);

	if (strstr (title (), "findme") == NULL || rows () != shown->rows) {
		return FALSE;
	}
	if (shown->query == NULL) {
		return !finding ();
	}
	return strstr (title (), "Search in") != NULL && entry != NULL && g_strcmp0 (gtk_entry_get_text (entry), shown->query) == 0;
}

/* A right click on the toolbar's Back button pops its history up, and so
   does holding the left button down a while. FALSE when there's no such button. */
static gboolean
press_back (guint button)
{
	GtkWidget *back = test_probe_button (window, "Back");
	GdkEvent *event;
	gboolean handled = FALSE;

	if (back == NULL) {
		return FALSE;
	}
	event = gdk_event_new (GDK_BUTTON_PRESS);
	event->button.window = g_object_ref (gtk_widget_get_window (back));
	event->button.button = button;
	event->button.time = GDK_CURRENT_TIME;
	gdk_event_set_device (event, gdk_seat_get_pointer (gdk_display_get_default_seat (gdk_display_get_default ())));
	g_signal_emit_by_name (back, "button-press-event", event, &handled);
	gdk_event_free (event);

	return TRUE;
}

static void
menu_items_cb (GtkWidget *widget, gpointer data)
{
	GList **items = data;

	if (GTK_IS_MENU (widget)) {
		GList *children = gtk_container_get_children (GTK_CONTAINER (widget));

		if (*items == NULL) {
			*items = children;
		} else {
			g_list_free (children);
		}
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), menu_items_cb, data);
	}
}

/* The items of the popup menu that is up, in order. */
static GList *
shown_menu_items (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l, *items = NULL;

	for (l = toplevels; l != NULL && items == NULL; l = l->next) {
		if (gtk_window_get_window_type (l->data) == GTK_WINDOW_POPUP &&
		    gtk_widget_get_visible (l->data)) {
			menu_items_cb (l->data, &items);
		}
	}
	g_list_free (toplevels);

	return items;
}

static void
count_glib_critical (const gchar *domain, GLogLevelFlags level, const gchar *message,
		     gpointer data)
{
	glib_criticals++;
	g_log_default_handler (domain, level, message, data);
}

/* By step. */
static const Shown shown[] = {
	[2] = { "apple", 2, "the search shows its 2 results", "_Back" },
	[3] = { NULL, 4, "Back shows the folder", "_Forward" },
	[4] = { "apple", 2, "Forward shows the search it left", "_Search for files..." },
	[5] = { NULL, 4, "leaving find mode shows the folder", "_Back" },
	[6] = { "apple", 2, "Back after leaving shows the search", "_Search for files..." },
	[7] = { NULL, 4, "leaving again shows the folder", "_Search for files..." },
	[9] = { "pear", 1, "a new search looks in the folder", NULL },
	[11] = { "apple", 2, "the history menu goes from one search to the other", "_Search for files..." },
	[12] = { NULL, 4, "leaving that one shows the folder", NULL },
};

/* Once what the step before set going has loaded and stays put. FALSE until then. */
static gboolean
showed (int at)
{
	if (loads == loads_before || !settled ()) {
		return FALSE;
	}
	check (shows (&shown[at]), shown[at].what);
	if (shown[at].next != NULL) {
		pick (shown[at].next);
	}
	return TRUE;
}

/* Each step waits for what the one before set going. Up to 10 seconds each. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	GList *items;
	gboolean pressed;

	if (++waited > test_probe_limit (100)) {
		char *line = g_strdup_printf ("timed out at step %d", step);

		check (FALSE, line);
		g_free (line);
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		if (window == NULL || test_probe_menu_item ("_Search for files...") == NULL || !settled ()) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_count_loads (&loads);
		pick ("_Search for files...");
		break;
	case 1:
	case 8:
		if (test_probe_search_entry (window) == NULL) {
			return G_SOURCE_CONTINUE;
		}
		query (step == 1 ? "apple" : "pear");
		break;
	case 9:
		if (!showed (step)) {
			return G_SOURCE_CONTINUE;
		}
		press_back (3);
		break;
	case 10:
		/* Back's history is the folder, the first search and the folder. */
		items = shown_menu_items ();
		if (g_list_length (items) != 3) {
			g_list_free (items);
			return G_SOURCE_CONTINUE;
		}
		loads_before = loads;
		gtk_menu_item_activate (GTK_MENU_ITEM (g_list_nth_data (items, 1)));
		g_list_free (items);
		break;
	case 12:
		if (!showed (step)) {
			return G_SOURCE_CONTINUE;
		}
		glib_handler = g_log_set_handler ("GLib", G_LOG_LEVEL_CRITICAL, count_glib_critical, NULL);
		press_back (1);
		break;
	case 13:
		/* Its timer has run once the menu is up, so the next press must not
		   remove it again (#2026102113191977). */
		items = waited < 20 ? NULL : shown_menu_items ();
		if (items == NULL) {
			return G_SOURCE_CONTINUE;
		}
		gtk_menu_shell_deactivate (GTK_MENU_SHELL (gtk_widget_get_parent (items->data)));
		g_list_free (items);
		pressed = press_back (1);
		g_log_remove_handler ("GLib", glib_handler);
		check (pressed && glib_criticals == 0, "holding Back down twice logs no GLib criticals");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	default:
		if (!showed (step)) {
			return G_SOURCE_CONTINUE;
		}
		break;
	}

	step++;
	waited = 0;
	steady = 0;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	out = test_probe_open ("NEMO_FIND_HISTORY_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
