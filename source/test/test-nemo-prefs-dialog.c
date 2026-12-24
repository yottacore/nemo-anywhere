/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-prefs-dialog.c - the Settings window as it opens.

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

/* Opens the real dialog. No scrollbar in it hides until hovered, so a page cut
 * short by a small screen doesn't look complete. Close is in a bar outside
 * the scrolling and is the default, and Escape closes. The window is never
 * more than 9 tenths of the work area, and its floor grows with the text
 * scale, which is how Windows passes a fractional display scale. No tab, in
 * the list on the left, ever keeps the keyboard, and Ctrl+Page Up and Down,
 * Ctrl+Tab and Ctrl+Shift+Tab step through the list, sub-tabs included.
 * Sub-tabs are indented rows, and the parent and its showing sub-tab are both
 * lit. List columns has a sub-tab for each list. No page needs a scrollbar at
 * the size the window opens. The search field sits over the pages, and goes
 * to the setting picked. The Keyboard tab lists the shortcuts, and changes,
 * turns off, and resets each one. Every control with a settings key has a
 * revert arrow right after it, live only while the value differs, and a
 * tooltip with the default in it then. A grayed row's tooltip starts with
 * why, and shows on screen too, which --tip-on-screen checks alone since it
 * moves the real pointer. Its arrow stays live. A click that focuses a text or number field
 * selects all of it, the wheel over a number field or a dropdown scrolls the
 * page, and Enter in a field closes the window. Opened again within a minute,
 * it shows the tab and scroll it closed on. The pages that build their own
 * widgets are left empty here. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-bulk-rename.h>
#include <libnemo-private/nemo-column-chooser.h>
#include <libnemo-private/nemo-column-utilities.h>
#include <libnemo-private/nemo-desktop-utils.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-shortcuts.h>
#include <libnemo-private/nemo-tab-list.h>
#include <libnemo-private/nemo-thumbnails.h>

#include "nemo-file-management-properties.h"
#include "nemo-settings-aliases.h"
#include "nemo-settings-revert.h"
#include "nemo-settings-search.h"
#include "nemo-plugin-manager.h"
#include "nemo-prefs-current-folder.h"
#include "nemo-prefs-file-cache.h"
#include "nemo-prefs-keyboard.h"
#include "nemo-template-config-widget.h"

#include "test-scratch.h"
#include "test-check.h"

/* The same floor the dialog is written with, for a 96dpi screen. */
#define MIN_WIDTH 1000
#define MIN_HEIGHT 700

/* Returns: (transfer floating) */
NemoPluginManager *
nemo_plugin_manager_new (void)
{
	return (NemoPluginManager *) gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
}

/* Returns: (transfer floating) */
GtkWidget *
nemo_template_config_widget_new (void)
{
	return gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
}

void
nemo_prefs_file_cache_setup (G_GNUC_UNUSED GtkBuilder *builder)
{
}

void
nemo_prefs_current_folder_setup (G_GNUC_UNUSED GtkBuilder *builder, G_GNUC_UNUSED GtkWidget *dialog, G_GNUC_UNUSED GtkWindow *parent)
{
}

static void
settle (void)
{
	int i;

	for (i = 0; i < 20; i++) {
		while (gtk_events_pending ()) {
			gtk_main_iteration ();
		}
		g_usleep (10000);
	}
}

static GtkWidget *
find_named (GtkWidget *widget, const char *name)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (g_strcmp0 (gtk_buildable_get_name (GTK_BUILDABLE (widget)), name) == 0) {
		return widget;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return NULL;
	}

	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = find_named (l->data, name);
	}
	g_list_free (children);

	return found;
}

static void
count_overlay (GtkWidget *widget, gpointer data)
{
	int *counts = data;

	if (GTK_IS_SCROLLED_WINDOW (widget)) {
		counts[0]++;
		if (gtk_scrolled_window_get_overlay_scrolling (GTK_SCROLLED_WINDOW (widget))) {
			counts[1]++;
		}
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), count_overlay, data);
	}
}

static GtkWidget *
open_dialog (void)
{
	GList *windows, *l;
	GtkWidget *dialog = NULL;

	nemo_file_management_properties_dialog_show (NULL, NULL);
	settle ();

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		if (g_strcmp0 (gtk_buildable_get_name (GTK_BUILDABLE (l->data)), "file_management_dialog") == 0) {
			dialog = l->data;
		}
	}
	g_list_free (windows);

	return dialog;
}

static void
test_widgets (GtkWidget *dialog)
{
	GtkWidget *close_button, *close_bar;
	int counts[2] = { 0, 0 };

	count_overlay (dialog, counts);
	g_print ("%d scrolled windows, %d with overlay scrolling\n", counts[0], counts[1]);
	check (counts[0] > 0);
	check (counts[1] == 0);

	close_button = find_named (dialog, "close_button");
	close_bar = find_named (dialog, "close_bar");
	check (close_button != NULL && close_bar != NULL);
	check (close_button != NULL && gtk_widget_has_default (close_button));
	check (close_bar != NULL && gtk_widget_get_ancestor (close_bar, GTK_TYPE_SCROLLED_WINDOW) == NULL);
	check (close_bar != NULL && gtk_widget_is_ancestor (close_button, close_bar));
}

/* With the keyboard in another window, GTK reports focus moves that didn't
 * happen, so the Tab walk below asks for it first and waits. */
static gboolean
take_keyboard (GtkWidget *window)
{
	/* A session that never gives it, such as another user's locked console, would otherwise cost 5 s a try. */
	static gboolean ever_had, never_will;
	int i;

	gtk_window_present (GTK_WINDOW (window));
	for (i = 0; i < 500 && !never_will && !gtk_window_has_toplevel_focus (GTK_WINDOW (window)); i++) {
		if (i % 10 == 0 && gtk_widget_get_mapped (window)) {
			gdk_window_focus (gtk_widget_get_window (window), GDK_CURRENT_TIME);
		}
		g_usleep (10000);
		while (gtk_events_pending ()) {
			gtk_main_iteration ();
		}
	}
	if (gtk_window_has_toplevel_focus (GTK_WINDOW (window))) {
		ever_had = TRUE;
	} else if (!ever_had) {
		never_will = TRUE;
	}

	return gtk_window_has_toplevel_focus (GTK_WINDOW (window));
}

static void
collect_rows (GtkWidget *widget, gpointer data)
{
	GPtrArray *rows = data;

	if (GTK_IS_LIST_BOX_ROW (widget) || GTK_IS_LIST_BOX (widget)) {
		g_ptr_array_add (rows, widget);
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), collect_rows, data);
	}
}

static gboolean
is_a_tab (GtkWidget *focus, GtkWidget *sidebar)
{
	return focus != NULL &&
	       (GTK_IS_NOTEBOOK (focus) || focus == sidebar || gtk_widget_is_ancestor (focus, sidebar));
}

/* Returns whether the key has a keycode, which GTK's own key bindings need. */
static gboolean
send_key (GtkWidget *dialog, guint keyval, GdkModifierType state)
{
	GdkEvent *event;
	GdkKeymapKey *keys = NULL;
	gint n_keys = 0;
	gboolean coded = FALSE;

	event = gdk_event_new (GDK_KEY_PRESS);
	event->key.window = g_object_ref (gtk_widget_get_window (dialog));
	event->key.keyval = keyval;
	event->key.state = state;
	/* Key bindings are looked up by keycode, not keyval. */
	if (gdk_keymap_get_entries_for_keyval (gdk_keymap_get_for_display (gdk_display_get_default ()),
					       keyval, &keys, &n_keys) && n_keys > 0) {
		event->key.hardware_keycode = (guint16) keys[0].keycode;
		event->key.group = (guint8) keys[0].group;
		coded = TRUE;
	}
	g_free (keys);
	event->key.time = GDK_CURRENT_TIME;
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (gdk_display_get_default ())));
	gtk_main_do_event (event);
	gdk_event_free (event);
	settle ();

	return coded;
}

/* Views draws a line under its 2 per-folder boxes, above the Default and
   Current sub-tabs (2026101816495205). */
static void
test_per_folder_line (GtkWidget *dialog)
{
	GtkWidget *remember = find_named (dialog, "remember_folder_settings_checkbutton");
	GtkWidget *line = find_named (dialog, "per_folder_separator");
	GtkWidget *stack = find_named (dialog, "views_stack");

	check (remember != NULL && line != NULL && stack != NULL);
	if (remember == NULL || line == NULL || stack == NULL) {
		return;
	}
	check (GTK_IS_SEPARATOR (line));
	check (gtk_widget_get_visible (line));
	remember = nemo_settings_revert_placed (remember);
	check (gtk_widget_get_parent (line) == gtk_widget_get_parent (remember));
	check (gtk_widget_get_parent (line) == gtk_widget_get_parent (stack));
	if (GTK_IS_BOX (gtk_widget_get_parent (line))) {
		GtkBox *box = GTK_BOX (gtk_widget_get_parent (line));
		int at_remember, at_line, at_stack;

		gtk_container_child_get (GTK_CONTAINER (box), remember, "position", &at_remember, NULL);
		gtk_container_child_get (GTK_CONTAINER (box), line, "position", &at_line, NULL);
		gtk_container_child_get (GTK_CONTAINER (box), stack, "position", &at_stack, NULL);
		check (at_remember < at_line && at_line < at_stack);
	}
}

static void
test_tabs_take_no_focus (GtkWidget *dialog)
{
	GtkWidget *sidebar = find_named (dialog, "page_sidebar");
	/* Views had Default and Current as tabs on top until 2026101009150769
	   moved them into the list as sub-tabs.
	GtkWidget *notebook = find_named (dialog, "views_notebook"); */
	GtkWidget *remember = find_named (dialog, "remember_folder_settings_checkbutton");
	GtkWidget *stack = find_named (dialog, "page_stack");
	GPtrArray *rows = g_ptr_array_new ();
	GHashTable *seen = g_hash_table_new (NULL, NULL);
	guint i;

	check (sidebar != NULL && remember != NULL && stack != NULL);
	if (sidebar == NULL || remember == NULL || stack == NULL) {
		g_ptr_array_free (rows, TRUE);
		g_hash_table_destroy (seen);
		return;
	}

	collect_rows (sidebar, rows);
	check (rows->len > 1);
	for (i = 0; i < rows->len; i++) {
		check (!gtk_widget_get_can_focus (rows->pdata[i]));
	}

	/* Tab right round the dialog, twice, never stopping on a tab. */
	if (take_keyboard (dialog)) {
		gtk_window_set_focus (GTK_WINDOW (dialog), NULL);
		for (i = 0; i < 400; i++) {
			GtkWidget *focus;

			if (!gtk_widget_child_focus (dialog, GTK_DIR_TAB_FORWARD)) {
				continue;
			}
			focus = gtk_window_get_focus (GTK_WINDOW (dialog));
			if (is_a_tab (focus, sidebar)) {
				g_print ("FAIL: Tab stopped on a tab: %s\n", G_OBJECT_TYPE_NAME (focus));
				failures++;
				break;
			}
			g_hash_table_add (seen, focus);
		}
		g_print ("Tab visited %u widgets\n", g_hash_table_size (seen));
		check (g_hash_table_size (seen) > 3);
	} else {
		g_print ("SKIP: the Tab walk, since the dialog never got the keyboard\n");
	}

	/* Views' tabs on top went with 2026101009150769, and with them this
	   check and the one below that the keys inside them stayed theirs.
	gtk_widget_grab_focus (notebook);
	check (!is_a_tab (gtk_window_get_focus (GTK_WINDOW (dialog)), sidebar)); */

	/* The list steps with Ctrl+Page Up and Down, and wraps round. Views
	   has sub-tabs now, so the first step stays on it. */
	gtk_widget_grab_focus (remember);
	check (g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (stack)), "views") == 0);
	send_key (dialog, GDK_KEY_Page_Down, GDK_CONTROL_MASK);
	/* check (g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (stack)), "behavior") == 0); */
	send_key (dialog, GDK_KEY_Page_Down, GDK_CONTROL_MASK);
	check (g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (stack)), "behavior") == 0);
	send_key (dialog, GDK_KEY_Page_Up, GDK_CONTROL_MASK);
	send_key (dialog, GDK_KEY_Page_Up, GDK_CONTROL_MASK);
	check (g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (stack)), "views") == 0);
	send_key (dialog, GDK_KEY_Page_Up, GDK_CONTROL_MASK);
	check (g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (stack)), "keyboard") == 0);
	send_key (dialog, GDK_KEY_Page_Down, GDK_CONTROL_MASK);
	check (g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (stack)), "views") == 0);

	/* The Views tabs check went here.
	gtk_notebook_set_current_page (GTK_NOTEBOOK (notebook), 0);
	gtk_widget_child_focus (gtk_notebook_get_nth_page (GTK_NOTEBOOK (notebook), 0), GTK_DIR_TAB_FORWARD);
	if (send_key (dialog, GDK_KEY_Page_Down, GDK_CONTROL_MASK)) {
		check (gtk_notebook_get_current_page (GTK_NOTEBOOK (notebook)) == 1);
	} else {
		g_print ("SKIP: Ctrl+Page Down in the Views tabs, since the key has no keycode\n");
	}
	check (g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (stack)), "views") == 0);
	gtk_notebook_set_current_page (GTK_NOTEBOOK (notebook), 0); */

	g_ptr_array_free (rows, TRUE);
	g_hash_table_destroy (seen);
}

/* The page showing, as stack names from the top down, such as
   "behavior/behavior-files". */
static char *
showing (GtkWidget *stack)
{
	GString *path = g_string_new (NULL);

	while (GTK_IS_STACK (stack)) {
		const char *name = gtk_stack_get_visible_child_name (GTK_STACK (stack));
		GtkWidget *page = gtk_stack_get_visible_child (GTK_STACK (stack));

		if (path->len > 0) {
			g_string_append_c (path, '/');
		}
		g_string_append (path, name != NULL ? name : "?");
		/* Views' sub-tabs sit under the switches shared by both. */
		stack = GTK_IS_STACK (page) ? page : find_named (page, "views_stack");
	}

	return g_string_free (path, FALSE);
}

static void
check_showing (GtkWidget *stack, const char *expected)
{
	char *path = showing (stack);

	if (g_strcmp0 (path, expected) != 0) {
		g_print ("FAIL: showing %s, expected %s\n", path, expected);
		failures++;
	}
	g_free (path);
}

