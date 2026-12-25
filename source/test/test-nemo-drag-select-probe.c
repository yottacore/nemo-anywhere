/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-drag-select-probe.c - presses and drags in a folder view from
   inside the program and reports whether each one dragged files or a band.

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

/* Preloaded into the real program by test-nemo-drag-select. Once the window
 * shows $NEMO_DRAG_FOLDER, it presses and drags in the folder view named by
 * $NEMO_DRAG_VIEW, through GTK's own event path, or through XTest for the
 * few that need real input, and checks what each did to
 * the selection, whether a file drag began, and when a menu opened. In the
 * list view it also right-clicks a Places row, and in the others a row of the
 * tree pane. Each list view check under Nemo Anywhere, and each icon view
 * check, also looks at the checkmarks. One "ok" or "FAIL" line per check goes to $NEMO_DRAG_OUT, and
 * "done" at the end. Every file drag is canceled, so nothing moves. */

#include <dlfcn.h>
#include <string.h>

#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#endif
#include <eel/eel-canvas.h>

#include "test-probe-view.h"
#include "test-probe.h"

#define BUTTON_MASK(b) (GDK_BUTTON1_MASK << ((b) - 1))

static FILE           *out;
static char           *folder_name;
static gboolean        list_mode;
static gboolean        classic;
static gboolean        anywhere;
static int             drag_part;	/* of the step, for one that takes some ticks */
static GtkWidget      *window;
static GtkWidget      *pane;
static GdkWindow      *bin;
static int             step;
static int             waited;
static int             ticks;
static int             drags;
static gboolean        dragging;
static int             bands;
static GdkDragContext *drag_context;
static guint           held;
static guint32         stamp;
#ifdef GDK_WINDOWING_X11
/* XTest, looked up at run time so the probe builds without its headers. */
static int           (*fake_motion) (Display *, int, int, int, unsigned long);
static int           (*fake_button) (Display *, unsigned int, Bool, unsigned long);
#endif
static gboolean        finished;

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
close_menu (void)
{
	GtkWidget *menu = test_probe_shown_menu ();

	if (menu != NULL) {
		gtk_menu_shell_deactivate (GTK_MENU_SHELL (menu));
	}
}

/* The pointer goes where each event says too, since the icon view's band
   reads where the pointer is. */
static void
send (GdkWindow *window_for, GdkEventType type, guint button, double x, double y, guint state)
{
	GdkSeat *seat = gdk_display_get_default_seat (gdk_window_get_display (window_for));
	GdkEvent *event = gdk_event_new (type);
	int origin_x, origin_y;

	gdk_window_get_origin (window_for, &origin_x, &origin_y);
	gdk_device_warp (gdk_seat_get_pointer (seat), gdk_window_get_screen (window_for),
			 origin_x + (int) x, origin_y + (int) y);
	stamp += 20;
	if (type == GDK_MOTION_NOTIFY) {
		event->motion.window = g_object_ref (window_for);
		event->motion.time = stamp;
		event->motion.x = x;
		event->motion.y = y;
		event->motion.x_root = origin_x + x;
		event->motion.y_root = origin_y + y;
		event->motion.state = state;
	} else {
		event->button.window = g_object_ref (window_for);
		event->button.time = stamp;
		event->button.x = x;
		event->button.y = y;
		event->button.x_root = origin_x + x;
		event->button.y_root = origin_y + y;
		event->button.button = button;
		event->button.state = state;
	}
	gdk_event_set_device (event, gdk_seat_get_pointer (seat));
	if (type == GDK_BUTTON_PRESS) {
		held |= BUTTON_MASK (button);
	} else if (type == GDK_BUTTON_RELEASE) {
		held &= ~BUTTON_MASK (button);
	}
	gtk_main_do_event (event);
	gdk_event_free (event);
}

/* GDK keeps a closed menu's grab on record until the X server has processed
   the ungrab, and until then GTK sends each click to the menu's window, not
   the view (#2026102413432024). A band's grab lasts while the button is down
   from one step to the next and sends nothing elsewhere, so it is left alone
   (#2026102507531487). */
static gboolean
grab_held (void)
{
	GdkDisplay *display = gtk_widget_get_display (window);
	GdkSeat *seat = gdk_display_get_default_seat (display);

	return gtk_grab_get_current () != NULL ||
	       (held == 0 &&
		(gdk_display_device_is_grabbed (display, gdk_seat_get_pointer (seat)) ||
		 gdk_display_device_is_grabbed (display, gdk_seat_get_keyboard (seat))));
}

/* The icon view sends a press to the item the pointer last moved over, as
   it always has by then, so the pointer gets there first. */
static void
press (GdkWindow *window_for, guint button, double x, double y, guint modifiers)
{
	send (window_for, GDK_MOTION_NOTIFY, 0, x, y, modifiers);
	send (window_for, GDK_BUTTON_PRESS, button, x, y, modifiers);
}

/* Press, then move well past the drag threshold in a few steps. The button
   stays down. */
static void
press_and_move (GdkWindow *window_for, guint button, guint modifiers,
		double x0, double y0, double x1, double y1)
{
	int i;

	drags = 0;
	bands = 0;
	close_menu ();
	press (window_for, button, x0, y0, modifiers);
	for (i = 1; i <= 4; i++) {
		send (window_for, GDK_MOTION_NOTIFY, 0, x0 + (x1 - x0) * i / 4, y0 + (y1 - y0) * i / 4,
		      modifiers | BUTTON_MASK (button));
	}
}

static void
release (GdkWindow *window_for, guint button, guint modifiers, double x, double y)
{
	send (window_for, GDK_BUTTON_RELEASE, button, x, y, modifiers | BUTTON_MASK (button));
	if (drag_context != NULL) {
		gtk_drag_cancel (drag_context);
		g_clear_object (&drag_context);
	}
}

/* The same drag through the X server, a step per tick, for what only real
   input shows: GDK's own grab and crossing events (#2026112610132091).
   FALSE until it's done, and TRUE at once without XTest, with no drag made,
   which is a failure said once, or the steps after it pass on nothing. */
