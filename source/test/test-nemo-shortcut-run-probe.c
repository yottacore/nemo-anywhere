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

#include <stdio.h>
#include <string.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

static FILE       *out;
static char       *answer;
static char       *drop_target;
static char       *drop_item;
static GtkWidget  *window;
static int         step;
static int         waited;

static gboolean
is_a (GtkWidget *widget, const char *type_name)
{
	GType type = g_type_from_name (type_name);

	return type != 0 && widget != NULL && g_type_is_a (G_OBJECT_TYPE (widget), type);
}

static void
find_container_cb (GtkWidget *widget, gpointer data)
{
	GtkWidget **found = data;

	if (*found != NULL) {
		return;
	}
	if (is_a (widget, "NemoIconContainer") && gtk_widget_get_mapped (widget)) {
		*found = widget;
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_container_cb, data);
	}
}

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

static GtkWidget *
find_question (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l;
	GtkWidget *found = NULL;

	for (l = toplevels; l != NULL && found == NULL; l = l->next) {
		if (GTK_IS_MESSAGE_DIALOG (l->data) && gtk_widget_get_mapped (l->data)) {
			found = l->data;
		}
	}
	g_list_free (toplevels);
	return found;
}

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	waited++;

	if (step == 0) {
		GList *toplevels;
		GList *l;
		GtkWidget *container = NULL;

		if (waited > 100) {
			fprintf (out, "FAIL timed out waiting for the icon view\ndone\n");
			fflush (out);
			return G_SOURCE_REMOVE;
		}
		toplevels = gtk_window_list_toplevels ();
		for (l = toplevels; l != NULL; l = l->next) {
			if (is_a (l->data, "NemoWindow") && gtk_widget_get_mapped (l->data)) {
				window = l->data;
			}
		}
		g_list_free (toplevels);
		if (window == NULL) {
			return G_SOURCE_CONTINUE;
		}
		find_container_cb (window, &container);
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
		GtkWidget *dialog = find_question ();
		char *text = NULL;

		if (dialog == NULL) {
			if (waited > 100) {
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
	fprintf (out, "done\n");
	fflush (out);
	return G_SOURCE_REMOVE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *path = g_getenv ("NEMO_SHORTRUN_OUT");

	answer = g_strdup (g_getenv ("NEMO_SHORTRUN_ANSWER"));
	drop_target = g_strdup (g_getenv ("NEMO_SHORTRUN_DROP"));
	drop_item = g_strdup (g_getenv ("NEMO_SHORTRUN_DROP_ITEM"));
	if (path == NULL) {
		return;
	}
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "w");
	/* The program it starts loads this too. */
	g_unsetenv ("NEMO_SHORTRUN_OUT");
	g_unsetenv ("NEMO_SHORTRUN_ANSWER");
	g_unsetenv ("NEMO_SHORTRUN_DROP");
	g_unsetenv ("NEMO_SHORTRUN_DROP_ITEM");
	g_unsetenv ("LD_PRELOAD");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
