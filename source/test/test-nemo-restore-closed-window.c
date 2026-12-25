/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-restore-closed-window.c - Restore from Trash after its window closed.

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

/* Restore from Trash makes the original folders in a thread first, then moves the items back. A window closed in between was still handed to the move, freed, as its parent (2026112815520081). Here the window goes before the folders are made, and the item has to come back with no critical on the way. The item is a plain file given its original path by hand, since a real trash here would need gvfs. */

#include "test.h"

#include <stdlib.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-private.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-scratch.h"
#include "test-check.h"

#define RESTORE_TIMEOUT_SECONDS 20

static int criticals;
static const char *restored_path;
static const char *source_path;
static int settle;

static void
count_logs (const char *domain, GLogLevelFlags level, const char *message, gpointer data)
{
	if ((level & (G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_ERROR)) != 0) {
		criticals++;
	}
	g_log_default_handler (domain, level, message, data);
}

static gboolean
exists (const char *path)
{
	GStatBuf st;

	return g_lstat (path, &st) == 0;
}

/* Back where it came from, and then a little longer so the job winds down too. */
static gboolean
poll_restored (G_GNUC_UNUSED gpointer data)
{
	if (exists (restored_path) && !exists (source_path) && ++settle >= 5) {
		gtk_main_quit ();
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

static gboolean
give_up (gpointer data)
{
	GList *windows, *l;

	/* main would remove it again, which is a critical, and those are counted. */
	*(guint *) data = 0;
	g_printerr ("FAIL: nothing was restored within %.0f seconds\n", RESTORE_TIMEOUT_SECONDS * test_slowness ());
	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		char *text = NULL;

		if (GTK_IS_MESSAGE_DIALOG (l->data)) {
			g_object_get (l->data, "text", &text, NULL);
		}
		g_printerr ("  open: %s %s\n", G_OBJECT_TYPE_NAME (l->data), text != NULL ? text : gtk_window_get_title (l->data) != NULL ? gtk_window_get_title (l->data) : "");
		g_free (text);
	}
	g_list_free (windows);
	failures++;
	gtk_main_quit ();
	return G_SOURCE_REMOVE;
}

int
main (int argc, char *argv[])
{
	char *config, *root, *source, *gone_dir, *restored;
	GtkWidget *window;
	GtkWidget *watch;
	NemoFile *file;
	GFile *location;
	GList *files;
	guint poll_id, timeout_id;

	/* The move asks the delete test guard otherwise, and nobody is here to answer. It's read once, so it's set before anything asks. */
	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);
	config = test_scratch_config_home ("nemo-restore-closed-home-XXXXXX");
	test_init (&argc, &argv);
	/* GDK logs criticals of its own with no monitor, as in a service session on Windows, and this counts them. The windowed run tests it. */
	if (gdk_display_get_n_monitors (gdk_display_get_default ()) == 0) {
		g_print ("SKIP: no monitor\n");
		g_free (config);
		return 77;
	}
	g_log_set_default_handler (count_logs, NULL);
	nemo_global_preferences_init ();

	root = test_scratch_dir ("nemo-restore-closed-XXXXXX", NULL);
	source = g_build_filename (root, "item.txt", NULL);
	gone_dir = g_build_filename (root, "gone", "deeper", NULL);
	restored = g_build_filename (gone_dir, "item.txt", NULL);
	check (g_file_set_contents (source, "come back", -1, NULL));
	source_path = source;
	restored_path = restored;

	location = g_file_new_for_path (source);
	file = nemo_file_get (location);
	g_object_unref (location);
	g_free (file->details->trash_orig_path);
	file->details->trash_orig_path = g_strdup (restored);

	window = test_window_new ("restore closed window test", 5);
	gtk_widget_show (window);
	watch = window;
	g_object_add_weak_pointer (G_OBJECT (window), (gpointer *) &watch);

	files = g_list_prepend (NULL, file);
	nemo_restore_files_from_trash (files, GTK_WINDOW (window));
	g_list_free (files);

	/* Before the main loop runs again, so the folders can't be made yet. */
	gtk_widget_destroy (window);
	check (watch == NULL);
	if (watch != NULL) {
		g_printerr ("the window is still there, so the test proves nothing\n");
		g_object_remove_weak_pointer (G_OBJECT (watch), (gpointer *) &watch);
	}

	poll_id = g_timeout_add (100, poll_restored, NULL);
	timeout_id = g_timeout_add_seconds ((guint) (RESTORE_TIMEOUT_SECONDS * test_slowness ()), give_up, &timeout_id);
	gtk_main ();
	if (timeout_id != 0) {
		g_source_remove (timeout_id);
	}
	if (settle < 5) {
		g_source_remove (poll_id);
	}

	check (exists (restored));
	check (!exists (source));
	check (criticals == 0);
	if (criticals > 0) {
		g_printerr ("%d critical(s) on the way\n", criticals);
	}

	g_free (file->details->trash_orig_path);
	file->details->trash_orig_path = NULL;
	nemo_file_unref (file);
	g_free (restored);
	g_free (gone_dir);
	g_free (source);
	g_free (root);
	g_free (config);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
