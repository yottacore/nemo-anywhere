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

static FILE       *out;
static const char *folder_path;
static const char *picture_path;
static GtkWidget  *window;
static GtkWidget  *props_alive;
static GtkWidget  *chooser_alive;
static gboolean    chooser_run_ended;
static int         waited;
static int         step;
static int         step_at;

static void
report (gboolean passed, const char *what)
{
	fprintf (out, "%s %s\n", passed ? "ok" : "FAIL", what);
	fflush (out);
}

static void
finish (void)
{
	fprintf (out, "done\n");
	fflush (out);
}

static gboolean
is_a (gpointer object, const char *type_name)
{
	GType type = g_type_from_name (type_name);

	return type != 0 && object != NULL && g_type_is_a (G_OBJECT_TYPE (object), type);
}

static GtkWidget *
find_toplevel (const char *type_name)
{
	GList *toplevels, *l;
	GtkWidget *found = NULL;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL; l = l->next) {
		if (is_a (l->data, type_name) && gtk_widget_get_mapped (l->data)) {
			found = l->data;
		}
	}
	g_list_free (toplevels);

	return found;
}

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

	if (++waited > 600) {
		report (FALSE, "the steps finished in time");
		finish ();
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = find_toplevel ("NemoWindow");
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
		report (gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_a, GDK_CONTROL_MASK), "Ctrl+A selects the file");
		report (gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_Return, GDK_MOD1_MASK), "Alt+Enter opens Properties");
		break;
	case 2:
		props = find_toplevel ("NemoPropertiesWindow");
		if (props == NULL) {
			if (waited - step_at > 100) {
				report (FALSE, "Properties opened");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "Properties opened");
		props_alive = props;
		g_object_add_weak_pointer (G_OBJECT (props), (gpointer *) &props_alive);
		break;
	case 3:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		button = props_alive != NULL ? find_icon_button (props_alive) : NULL;
		report (button != NULL, "Properties has the icon button");
		if (button == NULL) {
			finish ();
			return G_SOURCE_REMOVE;
		}
		g_idle_add (click_icon_button, button);
		break;
	case 4:
		chooser = find_toplevel ("GtkFileChooserDialog");
		if (chooser == NULL) {
			if (waited - step_at > 50) {
				report (FALSE, "the icon chooser opened");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "the icon chooser opened");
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
		report (props_alive == NULL, "Properties closed");
		report (chooser_alive == NULL && find_toplevel ("GtkFileChooserDialog") == NULL, "the icon chooser closed with Properties");
		if (chooser_alive != NULL) {
			/* The answer the person gives the orphaned chooser goes to the freed window. */
			gtk_dialog_response (GTK_DIALOG (chooser_alive), GTK_RESPONSE_OK);
		}
		break;
	case 7:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		report (chooser_run_ended, "the chooser's run ended");
		report (find_toplevel ("NemoWindow") == window, "the program is still running");
		finish ();
		return G_SOURCE_REMOVE;
	}

	step++;
	step_at = waited;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *path = g_getenv ("NEMO_ICONCHOOSER_OUT");

	folder_path = g_strdup (g_getenv ("NEMO_ICONCHOOSER_FOLDER"));
	picture_path = g_strdup (g_getenv ("NEMO_ICONCHOOSER_PICTURE"));
	if (path == NULL || folder_path == NULL || picture_path == NULL) {
		return;
	}
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "w");
	/* Anything the program starts loads this too, and would empty the file again. */
	g_unsetenv ("NEMO_ICONCHOOSER_OUT");
	g_unsetenv ("NEMO_ICONCHOOSER_FOLDER");
	g_unsetenv ("NEMO_ICONCHOOSER_PICTURE");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
