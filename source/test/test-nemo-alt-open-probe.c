/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-alt-open-probe.c - opens a folder with Shift+Return from outside
   any event.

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

/* Preloaded into the real program by test-nemo-alt-open. Once the icon view
 * shows, it selects all and hands the icon container a Shift+Return straight
 * from a timeout, so GTK has no current event while the alternate open runs.
 * Then the window has to show the one folder there, $NEMO_ALTOPEN_NAME. One
 * "ok" or "FAIL" line goes to $NEMO_ALTOPEN_OUT, and "done" at the end. */

#include <string.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

#include "test-probe.h"

static FILE      *out;
static char      *name;
static GtkWidget *window;
static int        step;
static int        waited;

static void
shift_return (GtkWidget *container)
{
	GdkEvent *event = gdk_event_new (GDK_KEY_PRESS);

	event->key.window = g_object_ref (gtk_widget_get_window (container));
	event->key.send_event = TRUE;
	event->key.keyval = GDK_KEY_Return;
	event->key.state = GDK_SHIFT_MASK;
	event->key.time = GDK_CURRENT_TIME;
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (gdk_display_get_default ())));
	gtk_widget_event (container, event);
	gdk_event_free (event);
}

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const char *title;

	waited++;
	if (waited > test_probe_limit (100)) {
		test_probe_report (out, FALSE, step == 0 ? "timed out waiting for the icon view" : "the folder never opened");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	if (step == 0) {
		GtkWidget *container;

		window = test_probe_window ("NemoWindow");
		container = window != NULL ? test_probe_find (window, "NemoIconContainer", TRUE) : NULL;
		/* Let the first layout settle. */
		if (container == NULL || waited < 20) {
			return G_SOURCE_CONTINUE;
		}
		gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_a, GDK_CONTROL_MASK);
		shift_return (container);
		step++;
		waited = 0;
		return G_SOURCE_CONTINUE;
	}

	title = gtk_window_get_title (GTK_WINDOW (window));
	if (title == NULL || strstr (title, name) == NULL) {
		return G_SOURCE_CONTINUE;
	}
	test_probe_report (out, TRUE, "Shift+Return with no current event opens the folder");
	test_probe_finish (out);
	return G_SOURCE_REMOVE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	name = g_strdup (g_getenv ("NEMO_ALTOPEN_NAME"));
	out = name != NULL ? test_probe_open ("NEMO_ALTOPEN_OUT") : NULL;
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
