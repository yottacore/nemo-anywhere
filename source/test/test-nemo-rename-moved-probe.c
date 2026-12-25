/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-rename-moved-probe.c - lays the icons out again while a picture
   is being renamed, from inside the program.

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

/* Preloaded into the real program by test-nemo-rename-photo, in place of
 * test-nemo-rename-photo-probe. A thumbnail of another aspect ratio coming in for the
 * row of a picture being renamed lays the icons out again. The picture moved
 * under the rename, and a move ended it, saving whatever had been typed so
 * far. A wider window lays the icons out again the same way, on demand.
 *
 * Once the window shows $NEMO_RENAME_FOLDER at the picture size and the
 * thumbnails have had time to come in, the probe selects the second picture,
 * presses F2, types part of a name, and widens the window. The rename has to
 * stay open, go with the picture and keep the text, and nothing may be saved
 * until Escape, which keeps the old name. One "ok" or "FAIL" line per check
 * goes to $NEMO_RENAME_OUT, and "done" at the end.
 *
 * No symbol of the program is used. Keys go through the window's own
 * shortcuts, and the file is picked through the view's accessible object. */

#include <stdio.h>
#include <string.h>

#include <gtk/gtk.h>

#include "test-probe.h"
#include "test-probe-rename.h"

#define PICTURE 1
#define TYPED   "half typ"

static FILE       *out;
static const char *folder_name;
static char       *folder_path;
static char       *old_path;
static char       *typed_path;
static GtkWidget  *window;
static GtkWidget  *pane;
static int         waited;
static int         step;
static int         step_at;
static int         item_x, item_y;

static gboolean
press (guint key, GdkModifierType mods)
{
	return gtk_accel_groups_activate (G_OBJECT (window), key, mods);
}

/* The box is under the middle of the picture, on its item. Both are in
   the canvas's pixels. */
static void
check_place (GtkWidget *field, EelCanvasItem *item, const char *when)
{
	GtkAllocation place;
	int field_middle, item_middle;
	char *line;

	gtk_widget_get_allocation (field, &place);
	field_middle = place.x + place.width / 2;
	item_middle = (int) (item->x1 + item->x2) / 2;
	line = g_strdup_printf ("%s: the field is under its picture (middle %d, picture %d; top %d, picture %d to %d)",
				when, field_middle, item_middle, place.y, (int) item->y1, (int) item->y2);
	test_probe_report (out, ABS (field_middle - item_middle) <= 6 && place.y >= item->y1 && place.y <= item->y2, line);
	g_free (line);
}

static void
widen (int extra)
{
	int height;

	gtk_window_get_size (GTK_WINDOW (window), NULL, &height);
	gtk_window_resize (GTK_WINDOW (window), 1240 + extra, height);
}

static void
type_in_field (GtkWidget *field)
{
	EelCanvasItem *item = test_probe_icon_item (pane, PICTURE);
	int position = 0;

	gtk_editable_delete_text (GTK_EDITABLE (field), 0, -1);
	gtk_editable_insert_text (GTK_EDITABLE (field), TYPED, -1, &position);
	g_assert (item != NULL);
	item_x = (int) item->x1;
	item_y = (int) item->y1;
	check_place (field, item, "before");
}

/* field is NULL when the move ended the rename. */
static void
check_after_move (GtkWidget *field)
{
	EelCanvasItem *item = test_probe_icon_item (pane, PICTURE);
	char *text, *line;

	g_assert (item != NULL);
	line = g_strdup_printf ("the picture moved (%d,%d to %d,%d)", item_x, item_y, (int) item->x1, (int) item->y1);
	test_probe_report (out, (int) item->x1 != item_x || (int) item->y1 != item_y, line);
	g_free (line);

	test_probe_report (out, field != NULL, "the rename field still shows");
	if (field != NULL) {
		check_place (field, item, "after");

		text = gtk_editable_get_chars (GTK_EDITABLE (field), 0, -1);
		line = g_strdup_printf ("the field kept what was typed (%s)", text);
		test_probe_report (out, g_strcmp0 (text, TYPED) == 0, line);
		g_free (line);
		g_free (text);
	} else {
		test_probe_report (out, FALSE, "after: the field is under its picture");
		test_probe_report (out, FALSE, "the field kept what was typed");
	}
	test_probe_report (out, g_file_test (old_path, G_FILE_TEST_EXISTS) && !g_file_test (typed_path, G_FILE_TEST_EXISTS), "nothing was saved while the rename was open");
}

/* Up to 40 seconds in all, or more on a slow box. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	AtkSelection *selection;
	AtkObject *picture;
	GtkWidget *field;
	int since;

	if (++waited > test_probe_limit (400)) {
		test_probe_report (out, FALSE, "the steps finished in time");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	if (step == 0) {
		pane = test_probe_pictures_shown (folder_name, &window);
		if (pane == NULL) {
			return G_SOURCE_CONTINUE;
		}
		step = 1;
		step_at = waited;
		return G_SOURCE_CONTINUE;
	}

	selection = ATK_SELECTION (gtk_widget_get_accessible (pane));
	field = test_probe_rename_field (pane);
	since = waited - step_at;
	switch (step) {
	case 1:
		/* Lets the thumbnails come in first, so only the wider window moves
		   the picture. */
		if (since < 20) {
			return G_SOURCE_CONTINUE;
		}
		picture = atk_object_ref_accessible_child (gtk_widget_get_accessible (pane), PICTURE);
		old_path = g_build_filename (folder_path, atk_object_get_name (picture), NULL);
		typed_path = g_build_filename (folder_path, TYPED, NULL);
		g_object_unref (picture);
		atk_selection_clear_selection (selection);
		atk_selection_add_selection (selection, PICTURE);
		break;
	case 2:
		if (since < 5) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, press (GDK_KEY_F2, 0), "F2 is a shortcut in the window");
		break;
	case 3:
		if (since < 3) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, field != NULL, "the rename field shows");
		if (field == NULL) {
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		type_in_field (field);
		widen (0);
		break;
	case 4:
		/* GTK lets one size change go by while a rename is open. */
		if (since < 3) {
			return G_SOURCE_CONTINUE;
		}
		widen (30);
		break;
	case 5:
		if (since < 5) {
			return G_SOURCE_CONTINUE;
		}
		check_after_move (field);
		test_probe_rename_escape (pane);
		break;
	case 6:
		if (since < 5) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, field == NULL && g_file_test (old_path, G_FILE_TEST_EXISTS) &&
			!g_file_test (typed_path, G_FILE_TEST_EXISTS),
			"Escape ended the rename and kept the old name");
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
	folder_name = g_strdup (g_getenv ("NEMO_RENAME_FOLDER"));
	folder_path = g_strdup (g_getenv ("NEMO_RENAME_PATH"));
	if (folder_name == NULL || folder_path == NULL) {
		return;
	}
	out = test_probe_open ("NEMO_RENAME_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
