/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tooltip-focus-probe.c - hovers each kind of tooltip with the
   window focused and then with another program focused, from inside the
   program.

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

/* Preloaded into the real program by test-nemo-tooltip-focus. Once the
 * window shows $NEMO_TIP_FOLDER it takes the focus and moves the pointer over
 * a toolbar button, a place, an icon and, in the list view, a row. Each has to
 * show its tooltip. Then it starts $NEMO_TIP_THIEF, another program that
 * takes the focus, and the tooltip up has to go, and none of the 4 may show.
 * One "ok" or "FAIL" line per check goes to $NEMO_TIP_OUT, and "done" at the
 * end.
 *
 * No symbol of the program is used. */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gtk/gtk.h>
#include <eel/eel-canvas.h>

#include "test-probe-icons.h"
#include "test-probe-view.h"
#include "test-probe.h"

/* Long enough for the first tooltip's delay, with room to spare. */
#define HOVER_TICKS 15
/* A tip that should show gets this long on a loaded box, hovered again each HOVER_TICKS. */
#define SHOW_TICKS  (HOVER_TICKS * 6)

typedef enum {
	TIP_BUTTON,
	TIP_PLACE,
	TIP_ICON,
	TIP_ROW,
} Tip;

static FILE       *out;
static char       *folder_name;
static char       *thief;
static GPid        thief_pid;
static GtkWidget  *window;
static int         waited;
static int         step;
static int         step_at;
static int         asks;

static void
report (gboolean passed, const char *what)
{
	test_probe_report (out, passed, what);
}

/* The first button on screen that has a tooltip of its own, or NULL. */
static void
button_with_tip (GtkWidget *widget, gpointer data)
{
	GtkWidget **found = data;

	if (*found != NULL) {
		return;
	}
	if (GTK_IS_BUTTON (widget) && gtk_widget_get_mapped (widget)) {
		g_autofree char *text = gtk_widget_get_tooltip_text (widget);

		if (text != NULL && *text != '\0') {
			*found = widget;
			return;
		}
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), button_with_tip, data);
	}
}

static gboolean
tooltip_showing (void)
{
	GList *toplevels, *l;
	gboolean showing = FALSE;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL; l = l->next) {
		if (gtk_window_get_type_hint (l->data) == GDK_WINDOW_TYPE_HINT_TOOLTIP &&
		    gtk_widget_get_mapped (l->data)) {
			showing = TRUE;
		}
	}
	g_list_free (toplevels);
	return showing;
}

static void
warp_to (GtkWidget *widget, int x, int y)
{
	GdkDisplay *display = gtk_widget_get_display (widget);
	GdkDevice *pointer = gdk_seat_get_pointer (gdk_display_get_default_seat (display));
	GtkWidget *toplevel = gtk_widget_get_toplevel (widget);
	int top_x, top_y, wx = 0, wy = 0;

	gdk_window_get_origin (gtk_widget_get_window (toplevel), &top_x, &top_y);
	gtk_widget_translate_coordinates (widget, toplevel, x, y, &wx, &wy);
	gdk_device_warp (pointer, gtk_widget_get_screen (widget), top_x + wx, top_y + wy);
}

static gboolean
tree_row_point (GtkTreeView *tree, const char *path_text, int *x, int *y)
{
	GtkTreePath *path = gtk_tree_path_new_from_string (path_text);
	GdkRectangle area;

	gtk_tree_view_get_background_area (tree, path, NULL, &area);
	gtk_tree_path_free (path);
	if (area.height <= 0) {
		return FALSE;
	}
	gtk_tree_view_convert_bin_window_to_widget_coords (tree, area.x + 40, area.y + area.height / 2, x, y);
	return TRUE;
}

/* Each gives the widget to point at and the place in it, or NULL when there's none. */

static GtkWidget *
button_point (int *x, int *y)
{
	GtkWidget *toolbar = test_probe_find (window, "GtkToolbar", TRUE);
	GtkWidget *button = NULL;

	if (toolbar != NULL) {
		button_with_tip (toolbar, &button);
	}
	if (button != NULL) {
		*x = gtk_widget_get_allocated_width (button) / 2;
		*y = gtk_widget_get_allocated_height (button) / 2;
	}
	return button;
}

