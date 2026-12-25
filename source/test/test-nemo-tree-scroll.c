/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tree-scroll.c - the folder tree's sideways scroll follows the
   selected folder.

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

/* In a narrow folder tree, a deep folder's indentation would push its name and
 * its children's out of the pane, so the tree scrolls sideways to show them,
 * and back to the left edge for a shallow folder (#2026102018234902). The
 * built program runs with the tree showing on a folder 6 deep, and
 * test-nemo-tree-scroll-probe preloaded to select and check.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#define RESULTS 3

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	static const char *const made[] = { "top/n1/n2/n3/n4/n5/n6/the-child-folder", "data", "cache" };
	g_autofree char *root = NULL;
	g_autofree char *folder = NULL;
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

	root = test_scratch_dir ("nemo-tree-scroll-XXXXXX", NULL);
	g_assert_nonnull (root);
	folder = g_build_filename (root, "top", "n1", "n2", "n3", "n4", "n5", "n6", NULL);
	out = g_build_filename (root, "scroll.txt", NULL);
	for (i = 0; i < G_N_ELEMENTS (made); i++) {
		g_autofree char *path = g_build_filename (root, made[i], NULL);

		check (g_mkdir_with_parents (path, 0700) == 0);
	}
	test_preload_settings (root, "window-state.start-with-tree: true\n"
				     "window-state.sidebar-tree-width: 200\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_TREE_SCROLL_OUT", out, TRUE);
	pid = test_preload_start (argv[1], argv[2], "1000x700", folder, envp);
	if (pid != 0) {
		/* The probe gives each of its 3 steps 10. */
		text = test_preload_wait (pid, out, 50);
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
