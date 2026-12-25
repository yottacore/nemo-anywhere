/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-places-focus-probe.c - clicks in "Places" from inside the program.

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

/* Preloaded into the real program by test-nemo-places-focus. Once the window
 * shows its first folder it clicks the place $NEMO_FOCUS_PLACE names, twice,
 * renames it from its menu, and writes what it saw to $NEMO_FOCUS_OUT, one
 * "ok" or "FAIL" line per check and "done" at the end. The clicks go through
 * GTK's own event path, so the tree view's handlers run as for a mouse.
 *
 * Two orders a slow box can give are made to happen on every box. The first
 * click comes while the first folder is still loading, and that load ends
 * before the window has looked at the place's folder, which it does from an
 * idle (2026100611482306). And the menu is put away before the window hears
 * of its grab. */

/* RTLD_NEXT. */
#define _GNU_SOURCE

#include <dlfcn.h>
#include <stdio.h>

#include <gtk/gtk.h>

#include "test-probe.h"
#include "test-probe-view.h"

static FILE       *out;
static const char *place_uri;
static const char *first_name;
static const char *second_name;
static GtkWidget  *window;
static GtkWidget  *places;
static GtkWidget  *places_pane;
static int         step;
static int         waited;
static GFile      *first_folder;
static gboolean    first_listing_open;
static gboolean    catching_idles;
static gboolean    idles_open;
static GList      *held;
static GList      *held_idles;

/* A result from GIO, kept back until its gate opens. */
typedef struct {
	GAsyncReadyCallback callback;
	gpointer            user_data;
	gboolean           *gate;
	GObject            *source;
	GAsyncResult       *result;
} Held;

static void
answer_cb (GObject *source, GAsyncResult *result, gpointer data)
{
	Held *hold = data;

	if (*hold->gate) {
		hold->callback (source, result, hold->user_data);
		g_free (hold);
		return;
	}
	hold->source = g_object_ref (source);
	hold->result = g_object_ref (result);
	held = g_list_append (held, hold);
}

static Held *
hold_answer (GAsyncReadyCallback callback, gpointer user_data, gboolean *gate)
{
	Held *hold = g_new0 (Held, 1);

	hold->callback = callback;
	hold->user_data = user_data;
	hold->gate = gate;
	return hold;
}

static void
open_gate (gboolean *gate)
{
	GList *l, *next;

	*gate = TRUE;
	for (l = held; l != NULL; l = next) {
		Held *hold = l->data;

		next = l->next;
		if (hold->gate != gate) {
			continue;
		}
		held = g_list_delete_link (held, l);
		hold->callback (hold->source, hold->result, hold->user_data);
		g_object_unref (hold->source);
		g_object_unref (hold->result);
		g_free (hold);
	}
}

typedef void (*EnumerateFunc) (GFile *, const char *, GFileQueryInfoFlags, int, GCancellable *,
			       GAsyncReadyCallback, gpointer);
typedef guint (*IdleAddFunc) (GSourceFunc, gpointer);

/* The first folder's listing, until the first click is in. */
void
g_file_enumerate_children_async (GFile *file, const char *attributes, GFileQueryInfoFlags flags,
				 int io_priority, GCancellable *cancellable,
				 GAsyncReadyCallback callback, gpointer user_data)
{
	static EnumerateFunc real;

	if (real == NULL) {
		real = (EnumerateFunc) dlsym (RTLD_NEXT, "g_file_enumerate_children_async");
	}
	if (first_folder != NULL && !first_listing_open && g_file_equal (file, first_folder)) {
		real (file, attributes, flags, io_priority, cancellable, answer_cb,
		      hold_answer (callback, user_data, &first_listing_open));
		return;
	}
	real (file, attributes, flags, io_priority, cancellable, callback, user_data);
}

static gboolean
held_idle_dispatch (G_GNUC_UNUSED GSource *source, GSourceFunc callback, gpointer data)
{
	return callback (data);
}

static GSourceFuncs held_idle_funcs = { .dispatch = held_idle_dispatch };

/* Idles the app asks for during the first click are real sources, so the app
 * can still remove one, but none is ready until the gate opens. */
guint
g_idle_add (GSourceFunc function, gpointer data)
{
	static IdleAddFunc real;
	GSource *source;
	guint id;

	if (real == NULL) {
		real = (IdleAddFunc) dlsym (RTLD_NEXT, "g_idle_add");
	}
	if (!catching_idles || !g_main_context_is_owner (g_main_context_default ())) {
		return real (function, data);
	}
	source = g_source_new (&held_idle_funcs, sizeof (GSource));
	g_source_set_priority (source, G_PRIORITY_DEFAULT_IDLE);
	g_source_set_callback (source, function, data, NULL);
	g_source_set_ready_time (source, -1);
	id = g_source_attach (source, NULL);
	held_idles = g_list_prepend (held_idles, source);

	return id;
}

