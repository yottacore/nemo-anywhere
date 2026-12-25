/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-places-focus.c - "Places" never keeps the keyboard.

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

/* A click on a place left the keyboard in "Places", so arrow keys and typing
 * went there instead of to the folder it opened. The built program opens one
 * folder with a bookmark to another, and test-nemo-places-focus-probe,
 * preloaded, clicks that bookmark, clicks it again, and renames it. After a
 * click the focus is in the folder with nothing selected, Places never takes
 * it except while a rename is under way, and the end of a rename hands it back.
 * The first click comes while the first folder is still loading, and it must
 * still go where it was sent.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <glib/gstdio.h>

#include "test-fake-png.h"
#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

/* Fewer means a step never ran. */
#define RESULTS 11

#if defined (__linux__) || defined (__FreeBSD__)

/* Returns: (transfer full): its path, free with g_free */
static char *
make_folder (const char *root, const char *name, gboolean pictures)
{
	const char *names[] = { "apple", "banana", "cherry" };
	char *folder = g_build_filename (root, name, NULL);
	guint i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		g_autofree char *file = g_strconcat (names[i], pictures ? ".png" : ".txt", NULL);
		g_autofree char *path = g_build_filename (folder, file, NULL);

		if (pictures) {
			check (g_file_set_contents (path, (const char *) fake_png, sizeof fake_png, NULL));
		} else {
			check (g_file_set_contents (path, file, -1, NULL));
		}
	}

	return folder;
}

#endif

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	g_autofree char *root = NULL;
	g_autofree char *first = NULL;
	g_autofree char *second = NULL;
	g_autofree char *second_uri = NULL;
	g_autofree char *gtk_config = NULL;
	g_autofree char *bookmarks = NULL;
	g_autofree char *line = NULL;
	g_autofree char *out = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-places-focus-XXXXXX", NULL);
	g_assert_nonnull (root);
	/* A folder of pictures switches to icon view once it has loaded, which
	 * must not happen when the load ends after a click elsewhere. */
	first = make_folder (root, "first", TRUE);
	second = make_folder (root, "second", FALSE);
	second_uri = g_filename_to_uri (second, NULL, NULL);

	gtk_config = g_build_filename (root, "config", "gtk-3.0", NULL);
	check (g_mkdir_with_parents (gtk_config, 0700) == 0);
	bookmarks = g_build_filename (gtk_config, "bookmarks", NULL);
	line = g_strdup_printf ("%s Second\n", second_uri);
	check (g_file_set_contents (bookmarks, line, -1, NULL));
	out = g_build_filename (root, "focus.txt", NULL);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_FOCUS_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_FOCUS_PLACE", second_uri, TRUE);
	envp = g_environ_setenv (envp, "NEMO_FOCUS_FIRST", "first", TRUE);
	envp = g_environ_setenv (envp, "NEMO_FOCUS_SECOND", "second", TRUE);
	pid = test_preload_start (argv[1], argv[2], "800x600", first, envp);
	if (pid != 0) {
		text = test_preload_wait (pid, out, 90);
		test_preload_results (NULL, text, RESULTS);
		test_stop (pid);
	}

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