static gboolean
x_drag (G_GNUC_UNUSED guint button, G_GNUC_UNUSED double x0, G_GNUC_UNUSED double y0, G_GNUC_UNUSED double x1, G_GNUC_UNUSED double y1)
{
#ifdef GDK_WINDOWING_X11
	static gboolean tried;
	GdkDisplay *display = gdk_window_get_display (bin);
	Display *xdisplay;
	int origin_x, origin_y, part = drag_part++;
	void *lib;

	if (!tried) {
		tried = TRUE;
		lib = GDK_IS_X11_DISPLAY (display) ? dlopen ("libXtst.so.6", RTLD_NOW) : NULL;
		if (lib != NULL) {
			*(void **) &fake_motion = dlsym (lib, "XTestFakeMotionEvent");
			*(void **) &fake_button = dlsym (lib, "XTestFakeButtonEvent");
		}
	}
	if (fake_motion == NULL || fake_button == NULL) {
		static gboolean said;

		if (!said) {
			report (FALSE, "XTest is there for the real-input drags");
			said = TRUE;
		}
		return TRUE;
	}

	xdisplay = GDK_DISPLAY_XDISPLAY (display);
	gdk_window_get_origin (bin, &origin_x, &origin_y);
	if (part == 0) {
		drags = 0;
		bands = 0;
		close_menu ();
		fake_motion (xdisplay, -1, origin_x + (int) x0, origin_y + (int) y0, CurrentTime);
	} else if (part == 1) {
		fake_button (xdisplay, button, True, CurrentTime);
		held |= BUTTON_MASK (button);
	} else if (part <= 9) {
		fake_motion (xdisplay, -1, origin_x + (int) (x0 + (x1 - x0) * (part - 1) / 8),
			     origin_y + (int) (y0 + (y1 - y0) * (part - 1) / 8), CurrentTime);
	} else if (part == 10) {
		fake_button (xdisplay, button, False, CurrentTime);
		held &= ~BUTTON_MASK (button);
	} else {
		if (drag_context != NULL) {
			gtk_drag_cancel (drag_context);
			g_clear_object (&drag_context);
		}
		return TRUE;
	}
	gdk_display_flush (display);
	return FALSE;
#else
	return TRUE;
#endif
}

static void
drag_begin_cb (G_GNUC_UNUSED GtkWidget *widget, GdkDragContext *context, G_GNUC_UNUSED gpointer data)
{
	drags++;
	dragging = TRUE;
	g_set_object (&drag_context, context);
}

static void
drag_end_cb (void)
{
	dragging = FALSE;
}

static void
band_started_cb (void)
{
	bands++;
}

/* "1,3,4" */
static char *
selected_list (void)
{
	GString *list = g_string_new (NULL);
	int i;

	for (i = 0; i < test_probe_item_count (pane); i++) {
		if (test_probe_is_selected (pane, i)) {
			g_string_append_printf (list, "%s%d", list->len > 0 ? "," : "", i);
		}
	}
	return g_string_free (list, FALSE);
}

/* Nemo Anywhere's checkmarks are the list view's first column, the one with
   no column-id. */
static GtkTreeViewColumn *
checkmark_column (void)
{
	GtkTreeViewColumn *first = gtk_tree_view_get_column (GTK_TREE_VIEW (pane), 0);

	return first != NULL && g_object_get_data (G_OBJECT (first), "column-id") == NULL ? first : NULL;
}

/* The rows with a mark, as selected_list puts them. */
static char *
marked_list (void)
{
	GtkTreeViewColumn *column = checkmark_column ();
	GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (pane));
	GString *list = g_string_new (NULL);
	GtkTreeIter iter;
	GList *cells;
	int row = 0;

	if (column == NULL || model == NULL || !gtk_tree_model_get_iter_first (model, &iter)) {
		return g_string_free (list, FALSE);
	}
	cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (column));
	do {
		char *text = NULL;

		gtk_tree_view_column_cell_set_cell_data (column, model, &iter, FALSE, FALSE);
		g_object_get (cells->data, "text", &text, NULL);
		if (text != NULL && text[0] != '\0') {
			g_string_append_printf (list, "%s%d", list->len > 0 ? "," : "", row);
		}
		g_free (text);
		row++;
	} while (gtk_tree_model_iter_next (model, &iter));
	g_list_free (cells);
	return g_string_free (list, FALSE);
}

static EelCanvasItem *
canvas_item (int item)
{
	AtkObject *child = atk_object_ref_accessible_child (gtk_widget_get_accessible (pane), item);
	GObject *object = ATK_IS_GOBJECT_ACCESSIBLE (child) ?
		atk_gobject_accessible_get_object (ATK_GOBJECT_ACCESSIBLE (child)) : NULL;

	g_object_unref (child);
	return (EelCanvasItem *) object;
}

/* The icons with a mark, as selected_list puts them. */
static char *
icon_marked_list (void)
{
	GString *list = g_string_new (NULL);
	int i;

	for (i = 0; i < test_probe_item_count (pane); i++) {
		gboolean marked = FALSE;

		g_object_get (canvas_item (i), "dim-checkmark", &marked, NULL);
		if (marked) {
			g_string_append_printf (list, "%s%d", list->len > 0 ? "," : "", i);
		}
	}
	return g_string_free (list, FALSE);
}

/* Under Nemo Anywhere the marks are part of every check in all 3 views, and
   under the other models the icon and compact views have none. */
static char *
marks (void)
{
	if (list_mode) {
		return anywhere ? marked_list () : NULL;
	}
	return icon_marked_list ();
}

/* For a check that doesn't name the whole selection. */
static gboolean
marks_follow (void)
{
	char *got = selected_list ();
	char *marked = marks ();
	gboolean follow = marked == NULL || strcmp (marked, anywhere ? got : "") == 0;

	g_free (marked);
	g_free (got);
	return follow;
}

static void
check_selection (const char *want, const char *what)
{
	char *got = selected_list ();
	char *marked = marks ();
	char *line = marked != NULL ?
		g_strdup_printf ("%s (selected %s, marked %s, want %s)", what, got, marked, want) :
		g_strdup_printf ("%s (selected %s, want %s)", what, got, want);

	report (strcmp (got, want) == 0 &&
		(marked == NULL || strcmp (marked, anywhere ? got : "") == 0), line);
	g_free (line);
	g_free (marked);
	g_free (got);
}

/* The row the keyboard focus is on, or -1. */
static int
cursor_row (void)
{
	GtkTreePath *path = NULL;
	int row = -1;

	gtk_tree_view_get_cursor (GTK_TREE_VIEW (pane), &path, NULL);
	if (path != NULL) {
		row = gtk_tree_path_get_indices (path)[0];
		gtk_tree_path_free (path);
	}
	return row;
}

