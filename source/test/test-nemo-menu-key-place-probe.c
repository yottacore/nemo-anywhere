/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-menu-key-place-probe.c - opens menus from inside the program and
   reports where they showed.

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

/* Preloaded into the real program by test-nemo-menu-key-place. Once the
 * window shows $NEMO_MENU_FOLDER it opens the folder view's menu with
 * Shift+F10 and nothing selected, then with an item far from the top left
 * selected, with Shift+F10 and the Menu key. $NEMO_MENU_VIEW says which view
 * the folder opened in. In the list view it also right-clicks a row and opens
 * the tree pane's menu from the keyboard. One "ok" or "FAIL" line per check
 * goes to $NEMO_MENU_OUT, and "done" at the end.
 *
 * The keys go through the widget's own key bindings, the ones a key press
 * runs, and the right click through GTK's event path. No symbol of the
 * program is used, so the item positions come from GTK and from the icon
 * view's accessible objects. */

#include <gtk/gtk.h>
#include <eel/eel-canvas.h>

#include "test-probe-view.h"
#include "test-probe.h"

/* Menu placement is exact to the pixel; this only allows for a theme border. */
#define SLACK 6

static FILE         *out;
static char         *folder_name;
static gboolean      list_mode;
static GtkWidget    *window;
static GtkWidget    *pane;
static GtkWidget    *menu;	/* the one that's up, as of this tick */
static GdkRectangle  want;
static guint         step;	/* in the table of them, once the folder shows */
static int           waited;	/* ticks, of this step */
static int           ticks;	/* and in all */

static const int none[] = { -1 };

static void
report (gboolean passed, const char *what)
{
	test_probe_report (out, passed, what);
}

static void
menu_rect (GdkRectangle *rect)
{
	GdkWindow *gdk_window = gtk_widget_get_window (gtk_widget_get_toplevel (menu));

	gdk_window_get_origin (gdk_window, &rect->x, &rect->y);
	rect->width = gdk_window_get_width (gdk_window);
	rect->height = gdk_window_get_height (gdk_window);
}

static gboolean
near (int got, int expected)
{
	return ABS (got - expected) <= SLACK;
}

/* The menu's top left on the item's bottom left, or its bottom left on the
   item's top left when there was no room below. */
static void
check_beside_item (const char *what)
{
	GdkRectangle got;
	char *line;
	gboolean below, above;

	menu_rect (&got);
	below = near (got.x, want.x) && near (got.y, want.y + want.height);
	above = near (got.x, want.x) && near (got.y + got.height, want.y);
	line = g_strdup_printf ("%s (item %d,%d %dx%d, menu %d,%d %dx%d)", what,
				want.x, want.y, want.width, want.height,
				got.x, got.y, got.width, got.height);
	report (below || above, line);
	g_free (line);
}

static void
check_at (int x, int y, const char *what)
{
	GdkRectangle got;
	char *line;

	menu_rect (&got);
	line = g_strdup_printf ("%s (want %d,%d, menu %d,%d)", what, x, y, got.x, got.y);
	report (near (got.x, x) && near (got.y, y), line);
	g_free (line);
}

static void
press_menu_key (GtkWidget *widget, guint key, GdkModifierType modifiers)
{
	if (!gtk_bindings_activate (G_OBJECT (widget), key, modifiers)) {
		report (FALSE, "the key has a binding");
	}
}

/* A tree row's name cell on screen, the full row high. The name is the
   expander column; under Nemo Anywhere the first column is the checkmarks. */
static void
row_screen_rect (GtkTreeView *tree_view, GtkTreePath *path, GdkRectangle *rect)
{
	GdkRectangle cell, row, widget;

	gtk_tree_view_get_cell_area (tree_view, path, gtk_tree_view_get_expander_column (tree_view), &cell);
	gtk_tree_view_get_background_area (tree_view, path, NULL, &row);
	gtk_tree_view_convert_bin_window_to_widget_coords (tree_view, cell.x, row.y, &rect->x, &rect->y);
	test_probe_screen_rect (GTK_WIDGET (tree_view), &widget);
	rect->x += widget.x;
	rect->y += widget.y;
	rect->width = cell.width;
	rect->height = row.height;
}

/* Selects an item well away from the pane's top left and notes where it is.
   An icon's place is read from the canvas item behind its accessible object. */
