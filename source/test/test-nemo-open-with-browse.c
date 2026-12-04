/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-open-with-browse.c - a program picked with Open With's browse
   button fills the custom command box with a line the box takes.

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

/* The browse button runs its own file chooser. The test picks a program in a folder with a space in its name, the way Program Files has one, and accepts. The box has to read the line back as that program: its icon says so and OK comes on (2026112815520059). */

#include <config.h>

#include <string.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-mime-application-chooser.h>
#include <libnemo-private/nemo-user-text.h>

#include "test-scratch.h"
#include "test-check.h"

#define PICK_SECONDS 30

typedef struct {
	const char *program;
	gint64      until;
	gboolean    asked;
	gboolean    accepted;
	gboolean    gave_up;
	gboolean    stopped;
} Pick;

static GtkWidget *
file_chooser_dialog (void)
{
	GList *windows = gtk_window_list_toplevels ();
	GtkWidget *found = NULL;

	for (GList *l = windows; l != NULL && found == NULL; l = l->next) {
		if (GTK_IS_FILE_CHOOSER_DIALOG (l->data)) {
			found = l->data;
		}
	}
	g_list_free (windows);
	return found;
}

/* A Home or Desktop button holds its icon beside its label, in a box. counts[0] is those with the icon in, counts[1] those still waiting for it. */
static void
count_path_bar_icons (GtkWidget *widget, gpointer data)
{
	guint *counts = data;

	if (GTK_IS_IMAGE (widget) && GTK_IS_BOX (gtk_widget_get_parent (widget))) {
		counts[gtk_image_get_storage_type (GTK_IMAGE (widget)) == GTK_IMAGE_EMPTY]++;
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), count_path_bar_icons, data);
	}
}

static GtkWidget *
find_by_type_name (GtkWidget *widget, const char *name)
{
	GtkWidget *found = NULL;

	if (g_strcmp0 (G_OBJECT_TYPE_NAME (widget), name) == 0) {
		return widget;
	}
	if (GTK_IS_CONTAINER (widget)) {
		GList *children = gtk_container_get_children (GTK_CONTAINER (widget));

		for (GList *l = children; l != NULL && found == NULL; l = l->next) {
			found = find_by_type_name (l->data, name);
		}
		g_list_free (children);
	}
	return found;
}

/* GTK 3.24's path bar looks up the Home button's icon in the background the first time it shows one, and keeps it after. A button that goes while its lookup is out is freed without the lookup being cancelled, and the lookup's callback then asserts on the freed button. The chooser can show another folder first, such as "/", before the home folder it was asked for, and a pick while the home folder's buttons are being made drops them, so under load an early pick raced the Home icon. The pick waits until the path bar shows the Home button with its icon in. */
static gboolean
path_bar_settled (GtkWidget *dialog)
{
	GtkWidget *bar = find_by_type_name (dialog, "GtkPathBar");
	guint counts[2] = { 0, 0 };

	if (bar == NULL) {
		return FALSE;
	}
	gtk_container_forall (GTK_CONTAINER (bar), count_path_bar_icons, counts);
	return counts[0] > 0 && counts[1] == 0;
}

/* The chooser reads its folder in the background, so the pick is made once it shows and its path bar has settled, and OK pressed once the chooser says the program is the one picked. */
static gboolean
pick_cb (gpointer data)
{
	Pick *pick = data;
	GtkWidget *dialog = file_chooser_dialog ();
	g_autofree char *picked = NULL;

	if (g_get_monotonic_time () > pick->until) {
		pick->gave_up = TRUE;
		pick->stopped = TRUE;
		if (dialog != NULL) {
			gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_CANCEL);
		}
		return G_SOURCE_REMOVE;
	}

	if (dialog == NULL) {
		return G_SOURCE_CONTINUE;
	}

	if (!pick->asked) {
		if (!path_bar_settled (dialog)) {
			return G_SOURCE_CONTINUE;
		}
		pick->asked = gtk_file_chooser_set_filename (GTK_FILE_CHOOSER (dialog), pick->program);
		return G_SOURCE_CONTINUE;
	}

	picked = gtk_file_chooser_get_filename (GTK_FILE_CHOOSER (dialog));
	if (!pick->accepted && g_strcmp0 (picked, pick->program) == 0) {
		pick->accepted = TRUE;
		gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_ACCEPT);
	}
	return G_SOURCE_CONTINUE;
}

/* A type with nothing set to open it, as most have on a fresh box, had the box's command compared with a NULL default, which GLib reports as a critical. */
static int criticals = 0;