/* The rows with the selected look, by their text, such as "Views|Default". */
static char *
lit_rows (GtkWidget *sidebar)
{
	GPtrArray *rows = g_ptr_array_new ();
	GString *lit = g_string_new (NULL);
	guint i;

	collect_rows (sidebar, rows);
	for (i = 0; i < rows->len; i++) {
		GtkWidget *row = rows->pdata[i];

		if (!GTK_IS_LIST_BOX_ROW (row) ||
		    !(gtk_widget_get_state_flags (row) & GTK_STATE_FLAG_SELECTED)) {
			continue;
		}
		if (lit->len > 0) {
			g_string_append_c (lit, '|');
		}
		g_string_append (lit, gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (GTK_BIN (row)))));
	}
	g_ptr_array_free (rows, TRUE);

	return g_string_free (lit, FALSE);
}

static void
check_lit (GtkWidget *sidebar, const char *expected)
{
	char *lit = lit_rows (sidebar);

	if (g_strcmp0 (lit, expected) != 0) {
		g_print ("FAIL: lit rows %s, expected %s\n", lit, expected);
		failures++;
	}
	g_free (lit);
}

static GtkWidget *
row_titled (GtkWidget *sidebar, const char *title)
{
	GPtrArray *rows = g_ptr_array_new ();
	GtkWidget *found = NULL;
	guint i;

	collect_rows (sidebar, rows);
	for (i = 0; i < rows->len && found == NULL; i++) {
		if (GTK_IS_LIST_BOX_ROW (rows->pdata[i]) &&
		    g_strcmp0 (gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (rows->pdata[i]))), title) == 0) {
			found = rows->pdata[i];
		}
	}
	g_ptr_array_free (rows, TRUE);

	return found;
}

static void
click_row (GtkWidget *sidebar, const char *title)
{
	GtkWidget *row = row_titled (sidebar, title);

	check (row != NULL);
	if (row != NULL) {
		g_signal_emit_by_name (gtk_widget_get_parent (row), "row-activated", row);
		settle ();
	}
}

/* 2026101009150767: Behavior is split into sub-tabs, and at the size it
   opens no page needs a scrollbar. 2026101009150769: sub-tabs are rows in
   the list, indented, and a parent and its showing sub-tab are both lit.
   2026101009150770: the keys go through sub-tabs before the next page. */
static void
test_sub_tabs (GtkWidget *dialog)
{
	GtkWidget *sidebar = find_named (dialog, "page_sidebar");
	GtkWidget *stack = find_named (dialog, "page_stack");
	GtkWidget *behavior = find_named (dialog, "behavior_stack");
	GtkWidget *row, *sub, *focus;
	GList *pages;
	guint count;
	int width = 0, height = 0;
	GdkRectangle work;

	check (sidebar != NULL && stack != NULL && behavior != NULL);
	if (sidebar == NULL || stack == NULL || behavior == NULL) {
		return;
	}

	pages = gtk_container_get_children (GTK_CONTAINER (behavior));
	count = g_list_length (pages);
	g_list_free (pages);
	g_print ("Behavior has %u sub-tabs\n", count);
	check (count >= 2 && count <= 4);

	/* Indented under the parent. */
	row = row_titled (sidebar, "Behavior");
	sub = row_titled (sidebar, "General");
	check (row != NULL && sub != NULL);
	if (row != NULL && sub != NULL) {
		check (gtk_widget_get_margin_start (gtk_bin_get_child (GTK_BIN (sub))) >
		       gtk_widget_get_margin_start (gtk_bin_get_child (GTK_BIN (row))));
	}

	check_showing (stack, "views/views-default");
	check_lit (sidebar, "Views|Default");

	click_row (sidebar, "Files and Trash");
	check_showing (stack, "behavior/behavior-files");
	check_lit (sidebar, "Behavior|Files and Trash");

	/* A parent opens on the sub-tab it last showed. */
	click_row (sidebar, "Display");
	check_lit (sidebar, "Display");
	click_row (sidebar, "Behavior");
	check_showing (stack, "behavior/behavior-files");
	check_lit (sidebar, "Behavior|Files and Trash");

	click_row (sidebar, "Current");
	check_showing (stack, "views/views-current");
	check_lit (sidebar, "Views|Current");

	/* Ctrl+Tab steps the tabs rather than the focus. Close sits outside the
	   pages, so a page switch leaves it the focus. */
	click_row (sidebar, "Default");
	focus = find_named (dialog, "close_button");
	gtk_widget_grab_focus (focus);
	check (gtk_window_get_focus (GTK_WINDOW (dialog)) == focus);
	send_key (dialog, GDK_KEY_Tab, GDK_CONTROL_MASK);
	check_showing (stack, "views/views-current");
	check (gtk_window_get_focus (GTK_WINDOW (dialog)) == focus);
	send_key (dialog, GDK_KEY_ISO_Left_Tab, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	check_showing (stack, "views/views-default");

	/* Past the last sub-tab is the next page, and back from the first
	   sub-tab is the last sub-tab of the page before. */
	click_row (sidebar, "Media and programs");
	send_key (dialog, GDK_KEY_Page_Down, GDK_CONTROL_MASK);
	check_showing (stack, "display");
	send_key (dialog, GDK_KEY_Page_Up, GDK_CONTROL_MASK);
	check_showing (stack, "behavior/behavior-programs");
	click_row (sidebar, "General");
	send_key (dialog, GDK_KEY_Tab, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	check_showing (stack, "views/views-current");
	check_lit (sidebar, "Views|Current");

	/* A hidden page has no row and the keys pass it by. */
	click_row (sidebar, "Toolbar");
	gtk_widget_hide (find_named (dialog, "scrolledwindow5"));
	settle ();
	check (row_titled (sidebar, "Preview") != NULL &&
	       !gtk_widget_get_visible (row_titled (sidebar, "Preview")));
	send_key (dialog, GDK_KEY_Page_Up, GDK_CONTROL_MASK);
	check_showing (stack, "list-columns/list-columns-search");
	gtk_widget_show (find_named (dialog, "scrolledwindow5"));
	settle ();
	check (gtk_widget_get_visible (row_titled (sidebar, "Preview")));

	/* Every page fits at the opening size, unless the screen kept the
	   window back. */
	gtk_window_get_size (GTK_WINDOW (dialog), &width, &height);
	nemo_desktop_utils_get_monitor_work_rect (nemo_desktop_utils_get_primary_monitor (), &work);
	if (height < work.height * 9 / 10) {
		const char *const leaves[] = {
			"views_default_page", "views_current_page", "scrolledwindow1",
			"behavior_files_scrolledwindow", "behavior_programs_scrolledwindow",
			"scrolledwindow3", "windows_scrolledwindow", "scrolledwindow4", "list_columns_search_scrolledwindow",
			"scrolledwindow5", "scrolledwindow6",
			"scrolledwindow8", "templates_scrolledwindow", "scrolledwindow7",
			"keyboard_scrolledwindow", NULL
		};
		int i;

		for (i = 0; leaves[i] != NULL; i++) {
			GtkWidget *page = find_named (dialog, leaves[i]);
			GtkWidget *scrolled;
			GtkAdjustment *adj;

			check (page != NULL);
			/* Windows is a page on Windows only. */
			if (page == NULL || !gtk_widget_get_visible (page)) {
				continue;
			}
			nemo_tab_list_show_page (NEMO_TAB_LIST (sidebar), page);
			settle ();
			scrolled = GTK_IS_SCROLLED_WINDOW (page) ? page : gtk_widget_get_ancestor (page, GTK_TYPE_SCROLLED_WINDOW);
			adj = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled));
			if (gtk_adjustment_get_upper (adj) > gtk_adjustment_get_page_size (adj) + 1) {
				g_print ("FAIL: %s needs %.0f of %.0f at %dx%d\n", leaves[i],
					 gtk_adjustment_get_upper (adj), gtk_adjustment_get_page_size (adj),
					 width, height);
				failures++;
			}
		}
	} else {
		g_print ("SKIP: the fit check, since the window is at the screen's cap\n");
	}

	click_row (sidebar, "Default");
}

static GtkWidget *
find_chooser (GtkWidget *widget)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (NEMO_IS_COLUMN_CHOOSER (widget)) {
		return widget;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return NULL;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = find_chooser (l->data);
	}
	g_list_free (children);
	return found;
}

static gboolean
strv_has (char **strv, const char *name)
{
	return strv != NULL && g_strv_contains ((const char * const *) strv, name);
}

/* 2026110520234231: List columns has a sub-tab for each list, each with its
   own columns. Only find results have a Hits column. */
static void
test_list_columns_tabs (GtkWidget *dialog)
{
	const char *const titles[] = { "Regular list view", "Search list view" };
	const char *const paths[] = { "list-columns/list-columns-regular",
				      "list-columns/list-columns-search" };
	GtkWidget *sidebar = find_named (dialog, "page_sidebar");
	GtkWidget *stack = find_named (dialog, "page_stack");
	GtkWidget *sub = find_named (dialog, "list_columns_stack");
	GList *pages;
	int i;

	check (sidebar != NULL && stack != NULL && sub != NULL && GTK_IS_STACK (sub));
	if (sidebar == NULL || stack == NULL || sub == NULL || !GTK_IS_STACK (sub)) {
		return;
	}
	check (gtk_widget_get_parent (sub) == stack);

	pages = gtk_container_get_children (GTK_CONTAINER (sub));
	check (g_list_length (pages) == 2);
	for (i = 0; i < 2 && g_list_nth (pages, i) != NULL; i++) {
		GtkWidget *page = g_list_nth_data (pages, i);
		GtkWidget *chooser = find_chooser (page);
		char *title = NULL;
		char **visible = NULL, **order = NULL;

		gtk_container_child_get (GTK_CONTAINER (sub), page, "title", &title, NULL);
		g_print ("List columns sub-tab %d is \"%s\"\n", i, title);
		check (g_strcmp0 (title, titles[i]) == 0);
		g_free (title);

		check (chooser != NULL);
		if (chooser != NULL) {
			nemo_column_chooser_get_settings (NEMO_COLUMN_CHOOSER (chooser), &visible, &order);
			check (strv_has (order, "name"));
			check (strv_has (order, "search_result_count") == (i == 1));
			if (i == 1) {
				char **want = nemo_search_columns_get_visible ();

				check (g_strv_equal ((const char * const *) visible, (const char * const *) want));
				g_strfreev (want);
			}
			g_strfreev (visible);
			g_strfreev (order);
		}

		check (row_titled (sidebar, titles[i]) != NULL);
		click_row (sidebar, titles[i]);
		check_showing (stack, paths[i]);
		check_lit (sidebar, i == 0 ? "List columns|Regular list view" : "List columns|Search list view");
	}
	g_list_free (pages);

	click_row (sidebar, "Default");
}

/* The field shows the renamer found here, showing it writes nothing, and the
   label and the field both list the known ones. */
static void
test_bulk_rename (GtkWidget *dialog)
{
	GtkWidget *entry = find_named (dialog, "bulk_rename_entry");
	GtkWidget *label = find_named (dialog, "command_label_0");
	char *found = nemo_bulk_rename_find_default ();
	char *known = nemo_bulk_rename_known_commands ();
	char *tip;

	check (entry != NULL && label != NULL);
	if (entry == NULL || label == NULL) {
		goto out;
	}
	check (g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (entry)), found) == 0);
	check (!nemo_config_is_set (nemo_preferences, NEMO_PREFERENCES_BULK_RENAME_TOOL));

	tip = gtk_widget_get_tooltip_text (entry);
	check (tip != NULL && g_str_has_prefix (tip, "Renamer programs need only accept a quoted list of files or folders."));
	check (tip != NULL && g_str_has_suffix (tip, known));
	g_free (tip);
	tip = gtk_widget_get_tooltip_text (label);
	check (tip != NULL && g_str_has_suffix (tip, known));
	g_free (tip);

out:
	g_free (known);
	g_free (found);
}

/* The selection model dropdown is on Advanced and lists only the models that
   are built, Nemo Classic and Nemo Anywhere v1 so far, in the design doc's
   order. */
static void
test_selection_model (GtkWidget *dialog)
{
	GtkWidget *combo = find_named (dialog, "selection_model_combobox");
	GtkWidget *page = find_named (dialog, "advanced_scrolledwindow");
	char *text;

	check (combo != NULL && page != NULL);
	if (combo == NULL || page == NULL) {
		return;
	}
	check (gtk_widget_is_ancestor (combo, page));
	/* The design doc's order: Nemo Anywhere, Nemo Classic, Nemo Anywhere v1, with Nemo Anywhere the default. */
	check (gtk_tree_model_iter_n_children (gtk_combo_box_get_model (GTK_COMBO_BOX (combo)), NULL) == 3);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)) == 0);
	text = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (combo));
	check (g_strcmp0 (text, "Nemo Anywhere") == 0);
	g_free (text);
	check (!nemo_config_is_set (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL));
	check (nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE);

	gtk_combo_box_set_active (GTK_COMBO_BOX (combo), 1);
	text = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (combo));
	check (g_strcmp0 (text, "Nemo Classic") == 0);
	g_free (text);
	text = nemo_config_get_string (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL);
	check (g_strcmp0 (text, "nemo-classic") == 0);
	g_free (text);
	check (nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_CLASSIC);

	gtk_combo_box_set_active (GTK_COMBO_BOX (combo), 2);
	text = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (combo));
	check (g_strcmp0 (text, "Nemo Anywhere v1") == 0);
	g_free (text);
	check (nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE_V1);

	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)) == 0);
	check (nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE);

	/* A settings file that names a model keeps it. */
	nemo_config_set_string (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL, "nemo-anywhere-v1");
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)) == 2);
	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL);
	check (nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE);
}

/* The Blake3 checksum section is on Advanced. Caching on full reads is on by
   default, and while it's off the box for saving onto files is grayed, and the
   thumbnail queue doesn't save onto files whatever that box says. The external
   drives box under it is off by default, grayed unless both boxes above are
   on, and its warning icon says why it's off. */