static gboolean
select_far_item (void)
{
	if (GTK_IS_TREE_VIEW (pane)) {
		GtkTreePath *path = gtk_tree_path_new_from_indices (7, -1);

		gtk_tree_view_set_cursor (GTK_TREE_VIEW (pane), path, NULL, FALSE);
		row_screen_rect (GTK_TREE_VIEW (pane), path, &want);
		gtk_tree_path_free (path);
	} else {
		AtkObject *accessible = gtk_widget_get_accessible (pane);
		GdkRectangle origin;
		int i, best = -1, best_distance = -1;
		int scroll_x = (int) gtk_adjustment_get_value
			(gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (pane)));
		int scroll_y = (int) gtk_adjustment_get_value
			(gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (pane)));

		test_probe_screen_rect (pane, &origin);
		for (i = 0; i < atk_object_get_n_accessible_children (accessible); i++) {
			AtkObject *child = atk_object_ref_accessible_child (accessible, i);
			GObject *object = ATK_IS_GOBJECT_ACCESSIBLE (child) ?
				atk_gobject_accessible_get_object (ATK_GOBJECT_ACCESSIBLE (child)) : NULL;
			/* By type name, since the program exports none of its own symbols. */
			EelCanvasItem *item = object != NULL &&
				g_type_is_a (G_OBJECT_TYPE (object), g_type_from_name ("EelCanvasItem")) ?
				(EelCanvasItem *) object : NULL;

			/* Only an icon wholly in sight; one scrolled away gets the top left. */
			if (item != NULL && (int) (item->x1 + item->y1) > best_distance &&
			    item->x1 - scroll_x >= 0 && item->x2 - scroll_x <= origin.width &&
			    item->y1 - scroll_y >= 0 && item->y2 - scroll_y <= origin.height) {
				best = i;
				best_distance = (int) (item->x1 + item->y1);
				want.x = origin.x + (int) item->x1 - scroll_x;
				want.y = origin.y + (int) item->y1 - scroll_y;
				want.width = (int) (item->x2 - item->x1);
				want.height = (int) (item->y2 - item->y1);
			}
			g_object_unref (child);
		}
		if (best < 0 || !atk_selection_add_selection (ATK_SELECTION (accessible), best)) {
			return FALSE;
		}
	}

	return TRUE;
}

/* What a step came to. WAIT has it called again on the next tick. */
typedef enum { WAIT, NEXT, END } Outcome;

typedef struct Step Step;

/* The ones that open a menu have a key, and the ones that check it have what it should do. */
struct Step {
	Outcome       (*run) (const Step *self);
	guint           key;
	GdkModifierType modifiers;
	const char     *what;
};

static Outcome
open_with_nothing_selected (const Step *self)
{
	gtk_widget_grab_focus (pane);
	test_probe_select_items (pane, none);
	press_menu_key (pane, self->key, self->modifiers);
	return NEXT;
}

static Outcome
check_corner (const Step *self)
{
	GdkRectangle rect;

	test_probe_screen_rect (pane, &rect);
	check_at (rect.x + 16, rect.y + 16, self->what);
	return NEXT;
}

/* The item is picked once, for both keys. */
static Outcome
open_at_item (const Step *self)
{
	if (want.width == 0 && !select_far_item ()) {
		report (FALSE, "an item could be selected");
		return END;
	}
	press_menu_key (pane, self->key, self->modifiers);
	return NEXT;
}

static Outcome
check_item (const Step *self)
{
	check_beside_item (self->what);
	return NEXT;
}

/* Well clear of where the keyboard menu went. */
static Outcome
right_click_row (G_GNUC_UNUSED const Step *self)
{
	GdkWindow *bin = gtk_tree_view_get_bin_window (GTK_TREE_VIEW (pane));
	GdkSeat *seat = gdk_display_get_default_seat (gtk_widget_get_display (pane));
	GdkEvent *event = gdk_event_new (GDK_BUTTON_PRESS);
	GtkTreePath *path = gtk_tree_path_new_from_indices (3, -1);
	GdkRectangle rect;
	int origin_x, origin_y;

	gtk_tree_view_get_background_area (GTK_TREE_VIEW (pane), path, NULL, &rect);
	gtk_tree_path_free (path);
	gdk_window_get_origin (bin, &origin_x, &origin_y);
	event->button.window = g_object_ref (bin);
	event->button.time = (guint32) (g_get_monotonic_time () / 1000);
	/* Near the left, so the menu has room to the right and isn't flipped. */
	event->button.x = 60;
	event->button.y = rect.y + rect.height / 2;
	event->button.x_root = origin_x + event->button.x;
	event->button.y_root = origin_y + event->button.y;
	event->button.button = 3;
	gdk_event_set_device (event, gdk_seat_get_pointer (seat));
	want.x = (int) event->button.x_root;
	want.y = (int) event->button.y_root;
	/* GTK places it where the pointer is, not where the event says. */
	gdk_device_warp (gdk_seat_get_pointer (seat), gtk_widget_get_screen (pane), want.x, want.y);
	gtk_main_do_event (event);
	/* The menu opens when the button comes up. */
	event->type = GDK_BUTTON_RELEASE;
	event->button.state = GDK_BUTTON3_MASK;
	gtk_main_do_event (event);
	gdk_event_free (event);
	return NEXT;
}