/* A row's middle, at x. */
static double
row_y (int row)
{
	GtkTreePath *path = gtk_tree_path_new_from_indices (row, -1);
	GdkRectangle area;

	gtk_tree_view_get_background_area (GTK_TREE_VIEW (pane), path, NULL, &area);
	gtk_tree_path_free (path);
	return area.y + area.height / 2;
}

/* Inside the Size column, left of its right-aligned text. */
static double
blank_x (void)
{
	GtkTreeView *tree_view = GTK_TREE_VIEW (pane);
	/* Nemo Anywhere's checkmarks come ahead of Name. */
	GtkTreeViewColumn *column = gtk_tree_view_get_column (tree_view, checkmark_column () != NULL ? 2 : 1);
	GtkTreePath *path = gtk_tree_path_new_from_indices (0, -1);
	GdkRectangle cell;

	gtk_tree_view_get_cell_area (tree_view, path, column, &cell);
	gtk_tree_path_free (path);
	return cell.x + 4;
}

/* The middle of the checkmark column. */
static double
checks_x (void)
{
	GtkTreePath *path = gtk_tree_path_new_from_indices (0, -1);
	GdkRectangle cell;

	gtk_tree_view_get_background_area (GTK_TREE_VIEW (pane), path, checkmark_column (), &cell);
	gtk_tree_path_free (path);
	return cell.x + cell.width / 2;
}

static void
icon_center (int item, double *x, double *y)
{
	EelCanvasItem *icon = canvas_item (item);

	g_assert (icon != NULL);
	*x = (icon->x1 + icon->x2) / 2;
	*y = (icon->y1 + icon->y2) / 2;
}

/* The spot in sight nearest to (near_x, near_y) that is clear of every icon. */
static gboolean
icon_blank (double near_x, double near_y, double *x, double *y)
{
	AtkObject *accessible = gtk_widget_get_accessible (pane);
	int n = atk_object_get_n_accessible_children (accessible);
	int left = (int) gtk_adjustment_get_value (gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (pane)));
	int top = (int) gtk_adjustment_get_value (gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (pane)));
	int width = gtk_widget_get_allocated_width (pane);
	int height = gtk_widget_get_allocated_height (pane);
	double best = -1;
	int px, py, i;

	for (py = top + 8; py < top + height - 8; py += 8) {
		for (px = left + 8; px < left + width - 8; px += 8) {
			gboolean clear = TRUE;
			double distance;

			for (i = 0; i < n && clear; i++) {
				AtkObject *child = atk_object_ref_accessible_child (accessible, i);
				EelCanvasItem *item = (EelCanvasItem *)
					atk_gobject_accessible_get_object (ATK_GOBJECT_ACCESSIBLE (child));

				clear = px < item->x1 - 8 || px > item->x2 + 8 ||
					py < item->y1 - 8 || py > item->y2 + 8;
				g_object_unref (child);
			}
			distance = (px - near_x) * (px - near_x) + (py - near_y) * (py - near_y);
			if (clear && (best < 0 || distance < best)) {
				best = distance;
				*x = px;
				*y = py;
			}
		}
	}

	return best >= 0;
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
	g_signal_connect (pane, "drag-end", G_CALLBACK (drag_end_cb), NULL);
	if (!list_mode) {
		g_signal_connect (pane, "band-select-started", G_CALLBACK (band_started_cb), NULL);
	}
	return TRUE;
}

/* The side pane's tree: Places in the list view run, the folder tree in
   the others. */
static GtkTreeView *
side_tree (void)
{
	GtkWidget *side = test_probe_find (window, list_mode ? "NemoPlacesSidebar" : "FMTreeView", TRUE);
	GtkWidget *tree = side != NULL ? test_probe_find (side, "GtkTreeView", TRUE) : NULL;

	return GTK_IS_TREE_VIEW (tree) ? GTK_TREE_VIEW (tree) : NULL;
}

static void
find_lists_cb (GtkWidget *widget, gpointer data)
{
	if (test_probe_is_a (widget, "NemoView") && gtk_widget_get_mapped (widget) &&
	    GTK_IS_TREE_VIEW (gtk_bin_get_child (GTK_BIN (widget)))) {
		*(GList **) data = g_list_append (*(GList **) data, gtk_bin_get_child (GTK_BIN (widget)));
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_lists_cb, data);
	}
}

/* The list in the other pane, once there are 2. */
static GtkWidget *
other_list (void)
{
	GList *lists = NULL, *l;
	GtkWidget *other = NULL;

	find_lists_cb (window, &lists);
	for (l = lists; l != NULL; l = l->next) {
		if (l->data != pane) {
			other = l->data;
		}
	}
	g_list_free (lists);
	return other;
}

static gboolean
pane_is_active (GtkWidget *widget)
{
	GtkWidget *window_pane = gtk_widget_get_ancestor (widget, g_type_from_name ("NemoWindowPane"));

	return window_pane != NULL &&
	       !gtk_style_context_has_class (gtk_widget_get_style_context (window_pane),
					     "nemo-inactive-pane");
}

/* The side pane's first real row, which in Places is under a heading. */
static double
side_row_y (GtkTreeView *tree)
{
	GtkTreePath *path = list_mode ? gtk_tree_path_new_from_indices (0, 0, -1) : gtk_tree_path_new_from_indices (0, -1);
	GdkRectangle area;

	gtk_tree_view_get_background_area (tree, path, NULL, &area);
	gtk_tree_path_free (path);
	return area.y + area.height / 2;
}

static const int none[] = { -1 };
static const int first[] = { 0, -1 };
static const int first_and_fourth[] = { 0, 3, -1 };
static const int second_to_fourth[] = { 1, 2, 3, -1 };
static const int second[] = { 1, -1 };

#define CTRL  GDK_CONTROL_MASK
#define SHIFT GDK_SHIFT_MASK

typedef enum { NAME, BLANK, CHECKS } Column;

/* In place of a row, a spot under the last of the 8. */
#define BELOW 8

static double
column_x (Column column)
{
	return column == CHECKS ? checks_x () : column == BLANK ? blank_x () : 40;
}

static double
below_rows (void)
{
	GtkTreePath *path = gtk_tree_path_new_from_indices (test_probe_item_count (pane) - 1, -1);
	GdkRectangle area;

	gtk_tree_view_get_background_area (GTK_TREE_VIEW (pane), path, NULL, &area);
	gtk_tree_path_free (path);
	return area.y + area.height + 20;
}

static double
spot_y (int row)
{
	return row == BELOW ? below_rows () : row_y (row);
}

