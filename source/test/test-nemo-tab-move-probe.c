/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tab-move-probe.c - what a window shows, read from inside the
   program, and a tab dragged off to empty screen.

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

/* Preloaded into every copy test-nemo-tab-move starts, and into any copy those
 * start in turn. Each one keeps $NEMO_TABMOVE_OUT/<pid> up to date with its
 * window's title, the current tab's view and the names selected in it, and how
 * many windows the process has. On SIGUSR1 it drags the current tab off to an
 * empty part of the screen: the pointer goes to the screen's far corner and
 * the tab bar is asked for a window to drop the tab in, which is the question
 * GTK asks when a tab is dropped outside every tab bar. SIGUSR2 runs the
 * command in $NEMO_TABMOVE_OUT/<pid>.do: "drop X Y" drops the tab the same way
 * at that point, over another copy's window, and "close" closes it from the
 * tab menu. "menus N" opens and closes each menu that is made on every open N
 * times, for test-nemo-menus-freed, and writes what was left over to
 * $NEMO_TABMOVE_OUT/<pid>.menus. No symbol of the program is used. */

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <glib-unix.h>
#include <gtk/gtk.h>

#include "test-probe-view.h"
#include "test-probe.h"

static char    *out_path;
static char    *last;
static gboolean tore;
static char    *pending;

static void run_pending (void);

static GtkWidget *
shown_window (void)
{
	return test_probe_window ("NemoWindow");
}

/* How many the process has, shown or not. */
static int
window_count (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l;
	int count = 0;

	for (l = toplevels; l != NULL; l = l->next) {
		if (test_probe_is_a (l->data, "NemoWindow")) {
			count++;
		}
	}
	g_list_free (toplevels);

	return count;
}

static const char *
view_name (GtkWidget *view)
{
	gboolean compact = FALSE;

	if (test_probe_is_a (view, "NemoListView")) {
		return "list";
	}
	if (test_probe_is_a (view, "NemoIconView")) {
		g_object_get (view, "compact", &compact, NULL);
		return compact ? "compact" : "icon";
	}
	return view != NULL ? G_OBJECT_TYPE_NAME (view) : "none";
}

/* Names in the order the view keeps them. Only the icon and compact views,
   whose accessible object reports the selection. */
static void
add_selected (GString *state, GtkWidget *view)
{
	GtkWidget *child = view != NULL ? gtk_bin_get_child (GTK_BIN (view)) : NULL;
	AtkObject *accessible;
	int i, n;

	if (child == NULL || !test_probe_is_a (child, "NemoIconContainer")) {
		return;
	}
	accessible = gtk_widget_get_accessible (child);
	if (!ATK_IS_SELECTION (accessible)) {
		return;
	}
	n = atk_selection_get_selection_count (ATK_SELECTION (accessible));
	for (i = 0; i < n; i++) {
		AtkObject *item = atk_selection_ref_selection (ATK_SELECTION (accessible), i);

		if (item != NULL) {
			g_string_append_printf (state, "%s%s", i > 0 ? "," : "",
						atk_object_get_name (item) != NULL ?
						atk_object_get_name (item) : "");
			g_object_unref (item);
		}
	}
}

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	GString *state = g_string_new (NULL);
	GtkWidget *window, *view = NULL;
	const char *title = NULL;

	run_pending ();

	window = shown_window ();
	if (window != NULL) {
		title = gtk_window_get_title (GTK_WINDOW (window));
		view = test_probe_find (window, "NemoView", TRUE);
	}
	g_string_append_printf (state, "title=%s\n", title != NULL ? title : "");
	g_string_append_printf (state, "view=%s\n", view_name (view));
	g_string_append (state, "selected=");
	add_selected (state, view);
	g_string_append_printf (state, "\nwindows=%d\ntore=%d\n", window_count (), tore ? 1 : 0);

	if (g_strcmp0 (state->str, last) != 0) {
		if (!g_file_set_contents (out_path, state->str, -1, NULL)) {
			g_printerr ("probe: could not write %s\n", out_path);
		}
		g_free (last);
		last = g_strdup (state->str);
	}
	g_string_free (state, TRUE);

	return G_SOURCE_CONTINUE;
}