static void
test_checksum_section (GtkWidget *dialog)
{
	NemoConfigGroup *group = nemo_config_get_group (NEMO_FILE_CACHE_GROUP);
	GtkWidget *full_reads = find_named (dialog, "file_cache_checksum_full_reads_checkbutton");
	GtkWidget *save = find_named (dialog, "file_cache_save_checksum_checkbutton");
	GtkWidget *page = find_named (dialog, "advanced_scrolledwindow");
	GtkWidget *external = find_named (dialog, "file_cache_save_checksum_external_checkbutton");
	GtkWidget *row = find_named (dialog, "file_cache_save_checksum_external_box");
	GtkWidget *warning = find_named (dialog, "file_cache_save_checksum_external_warning");
	g_autofree char *tip = NULL;

	check (full_reads != NULL && save != NULL && page != NULL);
	check (external != NULL && row != NULL && warning != NULL);
	if (full_reads == NULL || save == NULL || page == NULL || external == NULL || row == NULL || warning == NULL) {
		return;
	}
	check (gtk_widget_is_ancestor (full_reads, page));
	check (gtk_widget_is_ancestor (save, page));
	check (gtk_widget_is_ancestor (external, row));
	check (gtk_widget_is_ancestor (warning, row));

	check (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (external)));
	check (!gtk_widget_get_sensitive (external));
	tip = gtk_widget_get_tooltip_text (warning);
	check (tip != NULL && g_str_has_prefix (tip, "Not recommended.") &&
	       strstr (tip, "still go in the local file cache") != NULL);
	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (external), TRUE);
	check (nemo_config_get_boolean (group, NEMO_FILE_CACHE_SAVE_CHECKSUM_EXTERNAL));
	nemo_config_reset (group, NEMO_FILE_CACHE_SAVE_CHECKSUM_EXTERNAL);
	check (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (external)));

	check (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (full_reads)));
	check (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (save)));
	check (gtk_widget_get_sensitive (save));
	check (!nemo_thumbnail_saves_checksum ());

	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (save), TRUE);
	check (nemo_config_get_boolean (group, NEMO_FILE_CACHE_SAVE_CHECKSUM));
	check (nemo_thumbnail_saves_checksum ());
	check (gtk_widget_get_sensitive (external));

	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (full_reads), FALSE);
	check (!nemo_config_get_boolean (group, NEMO_FILE_CACHE_CHECKSUM_FULL_READS));
	check (!gtk_widget_get_sensitive (save));
	check (!gtk_widget_get_sensitive (external));
	check (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (save)));
	check (!nemo_thumbnail_saves_checksum ());

	/* From the settings file too, as a hand edit or another window would. */
	nemo_config_reset (group, NEMO_FILE_CACHE_CHECKSUM_FULL_READS);
	check (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (full_reads)));
	check (gtk_widget_get_sensitive (save));
	check (nemo_thumbnail_saves_checksum ());
	check (gtk_widget_get_sensitive (external));

	nemo_config_reset (group, NEMO_FILE_CACHE_SAVE_CHECKSUM);
	check (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (save)));
	check (!nemo_thumbnail_saves_checksum ());
	check (!gtk_widget_get_sensitive (external));
}

/* The default view lists the views in the View menu's order, and each row writes its own view. */
static void
test_default_view (GtkWidget *dialog)
{
	static const struct {
		const char *label;
		const char *value;
	} rows[] = {
		{ "Detailed view", "list-view" },
		{ "Compact view", "compact-view" },
		{ "Icon view", "icon-view" },
		{ "Image thumbnail view", "image-view" },
	};
	GtkWidget *combo = find_named (dialog, "default_view_combobox");
	GtkTreeModel *model;
	GtkTreeIter iter;
	char *text;
	guint i;

	check (combo != NULL);
	if (combo == NULL) {
		return;
	}
	model = gtk_combo_box_get_model (GTK_COMBO_BOX (combo));
	check (gtk_tree_model_iter_n_children (model, NULL) == (int) G_N_ELEMENTS (rows));
	check (!nemo_config_is_set (nemo_preferences, NEMO_PREFERENCES_DEFAULT_FOLDER_VIEWER));
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)) == 0);

	for (i = 0; i < G_N_ELEMENTS (rows); i++) {
		text = NULL;
		if (gtk_tree_model_iter_nth_child (model, &iter, NULL, (int) i)) {
			gtk_tree_model_get (model, &iter, 0, &text, -1);
		}
		check (g_strcmp0 (text, rows[i].label) == 0);
		g_free (text);

		gtk_combo_box_set_active (GTK_COMBO_BOX (combo), (int) i);
		text = nemo_config_get_string (nemo_preferences, NEMO_PREFERENCES_DEFAULT_FOLDER_VIEWER);
		check (g_strcmp0 (text, rows[i].value) == 0);
		g_free (text);
	}

	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_DEFAULT_FOLDER_VIEWER);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)) == 0);
}

/* Where pasted and new items go is on Advanced, under the selection model, with
   its 3 models in the design doc's order and the picked one's tooltip. */
static void
test_paste_target (GtkWidget *dialog)
{
	GtkWidget *combo = find_named (dialog, "paste_target_combobox");
	GtkWidget *above = find_named (dialog, "selection_model_combobox");
	GtkWidget *page = find_named (dialog, "advanced_scrolledwindow");
	GtkAllocation a, b;
	char *text;

	check (combo != NULL && above != NULL && page != NULL);
	if (combo == NULL || above == NULL || page == NULL) {
		return;
	}
	check (gtk_widget_is_ancestor (combo, page));
	check (gtk_widget_get_parent (gtk_widget_get_parent (gtk_widget_get_parent (combo))) ==
	       gtk_widget_get_parent (gtk_widget_get_parent (gtk_widget_get_parent (above))));
	gtk_widget_get_allocation (above, &a);
	gtk_widget_get_allocation (combo, &b);
	check (!gtk_widget_get_mapped (combo) || b.y > a.y);

	check (gtk_tree_model_iter_n_children (gtk_combo_box_get_model (GTK_COMBO_BOX (combo)), NULL) == 3);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)) == 0);
	text = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (combo));
	check (g_strcmp0 (text, "Nemo Anywhere") == 0);
	g_free (text);
	text = gtk_widget_get_tooltip_text (combo);
	check (text != NULL && g_str_has_prefix (text, "If a selected folder is expanded"));
	g_free (text);
	check (!nemo_config_is_set (nemo_preferences, NEMO_PREFERENCES_PASTE_TARGET));
	check (nemo_global_preferences_get_paste_target () == NEMO_PASTE_TARGET_ANYWHERE);

	gtk_combo_box_set_active (GTK_COMBO_BOX (combo), 1);
	text = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (combo));
	check (g_strcmp0 (text, "Nemo Classic") == 0);
	g_free (text);
	text = nemo_config_get_string (nemo_preferences, NEMO_PREFERENCES_PASTE_TARGET);
	check (g_strcmp0 (text, "nemo-classic") == 0);
	g_free (text);
	text = gtk_widget_get_tooltip_text (combo);
	check (text != NULL && g_str_has_prefix (text, "Works like upstream Nemo."));
	g_free (text);
	check (nemo_global_preferences_get_paste_target () == NEMO_PASTE_TARGET_CLASSIC);

	gtk_combo_box_set_active (GTK_COMBO_BOX (combo), 2);
	text = gtk_combo_box_text_get_active_text (GTK_COMBO_BOX_TEXT (combo));
	check (g_strcmp0 (text, "macOS/Dolphin") == 0);
	g_free (text);
	text = gtk_widget_get_tooltip_text (combo);
	check (text != NULL && g_str_has_prefix (text, "New items always go in the viewed folder"));
	g_free (text);
	check (nemo_global_preferences_get_paste_target () == NEMO_PASTE_TARGET_VIEWED_FOLDER);

	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_PASTE_TARGET);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (combo)) == 0);
	check (nemo_global_preferences_get_paste_target () == NEMO_PASTE_TARGET_ANYWHERE);
}

/* Under Nemo Anywhere the whole-name rename box gives way to "Swap behavior
   of F2 and Shift+F2" in the same place, and comes back with the model. The
   swap box writes its own key. */
static void
test_rename_boxes_by_model (GtkWidget *dialog)
{
	GtkWidget *check_button = find_named (dialog, "rename_selects_whole_name_checkbutton");
	GtkWidget *swap = find_named (dialog, "rename_swap_keys_checkbutton");

	check (check_button != NULL && swap != NULL);
	if (check_button == NULL || swap == NULL) {
		return;
	}
	check (g_strcmp0 (gtk_button_get_label (GTK_BUTTON (swap)), "Swap behavior of F2 and Shift+F2") == 0);
	check (gtk_widget_get_parent (nemo_settings_revert_placed (swap)) ==
	       gtk_widget_get_parent (nemo_settings_revert_placed (check_button)));

	/* Nemo Anywhere is the default. */
	check (!gtk_widget_get_visible (check_button));
	check (gtk_widget_get_visible (swap));
	check (gtk_widget_get_sensitive (swap));
	check (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (swap)));
	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (swap), TRUE);
	check (nemo_config_get_boolean (nemo_preferences, NEMO_PREFERENCES_RENAME_SWAP_KEYS));
	check (nemo_rename_key_takes_whole (FALSE));

	nemo_config_set_string (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL, "nemo-anywhere-v1");
	check (gtk_widget_get_visible (check_button));
	check (gtk_widget_get_sensitive (check_button));
	check (!gtk_widget_get_visible (swap));

	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL);
	check (!gtk_widget_get_visible (check_button));
	check (gtk_widget_get_visible (swap));

	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_RENAME_SWAP_KEYS);
	check (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (swap)));
}

/* The rows of the search's match list, as plain text. */
static GPtrArray *
match_rows (GtkWidget *dialog)
{
	GPtrArray *rows = g_ptr_array_new ();
	GPtrArray *texts = g_ptr_array_new_with_free_func (g_free);
	guint i;

	collect_rows (find_named (dialog, "settings_search_results"), rows);
	for (i = 0; i < rows->len; i++) {
		GtkWidget *row = rows->pdata[i];

		if (GTK_IS_LIST_BOX_ROW (row) && gtk_widget_get_visible (row)) {
			g_ptr_array_add (texts, g_strdup (gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (GTK_BIN (row))))));
		}
	}
	g_ptr_array_free (rows, TRUE);

	return texts;
}

/* 2026111912460963: a search field over the pages, outside the scrolling.
   Matches as typed come first, each with its path and the matched letters
   marked. Enter goes to the first, Escape empties the field before it closes
   anything, Ctrl+F goes to the field, and picking a tab leaves the search. */
/* FALSE when the dialog closed under it, so nothing after may touch it. */
static gboolean
test_search (GtkWidget *dialog)
{
	GtkWidget *entry = find_named (dialog, "settings_search_entry");
	GtkWidget *results = find_named (dialog, "settings_search_scroll");
	GtkWidget *stack = find_named (dialog, "page_stack");
	GtkWidget *sidebar = find_named (dialog, "page_sidebar");
	GtkWidget *reverse = find_named (dialog, "reverse_sort_checkbox");
	GtkListBoxRow *first;
	GPtrArray *texts;
	GtkAllocation entry_at, stack_at;

	check (entry != NULL && results != NULL && stack != NULL && reverse != NULL);
	if (entry == NULL || results == NULL || stack == NULL || reverse == NULL) {
		return TRUE;
	}

	check (gtk_widget_get_ancestor (entry, GTK_TYPE_SCROLLED_WINDOW) == NULL);
	gtk_widget_get_allocation (entry, &entry_at);
	gtk_widget_get_allocation (stack, &stack_at);
	check (entry_at.y + entry_at.height <= stack_at.y);
	check (!gtk_widget_get_visible (results));

	gtk_entry_set_text (GTK_ENTRY (entry), "reverse sort");
	settle ();
	check (gtk_widget_get_visible (results));
	check (!gtk_widget_get_visible (stack));
	texts = match_rows (dialog);
	check (texts->len >= 2);
	if (texts->len >= 2) {
		g_print ("first match: %s\n", (char *) texts->pdata[0]);
		check (strcmp (texts->pdata[0], "Views \xe2\x8f\xb5 Default \xe2\x8f\xb5 View \xe2\x8f\xb5 Reverse sort") == 0);
		check (g_str_has_prefix (texts->pdata[1], "Views \xe2\x8f\xb5 Current"));
	}
	g_ptr_array_free (texts, TRUE);

	first = gtk_list_box_get_row_at_index (GTK_LIST_BOX (find_named (dialog, "settings_search_results")), 0);
	check (first != NULL);
	if (first != NULL) {
		const char *markup = gtk_label_get_label (GTK_LABEL (gtk_bin_get_child (GTK_BIN (first))));

		check (strstr (markup, "weight=\"bold\" size=\"larger\"") != NULL);
		check (strstr (markup, ">Reverse sort</span>") != NULL);
	}

	/* Matched as typed, then loosely. */
	gtk_entry_set_text (GTK_ENTRY (entry), "rvrs srt");
	settle ();
	texts = match_rows (dialog);
	check (texts->len >= 1);
	if (texts->len >= 1) {
		check (g_str_has_suffix (texts->pdata[0], "Reverse sort"));
	}
	g_ptr_array_free (texts, TRUE);

	gtk_entry_set_text (GTK_ENTRY (entry), "zqxjzqxj");
	settle ();
	texts = match_rows (dialog);
	check (texts->len == 0);
	g_ptr_array_free (texts, TRUE);

	/* Enter goes to the first match, and leaves the search. */
	click_row (sidebar, "Advanced");
	gtk_entry_set_text (GTK_ENTRY (entry), "reverse sort");
	settle ();
	g_signal_emit_by_name (entry, "activate");
	settle ();
	check (*gtk_entry_get_text (GTK_ENTRY (entry)) == '\0');
	check (gtk_widget_get_visible (stack));
	check (!gtk_widget_get_visible (results));
	check_showing (stack, "views/views-default");
	check (gtk_window_get_focus (GTK_WINDOW (dialog)) == reverse);
	check (gtk_style_context_has_class (gtk_widget_get_style_context (reverse), "nemo-settings-found"));

	/* Enter in the empty field goes nowhere. */
	click_row (sidebar, "Advanced");
	settle ();
	GtkWidget *before = gtk_stack_get_visible_child (GTK_STACK (stack));
	g_signal_emit_by_name (entry, "activate");
	settle ();
	check (gtk_stack_get_visible_child (GTK_STACK (stack)) == before);

	/* A click on a match does the same. */
	gtk_entry_set_text (GTK_ENTRY (entry), "reverse sort");
	settle ();
	{
		GtkWidget *box = find_named (dialog, "settings_search_results");
		GtkListBoxRow *second = gtk_list_box_get_row_at_index (GTK_LIST_BOX (box), 1);

		check (second != NULL);
		if (second != NULL) {
			g_signal_emit_by_name (box, "row-activated", second);
			settle ();
			check (*gtk_entry_get_text (GTK_ENTRY (entry)) == '\0');
			check (!gtk_widget_get_visible (results));
			check_showing (stack, "views/views-current");
		}
	}

	/* Picking a tab leaves the search too. */
	gtk_entry_set_text (GTK_ENTRY (entry), "trash");
	settle ();
	click_row (sidebar, "Behavior");
	check (*gtk_entry_get_text (GTK_ENTRY (entry)) == '\0');
	check (gtk_widget_get_visible (stack));
	check (!gtk_widget_get_visible (results));

	send_key (dialog, GDK_KEY_f, GDK_CONTROL_MASK);
	check (gtk_window_get_focus (GTK_WINDOW (dialog)) == entry);

	/* The first Escape only empties the field. */
	g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
	gtk_entry_set_text (GTK_ENTRY (entry), "trash");
	settle ();
	check (send_key (dialog, GDK_KEY_Escape, 0));
	check (dialog != NULL);
	if (dialog != NULL) {
		check (*gtk_entry_get_text (GTK_ENTRY (entry)) == '\0');
		check (gtk_widget_get_visible (stack));
		g_object_remove_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
	}

	return dialog != NULL;
}