static void
click_row (Column column, int row, guint modifiers)
{
	press (bin, 1, column_x (column), row_y (row), modifiers);
	release (bin, 1, modifiers, column_x (column), row_y (row));
}

static void
drag_rows (guint button, guint modifiers, Column column, int from, int to)
{
	press_and_move (bin, button, modifiers, column_x (column), spot_y (from), column_x (column), spot_y (to));
	release (bin, button, modifiers, column_x (column), spot_y (to));
}

/* A drag down or up one column, and what it should have done. */
typedef struct {
	const int  *before;	/* selected first */
	guint       button;
	guint       modifiers;
	Column      column;
	int         from;
	int         to;
	int         drags;	/* of files */
	const char *want;	/* selected after */
	const char *what;
	const char *then;
} RowDrag;

/* A right drag's menu would come after the release, so it gets a tick first, and none should come. */
static gboolean
row_drag (const RowDrag *drag)
{
	gboolean right = drag->button == 3;

	if (!right || drag_part++ == 0) {
		if (drag->column == CHECKS && checkmark_column () == NULL) {
			report (FALSE, "the checkmark column is showing");
			finish ();
			return TRUE;
		}
		if ((drag->from == BELOW || drag->to == BELOW) && below_rows () >= gdk_window_get_height (bin)) {
			report (FALSE, "there is room below the rows");
			return TRUE;
		}
		test_probe_select_items (pane, drag->before);
		drag_rows (drag->button, drag->modifiers, drag->column, drag->from, drag->to);
		if (right) {
			return FALSE;
		}
	}
	report (drags == drag->drags && (!right || test_probe_shown_menu () == NULL), drag->what);
	check_selection (drag->want, drag->then);
	if (right) {
		close_menu ();
	}
	return TRUE;
}

static gboolean
list_blank_spot (void)
{
	/* From upstream's source: the blank part of the one row the press selected lets GtkTreeView band. Not seen there, as its Size column wasn't blank at this spot. */
	static const RowDrag bands_there = { none, 1, 0, BLANK, 2, 4, 0, "2,3,4", "a plain drag from a blank spot on a row not selected bands", "from the row pressed" };
	static const RowDrag drags_files = { none, 1, 0, BLANK, 2, 4, 1, "2", "a plain drag from a blank spot on a row drags files", "and the row pressed is selected at once" };

	report (gtk_tree_view_is_blank_at_pos (GTK_TREE_VIEW (pane), (int) blank_x (), (int) row_y (2), NULL, NULL, NULL, NULL),
		"the spot pressed in the Size column is blank");
	return row_drag (classic ? &bands_there : &drags_files);
}

static gboolean
list_shift (void)
{
	static const RowDrag drags_files = { first, 1, SHIFT, BLANK, 3, 5, 1, "0,1,2,3", "Shift and a drag from a row not selected drags files", "after picking the run from the cursor at once" };
	static const RowDrag bands_there = { first, 1, SHIFT, BLANK, 3, 5, 0, "3,4,5", "Shift and a drag from a row not selected drags no files", "and bands, in place of the selection" };

	return row_drag (classic ? &drags_files : &bands_there);
}

static gboolean
list_ctrl (void)
{
	static const RowDrag drags_files = { first, 1, CTRL, NAME, 4, 6, 1, "0,4", "Ctrl and a drag from a row not selected drags files", "after adding the row at once" };
	static const RowDrag bands_there = { first, 1, CTRL, NAME, 4, 6, 0, "0,4,5,6", "Ctrl and a drag from a row not selected drags no files", "and bands, adding to the selection" };

	return row_drag (classic ? &drags_files : &bands_there);
}

/* Each drag needs a tick of its own to let go. */
static gboolean
list_from_selected (void)
{
	static const RowDrag kept[] = {
		{ first_and_fourth, 1, CTRL, NAME, 3, 6, 1, "0,3", "Ctrl and a drag from a selected row drags files", "and keeps the selection" },
		/* #2026111019540307. Another row, so it's no double click. */
		{ first_and_fourth, 1, CTRL | SHIFT, NAME, 0, 6, 1, "0,3", "Ctrl+Shift and a drag from a selected row drags files", "and keeps the selection" },
		/* #2026111913460865 */
		{ first_and_fourth, 1, SHIFT, NAME, 3, 6, 1, "0,3", "Shift and a drag from a selected row drags files", "and keeps the selection" },
	};

	if (drag_part < (int) G_N_ELEMENTS (kept)) {
		row_drag (&kept[drag_part++]);
		return !anywhere;
	}

	/* The anchor goes to row 2. The run waits for the release. */
	click_row (NAME, 1, 0);
	click_row (NAME, 5, CTRL);
	click_row (NAME, 2, CTRL);
	press (bin, 1, column_x (NAME), row_y (5), SHIFT);
	check_selection ("1,2,5", "Shift and a press on a selected row keep the selection");
	release (bin, 1, SHIFT, column_x (NAME), row_y (5));
	check_selection ("2,3,4,5", "and the release picks the run from the anchor");
	return TRUE;
}

/* On an item not selected. */
static gboolean
right_press (double x, double y, const char *want, const char *then)
{
	switch (drag_part++) {
	case 0:
		close_menu ();
		test_probe_select_items (pane, second);
		press (bin, 3, x, y, 0);
		return FALSE;
	case 1:
		report ((test_probe_shown_menu () != NULL) == classic,
			classic ? "a right press opens the menu at once" :
				  "a right press opens no menu while the button is down");
		check_selection (want, then);
		send (bin, GDK_BUTTON_RELEASE, 3, x, y, GDK_BUTTON3_MASK);
		return FALSE;
	default:
		if (test_probe_shown_menu () == NULL) {
			return FALSE;
		}
		report (TRUE, classic ? "and it stays open when the button comes up" :
				       "the menu opens when the button comes up");
		close_menu ();
		return TRUE;
	}
}

static gboolean
list_right_press (void)
{
	return right_press (column_x (NAME), row_y (4), "4", "and selects the row it is on");
}

static gboolean
list_right_drag (void)
{
	static const RowDrag bands_there = { none, 3, 0, NAME, 1, 3, 0, "1,2,3", "a right drag opens no menu and drags no files", "and bands" };

	if (!classic) {
		return row_drag (&bands_there);
	}
	if (drag_part++ == 0) {
		test_probe_select_items (pane, none);
		drag_rows (3, 0, NAME, 1, 3);
		return FALSE;
	}
	report (test_probe_shown_menu () != NULL && drags == 0, "a right drag opens the menu and drags no files");
	check_selection ("1", "and selects the row pressed alone");
	close_menu ();
	return TRUE;
}