static Outcome
check_pointer (const Step *self)
{
	check_at (want.x, want.y, self->what);
	return NEXT;
}

/* On the open folder's row, a few levels down the tree. */
static Outcome
open_tree_menu (const Step *self)
{
	GtkWidget *tree_pane = test_probe_find (window, "FMTreeView", TRUE);
	GtkWidget *tree = tree_pane != NULL ? gtk_bin_get_child (GTK_BIN (tree_pane)) : NULL;
	GtkTreeModel *model;
	GtkTreeIter iter;
	GtkTreePath *path;

	if (!GTK_IS_TREE_VIEW (tree)) {
		report (FALSE, "the tree pane is showing");
		return END;
	}
	/* The tree opens its way down one listing at a time, so on a slow box
	   it can still be on the way when the steps before are done. */
	if (!gtk_tree_selection_get_selected (gtk_tree_view_get_selection (GTK_TREE_VIEW (tree)), &model, &iter)) {
		if (waited < test_probe_limit (100)) {
			return WAIT;
		}
		report (FALSE, "the tree shows the open folder");
		return END;
	}
	path = gtk_tree_model_get_path (model, &iter);
	gtk_widget_grab_focus (tree);
	gtk_tree_view_set_cursor (GTK_TREE_VIEW (tree), path, NULL, FALSE);
	row_screen_rect (GTK_TREE_VIEW (tree), path, &want);
	gtk_tree_path_free (path);
	press_menu_key (tree, self->key, self->modifiers);
	return NEXT;
}

/* By turns, one that opens a menu once the one before is down, and one that checks it once it's up. */
static const Step steps[] = {
	{ .run = open_with_nothing_selected, .key = GDK_KEY_F10, .modifiers = GDK_SHIFT_MASK },
	{ .run = check_corner, .what = "with nothing selected, the menu opens at the pane's top left" },
	{ .run = open_at_item, .key = GDK_KEY_F10, .modifiers = GDK_SHIFT_MASK },
	{ .run = check_item, .what = "Shift+F10 opens the menu below the selected item" },
	{ .run = open_at_item, .key = GDK_KEY_Menu },
	{ .run = check_item, .what = "the Menu key opens the menu below the selected item" },
	/* The list view only, from here on. */
	{ .run = right_click_row },
	{ .run = check_pointer, .what = "a right click opens the menu at the pointer" },
	{ .run = open_tree_menu, .key = GDK_KEY_F10, .modifiers = GDK_SHIFT_MASK },
	{ .run = check_item, .what = "Shift+F10 in the tree opens the menu below its row" },
};

#define ICON_STEPS 6

/* Icons are placed a moment after they are listed, so it's ready once they have been there for a second. */
static gboolean
folder_ready (void)
{
	static int settled;
	const char *title;

	window = test_probe_window ("NemoWindow");
	title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
	if (title == NULL || !g_str_has_prefix (title, folder_name)) {
		return FALSE;
	}
	pane = test_probe_view (window, list_mode);
	if (pane == NULL || test_probe_item_count (pane) < 12) {
		settled = 0;
		return FALSE;
	}

	return ++settled >= 10;
}

/* Each step waits for what the one before set going. Up to 10 seconds each, 30 for the folder, which has the program's start in it too, and 50 in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	static gboolean ready;
	Outcome outcome;

	if (++ticks > test_probe_limit (500) || ++waited > test_probe_limit (ready ? 100 : 300)) {
		g_autofree char *line = ready ? g_strdup_printf ("timed out at step %u", step) : g_strdup ("timed out before the folder was ready");

		report (FALSE, line);
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	if (!ready) {
		ready = folder_ready ();
		waited = ready ? 0 : waited;
		return G_SOURCE_CONTINUE;
	}

	menu = test_probe_shown_menu ();
	if ((menu != NULL) != (step % 2 == 1)) {
		return G_SOURCE_CONTINUE;
	}
	outcome = steps[step].run (&steps[step]);
	if (outcome == WAIT) {
		return G_SOURCE_CONTINUE;
	}
	if (menu != NULL) {
		test_probe_close_menu ();
	}
	step++;
	waited = 0;
	if (outcome == END || step == (list_mode ? G_N_ELEMENTS (steps) : ICON_STEPS)) {
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	if (g_getenv ("NEMO_MENU_VIEW") == NULL || g_getenv ("NEMO_MENU_FOLDER") == NULL) {
		return;
	}
	folder_name = g_strdup (g_getenv ("NEMO_MENU_FOLDER"));
	list_mode = g_strcmp0 (g_getenv ("NEMO_MENU_VIEW"), "list-view") == 0;
	out = test_probe_open ("NEMO_MENU_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
