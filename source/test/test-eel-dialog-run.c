/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-eel-dialog-run.c - a question whose asker closes under it.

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


/* eel_dialog_run and eel_dialog_ask have to end when the widget they ask for is destroyed, and never give back an answer or a dialog that's gone. Needs a display and skips without one. */

#include <config.h>

#include <stdlib.h>
#include <gtk/gtk.h>

#include <eel/eel-stock-dialogs.h>

#include "test-check.h"
#include "test-gui.h"

typedef struct {
	GtkWidget *answer;	/* gets OK, or NULL */
	GtkWidget *close;	/* destroyed after that, in the same turn, or NULL */
} Act;

static gboolean
act_cb (gpointer data)
{
	Act *act = data;

	if (act->answer != NULL) {
		gtk_dialog_response (GTK_DIALOG (act->answer), GTK_RESPONSE_OK);
	}
	if (act->close != NULL) {
		gtk_widget_destroy (act->close);
	}

	return G_SOURCE_REMOVE;
}

static GtkWidget *
new_dialog (GtkWidget *parent, GtkDialogFlags flags)
{
	return gtk_dialog_new_with_buttons ("Asked", GTK_WINDOW (parent), flags, "OK", GTK_RESPONSE_OK, NULL);
}

static GtkWidget *
new_window (GtkWidget **child)
{
	GtkWidget *window = gtk_window_new (GTK_WINDOW_TOPLEVEL);

	*child = gtk_label_new ("asker");
	gtk_container_add (GTK_CONTAINER (window), *child);
	gtk_widget_show_all (window);

	return window;
}

static guint
destroy_handlers (GtkWidget *widget)
{
	guint id = g_signal_lookup ("destroy", GTK_TYPE_WIDGET);

	return g_signal_handler_find (widget, G_SIGNAL_MATCH_ID, id, 0, NULL, NULL, NULL) != 0 ? 1 : 0;
}

static void
check_answered (void)
{
	GtkWidget *child, *window = new_window (&child);
	GtkWidget *dialog = new_dialog (window, 0);
	Act act = { dialog, NULL };

	g_idle_add (act_cb, &act);
	check (eel_dialog_run (&dialog, child) == GTK_RESPONSE_OK);
	check (dialog == act.answer);
	check (destroy_handlers (child) == 0);
	g_clear_pointer (&dialog, gtk_widget_destroy);

	dialog = act.answer = new_dialog (window, 0);
	g_object_add_weak_pointer (G_OBJECT (dialog), (gpointer *) &dialog);
	g_idle_add (act_cb, &act);
	check (eel_dialog_ask (GTK_DIALOG (dialog), child) == GTK_RESPONSE_OK);
	check (dialog == NULL);
	gtk_widget_destroy (window);
}

/* answered says OK is clicked first, in the same turn, which still can't count. */
static void
check_owner_gone (GtkDialogFlags flags, gboolean answered)
{
	GtkWidget *child, *window = new_window (&child);
	GtkWidget *dialog = new_dialog (window, flags);
	GtkWidget *up = dialog;
	Act act = { answered ? dialog : NULL, window };

	g_object_add_weak_pointer (G_OBJECT (up), (gpointer *) &up);
	g_idle_add (act_cb, &act);
	check (eel_dialog_run (&dialog, child) == GTK_RESPONSE_NONE);
	check (dialog == NULL);
	check (up == NULL);
	check (eel_dialog_run (&dialog, NULL) == GTK_RESPONSE_NONE);
}

/* A job's question stays up after its window goes, and still counts. */
static void
check_no_owner (void)
{
	GtkWidget *child, *window = new_window (&child);
	GtkWidget *dialog = new_dialog (window, 0);
	Act closes = { NULL, window };
	Act answers = { dialog, NULL };

	g_idle_add (act_cb, &closes);
	g_timeout_add (200, act_cb, &answers);
	check (eel_dialog_run (&dialog, NULL) == GTK_RESPONSE_OK);
	check (dialog != NULL);
	g_clear_pointer (&dialog, gtk_widget_destroy);
}

/* One that won't take a closed box for an answer has to end all the same. */
static void
check_simple_dialog (void)
{
	GtkWidget *child, *window = new_window (&child);
	Act act = { NULL, window };

	g_idle_add (act_cb, &act);
	check (eel_run_simple_dialog (child, TRUE, GTK_MESSAGE_QUESTION, "Go on?", "Or not.", "No", "Yes", NULL) == GTK_RESPONSE_NONE);
}

int
main (int argc, char *argv[])
{
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	/* A stale pointer is a critical at best. Not from every library, since Pango has one of its own under wine. */
	g_log_set_fatal_mask ("GLib-GObject", G_LOG_LEVEL_CRITICAL | G_LOG_FATAL_MASK);
	g_log_set_fatal_mask ("Gtk", G_LOG_LEVEL_CRITICAL | G_LOG_FATAL_MASK);

	check_answered ();
	check_owner_gone (0, FALSE);
	check_owner_gone (0, TRUE);
	check_owner_gone (GTK_DIALOG_DESTROY_WITH_PARENT, FALSE);
	check_owner_gone (GTK_DIALOG_DESTROY_WITH_PARENT, TRUE);
	check_no_owner ();
	check_simple_dialog ();
	test_settle ();

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("OK\n");
	return EXIT_SUCCESS;
}
