/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-rename-photo-probe.c - presses F2 on a picture in the icon view
   and looks at the field, from inside the program.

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

/* Preloaded into the real program by test-nemo-rename-photo. Once the window
 * shows $NEMO_RENAME_FOLDER at the picture size, it selects the first file
 * and presses F2, zooms in twice, and presses F2 again on the same file. Each
 * time the field has to be as wide as it asked to be and be in sight. One
 * "ok" or "FAIL" line per check goes to $NEMO_RENAME_OUT, and "done" at the
 * end.
 *
 * No symbol of the program is used. Keys go through the window's own
 * shortcuts, and the file is picked through the view's accessible object. */

#include <stdio.h>

#include <gtk/gtk.h>

#include "test-probe.h"
#include "test-probe-rename.h"

/* The field is a pixel of padding wider than the width it asks for, each side. */
#define PAD 1

static FILE       *out;
static const char *folder_name;
static GtkWidget  *window;
static GtkWidget  *pane;
static int         waited;
static int         step;
static int         step_at;

static void
check_field (const char *when)
{
	GtkWidget *field = test_probe_rename_field (pane);
	GtkAdjustment *vadj = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (pane));
	GtkAllocation place;
	int asked = -1, top, bottom;
	char *line;

	if (field == NULL) {
		line = g_strdup_printf ("%s: the rename field shows", when);
		test_probe_report (out, FALSE, line);
		g_free (line);
		return;
	}

	gtk_widget_get_allocation (field, &place);
	gtk_widget_get_size_request (field, &asked, NULL);
	line = g_strdup_printf ("%s: the field is as wide as asked (%d, asked %d)",
				when, place.width, asked + 2 * PAD);
	test_probe_report (out, asked > 0 && place.width == asked + 2 * PAD, line);
	g_free (line);

	/* A layout places its children where they are on the whole canvas. */
	top = (int) gtk_adjustment_get_value (vadj);
	bottom = top + gtk_widget_get_allocated_height (pane);
	line = g_strdup_printf ("%s: the field is in sight (%d to %d, sight %d to %d)",
				when, place.y, place.y + place.height, top, bottom);
	test_probe_report (out, place.y >= top && place.y + place.height <= bottom, line);
	g_free (line);
}

static gboolean
press (guint key, GdkModifierType mods)
{
	return gtk_accel_groups_activate (G_OBJECT (window), key, mods);
}

/* Up to 40 seconds in all, or more on a slow box. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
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
		/* And then a moment for the layout. */
		step = 1;
		step_at = waited;
		return G_SOURCE_CONTINUE;
	}

	since = waited - step_at;
	switch (step) {
	case 1:
		if (since < 10) {
			return G_SOURCE_CONTINUE;
		}
		atk_selection_add_selection (ATK_SELECTION (gtk_widget_get_accessible (pane)), 0);
		break;
	case 2:
		/* Rename turns on from an idle after the selection changes. */
		if (since < 5) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, press (GDK_KEY_F2, 0), "F2 is a shortcut in the window");
		break;
	case 3:
		if (since < 10) {
			return G_SOURCE_CONTINUE;
		}
		check_field ("first F2");
		/* Zooming ends the rename, as it always has. */
		press (GDK_KEY_equal, GDK_CONTROL_MASK);
		break;
	case 4:
		if (since < 10) {
			return G_SOURCE_CONTINUE;
		}
		press (GDK_KEY_equal, GDK_CONTROL_MASK);
		break;
	case 5:
		if (since < 20) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, test_probe_rename_field (pane) == NULL,
			"zooming ended the first rename");
		press (GDK_KEY_F2, 0);
		break;
	case 6:
		if (since < 10) {
			return G_SOURCE_CONTINUE;
		}
		check_field ("same file again after zooming in");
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
	if (folder_name == NULL) {
		return;
	}
	out = test_probe_open ("NEMO_RENAME_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