/* The first place under the first heading. */
static GtkWidget *
place_point (int *x, int *y)
{
	GtkWidget *side = test_probe_find (window, "NemoPlacesSidebar", TRUE);
	GtkWidget *places = side != NULL ? test_probe_find (side, "GtkTreeView", TRUE) : NULL;

	return places != NULL && tree_row_point (GTK_TREE_VIEW (places), "0:0", x, y) ? places : NULL;
}

static GtkWidget *
icon_point (int *x, int *y)
{
	GtkWidget *pane = test_probe_view (window, FALSE);
	EelCanvasItem *item = pane != NULL ? test_probe_icon_item (pane, 0) : NULL;

	if (item == NULL) {
		return NULL;
	}
	*x = (int) ((item->x1 + item->x2) / 2) - (int) gtk_adjustment_get_value (gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (pane)));
	*y = (int) (item->y1 + (item->y2 - item->y1) / 3) - (int) gtk_adjustment_get_value (gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (pane)));
	return pane;
}

static GtkWidget *
row_point (int *x, int *y)
{
	GtkWidget *list = test_probe_view (window, TRUE);

	return list != NULL && tree_row_point (GTK_TREE_VIEW (list), "0", x, y) ? list : NULL;
}

/* By Tip. */
static const struct {
	const char *name;
	GtkWidget *(*point) (int *x, int *y);
} tips[] = {
	{ "a toolbar button", button_point },
	{ "a place", place_point },
	{ "an icon", icon_point },
	{ "a list row", row_point },
};

/* Puts the pointer over the thing, or says why not. */
static void
hover (Tip tip)
{
	int x = 0, y = 0;
	GtkWidget *widget = tips[tip].point (&x, &y);

	if (widget == NULL) {
		g_autofree char *line = g_strdup_printf ("found %s to point at", tips[tip].name);

		report (FALSE, line);
		return;
	}

	/* From one side then the other, so it is a move GTK sees. */
	warp_to (widget, x - 2, y);
	warp_to (widget, x, y);
}

static void
check_tip (Tip tip, gboolean focused)
{
	char *line;

	if (focused) {
		line = g_strdup_printf ("%s shows its tooltip with the window focused", tips[tip].name);
		report (tooltip_showing (), line);
	} else {
		line = g_strdup_printf ("%s shows no tooltip with another program focused", tips[tip].name);
		report (!tooltip_showing (), line);
	}
	g_free (line);
}

/* Showing, or out of time. Hovers again now and then in case a re-layout moved the thing. */
static gboolean
shown_yet (Tip tip, int since)
{
	if (since < HOVER_TICKS) {
		return FALSE;
	}
	if (tooltip_showing () || since >= SHOW_TICKS) {
		return TRUE;
	}
	if (since % HOVER_TICKS == 0) {
		hover (tip);
	}
	return FALSE;
}

static gboolean
list_has_rows (void)
{
	int x, y;

	return row_point (&x, &y) != NULL;
}

static void
stop_thief (void)
{
	if (thief_pid > 0) {
		kill (thief_pid, SIGTERM);
		g_spawn_close_pid (thief_pid);
		thief_pid = 0;
	}
}

static void
finish (void)
{
	stop_thief ();
	test_probe_finish (out);
}

static gboolean
start_thief (void)
{
	char *argv[] = { thief, (char *) "--thief", NULL };
	GError *error = NULL;

	if (!g_spawn_async (NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, &thief_pid, &error)) {
		report (FALSE, error->message);
		g_clear_error (&error);
		return FALSE;
	}
	return TRUE;
}

/* The steps, in order. Each waits for the one before to settle. */
enum {
	WAIT_WINDOW,
	TAKE_FOCUS,
	FOCUSED_BUTTON,
	FOCUSED_PLACE,
	FOCUSED_ICON,
	TO_LIST,
	FOCUSED_ROW,
	STEAL,
	STOLEN,
	UNFOCUSED_ROW,
	UNFOCUSED_BUTTON,
	UNFOCUSED_PLACE,
	TO_ICONS,
	UNFOCUSED_ICON,
	ALL_DONE,
};

static void
next_step (void)
{
	step++;
	step_at = waited;
}

