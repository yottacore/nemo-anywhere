/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-view-keys.c - the views' order in the menus, and their keys.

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

/* The View menu and the toolbar list Detailed, Compact, Icon and Image thumbnail view in that order, and Ctrl+1 to Ctrl+4 switch to them. Image thumbnail view shows the icons bigger than icon view. A folder of pictures opens in Image thumbnail view, with its toolbar button pressed, and icon view keeps the plain size there. The built program runs with test-nemo-view-keys-probe preloaded to look and press the keys.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include "test-preload.h"
#include "test-fake-png.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

/* One text file is always there. The other 5 are pictures when images is set, which is mostly images. */
static void
make_files (const char *folder, gboolean images)
{
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < 6; i++) {
		gboolean picture = images && i > 0;
		g_autofree char *name = g_strdup_printf (picture ? "shot-%d.png" : "file-%d.txt", i);
		g_autofree char *path = g_build_filename (folder, name, NULL);

		if (picture) {
			check (g_file_set_contents (path, (const char *) fake_png, sizeof fake_png, NULL));
		} else {
			check (g_file_set_contents (path, name, -1, NULL));
		}
	}
}

static void
run (const char *exe, const char *probe, gboolean images)
{
	g_autofree char *root = test_scratch_dir ("nemo-view-keys-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "viewme", NULL);
	g_autofree char *out = g_build_filename (root, "keys.txt", NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	make_files (folder, images);
	test_preload_settings (root, "preferences.default-folder-viewer: list-view\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_VIEWKEYS_OUT", out, TRUE);
	if (images) {
		envp = g_environ_setenv (envp, "NEMO_VIEWKEYS_IMAGES", "1", TRUE);
	}
	pid = test_preload_start (exe, probe, "640x480", folder, envp);
	if (pid != 0) {
		/* The probe gives each step 10 seconds, and there are 5. */
		text = test_preload_wait (pid, out, 70);
		test_preload_results (images ? "image folder" : "view keys", text, images ? 3 : 7);
		test_stop (pid);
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
	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run (argv[1], argv[2], FALSE);
	run (argv[1], argv[2], TRUE);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
