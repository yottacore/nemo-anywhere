/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-shortcut-run-probe.c - opens what's in a folder and answers the
   question that shows.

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

/* Preloaded into the real program by test-nemo-shortcut-run. Once the icon view shows, it selects all and presses Return, or with $NEMO_SHORTRUN_DROP set to a launcher's URI, drops $NEMO_SHORTRUN_DROP_ITEM on it the way the icon view's drag code does. If a question shows within 10 seconds, it writes "dialog <text>" and answers it as $NEMO_SHORTRUN_ANSWER says: "run" takes the default button, as Enter does, and "cancel" cancels. Otherwise it writes "no dialog". Then it gives a program 5 seconds to start and writes "done". */

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

#include "test-probe-view.h"
#include "test-probe.h"

static FILE       *out;
static char       *answer;
static char       *drop_target;
static char       *drop_item;
static GtkWidget  *window;
static int         step;
static int         waited;

static void
press_return (GtkWidget *container)
{
	GdkEvent *event = gdk_event_new (GDK_KEY_PRESS);

	event->key.window = g_object_ref (gtk_widget_get_window (container));
	event->key.send_event = TRUE;
	event->key.keyval = GDK_KEY_Return;
	event->key.time = GDK_CURRENT_TIME;
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (gdk_display_get_default ())));
	gtk_widget_event (container, event);
	gdk_event_free (event);
}

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	waited++;

	if (step == 0) {
		GtkWidget *container;

		if (waited > test_probe_limit (200)) {
			test_probe_report (out, FALSE, "timed out waiting for the icon view");
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		window = test_probe_window ("NemoWindow");
		container = window != NULL ? test_probe_view (window, FALSE) : NULL;
		/* Let the first layout settle. */
		if (container == NULL || waited < 20) {
			return G_SOURCE_CONTINUE;
		}
		if (drop_target != NULL) {
			GList *items = g_list_append (NULL, drop_item);

			g_signal_emit_by_name (container, "move_copy_items", items, NULL, drop_target, GDK_ACTION_COPY, 0, 0);
			g_list_free (items);
		} else {
			gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_a, GDK_CONTROL_MASK);
			press_return (container);
		}
		step++;
		waited = 0;
		return G_SOURCE_CONTINUE;
	}

	if (step == 1) {
		GtkWidget *dialog = test_probe_window ("GtkMessageDialog");
		char *text = NULL;

		if (dialog == NULL) {
			if (waited > test_probe_limit (100)) {
				fprintf (out, "no dialog\n");
				fflush (out);
				step++;
				waited = 0;
			}
			return G_SOURCE_CONTINUE;
		}
		g_object_get (dialog, "text", &text, NULL);
		fprintf (out, "dialog %s\n", text != NULL ? text : "");
		fflush (out);
		g_free (text);
		if (g_strcmp0 (answer, "run") == 0) {
			gtk_window_activate_default (GTK_WINDOW (dialog));
		} else {
			gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_CANCEL);
		}
		step++;
		waited = 0;
		return G_SOURCE_CONTINUE;
	}

	if (waited < 50) {
		return G_SOURCE_CONTINUE;
	}
	test_probe_finish (out);
	return G_SOURCE_REMOVE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	answer = g_strdup (g_getenv ("NEMO_SHORTRUN_ANSWER"));
	drop_target = g_strdup (g_getenv ("NEMO_SHORTRUN_DROP"));
	drop_item = g_strdup (g_getenv ("NEMO_SHORTRUN_DROP_ITEM"));
	out = test_probe_open ("NEMO_SHORTRUN_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
