/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-system-dir.c - which launchers count as trusted by where they are.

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

/* A launcher that isn't executable runs with no question when it is under a system data folder. That test was a bare prefix match, so an empty XDG_DATA_DIRS entry, as in a trailing colon, matched every path, and /x/share matched /x/share-extracted. Checked both on the path test and on the trust the folder loader gives a downloaded launcher. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-scratch.h"
#include "test-check.h"

static void
check_in_system_dir (const char *root, const char *rel, gboolean want)
{
	char *path = g_build_filename (root, rel, NULL);
	GFile *file = g_file_new_for_path (path);

	if (nemo_is_in_system_dir (file) != want) {
		g_printerr ("FAIL: %s %s in a system folder\n", rel, want ? "should be" : "should not be");
		failures++;
	}
	g_object_unref (file);
	g_free (path);
}

#ifndef G_OS_WIN32
static void
ready_cb (G_GNUC_UNUSED NemoFile *file, gpointer data)
{
	g_main_loop_quit (data);
}

static char *
write_launcher (const char *root, const char *rel)
{
	char *path = g_build_filename (root, rel, NULL);
	char *dir = g_path_get_dirname (path);

	g_mkdir_with_parents (dir, 0700);
	if (!g_file_set_contents (path, "[Desktop Entry]\nType=Application\nName=Report.pdf\nExec=true\n", -1, NULL)) {
		g_printerr ("FAIL: cannot write %s\n", path);
		failures++;
	}
	g_chmod (path, 0644);
	g_free (dir);
	return path;
}

/* The trust the folder loader gives a launcher, which decides whether a double-click asks first. */
static void
check_trusted_launcher (const char *root, const char *rel, gboolean want)
{
	char *path = write_launcher (root, rel);
	GFile *location = g_file_new_for_path (path);
	NemoFile *file = nemo_file_get (location);
	GMainLoop *loop = g_main_loop_new (NULL, FALSE);

	nemo_file_call_when_ready (file, NEMO_FILE_ATTRIBUTE_INFO | NEMO_FILE_ATTRIBUTE_LINK_INFO, ready_cb, loop);
	g_main_loop_run (loop);

	if (!nemo_file_is_launcher (file)) {
		g_printerr ("FAIL: %s isn't read as a launcher\n", rel);
		failures++;
	} else if (nemo_file_is_trusted_link (file) != want) {
		g_printerr ("FAIL: launcher %s %s trusted\n", rel, want ? "should be" : "should not be");
		failures++;
	}

	g_main_loop_unref (loop);
	nemo_file_unref (file);
	g_object_unref (location);
	g_free (path);
}
#endif

int
main (int argc, char *argv[])
{
	const char *sys_dirs;
	char *root, *config, *list;

	root = test_scratch_dir ("nemo-sysdir-XXXXXX", NULL);
	g_assert (root != NULL);

	config = g_build_filename (root, "config", NULL);
	g_mkdir_with_parents (config, 0700);
	test_scratch_point_config_at (config);

	/* Set before anything reads the list, since GLib keeps the first one. The system folders stay on it for the type database, and the trailing separator is the empty entry. */
	sys_dirs = g_getenv ("XDG_DATA_DIRS");
	if (sys_dirs == NULL || sys_dirs[0] == '\0') {
		sys_dirs = "/usr/local/share:/usr/share";
	}
	list = g_strdup_printf ("%s/share%s%s/other/share/%s%s%s", root, G_SEARCHPATH_SEPARATOR_S, root, G_SEARCHPATH_SEPARATOR_S, sys_dirs, G_SEARCHPATH_SEPARATOR_S);
	g_setenv ("XDG_DATA_DIRS", list, TRUE);
	g_setenv ("HOME", root, TRUE);

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	check_in_system_dir (root, "share", TRUE);
	check_in_system_dir (root, "share/applications/a.desktop", TRUE);
	check_in_system_dir (root, "other/share/applications/a.desktop", TRUE);
	check_in_system_dir (root, "Downloads/Report.pdf.desktop", FALSE);
	check_in_system_dir (root, "share-extracted/Report.pdf.desktop", FALSE);
	check_in_system_dir (root, "sharex/Report.pdf.desktop", FALSE);
	check_in_system_dir (root, "other/share2/Report.pdf.desktop", FALSE);
	check_in_system_dir (root, "Report.pdf.desktop", FALSE);
	check_in_system_dir (root, ".gnome2/panel.desktop", TRUE);
	check_in_system_dir (root, ".gnome2-old/Report.pdf.desktop", FALSE);

#ifndef G_OS_WIN32
	/* Windows runs no launcher, so none is read as one there. */
	check_trusted_launcher (root, "Downloads/Report.pdf.desktop", FALSE);
	check_trusted_launcher (root, "share-extracted/Report.pdf.desktop", FALSE);
	check_trusted_launcher (root, "share/applications/app.desktop", TRUE);
#endif

	g_free (list);
	g_free (config);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("system-dir: all checks passed\n");
	return EXIT_SUCCESS;
}
