/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-long-press-probe.c - holds the left button down in a folder view
   and a side pane from inside the program, and checks the menu it opens.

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

/* Preloaded into the real program by test-nemo-long-press. Once the window
 * shows $NEMO_HOLD_FOLDER, it presses, holds, and lets go in the folder view
 * named by $NEMO_HOLD_VIEW, then in the side pane: Places beside the list
 * view, the folder tree beside the others. The button goes through the X
 * server, since the long press asks it whether the button is still down,
 * and the menu takes the pointer as it would for a person. One "ok" or
 * "FAIL" line per check goes to $NEMO_HOLD_OUT, and "done" at the end. */

#include <string.h>

#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/extensions/XTest.h>

#include "test-probe-icons.h"
#include "test-probe-view.h"
#include "test-probe.h"

typedef struct {
	double x, y;
} Spot;

static FILE           *out;
static char           *folder_name;
static gboolean        list_mode;
static gboolean        compact_mode;
static GtkWidget      *window;
static GtkWidget      *pane;
static GdkWindow      *bin;
static Display        *xdisplay;
static Spot            here;	/* where the press goes */
static Spot            there;	/* and what it moves to */
static guint           step;	/* in the table of them, once the folder shows */
static int             part;	/* of the step */
static int             ticks;
static gint64          part_start;
static int             drags;
static GdkDragContext *drag_context;
static gboolean        finished;
static gboolean        held;

static void
report (gboolean passed, const char *what)
{
	test_probe_report (out, passed, what);
}

static void
finish (void)
{
	test_probe_finish (out);
	finished = TRUE;
}

static void
pointer_to (GdkWindow *window_for, double x, double y)
{
	int origin_x, origin_y;

	gdk_window_get_origin (window_for, &origin_x, &origin_y);
	XTestFakeMotionEvent (xdisplay, -1, origin_x + (int) x, origin_y + (int) y, CurrentTime);
	XFlush (xdisplay);
}

/* Quarters of the way from here to there, forward or back. */
static void
move_in_steps (int from, int to)
{
	int i;

	for (i = from; ; i += from < to ? 1 : -1) {
		pointer_to (bin, here.x + (there.x - here.x) * i / 4, here.y + (there.y - here.y) * i / 4);
		if (i == to) {
			break;
		}
	}
}

static void
button (gboolean down)
{
	XTestFakeButtonEvent (xdisplay, 1, down, CurrentTime);
	XFlush (xdisplay);
	held = down;
}

static void
press_here (void)
{
	pointer_to (bin, here.x, here.y);
	button (TRUE);
}

/* Whether this part has had that long. */
static gboolean
waited (int ms)
{
	return g_get_monotonic_time () - part_start >= ms * G_TIME_SPAN_MILLISECOND;
}

static void
set_long_press_time (int ms)
{
	g_object_set (gtk_widget_get_settings (window), "gtk-long-press-time", ms, NULL);
}

static void
drag_begin_cb (G_GNUC_UNUSED GtkWidget *widget, GdkDragContext *context, G_GNUC_UNUSED gpointer data)
{
	drags++;
	g_set_object (&drag_context, context);
}

static void
check_selection (const char *want, const char *what)
{
	g_autofree char *got = test_probe_selection (pane);
	g_autofree char *line = g_strdup_printf ("%s (selected %s, want %s)", what, got, want);

	report (strcmp (got, want) == 0, line);
}

/* On the name, where a second slow click renames. */
static void
item_spot (int item, Spot *spot)
{
	double left = 0, top = 0;

	if (list_mode) {
		GtkTreePath *path = gtk_tree_path_new_from_indices (item, -1);
		GdkRectangle cell;

		/* The name is the expander column. Under Nemo Anywhere the first
		   column is the checkmarks. */
		gtk_tree_view_get_cell_area (GTK_TREE_VIEW (pane), path,
					     gtk_tree_view_get_expander_column (GTK_TREE_VIEW (pane)), &cell);
		gtk_tree_path_free (path);
		spot->x = cell.x + cell.width / 2;
		spot->y = cell.y + cell.height / 2;
	} else {
		AtkObject *child = atk_object_ref_accessible_child (gtk_widget_get_accessible (pane), item);
		EelCanvasItem *canvas_item = (EelCanvasItem *)
			atk_gobject_accessible_get_object (ATK_GOBJECT_ACCESSIBLE (child));

		if (compact_mode) {
			spot->x = canvas_item->x2 - 10;
			spot->y = (canvas_item->y1 + canvas_item->y2) / 2;
		} else {
			spot->x = (canvas_item->x1 + canvas_item->x2) / 2;
			spot->y = canvas_item->y2 - 6;
		}
		g_object_unref (child);
	}

	/* The button goes to whatever is under the pointer. */
	if (!list_mode) {
		left = gtk_adjustment_get_value (gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (pane)));
		top = gtk_adjustment_get_value (gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (pane)));
	}
	if (spot->x < left || spot->x >= left + gtk_widget_get_allocated_width (pane) ||
	    spot->y < top || spot->y >= top + gtk_widget_get_allocated_height (pane)) {
		report (FALSE, "the item pressed is in sight");
	}
}