static void
open_idles (void)
{
	GList *l;

	if (idles_open) {
		return;
	}
	idles_open = TRUE;
	for (l = held_idles; l != NULL; l = l->next) {
		if (!g_source_is_destroyed (l->data)) {
			g_source_set_ready_time (l->data, 0);
		}
	}
	g_list_free_full (held_idles, (GDestroyNotify) g_source_unref);
	held_idles = NULL;
}

static void
first_loaded_cb (G_GNUC_UNUSED GtkWidget *view, G_GNUC_UNUSED gboolean all_seen,
		 G_GNUC_UNUSED gpointer data)
{
	open_idles ();
}

static GtkWidget *
focus_widget (void)
{
	return gtk_window_get_focus (GTK_WINDOW (window));
}

static gboolean
focus_in_view (void)
{
	GtkWidget *widget;

	for (widget = focus_widget (); widget != NULL; widget = gtk_widget_get_parent (widget)) {
		if (test_probe_is_a (widget, "NemoView")) {
			return TRUE;
		}
	}
	return FALSE;
}

static gboolean
focus_in_places (void)
{
	GtkWidget *focus = focus_widget ();

	return focus != NULL && (focus == places_pane || gtk_widget_is_ancestor (focus, places_pane));
}

/* The list view's rows, which is the view a new folder opens in. */
static GtkTreeSelection *
view_selection (void)
{
	GtkWidget *view = test_probe_view (window, TRUE);

	return view != NULL ? gtk_tree_view_get_selection (GTK_TREE_VIEW (view)) : NULL;
}

static int
selected_in_view (void)
{
	GtkTreeSelection *selection = view_selection ();

	return selection != NULL ? gtk_tree_selection_count_selected_rows (selection) : -1;
}

static gboolean
title_starts (const char *name)
{
	const char *title = gtk_window_get_title (GTK_WINDOW (window));

	return title != NULL && g_str_has_prefix (title, name);
}

typedef struct {
	const char  *uri;
	GtkTreePath *path;
} RowSearch;

static gboolean
row_cb (GtkTreeModel *model, GtkTreePath *path, GtkTreeIter *iter, gpointer data)
{
	RowSearch *search = data;

	if (!test_probe_row_has_text (model, iter, search->uri)) {
		return FALSE;
	}
	search->path = gtk_tree_path_copy (path);

	return TRUE;
}

/* FALSE when the place isn't listed. */
static gboolean
click_place (guint button)
{
	RowSearch    search = { place_uri, NULL };
	GdkWindow   *bin = gtk_tree_view_get_bin_window (GTK_TREE_VIEW (places));
	GdkRectangle area;
	int          x, y;

	gtk_tree_model_foreach (gtk_tree_view_get_model (GTK_TREE_VIEW (places)), row_cb, &search);
	if (search.path == NULL) {
		return FALSE;
	}
	gtk_tree_view_get_cell_area (GTK_TREE_VIEW (places), search.path, NULL, &area);
	gtk_tree_path_free (search.path);

	/* Mid-row, clear of the eject column at the right edge. */
	x = gtk_widget_get_allocated_width (places) / 3;
	y = area.y + area.height / 2;
	test_probe_click (bin, GDK_BUTTON_PRESS, button, x, y);
	if (button == 1) {
		test_probe_click (bin, GDK_BUTTON_RELEASE, button, x, y);
	}
	return TRUE;
}

static GtkWidget *
find_item (GtkWidget *menu, const char *label)
{
	TestProbeLookup lookup = { label, NULL };

	test_probe_menu_item_cb (menu, &lookup);
	return lookup.found;
}

/* The menu of "Places" is the one with a plain "Remove" on it. It isn't asked
 * to be on screen: with other programs on the display the menu can lose the
 * race for the pointer and stay down, and its items work all the same. */
static GtkWidget *
places_menu_rename_item (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l;
	GtkWidget *found = NULL;

	for (l = toplevels; l != NULL && found == NULL; l = l->next) {
		GtkWidget *child = gtk_bin_get_child (GTK_BIN (l->data));

		if (GTK_IS_MENU (child) && find_item (child, "Remove") != NULL) {
			found = find_item (child, "_Rename...");
		}
	}
	g_list_free (toplevels);

	return found;
}

/* The window hears of the menu's grab, and of its end, before Rename starts.
 * A real click on the item comes after both. */
static void
settle (void)
{
	int i;

	gdk_display_sync (gtk_widget_get_display (window));
	for (i = 0; i < 1000 && gdk_events_pending (); i++) {
		gtk_main_iteration_do (FALSE);
	}
}