static gboolean
side_menu (const char *showing, gboolean at_once, const char *what)
{
	GtkTreeView *tree = side_tree ();

	if (tree == NULL) {
		report (FALSE, showing);
		finish ();
		return TRUE;
	}
	switch (drag_part++) {
	case 0:
		press (gtk_tree_view_get_bin_window (tree), 3, 30, side_row_y (tree), 0);
		return FALSE;
	case 1:
		report ((test_probe_shown_menu () != NULL) == at_once, what);
		send (gtk_tree_view_get_bin_window (tree), GDK_BUTTON_RELEASE, 3, 30, side_row_y (tree), GDK_BUTTON3_MASK);
		return FALSE;
	default:
		if (test_probe_shown_menu () == NULL) {
			return FALSE;
		}
		report (TRUE, "and opens it when the button comes up");
		close_menu ();
		return TRUE;
	}
}

/* Upstream opens it on the press. Places isn't part of the selection model, so it waits for the release in every one. */
static gboolean
places_menu (void)
{
	return side_menu ("Places is showing", FALSE, "a right press in Places opens no menu while the button is down");
}

static gboolean
open_extra_pane (void)
{
	GtkWidget *button = test_probe_button (window, "Show Hide Extra Pane");

	if (button == NULL) {
		report (FALSE, "the extra pane button is showing");
		finish ();
		return TRUE;
	}
	gtk_button_clicked (GTK_BUTTON (button));
	return TRUE;
}

/* A pane with a selection, made inactive the way a click in the other does. */
static gboolean
go_to_extra_pane (void)
{
	GtkWidget *other = other_list ();
	GdkEvent *event;
	gboolean handled;

	if (other == NULL || test_probe_item_count (pane) < 8) {
		return FALSE;
	}
	test_probe_select_items (pane, second);
	event = gdk_event_new (GDK_FOCUS_CHANGE);
	event->focus_change.window = g_object_ref (gtk_widget_get_window (other));
	event->focus_change.in = TRUE;
	g_signal_emit_by_name (other, "focus-in-event", event, &handled);
	gdk_event_free (event);
	return TRUE;
}

static gboolean
list_inactive_pane (void)
{
	report (!pane_is_active (pane), "the pane pressed in next is not the active one");
	drag_rows (1, 0, BLANK, 5, 7);
	if (classic) {
		report (drags == 0, "a drag in the pane that wasn't active only wakes it");
		check_selection ("1", "and leaves its selection alone");
	} else {
		report (drags == 1, "a drag in the pane that wasn't active drags files at once");
		check_selection ("5", "and the row pressed is selected");
	}
	report (pane_is_active (pane), "and that pane is the active one now");
	if (!anywhere) {
		finish ();
	}
	return TRUE;
}

static gboolean
checks_click (void)
{
	test_probe_select_items (pane, first_and_fourth);
	click_row (CHECKS, 3, 0);
	check_selection ("3", "a click in the checkmark column of a selected row selects it alone");
	return TRUE;
}

static gboolean
checks_ctrl_click (void)
{
	test_probe_select_items (pane, first_and_fourth);
	click_row (CHECKS, 0, CTRL);
	check_selection ("3", "Ctrl and a click in the checkmark column of a selected row unselects it");
	return TRUE;
}

static gboolean
band_down_focus (void)
{
	test_probe_select_items (pane, none);
	drag_rows (1, 0, CHECKS, 5, BELOW);
	check_selection ("5,6,7", "a drag from the checkmark column down past the rows bands to the last row");
	report (cursor_row () == 7, "and leaves the focus on the last row");
	return TRUE;
}

static gboolean
band_down_anchor (void)
{
	click_row (NAME, 3, SHIFT);
	check_selection ("3,4,5,6,7", "Shift and a click then pick the run from the last row");
	return TRUE;
}

static gboolean
band_up_focus (void)
{
	test_probe_select_items (pane, first);
	drag_rows (1, CTRL, BLANK, 5, 3);
	check_selection ("0,3,4,5", "Ctrl and a drag up from a row not selected bands, adding to the selection");
	report (cursor_row () == 3, "and leaves the focus on the top row it reached");
	return TRUE;
}

static gboolean
band_up_anchor (void)
{
	click_row (NAME, 1, SHIFT);
	check_selection ("1,2,3", "Shift and a click then pick the run from that row");
	return TRUE;
}

/* From the checkmark column out into Size, through the X server. */
static gboolean
drag_across (const int *before, int from, int to, const char *want, const char *what, const char *then)
{
	if (drag_part == 0) {
		test_probe_select_items (pane, before);
	}
	if (!x_drag (1, checks_x (), row_y (from), blank_x (), row_y (to))) {
		return FALSE;
	}
	report (drags == 0, what);
	check_selection (want, then);
	return TRUE;
}

static gboolean
across_plain (void)
{
	return drag_across (none, 1, 3, "1,2,3", "a plain drag from the checkmark column out into Size drags no files", "and bands from the row pressed");
}

static gboolean
across_selected (void)
{
	return drag_across (second_to_fourth, 2, 5, "2,3,4,5", "a plain drag from the checkmark column of a selected row out into Size drags no files", "and bands, in place of the selection");
}

/* Straight across, so the band never leaves the row. */
static gboolean
across_one_row (void)
{
	return drag_across (none, 4, 4, "4", "a plain drag from the checkmark column straight across the row drags no files", "and bands that row");
}

/* One or the other. A step is over once its function returns TRUE. */
typedef struct {
	gboolean (*run) (void);
	RowDrag    drag;
} ListStep;

/* Each step waits on what the one before set going, up to 10 seconds. No
   2 presses in a row hit one item, which would be a double click. */
