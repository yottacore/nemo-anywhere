/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-properties-tabs-probe.c - the Properties window's tabs and the
   keyboard, from inside the program.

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

/* Preloaded into the real program by test-nemo-properties-tabs. Once the
 * window shows $NEMO_PROPTABS_FOLDER it opens Properties on that folder with
 * Alt+Enter. The tabs along the top must never take the focus: not by Tab, and
 * not by a click, which still switches the page. Ctrl+Page Up and Down, and
 * Ctrl+Tab and Ctrl+Shift+Tab, step the pages and wrap round, from a page and
 * from the Close button. One "ok"
 * or "FAIL" line per check goes to $NEMO_PROPTABS_OUT, and "done" at the end.
 *
 * No symbol of the program is used. */

#include <stdio.h>

#include <gtk/gtk.h>

#include "test-gui.h"
#include "test-probe.h"

static FILE       *out;
static const char *folder_path;
static GtkWidget  *window;
static GtkWidget  *props;
static GtkWidget  *switcher;
static GtkStack   *stack;
static int         waited;
static int         step;
static int         step_at;

static void
find_button_cb (GtkWidget *widget, gpointer data)
{
	GtkWidget **found = data;

	if (*found == NULL && GTK_IS_BUTTON (widget) && gtk_widget_get_visible (widget) &&
	    gtk_widget_get_can_focus (widget) && !gtk_widget_is_ancestor (widget, gtk_widget_get_parent (GTK_WIDGET (stack))) &&
	    !gtk_widget_is_ancestor (widget, switcher)) {
		*found = widget;
	} else if (*found == NULL && GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_button_cb, data);
	}
}

static gboolean
on_a_tab (void)
{
	GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (props));

	return focus != NULL && gtk_widget_is_ancestor (focus, switcher);
}

static int
page_index (void)
{
	GList *children = gtk_container_get_children (GTK_CONTAINER (stack));
	int index = g_list_index (children, gtk_stack_get_visible_child (stack));

	g_list_free (children);
	return index;
}

static void
send_key (guint key, GdkModifierType modifiers)
{
	test_probe_key (props, GDK_KEY_PRESS, key, modifiers);
	test_pump ();
}

static void
key_shows (guint key, GdkModifierType modifiers, int page, const char *what)
{
	send_key (key, modifiers);
	test_probe_report (out, page_index () == page, what);
}

/* Right round the window, twice over. */
static void
check_tab_walk (void)
{
	GHashTable *seen;
	gboolean stopped = FALSE;
	int i;

	if (!test_take_keyboard (props)) {
		test_probe_report (out, FALSE, "the window took the keyboard, for the Tab walk");
		return;
	}
	seen = g_hash_table_new (NULL, NULL);
	gtk_window_set_focus (GTK_WINDOW (props), NULL);
	for (i = 0; i < 100 && !stopped; i++) {
		if (!gtk_widget_child_focus (props, GTK_DIR_TAB_FORWARD)) {
			continue;
		}
		stopped = on_a_tab ();
		g_hash_table_add (seen, gtk_window_get_focus (GTK_WINDOW (props)));
	}
	test_probe_report (out, !stopped, "Tab never stops on a tab");
	test_probe_report (out, g_hash_table_size (seen) >= 2, "Tab moves round the window");
	g_hash_table_destroy (seen);
}

/* A click picks the page and leaves the focus off the tab. */
static void
check_click (GtkWidget *second)
{
	GdkWindow *target = gtk_button_get_event_window (GTK_BUTTON (second));
	GList *children = gtk_container_get_children (GTK_CONTAINER (stack));
	int x = gtk_widget_get_allocated_width (second) / 2;
	int y = gtk_widget_get_allocated_height (second) / 2;

	gtk_stack_set_visible_child (stack, children->data);
	g_list_free (children);
	gtk_widget_child_focus (gtk_stack_get_visible_child (stack), GTK_DIR_TAB_FORWARD);
	test_pump ();
	test_probe_click (target, GDK_BUTTON_PRESS, 1, x, y);
	test_pump ();
	test_probe_click (target, GDK_BUTTON_RELEASE, 1, x, y);
	test_pump ();
	test_probe_report (out, page_index () == 1, "a click on the second tab shows its page");
	test_probe_report (out, !on_a_tab (), "the click leaves the focus off the tab");
}