/* Up to 80 seconds in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const char *title;
	int since = waited - step_at;
	GtkWidget *pane;

	if (++waited > test_probe_limit (800)) {
		report (FALSE, "the steps finished in time");
		finish ();
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case WAIT_WINDOW:
		window = test_probe_window ("NemoWindow");
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		pane = window != NULL ? test_probe_view (window, FALSE) : NULL;
		if (title == NULL || !g_str_has_prefix (title, folder_name) || pane == NULL || test_probe_item_count (pane) < 3) {
			return G_SOURCE_CONTINUE;
		}
		next_step ();
		break;
	case TAKE_FOCUS:
		/* With no window manager one ask can be lost, so ask until it takes. */
		if (!gtk_window_is_active (GTK_WINDOW (window))) {
			if (++asks > 50) {
				report (FALSE, "the window took the focus");
				finish ();
				return G_SOURCE_REMOVE;
			}
			gdk_window_focus (gtk_widget_get_window (window), GDK_CURRENT_TIME);
			return G_SOURCE_CONTINUE;
		}
		if (since < 10) {
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "the window took the focus");
		hover (TIP_BUTTON);
		next_step ();
		break;
	case FOCUSED_BUTTON:
	case FOCUSED_PLACE:
	case FOCUSED_ICON:
		if (!shown_yet (TIP_BUTTON + (step - FOCUSED_BUTTON), since)) {
			return G_SOURCE_CONTINUE;
		}
		check_tip (TIP_BUTTON + (step - FOCUSED_BUTTON), TRUE);
		if (step != FOCUSED_ICON) {
			hover (TIP_BUTTON + (step - FOCUSED_BUTTON) + 1);
		}
		next_step ();
		break;
	case TO_LIST:
		if (since == 1) {
			gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_1, GDK_CONTROL_MASK);
		}
		/* The list can take a while to fill when the box is busy. */
		if (since < 20 || (!list_has_rows () && since < 150)) {
			return G_SOURCE_CONTINUE;
		}
		hover (TIP_ROW);
		next_step ();
		break;
	case FOCUSED_ROW:
		if (!shown_yet (TIP_ROW, since)) {
			return G_SOURCE_CONTINUE;
		}
		check_tip (TIP_ROW, TRUE);
		if (!start_thief ()) {
			finish ();
			return G_SOURCE_REMOVE;
		}
		next_step ();
		break;
	case STEAL:
		if (gtk_window_is_active (GTK_WINDOW (window))) {
			if (since > 100) {
				report (FALSE, "another program took the focus");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "another program took the focus");
		next_step ();
		break;
	case STOLEN:
		if (since < 5) {
			return G_SOURCE_CONTINUE;
		}
		report (!tooltip_showing (), "the tooltip up went when the focus left");
		hover (TIP_ROW);
		next_step ();
		break;
	case UNFOCUSED_ROW:
	case UNFOCUSED_BUTTON:
		if (since < HOVER_TICKS) {
			return G_SOURCE_CONTINUE;
		}
		check_tip (step == UNFOCUSED_ROW ? TIP_ROW : TIP_BUTTON, FALSE);
		hover (step == UNFOCUSED_ROW ? TIP_BUTTON : TIP_PLACE);
		next_step ();
		break;
	case UNFOCUSED_PLACE:
		if (since < HOVER_TICKS) {
			return G_SOURCE_CONTINUE;
		}
		check_tip (TIP_PLACE, FALSE);
		next_step ();
		break;
	case TO_ICONS:
		if (since == 1) {
			gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_3, GDK_CONTROL_MASK);
		}
		if (since < 20) {
			return G_SOURCE_CONTINUE;
		}
		hover (TIP_ICON);
		next_step ();
		break;
	case UNFOCUSED_ICON:
		if (since < HOVER_TICKS) {
			return G_SOURCE_CONTINUE;
		}
		check_tip (TIP_ICON, FALSE);
		report (!gtk_window_is_active (GTK_WINDOW (window)), "the other program kept the focus throughout");
		next_step ();
		break;
	default:
		finish ();
		return G_SOURCE_REMOVE;
	}

	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	folder_name = g_strdup (g_getenv ("NEMO_TIP_FOLDER"));
	thief = g_strdup (g_getenv ("NEMO_TIP_THIEF"));
	if (folder_name == NULL || thief == NULL) {
		return;
	}
	out = test_probe_open ("NEMO_TIP_OUT");
	if (out != NULL) {
		g_timeout_add (100, tick, NULL);
	}
}
