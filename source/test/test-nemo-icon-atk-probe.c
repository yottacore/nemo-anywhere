/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-icon-atk-probe.c - asks the icons' accessible objects where they
   are, from inside the program.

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

/* Preloaded into the real program by test-nemo-icon-atk. Once the window
 * shows $NEMO_ATK_FOLDER and its icons are placed, it asks every icon in
 * sight for its extents, on screen and in the window, and for its picture's
 * place and size. With $NEMO_ATK_SCROLL set it scrolls part way down first.
 * Then it deletes one file of $NEMO_ATK_DIR and checks that the container's
 * accessible object sends children_changed::remove, naming a child and an
 * index that were still valid. One "ok" or "FAIL" line per check goes to
 * $NEMO_ATK_OUT, and "done" at the end.
 *
 * No symbol of the program is used. Where an icon is comes from the
 * canvas item behind its accessible object. */

#include <stdio.h>
#include <stdlib.h>
#include <glib/gstdio.h>

#include <gtk/gtk.h>
#include <eel/eel-canvas.h>

#include "test-probe.h"
#include "test-probe-view.h"

/* Item bounds are doubles rounded 2 ways; allow for that. */
#define SLACK 1

static FILE       *out;
static char       *folder_name;
static gboolean    compact;
static gboolean    scroll;
static int         scrolled_at;
static GtkWidget  *window;
static GtkWidget  *pane;
static int         waited;
static int         complaints;
static char       *folder_dir;
static int         children_before;
static int         removed_count;
static int         removed_index = -1;
static gboolean    removed_child_ok;
static gboolean    removal_started;
static int         removal_waited;
static GLogFunc    old_handler;
static gpointer    old_handler_data;

static void
screen_rect (GtkWidget *widget, GdkRectangle *rect)
{
	GtkWidget *toplevel = gtk_widget_get_toplevel (widget);
	int x = 0, y = 0;

	gdk_window_get_origin (gtk_widget_get_window (toplevel), &rect->x, &rect->y);
	gtk_widget_translate_coordinates (widget, toplevel, 0, 0, &x, &y);
	rect->x += x;
	rect->y += y;
	rect->width = gtk_widget_get_allocated_width (widget);
	rect->height = gtk_widget_get_allocated_height (widget);
}

static gboolean
near (int got, int expected)
{
	return ABS (got - expected) <= SLACK;
}

static gboolean
same_rect (const GdkRectangle *got, const GdkRectangle *expected)
{
	return near (got->x, expected->x) && near (got->y, expected->y) &&
		near (got->width, expected->width) && near (got->height, expected->height);
}

static gboolean
inside (const GdkRectangle *inner, const GdkRectangle *outer)
{
	return inner->width > 0 && inner->height > 0 &&
		inner->x >= outer->x - SLACK && inner->y >= outer->y - SLACK &&
		inner->x + inner->width <= outer->x + outer->width + SLACK &&
		inner->y + inner->height <= outer->y + outer->height + SLACK;
}

/* In the icon view the picture is centered at the top, with the label
   below. In the compact view it's at the left, with the label beside. */
static gboolean
picture_placed (const GdkRectangle *image, const GdkRectangle *icon)
{
	if (compact) {
		return near (image->x, icon->x);
	}
	return near (image->y, icon->y) &&
		near (image->x + image->width / 2, icon->x + icon->width / 2);
}

static void
count_complaint (const char *domain, GLogLevelFlags level, const char *message, G_GNUC_UNUSED gpointer data)
{
	if (level & (G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING)) {
		complaints++;
	}
	old_handler (domain, level, message, old_handler_data);
}

static void
note_first (char **line, const char *what, int i, const GdkRectangle *got,
	    const GdkRectangle *expected)
{
	if (*line == NULL) {
		*line = g_strdup_printf ("%s (icon %d: got %d,%d %dx%d, expected %d,%d %dx%d)",
					 what, i, got->x, got->y, got->width, got->height,
					 expected->x, expected->y, expected->width, expected->height);
	}
}

/* The canvas item behind an accessible icon, or NULL. */
static EelCanvasItem *
item_behind (AtkObject *child)
{
	GObject *object = child != NULL && ATK_IS_GOBJECT_ACCESSIBLE (child) ? atk_gobject_accessible_get_object (ATK_GOBJECT_ACCESSIBLE (child)) : NULL;

	return test_probe_is_a (object, "EelCanvasItem") ? (EelCanvasItem *) object : NULL;
}