static void
check_page_keys (int pages)
{
	GtkWidget *close_button = NULL;
	int i;

	/* From inside a page, both ways round the end. */
	gtk_widget_child_focus (gtk_stack_get_visible_child (stack), GTK_DIR_TAB_FORWARD);
	for (i = page_index (); i < pages - 1; i++) {
		send_key (GDK_KEY_Page_Down, GDK_CONTROL_MASK);
	}
	test_probe_report (out, page_index () == pages - 1, "Ctrl+Page Down steps to the last page");
	key_shows (GDK_KEY_Page_Down, GDK_CONTROL_MASK, 0, "Ctrl+Page Down wraps round to the first page");
	key_shows (GDK_KEY_Page_Up, GDK_CONTROL_MASK, pages - 1, "Ctrl+Page Up wraps round to the last page");

	/* Ctrl+Tab and Ctrl+Shift+Tab too, as in Settings. */
	key_shows (GDK_KEY_Tab, GDK_CONTROL_MASK, 0, "Ctrl+Tab wraps round to the first page");
	key_shows (GDK_KEY_ISO_Left_Tab, GDK_CONTROL_MASK | GDK_SHIFT_MASK, pages - 1, "Ctrl+Shift+Tab wraps round to the last page");

	/* And from outside the pages. */
	find_button_cb (props, &close_button);
	test_probe_report (out, close_button != NULL, "the window has a button below the pages");
	if (close_button != NULL) {
		gtk_widget_grab_focus (close_button);
		key_shows (GDK_KEY_Page_Up, GDK_CONTROL_MASK, pages - 2, "Ctrl+Page Up steps back from the Close button");
	}
	test_probe_report (out, !on_a_tab (), "the keys leave the focus off the tabs");
}

static void
check_tabs (void)
{
	GList *buttons, *l;
	gboolean focusable = FALSE;
	int pages;
	char *what;

	switcher = test_probe_find (props, "GtkStackSwitcher", FALSE);
	test_probe_report (out, switcher != NULL, "the window has tabs");
	if (switcher == NULL) {
		return;
	}
	stack = gtk_stack_switcher_get_stack (GTK_STACK_SWITCHER (switcher));
	buttons = gtk_container_get_children (GTK_CONTAINER (switcher));
	pages = (int) g_list_length (buttons);
	what = g_strdup_printf ("at least 2 tabs (%d)", pages);
	test_probe_report (out, pages >= 2, what);
	g_free (what);
	if (pages < 2) {
		g_list_free (buttons);
		return;
	}

	for (l = buttons; l != NULL; l = l->next) {
		focusable |= gtk_widget_get_can_focus (l->data);
	}
	test_probe_report (out, !focusable, "no tab can take the focus");

	check_tab_walk ();
	check_click (g_list_nth_data (buttons, 1));
	check_page_keys (pages);

	g_list_free (buttons);
}

/* Up to 60 seconds in all, or more on a slow box. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const char *title;
	char *base;

	if (++waited > test_probe_limit (600)) {
		test_probe_report (out, FALSE, "the steps finished in time");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		base = g_path_get_basename (folder_path);
		if (title == NULL || !g_str_has_prefix (title, base)) {
			g_free (base);
			return G_SOURCE_CONTINUE;
		}
		g_free (base);
		break;
	case 1:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		/* Ctrl+I is Properties only under Nemo Anywhere v1 and Nemo Classic. */
		test_probe_report (out, gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_Return, GDK_MOD1_MASK),
			"Alt+Enter is a shortcut in the window");
		break;
	case 2:
		props = test_probe_window ("NemoPropertiesWindow");
		if (props == NULL) {
			if (waited - step_at > test_probe_limit (100)) {
				test_probe_report (out, FALSE, "the Properties window opened");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		break;
	case 3:
		/* A moment for the pages to fill in. */
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, TRUE, "the Properties window opened");
		check_tabs ();
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	step++;
	step_at = waited;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	folder_path = g_strdup (g_getenv ("NEMO_PROPTABS_FOLDER"));
	if (folder_path == NULL) {
		return;
	}
	out = test_probe_open ("NEMO_PROPTABS_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