static GtkWidget *
find_bound (GtkWidget *widget, const char *key)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (g_strcmp0 (g_object_get_data (G_OBJECT (widget), NEMO_CONFIG_BOUND_KEY), key) == 0) {
		return widget;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return NULL;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = find_bound (l->data, key);
	}
	g_list_free (children);

	return found;
}

/* On a page this platform shows. */
static gboolean
shown_under (GtkWidget *widget, GtkWidget *top)
{
	for (; widget != NULL && widget != top; widget = gtk_widget_get_parent (widget)) {
		if (!gtk_widget_get_visible (widget)) {
			return FALSE;
		}
	}
	return widget == top;
}

/* 2026111912460983: every setting with aliases in the schema has a control
   the search finds, and gets them once. An alias typed lists its setting with
   the alias after the label. */
static void
test_search_aliases (GtkWidget *dialog)
{
	GtkWidget *entry = find_named (dialog, "settings_search_entry");
	GtkWidget *stack = find_named (dialog, "page_stack");
	const char *keyboard_words[] = { "keyboard", "shortcut", "hotkey", "key binding", "Keyboard shortcuts" };
	GPtrArray *entries, *texts;
	guint i, j;

	check (entry != NULL && stack != NULL);
	if (entry == NULL || stack == NULL) {
		return;
	}

	entries = nemo_settings_search_collect (stack);
	for (i = 0; settings_aliases[i].key != NULL; i++) {
		const char *key = settings_aliases[i].key;
		GtkWidget *control;
		guint given = 0;

		/* Its page is stubbed out above. */
		if (g_str_has_prefix (key, "file-cache.")) {
			continue;
		}
		control = find_bound (dialog, key);
		if (control == NULL) {
			g_printerr ("%s has aliases and no control\n", key);
			check (control != NULL);
			continue;
		}
		if (!shown_under (control, stack)) {
			continue;
		}
		for (j = 0; j < entries->len; j++) {
			NemoSettingsEntry *e = entries->pdata[j];

			if (e->aliases != NULL &&
			    g_strcmp0 (g_object_get_data (G_OBJECT (e->target), NEMO_CONFIG_BOUND_KEY), key) == 0) {
				given++;
				check (g_strv_equal ((const char *const *) e->aliases, settings_aliases[i].aliases));
			}
		}
		if (given != 1) {
			g_printerr ("%s's aliases are on %u entries\n", key, given);
		}
		check (given == 1);
	}
	g_ptr_array_free (entries, TRUE);

	gtk_entry_set_text (GTK_ENTRY (entry), "zebra stripes");
	settle ();
	texts = match_rows (dialog);
	check (texts->len >= 1);
	if (texts->len >= 1) {
		g_print ("alias match: %s\n", (char *) texts->pdata[0]);
		check (g_str_has_suffix (texts->pdata[0], " (zebra stripes)"));
	}
	g_ptr_array_free (texts, TRUE);

	/* 2026112312455764: the Keyboard tab has no settings key, so its words
	   come from the tab. */
	for (i = 0; i < G_N_ELEMENTS (keyboard_words); i++) {
		gboolean found = FALSE;

		gtk_entry_set_text (GTK_ENTRY (entry), keyboard_words[i]);
		settle ();
		texts = match_rows (dialog);
		for (j = 0; j < texts->len; j++) {
			const char *text = texts->pdata[j];

			found = found || strcmp (text, "Keyboard") == 0 || g_str_has_prefix (text, "Keyboard (");
		}
		if (!found) {
			g_printerr ("\"%s\" doesn't find the Keyboard tab\n", keyboard_words[i]);
		}
		check (found);
		g_ptr_array_free (texts, TRUE);
	}

	gtk_entry_set_text (GTK_ENTRY (entry), "");
	settle ();
}

/* A settings change shows in the controls at once, so only queued events need to run. */
static void
drain (void)
{
	while (gtk_events_pending ()) {
		gtk_main_iteration ();
	}
}

static void
collect_bound (GtkWidget *widget, GPtrArray *found)
{
	GList *children, *l;

	if (g_object_get_data (G_OBJECT (widget), NEMO_CONFIG_BOUND_KEY) != NULL) {
		g_ptr_array_add (found, widget);
		return;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL; l = l->next) {
		collect_bound (l->data, found);
	}
	g_list_free (children);
}

/* In the control's row, with at most its unit or name between them. */
static gboolean
arrow_right_after (GtkWidget *control, GtkWidget *arrow)
{
	GList *children, *l;
	gboolean seen = FALSE, found = FALSE;

	if (gtk_widget_get_parent (arrow) != gtk_widget_get_parent (control)) {
		return FALSE;
	}
	children = gtk_container_get_children (GTK_CONTAINER (gtk_widget_get_parent (arrow)));
	for (l = children; l != NULL; l = l->next) {
		if (l->data == control) {
			seen = TRUE;
		} else if (seen && l->data == arrow) {
			found = TRUE;
			break;
		} else if (seen && !GTK_IS_IMAGE (l->data) &&
			   !(GTK_IS_LABEL (l->data) && gtk_label_get_mnemonic_widget (l->data) == NULL)) {
			break;
		}
	}
	g_list_free (children);

	return found;
}

static int
combo_rows (GtkComboBox *combo)
{
	GtkTreeModel *model = gtk_combo_box_get_model (combo);

	return model != NULL ? gtk_tree_model_iter_n_children (model, NULL) : 0;
}

/* Text as the control shows it now, the way a tooltip's default line does. */
static char *
shown_now (GtkWidget *control, GPtrArray *radios)
{
	guint i;

	if (radios != NULL) {
		for (i = 0; i < radios->len; i++) {
			if (gtk_toggle_button_get_active (radios->pdata[i])) {
				return g_strdup (gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (radios->pdata[i]))));
			}
		}
		return NULL;
	}
	if (GTK_IS_TOGGLE_BUTTON (control)) {
		return g_strdup (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (control)) ? "On" : "Off");
	}
	if (GTK_IS_COMBO_BOX (control)) {
		GtkTreeIter iter;
		char *text = NULL;

		if (gtk_combo_box_get_active_iter (GTK_COMBO_BOX (control), &iter)) {
			gtk_tree_model_get (gtk_combo_box_get_model (GTK_COMBO_BOX (control)), &iter, 0, &text, -1);
		}
		return text;
	}
	if (GTK_IS_SPIN_BUTTON (control)) {
		return g_strdup_printf ("%.*f", (int) gtk_spin_button_get_digits (GTK_SPIN_BUTTON (control)),
					gtk_spin_button_get_value (GTK_SPIN_BUTTON (control)));
	}
	if (GTK_IS_ENTRY (control)) {
		const char *text = gtk_entry_get_text (GTK_ENTRY (control));

		return g_strdup (*text != '\0' ? text : "empty");
	}
	return NULL;
}

/* Moves the control off what it shows, as a person would. FALSE when it has nothing else to show. */
static gboolean
change (GtkWidget *control, GPtrArray *radios)
{
	guint i;

	if (radios != NULL) {
		for (i = 0; i < radios->len; i++) {
			if (!gtk_toggle_button_get_active (radios->pdata[i])) {
				gtk_toggle_button_set_active (radios->pdata[i], TRUE);
				return TRUE;
			}
		}
		return FALSE;
	}
	if (GTK_IS_TOGGLE_BUTTON (control)) {
		gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (control),
					      !gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (control)));
		return TRUE;
	}
	if (GTK_IS_COMBO_BOX (control)) {
		int rows = combo_rows (GTK_COMBO_BOX (control));

		if (rows < 2) {
			return FALSE;
		}
		gtk_combo_box_set_active (GTK_COMBO_BOX (control),
					  (gtk_combo_box_get_active (GTK_COMBO_BOX (control)) + 1) % rows);
		return TRUE;
	}
	if (GTK_IS_SPIN_BUTTON (control)) {
		gtk_spin_button_spin (GTK_SPIN_BUTTON (control), GTK_SPIN_STEP_FORWARD, 0);
		return TRUE;
	}
	if (GTK_IS_ENTRY (control)) {
		gtk_entry_set_text (GTK_ENTRY (control), "revert-test-tool");
		return TRUE;
	}
	return FALSE;
}

static gboolean
key_is_default (GtkWidget *control)
{
	NemoConfigGroup *group;
	const char *key;

	return nemo_config_control_key (control, &group, &key) && nemo_config_is_default (group, key);
}

/* One arrow per control, or per radio group after its last button. Every
   arrow is dim at the default, live after a change, and a press puts the
   default back, which the control then shows. While it differs, the
   control's tooltip ends with the default as the control shows it. */
static void
test_revert_arrows (GtkWidget *dialog)
{
	GtkWidget *stack = find_named (dialog, "page_stack");
	GPtrArray *controls = g_ptr_array_new ();
	GHashTable *radio_groups = g_hash_table_new_full (g_str_hash, g_str_equal, NULL,
							  (GDestroyNotify) g_ptr_array_unref);
	GHashTable *arrows = g_hash_table_new (NULL, NULL);
	guint i, tried = 0, untried = 0;

	check (stack != NULL);
	if (stack == NULL) {
		return;
	}
	collect_bound (stack, controls);
	check (controls->len > 50);

	for (i = 0; i < controls->len; i++) {
		GtkWidget *control = controls->pdata[i];
		GtkWidget *arrow = nemo_settings_revert_arrow_for (control);
		const char *key = g_object_get_data (G_OBJECT (control), NEMO_CONFIG_BOUND_KEY);

		if (arrow == NULL) {
			g_print ("FAIL: %s has no revert arrow\n", key);
			failures++;
			continue;
		}
		check (nemo_settings_revert_is_arrow (arrow));
		check (key_is_default (control));
		if (!key_is_default (control) || gtk_widget_get_sensitive (arrow)) {
			g_print ("FAIL: %s's arrow is live at the start\n", key);
			failures++;
		}
		if (GTK_IS_RADIO_BUTTON (control)) {
			GPtrArray *group = g_hash_table_lookup (radio_groups, key);

			if (group == NULL) {
				group = g_ptr_array_new ();
				g_hash_table_insert (radio_groups, (gpointer) key, group);
			}
			g_ptr_array_add (group, control);
		} else {
			if (g_hash_table_contains (arrows, arrow)) {
				g_print ("FAIL: %s shares its arrow\n", key);
				failures++;
			}
			g_hash_table_add (arrows, arrow);
			if (!arrow_right_after (control, arrow)) {
				g_print ("FAIL: %s's arrow isn't right after it\n", key);
				failures++;
			}
		}
	}

	/* Radio groups: one arrow, after the last button. */
	for (i = 0; i < controls->len; i++) {
		GtkWidget *control = controls->pdata[i];
		const char *key = g_object_get_data (G_OBJECT (control), NEMO_CONFIG_BOUND_KEY);
		GPtrArray *group = g_hash_table_lookup (radio_groups, key);
		GtkWidget *last;
		guint j;

		if (group == NULL || g_hash_table_contains (arrows, nemo_settings_revert_arrow_for (control))) {
			continue;
		}
		last = group->pdata[group->len - 1];
		for (j = 0; j < group->len; j++) {
			check (nemo_settings_revert_arrow_for (group->pdata[j]) == nemo_settings_revert_arrow_for (last));
		}
		g_hash_table_add (arrows, nemo_settings_revert_arrow_for (last));
		if (!arrow_right_after (last, nemo_settings_revert_arrow_for (last))) {
			g_print ("FAIL: %s's arrow isn't right after its last button\n", key);
			failures++;
		}
	}

	for (i = 0; i < controls->len; i++) {
		GtkWidget *control = controls->pdata[i];
		GtkWidget *arrow = nemo_settings_revert_arrow_for (control);
		const char *key = g_object_get_data (G_OBJECT (control), NEMO_CONFIG_BOUND_KEY);
		GPtrArray *radios = GTK_IS_RADIO_BUTTON (control) ? g_hash_table_lookup (radio_groups, key) : NULL;
		char *was, *tip, *line, *escaped, *gap;

		if (arrow == NULL || (radios != NULL && control != radios->pdata[0])) {
			continue;
		}

		tip = nemo_settings_revert_tooltip (control);
		check (tip == NULL || strstr (tip, "Default value:") == NULL);
		g_free (tip);

		was = shown_now (control, radios);
		if (!change (control, radios)) {
			g_print ("untried: %s has nothing else to show\n", key);
			untried++;
			g_free (was);
			continue;
		}
		drain ();
		tried++;

		if (key_is_default (control)) {
			g_print ("FAIL: changing %s's control left the key at its default\n", key);
			failures++;
		}
		/* Grayed or not, since a grayed control can still be put back. */
		if (!gtk_widget_get_sensitive (arrow)) {
			g_print ("FAIL: %s's arrow is dim after a change\n", key);
			failures++;
		}

		line = g_strdup_printf ("Default value: %s", was != NULL ? was : "");
		escaped = g_markup_escape_text (line, -1);
		tip = nemo_settings_revert_tooltip (control);
		gap = g_strconcat ("\n\n", escaped, NULL);
		if (was == NULL || tip == NULL || !g_str_has_suffix (tip, escaped) ||
		    (strcmp (tip, escaped) != 0 && !g_str_has_suffix (tip, gap))) {
			g_print ("FAIL: %s's tooltip is \"%s\", which doesn't end with \"%s\" after a blank line\n",
				 key, tip != NULL ? tip : "", escaped);
			failures++;
		}
		g_free (gap);
		g_free (tip);
		g_free (line);
		g_free (escaped);

		gtk_button_clicked (GTK_BUTTON (arrow));
		drain ();
		if (!key_is_default (control) || gtk_widget_get_sensitive (arrow)) {
			g_print ("FAIL: %s's arrow didn't put the default back\n", key);
			failures++;
		}
		tip = shown_now (control, radios);
		if (g_strcmp0 (tip, was) != 0) {
			g_print ("FAIL: %s shows %s after a revert, not %s\n", key, tip, was);
			failures++;
		}
		g_free (tip);
		g_free (was);
	}
	g_print ("revert arrows: %u tried, %u with nothing else to show\n", tried, untried);
	check (tried > 50);

	nemo_config_reset_all ();
	settle ();

	g_hash_table_destroy (arrows);
	g_hash_table_destroy (radio_groups);
	g_ptr_array_free (controls, TRUE);
}