/* Where the icon is drawn on screen. FALSE unless it's wholly in sight, since one scrolled away has no place. */
static gboolean
in_sight (AtkObject *child, const GdkRectangle *origin, int scroll_x, int scroll_y, GdkRectangle *expected)
{
	EelCanvasItem *item = item_behind (child);

	if (item == NULL ||
	    item->x1 - scroll_x < 0 || item->x2 - scroll_x > origin->width ||
	    item->y1 - scroll_y < 0 || item->y2 - scroll_y > origin->height) {
		return FALSE;
	}
	expected->x = origin->x + (int) (item->x1 + .5) - scroll_x;
	expected->y = origin->y + (int) (item->y1 + .5) - scroll_y;
	expected->width = (int) (item->x2 + .5) - (int) (item->x1 + .5);
	expected->height = (int) (item->y2 + .5) - (int) (item->y1 + .5);

	return TRUE;
}

/* From -1 each time, so an answer that never came shows. */
static GdkRectangle
extents_of (AtkObject *child, AtkCoordType coords)
{
	GdkRectangle got = { -1, -1, -1, -1 };

	atk_component_get_extents (ATK_COMPONENT (child), &got.x, &got.y, &got.width, &got.height, coords);
	return got;
}

static GdkRectangle
picture_of (AtkObject *child)
{
	GdkRectangle image = { -1, -1, -1, -1 };

	atk_image_get_image_position (ATK_IMAGE (child), &image.x, &image.y, ATK_XY_SCREEN);
	atk_image_get_image_size (ATK_IMAGE (child), &image.width, &image.height);
	return image;
}

/* The first icon is well above the view once scrolled. */
static void
check_out_of_sight (AtkObject *accessible)
{
	AtkObject *child = atk_object_ref_accessible_child (accessible, 0);
	GdkRectangle got = extents_of (child, ATK_XY_SCREEN);
	GdkRectangle image = picture_of (child);
	char *line = g_strdup_printf ("an icon out of sight has no place (extents %d,%d, picture %d,%d)", got.x, got.y, image.x, image.y);

	test_probe_report (out, got.x == G_MININT && got.y == G_MININT && image.x == G_MININT && image.y == G_MININT, line);
	g_free (line);
	g_object_unref (child);
}

static void
check_icons (void)
{
	AtkObject *accessible = gtk_widget_get_accessible (pane);
	GdkRectangle origin;
	int top_x, top_y;
	int scroll_x = (int) gtk_adjustment_get_value (gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (pane)));
	int scroll_y = (int) gtk_adjustment_get_value (gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (pane)));
	char *screen_bad = NULL, *window_bad = NULL, *image_bad = NULL, *line;
	int i, checked = 0;

	screen_rect (pane, &origin);
	gdk_window_get_origin (gtk_widget_get_window (gtk_widget_get_toplevel (pane)), &top_x, &top_y);

	complaints = 0;
	old_handler = g_log_set_default_handler (count_complaint, NULL);

	for (i = 0; i < atk_object_get_n_accessible_children (accessible); i++) {
		AtkObject *child = atk_object_ref_accessible_child (accessible, i);
		GdkRectangle expected, on_screen, in_window, image;

		if (!in_sight (child, &origin, scroll_x, scroll_y, &expected)) {
			g_object_unref (child);
			continue;
		}
		checked++;

		on_screen = extents_of (child, ATK_XY_SCREEN);
		if (!same_rect (&on_screen, &expected)) {
			note_first (&screen_bad, "extents on screen", i, &on_screen, &expected);
		}

		expected.x -= top_x;
		expected.y -= top_y;
		in_window = extents_of (child, ATK_XY_WINDOW);
		if (!same_rect (&in_window, &expected)) {
			note_first (&window_bad, "extents in the window", i, &in_window, &expected);
		}

		image = picture_of (child);
		if (!inside (&image, &on_screen) || !picture_placed (&image, &on_screen)) {
			note_first (&image_bad, "picture inside the icon", i, &image, &on_screen);
		}

		g_object_unref (child);
	}
	if (scroll) {
		check_out_of_sight (accessible);
	}

	g_log_set_default_handler (old_handler, old_handler_data);

	line = g_strdup_printf ("icons in sight to check (%d, scrolled %d)", checked, scroll_y);
	test_probe_report (out, checked >= 4 && (!scroll || scroll_y > 0), line);
	g_free (line);
	test_probe_report (out, screen_bad == NULL, screen_bad != NULL ? screen_bad : "each icon's extents on screen are where it is drawn");
	test_probe_report (out, window_bad == NULL, window_bad != NULL ? window_bad : "each icon's extents in the window are where it is drawn");
	test_probe_report (out, image_bad == NULL, image_bad != NULL ? image_bad : "each icon's picture is where it is drawn");
	line = g_strdup_printf ("no warning or critical while asking (%d)", complaints);
	test_probe_report (out, complaints == 0, line);
	g_free (line);

	g_free (screen_bad);
	g_free (window_bad);
	g_free (image_bad);
}