/* FALSE until the window shows its first folder and lists the place, which it does a moment later. */
static gboolean
click_first (void)
{
	GtkWidget *view;
	gboolean clicked;

	window = test_probe_window ("NemoWindow");
	if (window == NULL || !title_starts (first_name)) {
		return FALSE;
	}
	places = test_probe_find (window, "NemoPlacesTreeView", TRUE);
	places_pane = test_probe_find (window, "NemoPlacesSidebar", TRUE);
	view = test_probe_find (window, "NemoView", TRUE);
	if (places == NULL || places_pane == NULL || view == NULL) {
		return FALSE;
	}
	catching_idles = TRUE;
	clicked = click_place (1);
	catching_idles = FALSE;
	if (!clicked) {
		return FALSE;
	}
	g_signal_connect (test_probe_find (window, "NemoView", TRUE), "end_loading", G_CALLBACK (first_loaded_cb), NULL);
	open_gate (&first_listing_open);

	return TRUE;
}

static void
check_opened (void)
{
	test_probe_report (out, focus_in_view (), "a click on a place puts the focus in the folder");
	test_probe_report (out, !focus_in_places (), "a click on a place leaves none in Places");
	test_probe_report (out, selected_in_view () == 0, "nothing is selected in the folder");

	/* Neither a grab nor Tab nor F6 can put it there. F6 walks the panes
	 * the way Tab walks one pane, so the one check covers both. */
	gtk_widget_grab_focus (places);
	gtk_widget_grab_focus (places_pane);
	test_probe_report (out, !focus_in_places (), "Places refuses a grab");
	test_probe_report (out, !gtk_widget_child_focus (places_pane, GTK_DIR_TAB_FORWARD) && !focus_in_places (), "Tab passes Places by");

	if (view_selection () != NULL) {
		gtk_tree_selection_select_all (view_selection ());
	}
	test_probe_report (out, selected_in_view () > 0, "the folder has a selection to clear");
}

/* Each step waits for what the one before set going. Up to 10 seconds each, or more on a slow box, and 30 for the program to start, as a sanitizer build on a busy box can take most of 10. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	GtkWidget *entry, *item, *view;

	if (++waited > test_probe_limit (step == 0 ? 300 : 100)) {
		test_probe_report (out, FALSE, "timed out waiting");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		if (!click_first ()) {
			return G_SOURCE_CONTINUE;
		}
		break;
	case 1:
		/* Never longer than this, should the first folder's load want one
		 * of them. */
		if (waited > 30) {
			open_idles ();
		}
		/* The driver puts 3 files in each folder. */
		view = test_probe_view (window, TRUE);
		if (!title_starts (second_name) || view == NULL || test_probe_item_count (view) < 3) {
			return G_SOURCE_CONTINUE;
		}
		check_opened ();
		click_place (1);
		break;
	case 2:
		test_probe_report (out, focus_in_view (), "a click on the open folder's place keeps the focus in it");
		test_probe_report (out, selected_in_view () == 0, "and clears its selection");
		click_place (3);
		/* Run past the next tick's time, as a slow box does, so that tick
		 * comes before the window hears of the menu's grab. */
		g_usleep (150 * 1000);
		break;
	case 3:
		item = places_menu_rename_item ();
		if (item == NULL) {
			return G_SOURCE_CONTINUE;
		}
		gtk_menu_shell_deactivate (GTK_MENU_SHELL (gtk_widget_get_parent (item)));
		settle ();
		gtk_menu_item_activate (GTK_MENU_ITEM (item));
		break;
	case 4:
		entry = focus_widget ();
		if (!GTK_IS_ENTRY (entry)) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, focus_in_places (), "a rename takes the focus into Places");
		gtk_widget_activate (entry);
		break;
	case 5:
		test_probe_report (out, focus_in_view (), "the end of a rename gives the focus back to the folder");
		test_probe_report (out, !focus_in_places (), "and Places keeps none");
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
	place_uri = g_strdup (g_getenv ("NEMO_FOCUS_PLACE"));
	first_name = g_strdup (g_getenv ("NEMO_FOCUS_FIRST"));
	second_name = g_strdup (g_getenv ("NEMO_FOCUS_SECOND"));
	if (place_uri == NULL || first_name == NULL || second_name == NULL) {
		return;
	}
	out = test_probe_open ("NEMO_FOCUS_OUT");
	if (out == NULL) {
		return;
	}
	/* The driver makes both folders side by side, named as their titles. */
	{
		GFile *second = g_file_new_for_uri (place_uri);
		GFile *parent = g_file_get_parent (second);

		first_folder = g_file_get_child (parent, first_name);
		g_object_unref (parent);
		g_object_unref (second);
	}
	g_timeout_add (100, tick, NULL);
}