/* Clear of every item: below the rows, or the spot in sight nearest to that one that no icon is near. */
static gboolean
blank_spot (const Spot *near_to, Spot *spot)
{
	GtkTreePath *path;
	GdkRectangle area;

	if (!list_mode) {
		return test_probe_icon_blank (pane, 12, near_to->x, near_to->y, &spot->x, &spot->y);
	}

	path = gtk_tree_path_new_from_indices (test_probe_item_count (pane) - 1, -1);
	gtk_tree_view_get_background_area (GTK_TREE_VIEW (pane), path, NULL, &area);
	gtk_tree_path_free (path);
	spot->x = 40;
	spot->y = area.y + area.height + 30;
	return spot->y < gdk_window_get_height (bin);
}

static gboolean
renaming (void)
{
	GtkWidget *focus = gtk_window_get_focus (GTK_WINDOW (window));

	return focus != NULL && (GTK_IS_EDITABLE (focus) || test_probe_is_a (focus, "EelEditableLabel"));
}

static gboolean
title_unchanged (void)
{
	const char *title = gtk_window_get_title (GTK_WINDOW (window));

	return title != NULL && g_str_has_prefix (title, folder_name);
}

static gboolean
watch_pane (void)
{
	pane = test_probe_view (window, list_mode);
	if (pane == NULL) {
		return FALSE;
	}
	bin = list_mode ? gtk_tree_view_get_bin_window (GTK_TREE_VIEW (pane))
			: gtk_layout_get_bin_window (GTK_LAYOUT (pane));
	g_signal_connect (pane, "drag-begin", G_CALLBACK (drag_begin_cb), NULL);
	return TRUE;
}

static GtkTreeView *
side_tree (void)
{
	GtkWidget *side = test_probe_find (window, list_mode ? "NemoPlacesSidebar" : "FMTreeView", TRUE);
	GtkWidget *tree = side != NULL ? test_probe_find (side, "GtkTreeView", TRUE) : NULL;

	return GTK_IS_TREE_VIEW (tree) ? GTK_TREE_VIEW (tree) : NULL;
}

static const int none[] = { -1 };
static const int second_to_fourth[] = { 1, 2, 3, -1 };
static const int sixth[] = { 5, -1 };

/* What a part of a step came to. WAIT has it called again on the next tick. */
typedef enum { WAIT, NEXT, END } Outcome;

/* A selection of 3, held on the middle one. */
static Outcome
hold_selected (void)
{
	switch (part) {
	case 0:
		set_long_press_time (2000);
		test_probe_select_items (pane, second_to_fourth);
		item_spot (2, &here);
		press_here ();
		return NEXT;
	case 1:
		if (!waited (700)) {
			return WAIT;
		}
		report (test_probe_shown_menu () == NULL, "no menu yet at 700 ms, with GTK's long-press time set to 2 s");
		return NEXT;
	case 2:
		if (test_probe_shown_menu () == NULL) {
			return WAIT;
		}
		report (TRUE, "a long press on a selected item opens the menu while the button is down");
		check_selection ("1,2,3", "and the selection is all 3");
		set_long_press_time (500);
		button (FALSE);
		return NEXT;
	default:
		if (!waited (800)) {
			return WAIT;
		}
		report (test_probe_shown_menu () != NULL, "the menu stays up after the release");
		check_selection ("1,2,3", "and the release leaves all 3 selected");
		test_probe_close_menu ();
		return NEXT;
	}
}