static void
count_critical (const gchar *domain, GLogLevelFlags level, const gchar *message, gpointer data)
{
	criticals++;
	g_log_default_handler (domain, level, message, data);
}

/* The custom command box, the one entry outside the program list, and the browse button beside it. */
static gboolean
find_custom (GtkWidget *widget, GtkWidget **entry, GtkWidget **browse)
{
	if (GTK_IS_APP_CHOOSER_WIDGET (widget)) {
		return FALSE;
	}

	if (GTK_IS_ENTRY (widget)) {
		GtkWidget *box = gtk_widget_get_parent (widget);
		GList *children = gtk_container_get_children (GTK_CONTAINER (box));

		for (GList *l = children; l != NULL; l = l->next) {
			if (GTK_IS_BUTTON (l->data)) {
				*entry = widget;
				*browse = l->data;
			}
		}
		g_list_free (children);
		return *entry != NULL;
	}

	if (GTK_IS_CONTAINER (widget)) {
		GList *children = gtk_container_get_children (GTK_CONTAINER (widget));
		gboolean found = FALSE;

		for (GList *l = children; l != NULL && !found; l = l->next) {
			found = find_custom (l->data, entry, browse);
		}
		g_list_free (children);
		return found;
	}

	return FALSE;
}

static char *
make_program (const char *scratch)
{
	g_autofree char *folder = g_build_filename (scratch, "Program Files", "Viewer", NULL);
#ifdef G_OS_WIN32
	char *program = g_build_filename (folder, "viewer.exe", NULL);
#else
	char *program = g_build_filename (folder, "viewer", NULL);
#endif

	check (g_mkdir_with_parents (folder, 0700) == 0);
	check (g_file_set_contents (program, "", 0, NULL));
	check (g_chmod (program, 0700) == 0);
	return program;
}

int
main (int argc, char **argv)
{
	g_autofree char *home = test_scratch_config_home ("nemo-open-with-browse-home-XXXXXX");
	g_autofree char *scratch = test_scratch_dir ("nemo-open-with-browse-XXXXXX", NULL);
	g_autofree char *program = NULL;
	g_autofree char *content_type = NULL;
	g_autofree char *want = NULL;
	GtkWidget *ok, *chooser, *entry = NULL, *browse = NULL;
	Pick pick = { 0 };
	guint source;

	if (home == NULL || scratch == NULL) {
		g_printerr ("FAIL: could not make a temp dir\n");
		return 1;
	}
	/* the file chooser saves its own settings on close, and the suite has no dconf to take them */
	g_setenv ("GSETTINGS_BACKEND", "memory", TRUE);
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	nemo_global_preferences_init ();

	program = make_program (scratch);
	content_type = g_content_type_from_mime_type ("text/plain");
	ok = g_object_ref_sink (gtk_button_new ());
	chooser = g_object_ref_sink (nemo_mime_application_chooser_new ("file:///nowhere/a.txt", NULL, content_type, ok));

	check (find_custom (chooser, &entry, &browse));
	if (entry == NULL) {
		return 1;
	}

	g_log_set_handler ("GLib-GIO", G_LOG_LEVEL_CRITICAL, count_critical, NULL);
	g_log_set_handler ("GLib-GObject", G_LOG_LEVEL_CRITICAL, count_critical, NULL);
	pick.program = program;
	pick.until = g_get_monotonic_time () + PICK_SECONDS * G_USEC_PER_SEC;
	source = g_timeout_add (100, pick_cb, &pick);
	gtk_button_clicked (GTK_BUTTON (browse));
	if (!pick.stopped) {
		g_source_remove (source);
	}

	check (pick.accepted);
	check (!pick.gave_up);

	/* The program, read back the way the box reads it, quoted as this platform quotes. */
	want = nemo_user_text_quote (program);
	g_print ("box: %s\n", gtk_entry_get_text (GTK_ENTRY (entry)));
	check (g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (entry)), want) == 0);
	{
		gint argc_back = 0;
		g_auto (GStrv) argv_back = NULL;

		check (nemo_user_text_split_command (gtk_entry_get_text (GTK_ENTRY (entry)), &argc_back, &argv_back, NULL));
		check (argc_back == 1 && g_strcmp0 (argv_back[0], program) == 0);
	}
	check (g_strcmp0 (gtk_entry_get_icon_name (GTK_ENTRY (entry), GTK_ENTRY_ICON_SECONDARY), "ok") == 0);
	check (gtk_widget_get_sensitive (ok));
	check (criticals == 0);

	gtk_widget_destroy (chooser);
	g_object_unref (chooser);
	gtk_widget_destroy (ok);
	g_object_unref (ok);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return 1;
	}
	g_print ("OK\n");
	return 0;
}