/* A button pressed from the keyboard clicks a moment later, or on the key's release, which nothing sends here. */
static void
wait_for_dim (GtkWidget *arrow)
{
	int i;

	for (i = 0; i < 100 && gtk_widget_get_sensitive (arrow); i++) {
		g_usleep (10000);
		drain ();
	}
}

/* Space or Enter on a live arrow puts the default back and the focus on its
   control, since a dim arrow can't keep it. A dim one is no Tab stop. */
static void
test_revert_by_key (GtkWidget *dialog)
{
	GtkWidget *control = find_named (dialog, "sort_folders_first_checkbutton");
	GtkWidget *arrow = control != NULL ? nemo_settings_revert_arrow_for (control) : NULL;
	AtkObject *accessible;
	const char *icon = NULL;
	GtkIconSize size = GTK_ICON_SIZE_INVALID;
	char *tip;
	gboolean was;

	check (control != NULL && arrow != NULL);
	if (arrow == NULL) {
		return;
	}
	accessible = gtk_widget_get_accessible (arrow);
	check (g_strcmp0 (atk_object_get_name (accessible), "Revert Sort folders before files") == 0);
	tip = gtk_widget_get_tooltip_text (arrow);
	check (g_strcmp0 (tip, "Back to the default.") == 0);
	g_free (tip);
	gtk_image_get_icon_name (GTK_IMAGE (gtk_button_get_image (GTK_BUTTON (arrow))), &icon, &size);
	check (g_strcmp0 (icon, "edit-undo-symbolic") == 0 && size == GTK_ICON_SIZE_MENU);

	was = gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (control));
	gtk_widget_grab_focus (arrow);
	check (!gtk_widget_is_focus (arrow));

	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (control), !was);
	check (gtk_widget_get_sensitive (arrow));
	if (!take_keyboard (dialog)) {
		g_print ("SKIP: Space on an arrow, since the dialog never got the keyboard\n");
		nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_SORT_DIRECTORIES_FIRST);
		return;
	}
	gtk_widget_grab_focus (arrow);
	check (gtk_widget_is_focus (arrow));
	if (!send_key (dialog, GDK_KEY_space, 0)) {
		g_print ("SKIP: Space on an arrow, since the key has no keycode\n");
		nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_SORT_DIRECTORIES_FIRST);
		return;
	}
	wait_for_dim (arrow);
	check (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (control)) == was);
	check (!gtk_widget_get_sensitive (arrow));
	check (gtk_widget_is_focus (control));

	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (control), !was);
	gtk_widget_grab_focus (arrow);
	send_key (dialog, GDK_KEY_Return, 0);
	wait_for_dim (arrow);
	check (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (control)) == was);
	check (gtk_widget_is_focus (control));
}

/* Lines with more than one control: each caption line is one item of a list,
   and its arrow puts back that item alone. The Toolbar tab's buttons sit
   several to a line, each with its own arrow. */
static void
test_revert_per_control (GtkWidget *dialog)
{
	GtkWidget *first = find_named (dialog, "captions_0_combobox");
	GtkWidget *second = find_named (dialog, "captions_1_combobox");
	GtkWidget *up = find_named (dialog, "show_up_icon_toolbar_togglebutton");
	GtkWidget *reload = find_named (dialog, "show_reload_icon_toolbar_togglebutton");
	GtkWidget *style;
	int first_was, second_was;
	char *tip;

	check (first != NULL && second != NULL && up != NULL && reload != NULL);
	if (first == NULL || second == NULL || up == NULL || reload == NULL) {
		return;
	}
	check (nemo_settings_revert_arrow_for (first) != NULL);
	check (nemo_settings_revert_arrow_for (first) != nemo_settings_revert_arrow_for (second));
	check (nemo_settings_revert_arrow_for (up) != nemo_settings_revert_arrow_for (reload));
	check (g_strcmp0 (atk_object_get_name (gtk_widget_get_accessible (nemo_settings_revert_arrow_for (up))),
			  "Revert Up") == 0);

	first_was = gtk_combo_box_get_active (GTK_COMBO_BOX (first));
	second_was = gtk_combo_box_get_active (GTK_COMBO_BOX (second));
	gtk_combo_box_set_active (GTK_COMBO_BOX (first), first_was == 0 ? 1 : 0);
	gtk_combo_box_set_active (GTK_COMBO_BOX (second), second_was == 0 ? 1 : 0);
	check (gtk_widget_get_sensitive (nemo_settings_revert_arrow_for (first)));
	check (gtk_widget_get_sensitive (nemo_settings_revert_arrow_for (second)));

	gtk_button_clicked (GTK_BUTTON (nemo_settings_revert_arrow_for (first)));
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (first)) == first_was);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (second)) != second_was);
	check (!gtk_widget_get_sensitive (nemo_settings_revert_arrow_for (first)));
	check (gtk_widget_get_sensitive (nemo_settings_revert_arrow_for (second)));

	gtk_button_clicked (GTK_BUTTON (nemo_settings_revert_arrow_for (second)));
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (second)) == second_was);
	check (!nemo_config_is_set (nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_CAPTIONS));

	/* The theme dropdowns write their key by hand. A theme this box doesn't
	   have still differs from the default, which is the platform's own. */
	style = find_named (dialog, "appearance_style_combobox");
	check (style != NULL && nemo_settings_revert_arrow_for (style) != NULL);
	if (style == NULL || nemo_settings_revert_arrow_for (style) == NULL) {
		return;
	}
	nemo_config_set_string (nemo_appearance_preferences, NEMO_PREFERENCES_APPEARANCE_GTK_THEME, "revert-test-theme");
	check (gtk_widget_get_sensitive (nemo_settings_revert_arrow_for (style)));
	tip = nemo_settings_revert_tooltip (style);
	check (tip != NULL && g_str_has_suffix (tip, "\n\nDefault value: Nemo Anywhere"));
	g_free (tip);
	gtk_button_clicked (GTK_BUTTON (nemo_settings_revert_arrow_for (style)));
	check (nemo_config_is_default (nemo_appearance_preferences, NEMO_PREFERENCES_APPEARANCE_GTK_THEME));
	check (!gtk_widget_get_sensitive (nemo_settings_revert_arrow_for (style)));
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (style)) == 0);
}

/* Arrows have no words, and the search never lists one. */
static void
test_revert_not_searched (GtkWidget *dialog)
{
	GtkWidget *stack = find_named (dialog, "page_stack");
	GPtrArray *entries;
	guint i;

	check (stack != NULL);
	if (stack == NULL) {
		return;
	}
	entries = nemo_settings_search_collect (stack);
	check (entries->len > 50);
	for (i = 0; i < entries->len; i++) {
		NemoSettingsEntry *entry = entries->pdata[i];
		GtkWidget *target = entry->target;

		if (nemo_settings_revert_is_arrow (target) ||
		    (gtk_widget_get_ancestor (target, GTK_TYPE_BUTTON) != NULL &&
		     nemo_settings_revert_is_arrow (gtk_widget_get_ancestor (target, GTK_TYPE_BUTTON)))) {
			g_print ("FAIL: search lists an arrow as \"%s\"\n", entry->label);
			failures++;
		}
	}
	g_ptr_array_free (entries, TRUE);
}

/* Every control with a key that has a desc shows it, unless the layout or the
   code gave it a tooltip of its own, which stays. */
static void
test_revert_tooltips (GtkWidget *dialog)
{
	GtkWidget *stack = find_named (dialog, "page_stack");
	GtkWidget *date = find_named (dialog, "date_format_combobox");
	GtkWidget *terminal = find_named (dialog, "terminal_exec_entry");
	GPtrArray *controls = g_ptr_array_new ();
	char *tip;
	guint i, bare = 0;

	check (stack != NULL && date != NULL && terminal != NULL);
	if (stack == NULL || date == NULL || terminal == NULL) {
		g_ptr_array_free (controls, TRUE);
		return;
	}

	tip = gtk_widget_get_tooltip_text (date);
	check (nemo_config_get_summary (nemo_preferences, NEMO_PREFERENCES_DATE_FORMAT) != NULL);
	check (g_strcmp0 (tip, nemo_config_get_summary (nemo_preferences, NEMO_PREFERENCES_DATE_FORMAT)) == 0);
	g_free (tip);
	tip = gtk_widget_get_tooltip_text (terminal);
	check (g_strcmp0 (tip, "If empty, uses your default terminal.") == 0);
	g_free (tip);

	collect_bound (stack, controls);
	for (i = 0; i < controls->len; i++) {
		NemoConfigGroup *group;
		const char *key;

		tip = gtk_widget_get_tooltip_text (controls->pdata[i]);
		if (!nemo_config_control_key (controls->pdata[i], &group, &key)) {
			g_free (tip);
			continue;
		}
		check (nemo_config_get_summary (group, key) != NULL);
		if (tip == NULL || *tip == '\0') {
			g_print ("FAIL: %s has no tooltip\n", key);
			bare++;
		}
		g_free (tip);
	}
	check (bare == 0);
	g_ptr_array_free (controls, TRUE);
}

/* Whether the tip starts with why, then a blank line, then rest, or is why alone when rest is NULL. */
static gboolean
tip_is (GtkWidget *widget, const char *why, const char *rest)
{
	char *tip = nemo_settings_revert_tooltip (widget);
	char *escaped = g_markup_escape_text (why, -1);
	char *wanted = rest != NULL ? g_strconcat (escaped, "\n\n", rest, NULL) : g_strdup (escaped);
	gboolean same = g_strcmp0 (tip, wanted) == 0;

	if (!same) {
		g_print ("FAIL: %s's tip is \"%s\", not \"%s\"\n", gtk_buildable_get_name (GTK_BUILDABLE (widget)),
			 tip != NULL ? tip : "", wanted);
	}
	g_free (wanted);
	g_free (escaped);
	g_free (tip);

	return same;
}

static gboolean
tip_has_why (GtkWidget *widget, const char *why)
{
	char *tip = nemo_settings_revert_tooltip (widget);
	char *escaped = g_markup_escape_text (why, -1);
	gboolean has = tip != NULL && strstr (tip, escaped) != NULL;

	g_free (escaped);
	g_free (tip);

	return has;
}

/* What a grayed widget's tip has before its own. */
static gboolean
says_why (GtkWidget *widget)
{
	char *tip = nemo_settings_revert_tooltip (widget);
	char *base = gtk_widget_get_tooltip_markup (widget);
	gboolean says = tip != NULL && *tip != '\0' &&
			(base == NULL || (!g_str_has_prefix (tip, base) && strstr (tip, base) != NULL));

	g_free (base);
	g_free (tip);

	return says;
}

/* Every widget that grays itself under top, and shows, has a reason. */
static void
check_every_grayed_says_why (GtkWidget *widget, guint *grayed)
{
	GList *children, *l;

	/* Its move buttons gray with the row picked in its list, which isn't a setting. */
	if (!gtk_widget_get_visible (widget) || NEMO_IS_COLUMN_CHOOSER (widget)) {
		return;
	}
	if (!gtk_widget_get_sensitive (widget) && !nemo_settings_revert_is_arrow (widget)) {
		(*grayed)++;
		if (!says_why (widget)) {
			g_print ("FAIL: %s %s in %s is grayed and its tip doesn't say why\n",
				 G_OBJECT_TYPE_NAME (widget), gtk_buildable_get_name (GTK_BUILDABLE (widget)),
				 gtk_buildable_get_name (GTK_BUILDABLE (gtk_widget_get_parent (widget))));
			failures++;
		}
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL; l = l->next) {
		check_every_grayed_says_why (l->data, grayed);
	}
	g_list_free (children);
}

/* A grayed row's tip starts with why, then a blank line, then the tip it has
   otherwise, and goes back to that once the row is live. Its revert arrow
   stays live while the value differs, and puts the default back with the row
   still grayed. With every gate off, and then with Remember per-folder
   settings on, nothing grayed is left without a reason. */