static const ListStep list_steps[] = {
	{ .run = list_blank_spot },
	{ .drag = { second_to_fourth, 1, 0, NAME, 1, 5, 1, "1,2,3", "a plain drag from a selected row drags files", "and keeps every selected row" } },
	{ .run = list_shift },
	{ .run = list_ctrl },
	{ .run = list_from_selected },
	{ .drag = { none, 1, 0, NAME, BELOW, 5, 0, "5,6,7", "a drag below the rows drags no files", "and bands up into them" } },
	{ .run = list_right_press },
	{ .run = list_right_drag },
	{ .run = places_menu },
	{ .run = open_extra_pane },
	{ .run = go_to_extra_pane },
	{ .run = list_inactive_pane },
	/* The rest are Nemo Anywhere's only. Every drag from its checkmark column bands, selected row or not. */
	{ .drag = { none, 1, 0, CHECKS, 1, 3, 0, "1,2,3", "a plain drag from the checkmark column drags no files", "and bands from the row pressed" } },
	{ .drag = { second_to_fourth, 1, 0, CHECKS, 2, 5, 0, "2,3,4,5", "a plain drag from the checkmark column of a selected row drags no files", "and bands, in place of the selection" } },
	/* The expanders are Name's, so this isn't a press on one. */
	{ .drag = { first, 1, SHIFT, CHECKS, 4, 6, 0, "4,5,6", "Shift and a drag from the checkmark column drags no files", "and bands, in place of the selection" } },
	{ .run = checks_click },
	{ .drag = { second_to_fourth, 1, CTRL, CHECKS, 2, 5, 0, "1,2,3,4,5", "Ctrl and a drag from the checkmark column of a selected row drags no files", "and bands, adding to the selection" } },
	{ .drag = { first_and_fourth, 1, SHIFT, CHECKS, 3, 5, 0, "3,4,5", "Shift and a drag from the checkmark column of a selected row drags no files", "and bands, in place of the selection" } },
	{ .drag = { second_to_fourth, 3, 0, CHECKS, 2, 4, 0, "2,3,4", "a right drag from the checkmark column of a selected row opens no menu and drags no files", "and bands, in place of the selection" } },
	{ .drag = { second_to_fourth, 2, 0, CHECKS, 2, 5, 0, "2,3,4,5", "a middle drag from the checkmark column of a selected row drags no files", "and bands, in place of the selection" } },
	{ .run = checks_ctrl_click },
	/* A band leaves the focus and the anchor on the last row it touched. */
	{ .run = band_down_focus },
	{ .run = band_down_anchor },
	{ .run = band_up_focus },
	{ .run = band_up_anchor },
	/* Every band with Ctrl held adds (#2026111707591589). */
	{ .drag = { first, 1, CTRL, NAME, BELOW, 5, 0, "0,5,6,7", "Ctrl and a drag below the rows drags no files", "and bands, adding to the selection" } },
	{ .drag = { first, 3, CTRL, BLANK, 2, 4, 0, "0,2,3,4", "Ctrl and a right drag from a row not selected opens no menu and drags no files", "and bands, adding to the selection" } },
	{ .drag = { first, 3, CTRL, NAME, BELOW, 5, 0, "0,5,6,7", "Ctrl and a right drag below the rows opens no menu and drags no files", "and bands, adding to the selection" } },
	{ .drag = { first_and_fourth, 3, CTRL, CHECKS, 3, 5, 0, "0,3,4,5", "Ctrl and a right drag from the checkmark column of a selected row opens no menu and drags no files", "and bands, adding to the selection" } },
	{ .drag = { second_to_fourth, 2, CTRL, CHECKS, 2, 5, 0, "1,2,3,4,5", "Ctrl and a middle drag from the checkmark column of a selected row drags no files", "and bands, adding to the selection" } },
	{ .drag = { first, 1, CTRL | SHIFT, BLANK, 4, 6, 0, "0,4,5,6", "Ctrl+Shift and a drag from a row not selected drags no files", "and bands, adding to the selection" } },
	{ .drag = { second_to_fourth, 1, CTRL | SHIFT, CHECKS, 3, 5, 0, "1,2,3,4,5", "Ctrl+Shift and a drag from the checkmark column of a selected row drags no files", "and bands, adding to the selection" } },
	/* A drag from the checkmark column still bands when it goes out into the other columns (#2026112610132091). */
	{ .run = across_plain },
	{ .run = across_selected },
	{ .run = across_one_row },
};

static gboolean
list_tick (void)
{
	const ListStep *now = &list_steps[step - 1];

	if (!(now->run != NULL ? now->run () : row_drag (&now->drag))) {
		return FALSE;
	}
	if (step == (int) G_N_ELEMENTS (list_steps) && !finished) {
		finish ();
	}
	return TRUE;
}