static void
drop_at (int x, int y)
{
	GtkWidget *window, *notebook, *page;
	GdkDisplay *display = gdk_display_get_default ();
	GtkNotebook *dropped_in = NULL;

	window = shown_window ();
	notebook = window != NULL ? test_probe_find (window, "NemoNotebook", TRUE) : NULL;
	if (notebook == NULL) {
		return;
	}
	page = gtk_notebook_get_nth_page (GTK_NOTEBOOK (notebook),
					  gtk_notebook_get_current_page (GTK_NOTEBOOK (notebook)));

	gdk_device_warp (gdk_seat_get_pointer (gdk_display_get_default_seat (display)),
			 gdk_display_get_default_screen (display), x, y);
	gdk_display_sync (display);

	g_signal_emit_by_name (notebook, "create-window", page, x, y, &dropped_in);
	tore = TRUE;
}

static gboolean
tear_off (G_GNUC_UNUSED gpointer data)
{
	g_free (pending);
	pending = g_strdup ("tear");
	run_pending ();

	return G_SOURCE_CONTINUE;
}

/* The menu the Menu key opens on the tab bar, then its last item, Close tab. */
static void
close_from_menu (void)
{
	GtkWidget *window, *notebook, *item;
	GList *menus, *items;
	gboolean handled = FALSE;

	window = shown_window ();
	notebook = window != NULL ? test_probe_find (window, "NemoNotebook", TRUE) : NULL;
	if (notebook == NULL) {
		return;
	}
	g_signal_emit_by_name (notebook, "popup-menu", &handled);
	menus = gtk_menu_get_for_attach_widget (notebook);
	if (!handled || menus == NULL) {
		return;
	}
	items = gtk_container_get_children (GTK_CONTAINER (g_list_last (menus)->data));
	item = items != NULL ? g_object_ref (g_list_last (items)->data) : NULL;
	g_list_free (items);
	if (item == NULL) {
		return;
	}
	gtk_menu_shell_deactivate (GTK_MENU_SHELL (g_list_last (menus)->data));
	gtk_menu_item_activate (GTK_MENU_ITEM (item));
	g_object_unref (item);
}

static void
settle (void)
{
	int i;

	for (i = 0; i < 10; i++) {
		while (gtk_events_pending ()) {
			gtk_main_iteration ();
		}
		g_usleep (10000);
	}
}

static int
count_toplevels (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	int n = g_list_length (toplevels);

	g_list_free (toplevels);
	return n;
}

/* Closes whatever menu is open, as Escape would. FALSE if none was. */
static gboolean
close_open_menu (void)
{
	GtkWidget *menu = test_probe_shown_menu ();

	if (menu != NULL) {
		gtk_menu_shell_cancel (GTK_MENU_SHELL (menu));
	}

	return menu != NULL;
}

/* TRUE if the widget took the click. */
static gboolean
press_button_3 (GtkWidget *widget)
{
	GdkEvent *event = gdk_event_new (GDK_BUTTON_PRESS);
	GdkDisplay *display = gdk_display_get_default ();
	gboolean handled = FALSE;

	event->button.window = g_object_ref (gtk_widget_get_window (widget));
	event->button.button = 3;
	event->button.time = gtk_get_current_event_time ();
	gdk_event_set_device (event, gdk_seat_get_pointer (gdk_display_get_default_seat (display)));
	g_signal_emit_by_name (widget, "button-press-event", event, &handled);
	gdk_event_free (event);

	return handled;
}

static gboolean
open_tab_menu (GtkWidget *window)
{
	GtkWidget *notebook = test_probe_find (window, "NemoNotebook", TRUE);
	gboolean handled = FALSE;

	if (notebook != NULL) {
		g_signal_emit_by_name (notebook, "popup-menu", &handled);
	}
	return handled;
}

static gboolean
right_click_action (GtkWidget *window, const char *action_name)
{
	GtkWidget *button = test_probe_button (window, action_name);

	return button != NULL && press_button_3 (button);
}

/* The history menu a right-click on Back opens. */
static gboolean
open_back_menu (GtkWidget *window)
{
	return right_click_action (window, "Back");
}