/* A second, slow click on a selected item's name, held. Let go at once, it would rename. */
static Outcome
hold_second_click (void)
{
	switch (part) {
	case 0:
		test_probe_select_items (pane, sixth);
		item_spot (5, &here);
		press_here ();
		button (FALSE);
		return NEXT;
	case 1:
		if (!waited (700)) {
			return WAIT;
		}
		button (TRUE);
		return NEXT;
	case 2:
		return test_probe_shown_menu () != NULL ? NEXT : WAIT;
	case 3:
		/* Past the half second in which GTK keeps a menu up on any release. */
		if (!waited (800)) {
			return WAIT;
		}
		button (FALSE);
		return NEXT;
	default:
		if (!waited (700)) {
			return WAIT;
		}
		report (test_probe_shown_menu () != NULL && !renaming (), "a long press as the second slow click, let go late, keeps its menu up and starts no rename");
		check_selection ("5", "and keeps the item selected");
		report (title_unchanged (), "and opens nothing");
		test_probe_close_menu ();
		return NEXT;
	}
}

/* A quick click still only selects, and nothing is left over from the press the menu took. */
static Outcome
quick_click (void)
{
	switch (part) {
	case 0:
		item_spot (7, &here);
		press_here ();
		button (FALSE);
		return NEXT;
	default:
		if (!waited (1000)) {
			return WAIT;
		}
		report (test_probe_shown_menu () == NULL, "a quick click opens no menu");
		check_selection ("7", "and selects the item clicked");
		return NEXT;
	}
}

/* Empty space. The bands after it go from the same spot to the same item. */
static Outcome
hold_blank (void)
{
	switch (part) {
	case 0:
		item_spot (7, &there);
		if (!blank_spot (&there, &here)) {
			report (FALSE, "there is an empty spot");
			return END;
		}
		press_here ();
		return NEXT;
	case 1:
		if (test_probe_shown_menu () == NULL) {
			return WAIT;
		}
		report (TRUE, "a long press on empty space opens a menu");
		check_selection ("", "and nothing is selected");
		button (FALSE);
		return NEXT;
	default:
		if (!waited (800)) {
			return WAIT;
		}
		report (test_probe_shown_menu () != NULL, "and it stays up after the release");
		test_probe_close_menu ();
		return NEXT;
	}
}

/* A band, held still once it has started. */
static Outcome
hold_band (void)
{
	switch (part) {
	case 0:
		test_probe_select_items (pane, none);
		press_here ();
		move_in_steps (1, 4);
		return NEXT;
	default:
		if (!waited (1500)) {
			return WAIT;
		}
		report (test_probe_shown_menu () == NULL, "a band held still opens no menu");
		report (test_probe_is_selected (pane, 7), "and selects what it covers");
		button (FALSE);
		return NEXT;
	}
}

/* Out and back before the long-press time is up, then held. */
static Outcome
band_out_and_back (void)
{
	switch (part) {
	case 0:
		if (!waited (500)) {
			return WAIT;
		}
		press_here ();
		move_in_steps (1, 4);
		return NEXT;
	case 1:
		/* GTK folds motion it hasn't read yet into the last one, so the
		   way out has to be read before the way back. */
		if (!waited (200)) {
			return WAIT;
		}
		move_in_steps (3, 0);
		return NEXT;
	default:
		if (!waited (1500)) {
			return WAIT;
		}
		report (test_probe_shown_menu () == NULL, "nor does one that goes out and comes back first");
		button (FALSE);
		return NEXT;
	}
}

/* A file drag, held still. */
static Outcome
hold_drag (void)
{
	switch (part) {
	case 0:
		if (!waited (500)) {
			return WAIT;
		}
		test_probe_select_items (pane, none);
		drags = 0;
		item_spot (1, &here);
		item_spot (4, &there);
		press_here ();
		move_in_steps (1, 4);
		return NEXT;
	default:
		if (drag_context != NULL) {
			gtk_drag_cancel (drag_context);
			g_clear_object (&drag_context);
		}
		if (!waited (1500)) {
			return WAIT;
		}
		report (drags == 1, "a press that moves drags files");
		report (test_probe_shown_menu () == NULL, "and opens no menu, held still after");
		button (FALSE);
		return NEXT;
	}
}

