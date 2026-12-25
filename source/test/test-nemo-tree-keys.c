/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tree-keys.c - Right and Left in the folder tree, and what a
   folder change there leaves selected.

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

/* Under Nemo Anywhere, Right and Left in the folder tree open and close the
 * focused folder as in list view's tree column (#2026102018234900), and a
 * folder change made in the tree leaves nothing selected in the content view,
 * where Back and Up still select the folder just left (#2026102018234901). The
 * tree's focus moves with Ctrl+Up and Ctrl+Down and opens nothing, with the
 * content view's rules for Escape, Ctrl+Space, Up, Ctrl+Home and Ctrl+End
 * (#2026111013031747). F2 and the menu's Rename rename the tree's folder in place
 * (#2026102018234903). The built program runs in the list view with the tree showing, and
 * test-nemo-tree-keys-probe preloaded to press, click and check.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#define RESULTS 27

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	static const char *const made[] = { "top/alpha/inner", "top/beta", "data", "cache" };
	g_autofree char *root = NULL;
	g_autofree char *folder = NULL;
	g_autofree char *file = NULL;
	g_autofree char *out = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;
	guint i;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}

	/* The probe moves the pointer. */
	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-tree-keys-XXXXXX", NULL);
	g_assert_nonnull (root);
	folder = g_build_filename (root, "top", NULL);
	out = g_build_filename (root, "keys.txt", NULL);
	for (i = 0; i < G_N_ELEMENTS (made); i++) {
		g_autofree char *path = g_build_filename (root, made[i], NULL);

		check (g_mkdir_with_parents (path, 0700) == 0);
	}
	file = g_build_filename (folder, "file.txt", NULL);
	check (g_file_set_contents (file, "x", -1, NULL));
	test_preload_settings (root, "preferences.default-folder-viewer: list-view\n"
				     "preferences.selection-model: nemo-anywhere\n"
				     "window-state.start-with-tree: true\n"
				     "window-state.sidebar-tree-width: 260\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_TREE_KEYS_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_TREE_KEYS_FOLDER", "top", TRUE);
	pid = test_preload_start (argv[1], argv[2], "1000x700", folder, envp);
	if (pid != 0) {
		/* The probe gives each of its 20 steps up to 10, but the whole run gets this. */
		text = test_preload_wait (pid, out, 150);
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