static void
on_child_removed (G_GNUC_UNUSED AtkObject *parent, gint index, AtkObject *child, G_GNUC_UNUSED gpointer data)
{
	removed_count++;
	removed_index = index;
	removed_child_ok = item_behind (child) != NULL;
}

static void
start_removal (void)
{
	AtkObject *accessible = gtk_widget_get_accessible (pane);
	GDir *dir = g_dir_open (folder_dir, 0, NULL);
	const char *name = dir != NULL ? g_dir_read_name (dir) : NULL;
	char *path;

	children_before = atk_object_get_n_accessible_children (accessible);
	g_signal_connect (accessible, "children_changed::remove",
			  G_CALLBACK (on_child_removed), NULL);
	if (name != NULL) {
		path = g_build_filename (folder_dir, name, NULL);
		g_unlink (path);
		g_free (path);
	}
	if (dir != NULL) {
		g_dir_close (dir);
	}
	removal_started = TRUE;
}

static void
check_removal (void)
{
	char *line;

	line = g_strdup_printf ("removing an icon sends children_changed::remove once (%d)", removed_count);
	test_probe_report (out, removed_count == 1, line);
	g_free (line);
	line = g_strdup_printf ("it names the icon's item and a valid index (%d of %d)", removed_index, children_before);
	test_probe_report (out, removed_child_ok && removed_index >= 0 && removed_index < children_before, line);
	g_free (line);
}

/* Up to 30 seconds for the window and its icons, as a sanitizer start on a busy box can take most of 10. The removal keeps its own limit below. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const char *title;

	if (++waited > test_probe_limit (300) && !removal_started) {
		test_probe_report (out, FALSE, "the folder showed its icons in time");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	window = test_probe_window ("NemoWindow");
	title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
	if (title == NULL || !g_str_has_prefix (title, folder_name)) {
		return G_SOURCE_CONTINUE;
	}
	/* Icons are placed a moment after they are listed, so give it a second. */
	pane = test_probe_view (window, FALSE);
	if (pane == NULL || test_probe_item_count (pane) < 12 || waited < 10) {
		return G_SOURCE_CONTINUE;
	}
	/* Scrolled part way down, so an icon's place has to allow for it. */
	if (scroll && scrolled_at == 0) {
		GtkAdjustment *adjustment = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (pane));

		gtk_adjustment_set_value (adjustment, (gtk_adjustment_get_upper (adjustment) - gtk_adjustment_get_page_size (adjustment)) / 2);
		scrolled_at = waited;
		return G_SOURCE_CONTINUE;
	}
	if (scroll && waited < scrolled_at + 5) {
		return G_SOURCE_CONTINUE;
	}

	if (!removal_started) {
		check_icons ();
		start_removal ();
		return G_SOURCE_CONTINUE;
	}
	/* The file monitor takes a moment; up to 5 seconds. */
	if (removed_count == 0 && ++removal_waited < test_probe_limit (50)) {
		return G_SOURCE_CONTINUE;
	}
	check_removal ();
	test_probe_finish (out);
	return G_SOURCE_REMOVE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	folder_name = g_strdup (g_getenv ("NEMO_ATK_FOLDER"));
	folder_dir = g_strdup (g_getenv ("NEMO_ATK_DIR"));
	compact = g_strcmp0 (g_getenv ("NEMO_ATK_VIEW"), "compact-view") == 0;
	scroll = g_getenv ("NEMO_ATK_SCROLL") != NULL;
	if (folder_name == NULL || folder_dir == NULL || (out = test_probe_open ("NEMO_ATK_OUT")) == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