static Outcome
hold_side_pane (void)
{
	GtkTreeView *tree;
	GtkTreePath *path;
	GdkRectangle area;

	switch (part) {
	case 0:
		if (!waited (500)) {
			return WAIT;
		}
		test_probe_close_menu ();
		tree = side_tree ();
		if (tree == NULL) {
			report (FALSE, list_mode ? "Places is showing" : "the tree pane is showing");
			return END;
		}
		path = list_mode ? gtk_tree_path_new_from_indices (0, 0, -1)
				 : gtk_tree_path_new_from_indices (0, -1);
		gtk_tree_view_get_background_area (tree, path, NULL, &area);
		gtk_tree_path_free (path);
		pointer_to (gtk_tree_view_get_bin_window (tree), 30, area.y + area.height / 2);
		button (TRUE);
		return NEXT;
	case 1:
		if (test_probe_shown_menu () == NULL) {
			return WAIT;
		}
		report (TRUE, list_mode ? "a long press on a Places row opens its menu"
					: "a long press on a tree row opens its menu");
		button (FALSE);
		return NEXT;
	default:
		if (!waited (800)) {
			return WAIT;
		}
		report (test_probe_shown_menu () != NULL, "and it stays up after the release");
		/* Places opens a row when the button comes up. */
		if (list_mode) {
			report (title_unchanged (), "and the release opens nothing");
		}
		test_probe_close_menu ();
		return NEXT;
	}
}

/* One script for all the views, so they can't drift apart. No 2 presses in a row hit one item quickly enough to be a double click. */
static const struct {
	const char *name;
	Outcome   (*run) (void);
	int         parts;
} steps[] = {
	{ "hold_selected", hold_selected, 4 },
	{ "hold_second_click", hold_second_click, 5 },
	{ "quick_click", quick_click, 2 },
	{ "hold_blank", hold_blank, 3 },
	{ "hold_band", hold_band, 2 },
	{ "band_out_and_back", band_out_and_back, 3 },
	{ "hold_drag", hold_drag, 2 },
	{ "hold_side_pane", hold_side_pane, 3 },
};

/* Icons are placed a moment after they are listed, so it's ready once the folder has shown for a second. */
static gboolean
folder_ready (void)
{
	const char *title;

	window = test_probe_window ("NemoWindow");
	title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
	if (title == NULL || !g_str_has_prefix (title, folder_name) ||
	    (pane == NULL && !watch_pane ()) || test_probe_item_count (pane) < 8) {
		part_start = g_get_monotonic_time ();
		return FALSE;
	}

	return waited (1000);
}

static gboolean
give_up (void)
{
	g_autofree char *line = xdisplay == NULL ? g_strdup ("timed out before the folder was ready") : g_strdup_printf ("timed out at %s, part %d", steps[step].name, part);

	report (FALSE, line);
	if (held) {
		button (FALSE);
	}
	test_probe_close_menu ();
	finish ();
	return G_SOURCE_REMOVE;
}

/* Up to 60 seconds in all, and 10 for a part. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	Outcome outcome;

	if (finished) {
		return G_SOURCE_REMOVE;
	}
	if (++ticks > test_probe_limit (600)) {
		return give_up ();
	}

	if (xdisplay == NULL) {
		if (folder_ready ()) {
			xdisplay = GDK_DISPLAY_XDISPLAY (gtk_widget_get_display (window));
			gtk_widget_grab_focus (pane);
			part_start = g_get_monotonic_time ();
		}
		return G_SOURCE_CONTINUE;
	}
	if (waited (test_probe_limit (10000))) {
		return give_up ();
	}
	if (test_probe_shown_menu () == NULL && test_probe_grab_held (window, held)) {
		return G_SOURCE_CONTINUE;
	}

	outcome = steps[step].run ();
	if (outcome == WAIT) {
		return G_SOURCE_CONTINUE;
	}
	part_start = g_get_monotonic_time ();
	if (++part == steps[step].parts) {
		part = 0;
		step++;
	}
	if (outcome == END || step == G_N_ELEMENTS (steps)) {
		finish ();
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *view = g_getenv ("NEMO_HOLD_VIEW");

	if (view == NULL || g_getenv ("NEMO_HOLD_FOLDER") == NULL) {
		return;
	}
	folder_name = g_strdup (g_getenv ("NEMO_HOLD_FOLDER"));
	list_mode = g_strcmp0 (view, "list-view") == 0;
	compact_mode = g_strcmp0 (view, "compact-view") == 0;
	out = test_probe_open ("NEMO_HOLD_OUT");
	if (out == NULL) {
		return;
	}
	part_start = g_get_monotonic_time ();
	g_timeout_add (100, tick, NULL);
}
