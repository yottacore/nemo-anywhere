/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-rename-photo.c - F2 on a picture in a folder of pictures.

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

/* In a folder of pictures the icon view shows big icons, and F2 there showed
 * nothing anyone could type into. The name under a tall picture sat below
 * what was in sight, and a second F2 on the same file after the size changed
 * got a field at the old width, with the name outside it. The built program
 * runs in a short window with test-nemo-rename-photo-probe preloaded to press
 * the keys and look.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own. Linux and FreeBSD only, since it works by
 * LD_PRELOAD. Another probe can be given, with how many results it reports
 * as argv[3]. */

#include <config.h>

#include <stdlib.h>

#include <glib/gstdio.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#define RESULTS 6

#if defined (__linux__) || defined (__FreeBSD__)
/* Different aspect ratios, so the rows aren't all one height. */
static void
make_pictures (const char *folder)
{
	static const int sizes[][2] = {
		{ 1600, 1200 }, { 900, 1400 }, { 2000, 700 }, { 1200, 1200 }, { 1500, 1000 }, { 800, 1200 },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		GdkPixbuf *picture = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, sizes[i][0], sizes[i][1]);
		char *path = g_strdup_printf ("%s/beach day %u.png", folder, i + 1);

		gdk_pixbuf_fill (picture, 0x3070a0ff + (i << 16));
		check (gdk_pixbuf_save (picture, path, "png", NULL, NULL));
		g_free (path);
		g_object_unref (picture);
	}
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
	g_autofree char *folder = NULL;
	g_autofree char *out = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module> [results]\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-rename-photo-XXXXXX", NULL);
	g_assert_nonnull (root);
	folder = g_build_filename (root, "pics", NULL);
	out = g_build_filename (root, "rename.txt", NULL);
	check (g_mkdir_with_parents (folder, 0700) == 0);
	make_pictures (folder);
	test_preload_settings (root, "preferences.default-folder-viewer: icon-view\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_RENAME_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_RENAME_FOLDER", "pics", TRUE);
	envp = g_environ_setenv (envp, "NEMO_RENAME_PATH", folder, TRUE);
	/* Short, so a big picture's name starts below what is in sight. */
	pid = test_preload_start (argv[1], argv[2], "900x480", folder, envp);
	if (pid != 0) {
		text = test_preload_wait (pid, out, 60);
		test_preload_results (NULL, text, argc > 3 ? atoi (argv[3]) : RESULTS);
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