static void
test_grayed_rows (GtkWidget *dialog)
{
	const char *remember_why = "Turn on Remember per-folder settings to use this.";
	const char *sort_why = "Turn off Remember per-folder settings to use this. That setting already keeps each folder's sort.";
	const char *tips_why = "Turn on Show tooltips in icon and compact views or Show tooltips in list views to use this.";
	const char *rename_why = "Pick Double click to open items to use this.";
	const char *reads_why = "Turn on Cache whenever files require a full-read anyway to use this.";
#ifdef G_OS_WIN32
	const char *persist_why = "Turn on Persist across hosts via alternate data streams to use this.";
#else
	const char *persist_why = "Turn on Persist across hosts via xattrs to use this.";
#endif
	GtkWidget *stack = find_named (dialog, "page_stack");
	GtkWidget *inherit = find_named (dialog, "inherit_view_checkbox");
	GtkWidget *sort = find_named (dialog, "remember_folder_sort_checkbutton");
	GtkWidget *file_type = find_named (dialog, "tt_show_file_type_checkbutton");
	GtkWidget *rename = find_named (dialog, "quick_renames_with_pause_in_between");
	GtkWidget *single = find_named (dialog, "single_click_radiobutton");
	GtkWidget *checksum = find_named (dialog, "file_cache_save_checksum_checkbutton");
	GtkWidget *external = find_named (dialog, "file_cache_save_checksum_external_checkbutton");
	GtkWidget *warning = find_named (dialog, "file_cache_save_checksum_external_warning");
	NemoConfigGroup *cache = nemo_config_get_group (NEMO_FILE_CACHE_GROUP);
	GtkWidget *arrow;
	char *base;
	guint grayed = 0;

	check (stack != NULL && inherit != NULL && sort != NULL && file_type != NULL && rename != NULL &&
	       single != NULL && checksum != NULL && external != NULL && warning != NULL);
	if (stack == NULL || inherit == NULL || sort == NULL || file_type == NULL || rename == NULL ||
	    single == NULL || checksum == NULL || external == NULL || warning == NULL) {
		return;
	}

	/* Off by default, so Inherit is grayed. */
	check (!gtk_widget_is_sensitive (inherit));
	base = gtk_widget_get_tooltip_markup (inherit);
	check (base != NULL && *base != '\0');
	check (tip_is (inherit, remember_why, base));
	check (gtk_widget_is_sensitive (sort));
	check (!tip_has_why (sort, sort_why));

	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS, TRUE);
	drain ();
	check (gtk_widget_is_sensitive (inherit));
	check (!tip_has_why (inherit, remember_why));
	check (!gtk_widget_is_sensitive (sort));
	g_free (base);
	base = gtk_widget_get_tooltip_markup (sort);
	check (tip_is (sort, sort_why, base));
	g_free (base);
	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS);
	drain ();

	/* The arrow of a grayed control stays live, and putting the value back leaves it grayed. */
	arrow = nemo_settings_revert_arrow_for (inherit);
	check (arrow != NULL);
	if (arrow != NULL) {
		nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_INHERIT_VIEW_SETTINGS,
					 !nemo_config_get_boolean (nemo_preferences, NEMO_PREFERENCES_INHERIT_VIEW_SETTINGS));
		drain ();
		check (!gtk_widget_is_sensitive (inherit));
		check (gtk_widget_is_sensitive (arrow));
		check (tip_has_why (inherit, remember_why));
		gtk_button_clicked (GTK_BUTTON (arrow));
		drain ();
		check (nemo_config_is_default (nemo_preferences, NEMO_PREFERENCES_INHERIT_VIEW_SETTINGS));
		check (!gtk_widget_is_sensitive (inherit));
		check (!gtk_widget_get_sensitive (arrow));
	}

	/* Tooltip parts, with both tooltip boxes off by default. */
	check (!gtk_widget_is_sensitive (file_type));
	check (tip_has_why (file_type, tips_why));
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_TOOLTIPS_LIST_VIEW, TRUE);
	drain ();
	check (gtk_widget_is_sensitive (file_type));
	check (!tip_has_why (file_type, tips_why));
	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_TOOLTIPS_LIST_VIEW);
	drain ();

	check (gtk_widget_is_sensitive (rename));
	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (single), TRUE);
	drain ();
	check (!gtk_widget_is_sensitive (rename));
	check (tip_has_why (rename, rename_why));
	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_CLICK_POLICY);
	drain ();
	check (gtk_widget_is_sensitive (rename));
	check (!tip_has_why (rename, rename_why));

	/* The external drives row names the higher box that's off. */
	check (gtk_widget_is_sensitive (checksum));
	check (!gtk_widget_is_sensitive (external) && !gtk_widget_is_sensitive (warning));
	check (tip_has_why (external, persist_why));
	check (tip_has_why (warning, persist_why));
	nemo_config_set_boolean (cache, NEMO_FILE_CACHE_CHECKSUM_FULL_READS, FALSE);
	drain ();
	check (!gtk_widget_is_sensitive (checksum));
	check (tip_has_why (checksum, reads_why));
	check (tip_has_why (external, reads_why) && !tip_has_why (external, persist_why));
	check (tip_has_why (warning, reads_why));
	nemo_config_reset (cache, NEMO_FILE_CACHE_CHECKSUM_FULL_READS);
	nemo_config_set_boolean (cache, NEMO_FILE_CACHE_SAVE_CHECKSUM, TRUE);
	drain ();
	check (gtk_widget_is_sensitive (external) && gtk_widget_is_sensitive (warning));
	check (!tip_has_why (external, persist_why) && !tip_has_why (warning, persist_why));
	nemo_config_reset (cache, NEMO_FILE_CACHE_SAVE_CHECKSUM);
	drain ();

	/* The whole class: every gate off, then the one that grays when on. */
	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (single), TRUE);
	nemo_config_set_boolean (cache, NEMO_FILE_CACHE_CHECKSUM_FULL_READS, FALSE);
	drain ();
	check_every_grayed_says_why (stack, &grayed);
	nemo_config_reset_all ();
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS, TRUE);
	drain ();
	check_every_grayed_says_why (stack, &grayed);
	g_print ("grayed rows: %u looked at\n", grayed);
	check (grayed >= 10);
	nemo_config_reset_all ();
	settle ();
}

static gboolean
is_tooltip_window (GtkWidget *window)
{
	return g_strcmp0 (G_OBJECT_TYPE_NAME (window), "GtkTooltipWindow") == 0;
}

static void
gather_text (GtkWidget *widget, gpointer data)
{
	GString *text = data;

	if (GTK_IS_LABEL (widget) && gtk_widget_get_visible (widget)) {
		g_string_append (text, gtk_label_get_text (GTK_LABEL (widget)));
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), gather_text, data);
	}
}

/* The text of the tooltip on screen, or NULL. */
static char *
tooltip_shown (void)
{
	GList *windows, *l;
	GString *text = NULL;

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		if (is_tooltip_window (l->data) && gtk_widget_get_mapped (l->data)) {
			text = g_string_new (NULL);
			gather_text (l->data, text);
			break;
		}
	}
	g_list_free (windows);

	return text != NULL ? g_string_free (text, FALSE) : NULL;
}

static GdkDevice *
test_pointer (void)
{
	return gdk_seat_get_pointer (gdk_display_get_default_seat (gdk_display_get_default ()));
}

/* Rests the real pointer on the widget and waits for its tooltip. */
static char *
hover (GtkWidget *widget)
{
	GdkWindow *window = gtk_widget_get_window (widget);
	GtkAllocation at;
	gint x = 0, y = 0, i;
	char *text = NULL, *still = NULL;

	gtk_widget_get_allocation (widget, &at);
	gdk_window_get_origin (window, &x, &y);
	if (!gtk_widget_get_has_window (widget)) {
		x += at.x;
		y += at.y;
	}
	gdk_device_warp (test_pointer (), gdk_screen_get_default (), x + 8, y + at.height / 2);
	for (i = 0; i < 300 && text == NULL; i++) {
		g_usleep (10000);
		drain ();
		text = tooltip_shown ();
	}
	gdk_device_warp (test_pointer (), gdk_screen_get_default (),
			 gdk_screen_get_width (gdk_screen_get_default ()) - 1,
			 gdk_screen_get_height (gdk_screen_get_default ()) - 1);
	for (i = 0; i < 100 && (still = tooltip_shown ()) != NULL; i++) {
		g_clear_pointer (&still, g_free);
		g_usleep (10000);
		drain ();
	}
	g_free (still);

	return text;
}

/* GTK shows a tip on a grayed widget too, and it's the one with the why.
   Tried a few times, since a window opening over the dialog takes the
   pointer. */
static void
test_grayed_tip_shows (GtkWidget *dialog)
{
	const char *why = "Turn on Remember per-folder settings to use this.";
	GtkWidget *stack = find_named (dialog, "page_stack");
	GtkWidget *remember = find_named (dialog, "remember_folder_settings_checkbutton");
	GtkWidget *inherit = find_named (dialog, "inherit_view_checkbox");
	char *grayed = NULL;
	gboolean any_live = FALSE;
	int tries;

	check (stack != NULL && remember != NULL && inherit != NULL);
	if (stack == NULL || remember == NULL || inherit == NULL) {
		return;
	}
	gtk_stack_set_visible_child_name (GTK_STACK (stack), "views");
	take_keyboard (dialog);
	settle ();
	check (!gtk_widget_is_sensitive (inherit));

	for (tries = 0; tries < 3 && grayed == NULL; tries++) {
		char *live = hover (remember);

		if (live == NULL) {
			continue;
		}
		any_live = TRUE;
		g_free (live);
		grayed = hover (inherit);
	}
	if (!any_live) {
		g_print ("SKIP: grayed tips on screen, since no tip showed on a live control\n");
		return;
	}
	g_print ("tip on a grayed row: %s\n", grayed != NULL ? grayed : "(none)");
	check (grayed != NULL && g_str_has_prefix (grayed, why) && strstr (grayed, "\n\n") != NULL);
	g_free (grayed);
}

/* The field's own window, the widest one, where GTK sends what the pointer does over the text. */
static GdkWindow *
text_window (GtkWidget *field)
{
	GList *l;
	GdkWindow *found = NULL;

	for (l = gdk_window_peek_children (gtk_widget_get_window (field)); l != NULL; l = l->next) {
		gpointer data = NULL;

		gdk_window_get_user_data (l->data, &data);

		if (data == field && (found == NULL || gdk_window_get_width (l->data) > gdk_window_get_width (found))) {
			found = l->data;
		}
	}

	return found;
}

/* Far enough apart that no 2 clicks make a double click. */
static guint32 pointer_time = 1000;

static void
send_pointer (GtkWidget *field, GdkEventType type, gdouble x)
{
	GdkWindow *window = text_window (field);
	GdkEvent *event = gdk_event_new (type);
	gdouble y = gdk_window_get_height (window) / 2.0;
	gint rx = 0, ry = 0;

	pointer_time += 1000;
	gdk_window_get_origin (window, &rx, &ry);
	if (type == GDK_MOTION_NOTIFY) {
		event->motion.window = g_object_ref (window);
		event->motion.time = pointer_time;
		event->motion.x = x;
		event->motion.y = y;
		event->motion.x_root = rx + x;
		event->motion.y_root = ry + y;
		event->motion.state = GDK_BUTTON1_MASK;
	} else {
		event->button.window = g_object_ref (window);
		event->button.time = pointer_time;
		event->button.x = x;
		event->button.y = y;
		event->button.x_root = rx + x;
		event->button.y_root = ry + y;
		event->button.button = GDK_BUTTON_PRIMARY;
		event->button.state = type == GDK_BUTTON_RELEASE ? GDK_BUTTON1_MASK : 0;
	}
	gdk_event_set_device (event, test_pointer ());
	gdk_event_set_source_device (event, test_pointer ());
	gtk_main_do_event (event);
	gdk_event_free (event);
	drain ();
}

/* Past the double click time, which GTK counts on the clock rather than by the events' times. */
static void
pause_past_double_click (void)
{
	gint double_ms = 400;

	g_object_get (gtk_settings_get_default (), "gtk-double-click-time", &double_ms, NULL);
	g_usleep ((double_ms + 50) * 1000);
	drain ();
}

static gboolean
all_selected (GtkWidget *field)
{
	gint start = -1, end = -1;

	return gtk_editable_get_selection_bounds (GTK_EDITABLE (field), &start, &end) &&
	       start == 0 && end == (gint) gtk_entry_get_text_length (GTK_ENTRY (field));
}

typedef enum {
	CLICK_IN,
	CLICK_IN_FOCUSED,
	DRAG_IN
} ClickKind;

/* Another test's window on a shared display can take the keyboard, and then
   a click gives no focus, so a click that lost it is tried again. FALSE when
   it kept being lost. */
static gboolean
click_field (GtkWidget *dialog, GtkWidget *field, GtkWidget *elsewhere, ClickKind kind)
{
	int tries;

	for (tries = 0; tries < 5; tries++) {
		if (!take_keyboard (dialog)) {
			continue;
		}
		gtk_editable_set_position (GTK_EDITABLE (field), 0);
		gtk_widget_grab_focus (kind == CLICK_IN_FOCUSED ? field : elsewhere);
		pause_past_double_click ();
		if (kind == DRAG_IN) {
			send_pointer (field, GDK_BUTTON_PRESS, 2);
			send_pointer (field, GDK_MOTION_NOTIFY, 20);
			send_pointer (field, GDK_MOTION_NOTIFY, 40);
			send_pointer (field, GDK_BUTTON_RELEASE, 40);
		} else {
			send_pointer (field, GDK_BUTTON_PRESS, 4);
			send_pointer (field, GDK_BUTTON_RELEASE, 4);
		}
		if (gtk_window_has_toplevel_focus (GTK_WINDOW (dialog))) {
			return TRUE;
		}
	}
	g_print ("SKIP: a click into %s, since the dialog kept losing the keyboard\n",
		 gtk_buildable_get_name (GTK_BUILDABLE (field)));

	return FALSE;
}

/* A click that focuses a text or number field selects all of it. A click in
   a field that has the focus puts the caret down, and a drag keeps what it
   selected. */
static void
test_select_all_on_click (GtkWidget *dialog)
{
	GtkWidget *stack = find_named (dialog, "page_stack");
	GtkWidget *terminal = find_named (dialog, "terminal_exec_entry");
	GtkWidget *spin = find_named (dialog, "icon_view_size_spinbutton");
	GtkWidget *search = find_named (dialog, "settings_search_entry");
	GtkWidget *elsewhere = find_named (dialog, "close_button");
	GtkWidget *fields[3];
	gint start = -1, end = -1;
	guint i;

	check (stack != NULL && terminal != NULL && spin != NULL && search != NULL && elsewhere != NULL);
	if (stack == NULL || terminal == NULL || spin == NULL || search == NULL || elsewhere == NULL) {
		return;
	}

	gtk_stack_set_visible_child_name (GTK_STACK (stack), "behavior");
	gtk_stack_set_visible_child_name (GTK_STACK (find_named (dialog, "behavior_stack")), "behavior-programs");
	settle ();
	gtk_entry_set_text (GTK_ENTRY (terminal), "xterm -e some-long-command --with-flags");

	if (click_field (dialog, terminal, elsewhere, CLICK_IN)) {
		check (gtk_widget_has_focus (terminal));
		check (all_selected (terminal));
	}
	if (click_field (dialog, terminal, elsewhere, CLICK_IN_FOCUSED)) {
		check (!gtk_editable_get_selection_bounds (GTK_EDITABLE (terminal), NULL, NULL));
	}
	if (click_field (dialog, terminal, elsewhere, DRAG_IN)) {
		check (gtk_widget_has_focus (terminal));
		check (gtk_editable_get_selection_bounds (GTK_EDITABLE (terminal), &start, &end));
		g_print ("a drag selected %d to %d\n", start, end);
		check (start == 0 && end > 0 && !all_selected (terminal));
	}
	nemo_config_reset (nemo_config_get_group ("terminal"), "exec");

	nemo_tab_list_show_page (NEMO_TAB_LIST (find_named (dialog, "page_sidebar")), spin);
	settle ();
	fields[0] = spin;
	fields[1] = search;
	fields[2] = NULL;
	for (i = 0; fields[i] != NULL; i++) {
		if (fields[i] == search) {
			/* Its matches take the pages' place. */
			gtk_entry_set_text (GTK_ENTRY (search), "zqxjzqxj");
			settle ();
		}
		if (!click_field (dialog, fields[i], elsewhere, CLICK_IN)) {
			continue;
		}
		if (!gtk_widget_has_focus (fields[i]) || !all_selected (fields[i])) {
			gint from = -1, to = -1;

			gtk_editable_get_selection_bounds (GTK_EDITABLE (fields[i]), &from, &to);
			g_print ("FAIL: a click into %s didn't select all of it: focus %d, %d to %d of \"%s\"\n",
				 gtk_buildable_get_name (GTK_BUILDABLE (fields[i])), gtk_widget_has_focus (fields[i]),
				 from, to, gtk_entry_get_text (GTK_ENTRY (fields[i])));
			failures++;
		}
	}
	gtk_entry_set_text (GTK_ENTRY (search), "");
	gtk_widget_grab_focus (elsewhere);
	settle ();
}

static int scrolls_seen;

static gboolean
count_scroll (G_GNUC_UNUSED GtkWidget *widget, G_GNUC_UNUSED GdkEvent *event, G_GNUC_UNUSED gpointer data)
{
	scrolls_seen++;
	return GDK_EVENT_PROPAGATE;
}

