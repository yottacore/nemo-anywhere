/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-desktop-dir.c - where the Desktop is, and that looking for it doesn't make it.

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

/* The Desktop lookup made the folder, and the path bar asks for it in every window, so a home with none got one. On Windows it read only the XDG file, so a Desktop the shell keeps elsewhere, such as in OneDrive, was missed for an empty one in the profile, while the default bookmarks asked the shell. Here the XDG file names a Desktop that isn't there: off Windows that's the path returned, and on Windows the shell's is. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-scratch.h"
#include "test-check.h"

static gboolean
same_path (const char *a, const char *b)
{
	GFile *fa = g_file_new_for_path (a);
	GFile *fb = g_file_new_for_path (b);
	gboolean same = g_file_equal (fa, fb);

	if (!same) {
		g_printerr ("got %s, want %s\n", a, b);
	}
	g_object_unref (fa);
	g_object_unref (fb);
	return same;
}

int
main (int argc, char *argv[])
{
	char *root, *config, *dirs_file, *moved, *plain, *want, *got, *uri;
	GFile *location, *want_file;

	root = test_scratch_dir ("nemo-desktopdir-XXXXXX", NULL);
	g_assert (root != NULL);

	/* Before anything reads it, since GLib and the XDG cache both keep the first. */
	config = g_build_filename (root, "config", NULL);
	g_mkdir_with_parents (config, 0700);
	test_scratch_point_config_at (config);
	g_setenv ("HOME", root, TRUE);

	dirs_file = g_build_filename (config, "user-dirs.dirs", NULL);
	check (g_file_set_contents (dirs_file, "XDG_DESKTOP_DIR=\"$HOME/Moved Desk\"\n", -1, NULL));
	moved = g_build_filename (root, "Moved Desk", NULL);
	plain = g_build_filename (root, "Desktop", NULL);

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

#ifdef G_OS_WIN32
	want = g_strdup (g_get_user_special_dir (G_USER_DIRECTORY_DESKTOP));
#else
	want = g_strdup (moved);
#endif
	want_file = g_file_new_for_path (want);

	got = nemo_get_desktop_directory ();
	check (same_path (got, want));
	g_free (got);

	location = nemo_get_desktop_location ();
	check (g_file_equal (location, want_file));
	g_object_unref (location);

	uri = nemo_get_desktop_directory_uri ();
	location = g_file_new_for_uri (uri);
	check (g_file_equal (location, want_file));
	g_object_unref (location);
	g_free (uri);

	check (nemo_is_desktop_directory (want_file));

	/* None of those makes a folder, the one the XDG file names or the usual name. */
	check (!g_file_test (moved, G_FILE_TEST_EXISTS));
	check (!g_file_test (plain, G_FILE_TEST_EXISTS));

#ifndef G_OS_WIN32
	/* Copy to and Move to the Desktop still make it, since the user asked to put something there. The Windows one is the real profile's, so it's left alone. */
	nemo_ensure_desktop_directory ();
	check (g_file_test (moved, G_FILE_TEST_IS_DIR));
	check (!g_file_test (plain, G_FILE_TEST_EXISTS));
#endif

	g_object_unref (want_file);
	g_free (want);
	g_free (plain);
	g_free (moved);
	g_free (dirs_file);
	g_free (config);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("desktop-dir: all checks passed\n");
	return EXIT_SUCCESS;
}