static gboolean
icon_tick (void)
{
	GtkTreeView *tree = side_tree ();
	static double x0, y0, x1, y1;
	GdkRectangle area;
	GtkTreePath *path;

	switch (step) {
	case 1:
		test_probe_select_items (pane, none);
		icon_center (2, &x0, &y0);
		icon_center (5, &x1, &y1);
		press_and_move (bin, 1, 0, x0, y0, x1, y1);
		release (bin, 1, 0, x1, y1);
		report (drags == 1, "a plain drag from an icon drags files");
		check_selection ("2", "and the icon pressed is selected at once");
		break;
	case 2:
		test_probe_select_items (pane, first);
		icon_center (3, &x0, &y0);
		icon_center (5, &x1, &y1);
		press_and_move (bin, 1, GDK_SHIFT_MASK, x0, y0, x1, y1);
		break;
	case 3:
		/* The band follows the pointer on a timer, so it gets a tick. */
		release (bin, 1, GDK_SHIFT_MASK, x1, y1);
		if (classic) {
			report (drags == 1 && bands == 0, "Shift and a drag from an icon not selected drags files");
			check_selection ("0,1,2,3", "after picking the run at once");
		} else {
			report (drags == 0 && bands == 1, "Shift and a drag from an icon not selected bands");
			report (test_probe_is_selected (pane, 3) && test_probe_is_selected (pane, 5) && !test_probe_is_selected (pane, 0) && marks_follow (),
				"and the band replaces the selection");
		}
		break;
	case 4:
		test_probe_select_items (pane, first);
		icon_center (4, &x0, &y0);
		icon_center (6, &x1, &y1);
		press_and_move (bin, 1, GDK_CONTROL_MASK, x0, y0, x1, y1);
		/* Held past the next tick, which is older than the band's timer
		   and so goes first. The release then comes before the band has
		   moved, as on a busy box (#2026102508301150). The other bands
		   get their timer. */
		g_usleep (150 * 1000);
		break;
	case 5:
		release (bin, 1, GDK_CONTROL_MASK, x1, y1);
		if (classic) {
			report (drags == 1 && bands == 0, "Ctrl and a drag from an icon not selected drags files");
			check_selection ("0,4", "after adding the icon at once");
		} else {
			report (drags == 0 && bands == 1, "Ctrl and a drag from an icon not selected bands");
			report (test_probe_is_selected (pane, 0) && test_probe_is_selected (pane, 4) && test_probe_is_selected (pane, 6) && marks_follow (),
				"and the band adds to the selection");
		}
		break;
	case 6:
		test_probe_select_items (pane, first_and_fourth);
		icon_center (3, &x0, &y0);
		icon_center (6, &x1, &y1);
		press_and_move (bin, 1, GDK_CONTROL_MASK, x0, y0, x1, y1);
		release (bin, 1, GDK_CONTROL_MASK, x1, y1);
		report (drags == 1 && bands == 0, "Ctrl and a drag from a selected icon drags files");
		check_selection ("0,3", "and keeps the selection");
		break;
	case 7:
		close_menu ();
		test_probe_select_items (pane, second);
		icon_center (6, &x0, &y0);
		press (bin, 3, x0, y0, 0);
		break;
	case 8:
		report ((test_probe_shown_menu () != NULL) == classic,
			classic ? "a right press opens the menu at once" :
				  "a right press opens no menu while the button is down");
		check_selection ("6", "and selects the icon it is on");
		send (bin, GDK_BUTTON_RELEASE, 3, x0, y0, GDK_BUTTON3_MASK);
		break;
	case 9:
		if (test_probe_shown_menu () == NULL) {
			return FALSE;
		}
		report (TRUE, classic ? "and it stays open when the button comes up" :
				       "the menu opens when the button comes up");
		close_menu ();
		break;
	case 10:
		test_probe_select_items (pane, first);
		icon_center (7, &x1, &y1);
		if (!icon_blank (x1, y1, &x0, &y0)) {
			report (FALSE, "there is a spot clear of the icons");
			break;
		}
		press_and_move (bin, 3, 0, x0, y0, x1, y1);
		break;
	case 11:
		release (bin, 3, 0, x1, y1);
		break;
	case 12:
		if (classic) {
			report (test_probe_shown_menu () != NULL && drags == 0 && bands == 0,
				"a right drag from the background opens the menu and doesn't band");
			check_selection ("", "and clears the selection");
		} else {
			report (test_probe_shown_menu () == NULL && drags == 0 && bands == 1,
				"a right drag from the background bands and opens no menu");
			report (test_probe_is_selected (pane, 7) && !test_probe_is_selected (pane, 0), "and the band replaces the selection");
		}
		close_menu ();
		break;
	case 13:
		if (tree == NULL) {
			report (FALSE, "the tree pane is showing");
			finish ();
			return TRUE;
		}
		path = gtk_tree_path_new_from_indices (0, -1);
		gtk_tree_view_get_background_area (tree, path, NULL, &area);
		gtk_tree_path_free (path);
		press (gtk_tree_view_get_bin_window (tree), 3, 30, area.y + area.height / 2, 0);
		break;
	case 14:
		report ((test_probe_shown_menu () != NULL) == classic,
			classic ? "a right press in the tree opens its menu at once" :
				  "a right press in the tree opens no menu while the button is down");
		path = gtk_tree_path_new_from_indices (0, -1);
		gtk_tree_view_get_background_area (tree, path, NULL, &area);
		gtk_tree_path_free (path);
		send (gtk_tree_view_get_bin_window (tree), GDK_BUTTON_RELEASE, 3, 30,
		      area.y + area.height / 2, GDK_BUTTON3_MASK);
		break;
	case 15:
		if (test_probe_shown_menu () == NULL) {
			return FALSE;
		}
		report (TRUE, "and opens it when the button comes up");
		close_menu ();
		if (!anywhere) {
			finish ();
			return TRUE;
		}
		break;
	/* A band leaves the focus and the anchor on the last icon it touched,
	   the one under the pointer here. */
	case 16:
		test_probe_select_items (pane, none);
		icon_center (0, &x1, &y1);
		if (!icon_blank (x1, y1, &x0, &y0)) {
			report (FALSE, "there is a spot clear of the icons");
			break;
		}
		icon_center (2, &x1, &y1);
		press_and_move (bin, 1, 0, x0, y0, x1, y1);
		break;
	case 17:
		release (bin, 1, 0, x1, y1);
		{
			/* More than one, so the anchor isn't only the one icon picked. */
			char *got = selected_list ();
			char *line = g_strdup_printf ("a drag from the background to an icon bands over it and more (selected %s)",
						      got);

			report (drags == 0 && bands == 1 && test_probe_is_selected (pane, 2) && strchr (got, ',') != NULL &&
				marks_follow (), line);
			g_free (line);
			g_free (got);
		}
		icon_center (5, &x0, &y0);
		press (bin, 1, x0, y0, GDK_SHIFT_MASK);
		release (bin, 1, GDK_SHIFT_MASK, x0, y0);
		check_selection ("2,3,4,5", "Shift and a click then pick the run from the icon the band ended on");
		break;
	/* Every band with Ctrl held adds (#2026111707591589). */
	case 18:
		test_probe_select_items (pane, first);
		icon_center (3, &x1, &y1);
		if (!icon_blank (x1, y1, &x0, &y0)) {
			report (FALSE, "there is a spot clear of the icons");
			break;
		}
		press_and_move (bin, 1, GDK_CONTROL_MASK, x0, y0, x1, y1);
		break;
	case 19:
		release (bin, 1, GDK_CONTROL_MASK, x1, y1);
		report (drags == 0 && bands == 1 && test_probe_is_selected (pane, 0) && test_probe_is_selected (pane, 3) && marks_follow (),
			"Ctrl and a drag from the background bands, adding to the selection");
		break;
	case 20:
		/* #2026111021233343. The anchor goes to icon 0, and the press on
		   icon 3 doesn't follow one on it. */
		icon_center (3, &x0, &y0);
		press (bin, 1, x0, y0, 0);
		release (bin, 1, 0, x0, y0);
		icon_center (0, &x1, &y1);
		press (bin, 1, x1, y1, GDK_CONTROL_MASK);
		release (bin, 1, GDK_CONTROL_MASK, x1, y1);
		icon_center (6, &x1, &y1);
		press_and_move (bin, 1, GDK_CONTROL_MASK | GDK_SHIFT_MASK, x0, y0, x1, y1);
		release (bin, 1, GDK_CONTROL_MASK | GDK_SHIFT_MASK, x1, y1);
		report (drags == 1 && bands == 0, "Ctrl+Shift and a drag from a selected icon drags files");
		check_selection ("0,3", "and keeps the selection as it was");
		break;
	case 21:
		/* #2026111913460865. As above, with Shift alone, and other icons
		   so no press follows one on the same icon. */
		icon_center (4, &x0, &y0);
		press (bin, 1, x0, y0, 0);
		release (bin, 1, 0, x0, y0);
		icon_center (1, &x1, &y1);
		press (bin, 1, x1, y1, GDK_CONTROL_MASK);
		release (bin, 1, GDK_CONTROL_MASK, x1, y1);
		icon_center (6, &x1, &y1);
		press_and_move (bin, 1, GDK_SHIFT_MASK, x0, y0, x1, y1);
		release (bin, 1, GDK_SHIFT_MASK, x1, y1);
		report (drags == 1 && bands == 0, "Shift and a drag from a selected icon drags files");
		check_selection ("1,4", "and keeps the selection as it was");
		break;
	case 22:
		/* The anchor goes to icon 2. The run waits for the release. */
		icon_center (1, &x0, &y0);
		press (bin, 1, x0, y0, 0);
		release (bin, 1, 0, x0, y0);
		icon_center (5, &x1, &y1);
		press (bin, 1, x1, y1, GDK_CONTROL_MASK);
		release (bin, 1, GDK_CONTROL_MASK, x1, y1);
		icon_center (2, &x0, &y0);
		press (bin, 1, x0, y0, GDK_CONTROL_MASK);
		release (bin, 1, GDK_CONTROL_MASK, x0, y0);
		press (bin, 1, x1, y1, GDK_SHIFT_MASK);
		check_selection ("1,2,5", "Shift and a press on a selected icon keep the selection");
		release (bin, 1, GDK_SHIFT_MASK, x1, y1);
		check_selection ("2,3,4,5", "and the release picks the run from the anchor");
		break;
	case 23:
		icon_center (0, &x0, &y0);
		press (bin, 1, x0, y0, 0);
		release (bin, 1, 0, x0, y0);
		icon_center (4, &x0, &y0);
		icon_center (6, &x1, &y1);
		press_and_move (bin, 1, GDK_CONTROL_MASK | GDK_SHIFT_MASK, x0, y0, x1, y1);
		break;
	case 24:
		release (bin, 1, GDK_CONTROL_MASK | GDK_SHIFT_MASK, x1, y1);
		{
			char *got = selected_list ();
			char *line = g_strdup_printf ("Ctrl+Shift and a drag from an icon not selected bands, adding only what it touches (selected %s)",
						      got);

			report (drags == 0 && bands == 1 && test_probe_is_selected (pane, 0) && test_probe_is_selected (pane, 4) && test_probe_is_selected (pane, 6) &&
				!test_probe_is_selected (pane, 1) && !test_probe_is_selected (pane, 2) && marks_follow (), line);
			g_free (line);
			g_free (got);
		}
		break;
	case 25:
		test_probe_select_items (pane, first);
		icon_center (7, &x1, &y1);
		if (!icon_blank (x1, y1, &x0, &y0)) {
			report (FALSE, "there is a spot clear of the icons");
			break;
		}
		press_and_move (bin, 3, GDK_CONTROL_MASK, x0, y0, x1, y1);
		break;
	case 26:
		release (bin, 3, GDK_CONTROL_MASK, x1, y1);
		break;
	case 27:
		report (test_probe_shown_menu () == NULL && drags == 0 && bands == 1 &&
			test_probe_is_selected (pane, 0) && test_probe_is_selected (pane, 7) && marks_follow (),
			"Ctrl and a right drag from the background bands, adding to the selection");
		close_menu ();
		break;
	case 28:
		test_probe_select_items (pane, first);
		icon_center (4, &x0, &y0);
		icon_center (6, &x1, &y1);
		press_and_move (bin, 3, GDK_CONTROL_MASK, x0, y0, x1, y1);
		break;
	case 29:
		release (bin, 3, GDK_CONTROL_MASK, x1, y1);
		break;
	case 30:
		report (test_probe_shown_menu () == NULL && drags == 0 && bands == 1 &&
			test_probe_is_selected (pane, 0) && test_probe_is_selected (pane, 4) && test_probe_is_selected (pane, 6) && marks_follow (),
			"Ctrl and a right drag from an icon not selected bands, adding to the selection");
		close_menu ();
		finish ();
		return TRUE;
	}

	return TRUE;
}