/* Up has no menu, and the right-click is taken all the same. */
static gboolean
open_up_menu (GtkWidget *window)
{
	return right_click_action (window, "Up");
}

/* The menu of columns a right-click on the list view's header opens. */
static gboolean
open_column_menu (GtkWidget *window)
{
	GtkWidget *view = test_probe_find (window, "NemoListView", TRUE);
	GtkWidget *tree = view != NULL ? test_probe_find (view, "GtkTreeView", TRUE) : NULL;
	GtkTreeViewColumn *column;

	/* The Name column, which is the expander column. Under Nemo Anywhere the
	   first column is the checkmarks. */
	column = tree != NULL ? gtk_tree_view_get_expander_column (GTK_TREE_VIEW (tree)) : NULL;
	if (column == NULL) {
		return FALSE;
	}
	return press_button_3 (gtk_tree_view_column_get_button (column));
}

/* How many of the opens were taken and showed a menu, and how many windows
   were left over after all of them. A menu is a window of its own. */
static void
open_and_close (GString *report, const char *name, gboolean (*open) (GtkWidget *), int times)
{
	GtkWidget *window;
	int before, taken = 0, shown = 0, i;

	window = shown_window ();
	if (window == NULL) {
		return;
	}
	/* The first one can build things that are kept, such as a theme's. */
	open (window);
	settle ();
	close_open_menu ();
	settle ();

	before = count_toplevels ();
	for (i = 0; i < times; i++) {
		if (open (window)) {
			taken++;
		}
		settle ();
		if (close_open_menu ()) {
			shown++;
		}
		settle ();
	}
	g_string_append_printf (report, "%s-taken=%d\n%s-shown=%d\n%s-left=%d\n", name, taken,
				name, shown, name, count_toplevels () - before);
}

static void
check_menus (int times)
{
	GString *report = g_string_new (NULL);
	char *path = g_strconcat (out_path, ".menus", NULL);

	open_and_close (report, "tab", open_tab_menu, times);
	open_and_close (report, "back", open_back_menu, times);
	open_and_close (report, "up", open_up_menu, times);
	open_and_close (report, "columns", open_column_menu, times);
	if (!g_file_set_contents (path, report->str, -1, NULL)) {
		g_printerr ("probe: could not write %s\n", path);
	}
	g_free (path);
	g_string_free (report, TRUE);
}

/* The title is up a moment before the tab bar, and on a slow box a command
   can come in between. It waits for the tab bar rather than being lost. */
static void
run_pending (void)
{
	GtkWidget *window;
	char *text = pending;
	int x, y, times;

	if (text == NULL) {
		return;
	}
	window = shown_window ();
	if (window == NULL || test_probe_find (window, "NemoNotebook", TRUE) == NULL) {
		return;
	}
	pending = NULL;

	if (strcmp (text, "tear") == 0) {
		GdkWindow *root = gdk_get_default_root_window ();

		/* Over nothing at all, no window of any copy. */
		drop_at (gdk_window_get_width (root) - 2, gdk_window_get_height (root) - 2);
	} else if (sscanf (text, "drop %d %d", &x, &y) == 2) {
		drop_at (x, y);
	} else if (sscanf (text, "menus %d", &times) == 1) {
		check_menus (times);
	} else if (g_str_has_prefix (text, "close")) {
		close_from_menu ();
	}
	g_free (text);
}

static gboolean
run_command (G_GNUC_UNUSED gpointer data)
{
	char *path = g_strconcat (out_path, ".do", NULL);
	char *text = NULL;

	if (g_file_get_contents (path, &text, NULL, NULL)) {
		g_free (pending);
		pending = text;
		run_pending ();
	}
	g_free (path);

	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *dir = g_getenv ("NEMO_TABMOVE_OUT");

	if (dir == NULL) {
		return;
	}
	out_path = g_strdup_printf ("%s/%d", dir, (int) getpid ());
	g_timeout_add (100, tick, NULL);
	g_unix_signal_add (SIGUSR1, tear_off, NULL);
	g_unix_signal_add (SIGUSR2, run_command, NULL);
}