static void
wheel (GtkWidget *widget, GdkScrollDirection direction)
{
	GdkEvent *event = gdk_event_new (GDK_SCROLL);

	event->scroll.window = g_object_ref (gtk_widget_get_window (widget));
	event->scroll.direction = direction;
	event->scroll.time = GDK_CURRENT_TIME;
	gdk_event_set_device (event, test_pointer ());
	gdk_event_set_source_device (event, test_pointer ());
	gtk_propagate_event (widget, event);
	gdk_event_free (event);
	drain ();
}

/* The wheel over a number field or a dropdown goes to the page, focused or not, and the value stays. */
static void
test_wheel_guard (GtkWidget *dialog)
{
	GtkWidget *spin = find_named (dialog, "icon_view_size_spinbutton");
	GtkWidget *combo = find_named (dialog, "default_view_combobox");
	GtkWidget *page = find_named (dialog, "scrolledwindow2");
	GtkWidget *controls[3];
	guint i, pass;

	check (spin != NULL && combo != NULL && page != NULL);
	if (spin == NULL || combo == NULL || page == NULL) {
		return;
	}
	controls[0] = spin;
	controls[1] = combo;
	controls[2] = NULL;
	g_signal_connect (page, "scroll-event", G_CALLBACK (count_scroll), NULL);

	for (pass = 0; pass < 2; pass++) {
		for (i = 0; controls[i] != NULL; i++) {
			GtkWidget *control = controls[i];
			gdouble value = GTK_IS_SPIN_BUTTON (control) ? gtk_spin_button_get_value (GTK_SPIN_BUTTON (control)) : 0;
			gint row = GTK_IS_COMBO_BOX (control) ? gtk_combo_box_get_active (GTK_COMBO_BOX (control)) : 0;

			if (pass == 1) {
				gtk_widget_grab_focus (control);
			}
			scrolls_seen = 0;
			/* One way at a time, since a turn back would undo a change. */
			wheel (control, pass == 0 ? GDK_SCROLL_UP : GDK_SCROLL_DOWN);
			if ((GTK_IS_SPIN_BUTTON (control) && gtk_spin_button_get_value (GTK_SPIN_BUTTON (control)) != value) ||
			    (GTK_IS_COMBO_BOX (control) && gtk_combo_box_get_active (GTK_COMBO_BOX (control)) != row)) {
				g_print ("FAIL: the wheel changed %s%s\n", gtk_buildable_get_name (GTK_BUILDABLE (control)),
					 pass == 1 ? " with the focus" : "");
				failures++;
			}
			if (scrolls_seen != 1) {
				g_print ("FAIL: the page didn't get the wheel turn over %s\n",
					 gtk_buildable_get_name (GTK_BUILDABLE (control)));
				failures++;
			}
		}
	}
	g_signal_handlers_disconnect_by_func (page, count_scroll, NULL);
	nemo_config_reset_all ();
	settle ();
}

static void
noop (void)
{
}

/* Like a window's menus, with a key loaded from the file before the actions are added, which is the order the app does it in. */
static const GtkActionEntry kb_entries[] = {
	{ "Menu", NULL, "_Menu", NULL, NULL, NULL },
	{ "Cut", NULL, "Cu_t", "<control>x", "Cut the selection", G_CALLBACK (noop) },
	{ "Trash", NULL, "Mo_ve to Trash", "Delete", NULL, G_CALLBACK (noop) },
	{ "Rename", NULL, "_Rename...", "F2", NULL, G_CALLBACK (noop) },
	{ "Bare", NULL, "_Bare", NULL, NULL, G_CALLBACK (noop) },
};

static const GtkToggleActionEntry kb_toggles[] = {
	{ "Hidden", NULL, "Show _Hidden Files", "<control>h", NULL, G_CALLBACK (noop), FALSE },
};

static GtkActionGroup *kb_group;

static void
add_test_shortcuts (void)
{
	gtk_accel_map_change_entry ("<Actions>/TestActions/Rename", GDK_KEY_F6, 0, TRUE);

	kb_group = gtk_action_group_new ("TestActions");
	gtk_action_group_add_actions (kb_group, kb_entries, G_N_ELEMENTS (kb_entries), NULL);
	nemo_shortcuts_note_actions (kb_group, kb_entries, G_N_ELEMENTS (kb_entries));
	gtk_action_group_add_toggle_actions (kb_group, kb_toggles, G_N_ELEMENTS (kb_toggles), NULL);
	nemo_shortcuts_note_toggle_actions (kb_group, kb_toggles, G_N_ELEMENTS (kb_toggles));
}

static GtkWidget *
find_widget_named (GtkWidget *widget, const char *name)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (g_strcmp0 (gtk_widget_get_name (widget), name) == 0) {
		return widget;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return NULL;
	}

	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = find_widget_named (l->data, name);
	}
	g_list_free (children);

	return found;
}

static char *
kb_row (GtkTreeModel *model, const char *name, guint *key, GdkModifierType *mods, char **reset)
{
	g_autofree char *accel_path = g_strconcat ("<Actions>/TestActions/", name, NULL);
	GtkTreeIter iter;
	gboolean more;

	for (more = gtk_tree_model_get_iter_first (model, &iter); more; more = gtk_tree_model_iter_next (model, &iter)) {
		g_autofree char *row_path = NULL;

		gtk_tree_model_get (model, &iter, NEMO_PREFS_KEYBOARD_COL_PATH, &row_path, -1);
		if (g_strcmp0 (row_path, accel_path) == 0) {
			gtk_tree_model_get (model, &iter,
					    NEMO_PREFS_KEYBOARD_COL_KEY, key,
					    NEMO_PREFS_KEYBOARD_COL_MODS, mods,
					    NEMO_PREFS_KEYBOARD_COL_RESET, reset,
					    -1);
			return gtk_tree_model_get_string_from_iter (model, &iter);
		}
	}

	return NULL;
}

static gboolean
kb_is (GtkTreeModel *model, const char *name, guint want_key, GdkModifierType want_mods, gboolean want_reset)
{
	g_autofree char *accel_path = g_strconcat ("<Actions>/TestActions/", name, NULL);
	g_autofree char *row = NULL;
	g_autofree char *reset = NULL;
	GtkAccelKey current = { 0, 0, 0 };
	guint key = 0;
	GdkModifierType mods = 0;
	gboolean ok;

	row = kb_row (model, name, &key, &mods, &reset);
	gtk_accel_map_lookup_entry (accel_path, &current);
	ok = row != NULL && key == want_key && mods == want_mods && (reset != NULL) == want_reset &&
		current.accel_key == want_key && current.accel_mods == want_mods;
	if (!ok) {
		g_print ("%s: row %u/%x, map %u/%x, reset %s; wanted %u/%x\n", name, key, mods,
			 current.accel_key, current.accel_mods, reset != NULL ? "shown" : "hidden", want_key, want_mods);
	}

	return ok;
}

/* As a person does it: Enter on the row, then the keys. */
static void
kb_edit (GtkWidget *dialog, GtkWidget *tree, GtkTreeModel *model, const char *name, guint key, GdkModifierType mods)
{
	g_autofree char *reset = NULL;
	guint k;
	GdkModifierType m;
	g_autofree char *row = kb_row (model, name, &k, &m, &reset);
	GtkTreePath *path;

	if (row == NULL) {
		return;
	}
	path = gtk_tree_path_new_from_string (row);
	gtk_tree_view_set_cursor (GTK_TREE_VIEW (tree), path, NULL, FALSE);
	gtk_tree_path_free (path);
	send_key (dialog, GDK_KEY_Return, 0);
	send_key (dialog, key, mods);
	settle ();
}

static void
kb_click_reset (GtkWidget *tree, GtkTreeModel *model, const char *name)
{
	g_autofree char *reset = NULL;
	guint k;
	GdkModifierType m;
	g_autofree char *row = kb_row (model, name, &k, &m, &reset);
	GtkTreePath *path;
	GdkRectangle area;
	GdkEvent *event;

	if (row == NULL) {
		return;
	}
	path = gtk_tree_path_new_from_string (row);
	gtk_tree_view_get_cell_area (GTK_TREE_VIEW (tree), path,
				     gtk_tree_view_get_column (GTK_TREE_VIEW (tree), 2), &area);
	gtk_tree_path_free (path);

	event = gdk_event_new (GDK_BUTTON_PRESS);
	event->button.window = g_object_ref (gtk_tree_view_get_bin_window (GTK_TREE_VIEW (tree)));
	event->button.x = area.x + area.width / 2.0;
	event->button.y = area.y + area.height / 2.0;
	event->button.button = GDK_BUTTON_PRIMARY;
	event->button.time = GDK_CURRENT_TIME;
	gdk_event_set_device (event, gdk_seat_get_pointer (gdk_display_get_default_seat (gdk_display_get_default ())));
	gtk_widget_event (tree, event);
	gdk_event_free (event);
}

/* The Keyboard tab lists every action with a name, with the key it has now,
 * and not the submenus. A key from the file shows, with the revert arrow,
 * and the arrow puts back the key the action started with. Enter on a row
 * waits for a key, which takes Ctrl+Page Down and Escape too. A key another
 * action has is taken, and that one turned off, by a change or a revert
 * arrow alike. A plain letter is refused and says why. Backspace turns a
 * key off. Reset all puts every one back. */
static void
test_keyboard (GtkWidget *dialog)
{
	GtkWidget *stack, *tree, *note, *reset_all;
	GtkTreeModel *model;
	GtkTreeIter iter;
	g_autofree char *first = NULL;

	stack = find_named (dialog, "page_stack");
	tree = find_widget_named (dialog, "keyboard_tree");
	note = find_widget_named (dialog, "keyboard_note");
	reset_all = find_widget_named (dialog, "keyboard_reset_all");
	check (stack != NULL && tree != NULL && note != NULL && reset_all != NULL);
	if (stack == NULL || tree == NULL || note == NULL || reset_all == NULL) {
		return;
	}
	gtk_stack_set_visible_child_name (GTK_STACK (stack), "keyboard");
	settle ();

	model = gtk_tree_view_get_model (GTK_TREE_VIEW (tree));
	g_print ("Keyboard tab: %d rows\n", gtk_tree_model_iter_n_children (model, NULL));
	check (gtk_tree_model_iter_n_children (model, NULL) == 5);
	check (gtk_tree_model_get_iter_first (model, &iter));
	gtk_tree_model_get (model, &iter, NEMO_PREFS_KEYBOARD_COL_LABEL, &first, -1);
	check (g_strcmp0 (first, "Bare") == 0);

	check (kb_is (model, "Cut", GDK_KEY_x, GDK_CONTROL_MASK, FALSE));
	check (kb_is (model, "Bare", 0, 0, FALSE));
	check (kb_is (model, "Rename", GDK_KEY_F6, 0, TRUE));

	kb_click_reset (tree, model, "Rename");
	check (kb_is (model, "Rename", GDK_KEY_F2, 0, FALSE));

	gtk_widget_grab_focus (tree);
	settle ();
	if (!gtk_widget_has_focus (tree)) {
		g_print ("SKIP: changing keys, since the dialog never got the keyboard\n");
		gtk_stack_set_visible_child_name (GTK_STACK (stack), "views");
		return;
	}

	kb_edit (dialog, tree, model, "Cut", GDK_KEY_k, GDK_CONTROL_MASK);
	check (kb_is (model, "Cut", GDK_KEY_k, GDK_CONTROL_MASK, TRUE));
	check (*gtk_label_get_text (GTK_LABEL (note)) == '\0');

	/* Taken by the next key, not by the dialog's own. */
	kb_edit (dialog, tree, model, "Bare", GDK_KEY_Page_Down, GDK_CONTROL_MASK);
	check (kb_is (model, "Bare", GDK_KEY_Page_Down, GDK_CONTROL_MASK, TRUE));
	check (g_strcmp0 (gtk_stack_get_visible_child_name (GTK_STACK (stack)), "keyboard") == 0);

	kb_edit (dialog, tree, model, "Cut", GDK_KEY_Escape, 0);
	check (kb_is (model, "Cut", GDK_KEY_k, GDK_CONTROL_MASK, TRUE));
	check (gtk_widget_get_visible (dialog));

	kb_edit (dialog, tree, model, "Cut", GDK_KEY_q, 0);
	check (kb_is (model, "Cut", GDK_KEY_k, GDK_CONTROL_MASK, TRUE));
	check (strstr (gtk_label_get_text (GTK_LABEL (note)), "Ctrl or Alt") != NULL);

	/* 2026112312181296: a taken key moves, from every row that had it. The
	   file can give one key to 2 rows, as Bare's Ctrl+H stands in for. */
	gtk_accel_map_change_entry ("<Actions>/TestActions/Bare", GDK_KEY_h, GDK_CONTROL_MASK, TRUE);
	settle ();
	kb_edit (dialog, tree, model, "Cut", GDK_KEY_h, GDK_CONTROL_MASK);
	g_print ("Taken: %s\n", gtk_label_get_text (GTK_LABEL (note)));
	check (kb_is (model, "Cut", GDK_KEY_h, GDK_CONTROL_MASK, TRUE));
	check (kb_is (model, "Hidden", 0, 0, TRUE));
	check (kb_is (model, "Bare", 0, 0, FALSE));
	check (strstr (gtk_label_get_text (GTK_LABEL (note)), "Show Hidden Files") != NULL ||
	       strstr (gtk_label_get_text (GTK_LABEL (note)), "Bare") != NULL);

	/* The revert arrow takes it back the same way. */
	kb_click_reset (tree, model, "Hidden");
	settle ();
	g_print ("Taken back: %s\n", gtk_label_get_text (GTK_LABEL (note)));
	check (kb_is (model, "Hidden", GDK_KEY_h, GDK_CONTROL_MASK, FALSE));
	check (kb_is (model, "Cut", 0, 0, TRUE));
	check (strstr (gtk_label_get_text (GTK_LABEL (note)), "Cut") != NULL);

	/* A row GTK won't change leaves the key where it was. */
	gtk_accel_map_lock_path ("<Actions>/TestActions/Cut");
	kb_edit (dialog, tree, model, "Cut", GDK_KEY_h, GDK_CONTROL_MASK);
	gtk_accel_map_unlock_path ("<Actions>/TestActions/Cut");
	check (kb_is (model, "Hidden", GDK_KEY_h, GDK_CONTROL_MASK, FALSE));
	check (kb_is (model, "Cut", 0, 0, TRUE));
	check (strstr (gtk_label_get_text (GTK_LABEL (note)), "couldn't") != NULL);

	kb_click_reset (tree, model, "Cut");
	check (kb_is (model, "Cut", GDK_KEY_x, GDK_CONTROL_MASK, FALSE));
	check (*gtk_label_get_text (GTK_LABEL (note)) == '\0');

	kb_edit (dialog, tree, model, "Cut", GDK_KEY_BackSpace, 0);
	check (kb_is (model, "Cut", 0, 0, TRUE));

	kb_click_reset (tree, model, "Cut");
	check (kb_is (model, "Cut", GDK_KEY_x, GDK_CONTROL_MASK, FALSE));

	/* Trash's Delete goes to Bare, and back by Reset all. */
	kb_edit (dialog, tree, model, "Trash", GDK_KEY_d, GDK_CONTROL_MASK);
	kb_edit (dialog, tree, model, "Bare", GDK_KEY_Delete, 0);
	kb_edit (dialog, tree, model, "Cut", GDK_KEY_F7, 0);
	check (kb_is (model, "Bare", GDK_KEY_Delete, 0, TRUE));
	check (kb_is (model, "Cut", GDK_KEY_F7, 0, TRUE));
	gtk_button_clicked (GTK_BUTTON (reset_all));
	check (kb_is (model, "Trash", GDK_KEY_Delete, 0, FALSE));
	check (kb_is (model, "Bare", 0, 0, FALSE));
	check (kb_is (model, "Cut", GDK_KEY_x, GDK_CONTROL_MASK, FALSE));

	gtk_stack_set_visible_child_name (GTK_STACK (stack), "views");
	settle ();
}

