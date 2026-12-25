/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-icon-chooser-closed-probe.c - Properties closing while its icon chooser is open.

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

/* Preloaded into the real program by test-nemo-icon-chooser-closed. Once the window shows $NEMO_ICONCHOOSER_FOLDER it opens Properties on its one
 * file, presses the icon button and, with the chooser up and a picture picked, closes Properties, as the window manager or the file going away does.
 * The chooser has to close with it, and the program keep running. One "ok" or "FAIL" line per check goes to $NEMO_ICONCHOOSER_OUT, and "done" at the end.
 *
 * No symbol of the program is used. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gtk/gtk.h>

#include "test-probe.h"

static FILE       *out;
static char       *folder_path;
static char       *picture_path;
static GtkWidget  *window;
static GtkWidget  *props_alive;
static GtkWidget  *chooser_alive;
static gboolean    chooser_run_ended;
static int         waited;
static int         step;
static int         step_at;

/* The icon button is the only button whose child is an image. */
static GtkWidget *
find_icon_button (GtkWidget *widget)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (GTK_IS_BUTTON (widget) && GTK_IS_IMAGE (gtk_bin_get_child (GTK_BIN (widget)))) {
		return widget;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return NULL;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = find_icon_button (l->data);
	}
	g_list_free (children);

	return found;
}

/* Its own source, since the click runs the chooser's loop until the chooser ends, and tick has to keep running inside it. */
static gboolean
click_icon_button (gpointer data)
{
	gtk_button_clicked (GTK_BUTTON (data));
	chooser_run_ended = TRUE;
	return G_SOURCE_REMOVE;
}

/* Up to 60 seconds in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const char *title;
	char *base;
	gboolean showing;
	GtkWidget *props, *button, *chooser;

	if (++waited > test_probe_limit (600)) {
		test_probe_report (out, FALSE, "the steps finished in time");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		base = g_path_get_basename (folder_path);
		showing = title != NULL && g_str_has_prefix (title, base);
		g_free (base);
		if (!showing) {
			return G_SOURCE_CONTINUE;
		}
		break;
	case 1:
		if (waited - step_at < 20) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_a, GDK_CONTROL_MASK), "Ctrl+A selects the file");
		test_probe_report (out, gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_Return, GDK_MOD1_MASK), "Alt+Enter opens Properties");
		break;
	case 2:
		props = test_probe_window ("NemoPropertiesWindow");
		if (props == NULL) {
			if (waited - step_at > test_probe_limit (100)) {
				test_probe_report (out, FALSE, "Properties opened");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, TRUE, "Properties opened");
		props_alive = props;
		g_object_add_weak_pointer (G_OBJECT (props), (gpointer *) &props_alive);
		break;
	case 3:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		button = props_alive != NULL ? find_icon_button (props_alive) : NULL;
		test_probe_report (out, button != NULL, "Properties has the icon button");
		if (button == NULL) {
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		g_idle_add (click_icon_button, button);
		break;
	case 4:
		chooser = test_probe_window ("GtkFileChooserDialog");
		if (chooser == NULL) {
			if (waited - step_at > test_probe_limit (50)) {
				test_probe_report (out, FALSE, "the icon chooser opened");
				test_probe_finish (out);
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, TRUE, "the icon chooser opened");
		chooser_alive = chooser;
		g_object_add_weak_pointer (G_OBJECT (chooser), (gpointer *) &chooser_alive);
		gtk_file_chooser_set_filename (GTK_FILE_CHOOSER (chooser), picture_path);
		break;
	case 5:
		if (waited - step_at < 5) {
			return G_SOURCE_CONTINUE;
		}
		/* A close by the window manager and the file going away both end here. */
		gtk_widget_destroy (props_alive);
		break;
	case 6:
		if (waited - step_at < 5) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, props_alive == NULL, "Properties closed");
		test_probe_report (out, chooser_alive == NULL && test_probe_window ("GtkFileChooserDialog") == NULL, "the icon chooser closed with Properties");
		if (chooser_alive != NULL) {
			/* The answer the person gives the orphaned chooser goes to the freed window. */
			gtk_dialog_response (GTK_DIALOG (chooser_alive), GTK_RESPONSE_OK);
		}
		break;
	case 7:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, chooser_run_ended, "the chooser's run ended");
		test_probe_report (out, test_probe_window ("NemoWindow") == window, "the program is still running");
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
	folder_path = g_strdup (g_getenv ("NEMO_ICONCHOOSER_FOLDER"));
	picture_path = g_strdup (g_getenv ("NEMO_ICONCHOOSER_PICTURE"));
	if (folder_path == NULL || picture_path == NULL || (out = test_probe_open ("NEMO_ICONCHOOSER_OUT")) == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
