/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-new-folder-path-gui.c - New folder named with a path, in the
   real window.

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

/* A new folder's first name can be a path, which makes each folder of it,
 * nested. The name goes in through the rename box New folder opens, so this
 * runs the built program with test-nemo-new-folder-path-probe preloaded to
 * press the keys and look, in the icon view or the list view (argv[3]).
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own. Linux and FreeBSD only, since it works by
 * LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#define RESULTS 8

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
	g_autofree char *settings = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	if (argc < 4) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module> icon|list\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-new-folder-path-gui-XXXXXX", NULL);
	g_assert_nonnull (root);
	folder = g_build_filename (root, "projects", NULL);
	out = g_build_filename (root, "nest.txt", NULL);
	check (g_mkdir_with_parents (folder, 0700) == 0);
	settings = g_strdup_printf ("preferences.default-folder-viewer: %s\n", strcmp (argv[3], "list") == 0 ? "list-view" : "icon-view");
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_NEST_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_NEST_FOLDER", folder, TRUE);
	/* Undo removes folders, which the guard would ask about. */
	envp = g_environ_setenv (envp, "NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);
	pid = test_preload_start (argv[1], argv[2], "900x600", folder, envp);
	if (pid != 0) {
		/* The probe stops itself at 60. */
		text = test_preload_wait (pid, out, 70);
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