/* A view takes about 6 seconds, and has 150 in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	if (finished) {
		return G_SOURCE_REMOVE;
	}
	if (++waited > test_probe_limit (100) || ++ticks > test_probe_limit (1500)) {
		char *line = g_strdup_printf ("timed out at step %d", step);

		report (FALSE, line);
		g_free (line);
		close_menu ();
		finish ();
		return G_SOURCE_REMOVE;
	}

	if (step == 0) {
		const char *title;

		window = test_probe_window ("NemoWindow");
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		if (title == NULL || !g_str_has_prefix (title, folder_name)) {
			return G_SOURCE_CONTINUE;
		}
		/* Icons are placed a moment after they are listed, so give it a second. */
		if ((pane == NULL && !watch_pane ()) || test_probe_item_count (pane) < 8 || waited < 10) {
			return G_SOURCE_CONTINUE;
		}
		gtk_widget_grab_focus (pane);
	} else if (test_probe_shown_menu () == NULL && drag_context == NULL &&
		   (dragging || grab_held ())) {
		/* A canceled drag takes a moment to let go, and so does a menu. */
		return G_SOURCE_CONTINUE;
	} else if (!(list_mode ? list_tick () : icon_tick ())) {
		return G_SOURCE_CONTINUE;
	}

	if (finished) {
		return G_SOURCE_REMOVE;
	}
	step++;
	waited = 0;
	drag_part = 0;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *view = g_getenv ("NEMO_DRAG_VIEW");

	if (view == NULL || g_getenv ("NEMO_DRAG_FOLDER") == NULL) {
		return;
	}
	list_mode = g_strcmp0 (view, "list-view") == 0;
	classic = g_strcmp0 (g_getenv ("NEMO_DRAG_MODEL"), "nemo-classic") == 0;
	anywhere = g_strcmp0 (g_getenv ("NEMO_DRAG_MODEL"), "nemo-anywhere") == 0;
	folder_name = g_strdup (g_getenv ("NEMO_DRAG_FOLDER"));
	out = test_probe_open ("NEMO_DRAG_OUT");
	if (out == NULL) {
		return;
	}
	stamp = (guint32) (g_get_monotonic_time () / 1000);
	g_timeout_add (100, tick, NULL);
}