static void
test_escape_closes (GtkWidget *dialog)
{
	GdkEvent *event;

	g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);

	event = gdk_event_new (GDK_KEY_PRESS);
	event->key.window = g_object_ref (gtk_widget_get_window (dialog));
	event->key.keyval = GDK_KEY_Escape;
	event->key.state = 0;
	event->key.time = GDK_CURRENT_TIME;
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (gdk_display_get_default ())));
	gtk_main_do_event (event);
	gdk_event_free (event);
	settle ();

	check (dialog == NULL);
	if (dialog != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
		gtk_widget_destroy (dialog);
	}
}

/* A button pressed by Enter clicks a moment later. */
static void
wait_for_close (GtkWidget **dialog)
{
	int i;

	for (i = 0; i < 100 && *dialog != NULL; i++) {
		g_usleep (10000);
		drain ();
	}
}

/* Enter in a field gets the same as Close, once the field has taken what was
   typed. Every text and number field has it but the search field, where
   Enter goes to the match, and a Keyboard tab row waiting for a key takes
   Enter as that key's press. */
static void
check_enter_takes (GtkWidget *widget, gpointer data)
{
	guint *fields = data;

	if (GTK_IS_ENTRY (widget)) {
		gboolean own = g_strcmp0 (gtk_buildable_get_name (GTK_BUILDABLE (widget)), "settings_search_entry") == 0;

		(*fields)++;
		if (gtk_entry_get_activates_default (GTK_ENTRY (widget)) == own) {
			g_print ("FAIL: Enter in %s %s\n", gtk_buildable_get_name (GTK_BUILDABLE (widget)),
				 own ? "closes instead of going to the match" : "doesn't close");
			failures++;
		}
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_foreach (GTK_CONTAINER (widget), check_enter_takes, data);
	}
}

static void
test_enter_closes (void)
{
	GtkWidget *dialog, *spin, *terminal, *search, *stack, *tree;
	guint fields = 0;

	dialog = open_dialog ();
	check (dialog != NULL);
	if (dialog == NULL) {
		return;
	}
	g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
	gtk_container_foreach (GTK_CONTAINER (dialog), check_enter_takes, &fields);
	g_print ("Enter: %u fields\n", fields);
	check (fields >= 8);

	if (!take_keyboard (dialog)) {
		g_print ("SKIP: Enter in a field, since the dialog never got the keyboard\n");
		gtk_widget_destroy (dialog);
		settle ();
		return;
	}

	/* The search field and a waiting Keyboard tab row keep Enter. */
	search = find_named (dialog, "settings_search_entry");
	stack = find_named (dialog, "page_stack");
	tree = find_widget_named (dialog, "keyboard_tree");
	check (search != NULL && stack != NULL && tree != NULL);
	if (search == NULL || stack == NULL || tree == NULL) {
		gtk_widget_destroy (dialog);
		settle ();
		return;
	}
	gtk_widget_grab_focus (search);
	gtk_entry_set_text (GTK_ENTRY (search), "reverse sort");
	settle ();
	send_key (dialog, GDK_KEY_Return, 0);
	wait_for_close (&dialog);
	check (dialog != NULL);
	if (dialog == NULL) {
		return;
	}
	check_showing (stack, "views/views-default");

	gtk_stack_set_visible_child_name (GTK_STACK (stack), "keyboard");
	settle ();
	gtk_widget_grab_focus (tree);
	{
		GtkTreePath *first = gtk_tree_path_new_first ();

		gtk_tree_view_set_cursor (GTK_TREE_VIEW (tree), first, NULL, FALSE);
		gtk_tree_path_free (first);
	}
	settle ();
	send_key (dialog, GDK_KEY_Return, 0);
	send_key (dialog, GDK_KEY_Return, 0);
	wait_for_close (&dialog);
	check (dialog != NULL);
	if (dialog == NULL) {
		return;
	}
	gtk_button_clicked (GTK_BUTTON (find_widget_named (dialog, "keyboard_reset_all")));
	gtk_stack_set_visible_child_name (GTK_STACK (stack), "views");
	settle ();

	/* A number typed and not yet taken is taken, then the window closes. */
	spin = find_named (dialog, "icon_view_size_spinbutton");
	check (spin != NULL);
	if (spin == NULL) {
		gtk_widget_destroy (dialog);
		settle ();
		return;
	}
	gtk_widget_grab_focus (spin);
	gtk_entry_set_text (GTK_ENTRY (spin), "150");
	drain ();
	check (nemo_config_is_default (nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_DEFAULT_ICON_SIZE));
	send_key (dialog, GDK_KEY_Return, 0);
	wait_for_close (&dialog);
	check (dialog == NULL);
	check (!nemo_config_is_default (nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_DEFAULT_ICON_SIZE));
	nemo_config_reset_all ();
	if (dialog != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
		gtk_widget_destroy (dialog);
		settle ();
	}

	dialog = open_dialog ();
	check (dialog != NULL);
	if (dialog == NULL) {
		return;
	}
	g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
	terminal = find_named (dialog, "terminal_exec_entry");
	check (terminal != NULL);
	if (terminal != NULL && !take_keyboard (dialog)) {
		g_print ("SKIP: Enter on the keypad, since the dialog never got the keyboard\n");
		g_object_remove_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
		gtk_widget_destroy (dialog);
		settle ();
		return;
	}
	if (terminal != NULL) {
		nemo_tab_list_show_page (NEMO_TAB_LIST (find_named (dialog, "page_sidebar")), terminal);
		settle ();
		gtk_widget_grab_focus (terminal);
#ifdef G_OS_WIN32
		/* GDK's win32 keymap turns VK_RETURN into Return only, so a made-up KP_Enter matches no binding. */
		send_key (dialog, GDK_KEY_Return, 0);
#else
		send_key (dialog, GDK_KEY_KP_Enter, 0);
#endif
		wait_for_close (&dialog);
	}
	check (dialog == NULL);
	if (dialog != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
		gtk_widget_destroy (dialog);
	}
	settle ();
}

static gint64 fake_now;

static gint64
fake_clock (void)
{
	return fake_now;
}

/* Opened, then made short, so its pages have room to scroll. */
static GtkWidget *
open_short_dialog (void)
{
	GtkWidget *dialog = open_dialog ();

	if (dialog != NULL) {
		gtk_window_resize (GTK_WINDOW (dialog), 1000, 300);
		settle ();
	}
	return dialog;
}

static GtkAdjustment *
files_scroll (GtkWidget *dialog)
{
	GtkWidget *page = find_named (dialog, "behavior_files_scrolledwindow");

	return page != NULL ? gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (page)) : NULL;
}

/* Within a minute of a close, the window opens on the same tab and sub-tab,
   scrolled as it was, with the search empty. Later, it opens on the first
   tab. */
static void
test_reopen (void)
{
	GtkWidget *dialog;
	GtkAdjustment *adj;
	gdouble wanted;

	fake_now = g_get_monotonic_time ();
	nemo_file_management_properties_set_clock_for_test (fake_clock);

	dialog = open_short_dialog ();
	check (dialog != NULL);
	if (dialog == NULL) {
		nemo_file_management_properties_set_clock_for_test (NULL);
		return;
	}
	nemo_tab_list_show_page (NEMO_TAB_LIST (find_named (dialog, "page_sidebar")),
				 find_named (dialog, "behavior_files_scrolledwindow"));
	settle ();
	adj = files_scroll (dialog);
	check (adj != NULL);
	if (adj == NULL) {
		gtk_widget_destroy (dialog);
		nemo_file_management_properties_set_clock_for_test (NULL);
		return;
	}
	wanted = MIN (80, (gtk_adjustment_get_upper (adj) - gtk_adjustment_get_page_size (adj)) / 2);
	g_print ("reopen: scrolled to %.0f of %.0f\n", wanted, gtk_adjustment_get_upper (adj));
	check (wanted >= 20);
	gtk_adjustment_set_value (adj, wanted);
	gtk_entry_set_text (GTK_ENTRY (find_named (dialog, "settings_search_entry")), "trash");
	settle ();
	gtk_widget_destroy (dialog);
	settle ();

	fake_now += 59 * G_USEC_PER_SEC;
	dialog = open_short_dialog ();
	check (dialog != NULL);
	if (dialog == NULL) {
		nemo_file_management_properties_set_clock_for_test (NULL);
		return;
	}
	check_showing (find_named (dialog, "page_stack"), "behavior/behavior-files");
	check_lit (find_named (dialog, "page_sidebar"), "Behavior|Files and Trash");
	check (*gtk_entry_get_text (GTK_ENTRY (find_named (dialog, "settings_search_entry"))) == '\0');
	check (gtk_widget_get_visible (find_named (dialog, "page_stack")));
	adj = files_scroll (dialog);
	g_print ("reopen: back at %.0f\n", adj != NULL ? gtk_adjustment_get_value (adj) : -1);
	check (adj != NULL && ABS (gtk_adjustment_get_value (adj) - wanted) < 0.5);

	/* Another sub-tab, closed and opened past the minute. */
	nemo_tab_list_show_page (NEMO_TAB_LIST (find_named (dialog, "page_sidebar")),
				 find_named (dialog, "list_columns_search_scrolledwindow"));
	settle ();
	gtk_widget_destroy (dialog);
	settle ();
	fake_now += 61 * G_USEC_PER_SEC;
	dialog = open_short_dialog ();
	check (dialog != NULL);
	if (dialog != NULL) {
		check_showing (find_named (dialog, "page_stack"), "views/views-default");
		adj = files_scroll (dialog);
		check (adj != NULL && gtk_adjustment_get_value (adj) == 0);
		gtk_widget_destroy (dialog);
		settle ();
	}

	nemo_file_management_properties_set_clock_for_test (NULL);
}

/* xft_dpi is in 1024ths of a dot per inch, as GTK keeps it. */
static void
test_size (int xft_dpi)
{
	GdkRectangle work;
	GtkWidget *dialog;
	double scale = MAX (1.0, xft_dpi / 1024.0 / 96.0);
	int width = 0, height = 0;
	int cap_width, cap_height, floor_width, floor_height;

	g_object_set (gtk_settings_get_default (), "gtk-xft-dpi", xft_dpi, NULL);
	nemo_desktop_utils_get_monitor_work_rect (nemo_desktop_utils_get_primary_monitor (), &work);

	dialog = open_dialog ();
	check (dialog != NULL);
	if (dialog == NULL) {
		return;
	}

	gtk_window_get_default_size (GTK_WINDOW (dialog), &width, &height);
	cap_width = work.width * 9 / 10;
	cap_height = work.height * 9 / 10;
	floor_width = MIN ((int) (MIN_WIDTH * scale), cap_width);
	floor_height = MIN ((int) (MIN_HEIGHT * scale), cap_height);
	g_print ("dpi %d: %dx%d in a %dx%d work area (floor %dx%d)\n",
		 xft_dpi / 1024, width, height, work.width, work.height, floor_width, floor_height);

	check (width <= cap_width);
	check (height <= cap_height);
	check (width >= floor_width);
	check (height >= floor_height);

	gtk_widget_destroy (dialog);
	settle ();
}

int
main (int argc, char *argv[])
{
	GtkWidget *dialog;
	char *tmp;

	tmp = test_scratch_config_home ("nemo-prefs-dialog-test-XXXXXX");

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		g_free (tmp);
		return 77;
	}
	/* A session with no monitor, such as a service session on Windows, has
	   nothing to place a menu or size a dialog against. */
	if (gdk_display_get_n_monitors (gdk_display_get_default ()) == 0) {
		g_print ("SKIP: no monitor\n");
		g_free (tmp);
		return 77;
	}

	nemo_global_preferences_init ();
	add_test_shortcuts ();

	if (argc > 1 && strcmp (argv[1], "--tip-on-screen") == 0) {
		dialog = open_dialog ();
		check (dialog != NULL);
		if (dialog != NULL) {
			test_grayed_tip_shows (dialog);
			gtk_widget_destroy (dialog);
		}
		g_free (tmp);
		if (failures > 0) {
			g_printerr ("%d check(s) failed\n", failures);
			return EXIT_FAILURE;
		}
		g_print ("PASS\n");
		return EXIT_SUCCESS;
	}

	dialog = open_dialog ();
	check (dialog != NULL);
	if (dialog != NULL) {
		test_widgets (dialog);
		test_revert_arrows (dialog);
		test_revert_per_control (dialog);
		test_revert_tooltips (dialog);
		test_revert_not_searched (dialog);
		test_grayed_rows (dialog);
		test_select_all_on_click (dialog);
		test_wheel_guard (dialog);
		test_per_folder_line (dialog);
		test_tabs_take_no_focus (dialog);
		test_sub_tabs (dialog);
		test_list_columns_tabs (dialog);
		test_bulk_rename (dialog);
		test_default_view (dialog);
		test_selection_model (dialog);
		test_paste_target (dialog);
		test_rename_boxes_by_model (dialog);
		test_checksum_section (dialog);
		if (test_search (dialog)) {
			test_search_aliases (dialog);
			test_revert_by_key (dialog);
			test_keyboard (dialog);
			test_escape_closes (dialog);
		}
	}
	test_enter_closes ();
	test_reopen ();

	/* 100%, 115%, where the floor still fits a 1280 wide screen, and 200%,
	   where only the cap keeps it on screen. */
	test_size (96 * 1024);
	test_size (110 * 1024);
	test_size (192 * 1024);

	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("PASS\n");
	return EXIT_SUCCESS;
}
