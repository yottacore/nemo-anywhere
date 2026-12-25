/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-long-press.c - a left press held still opens the menu, in each
   folder view and side pane.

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

/* A plain left press held for GTK's long-press time opens the same menu a
 * right click does, on an item or on empty space, and in Places and the
 * folder tree. The release after it changes no selection, starts no rename
 * and opens nothing, and the menu stays up. A press that moved first is a
 * drag or a band and opens nothing. The built program runs once per view,
 * with test-nemo-long-press-probe preloaded to press, hold, and check.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and also a display. Runs
 * on an X server of its own, since the menu takes the pointer. Linux and
 * FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

static void
run_view (const char *exe, const char *probe, const char *view, int expected)
{
	g_autofree char *root = test_scratch_dir ("nemo-long-press-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "longpress", NULL);
	g_autofree char *out = g_build_filename (root, "holds.txt", NULL);
	g_autofree char *settings = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	/* Few enough that the list leaves room below its rows. */
	for (i = 0; i < 8; i++) {
		g_autofree char *path = g_strdup_printf ("%s/file-%02d-%.*s.txt", folder, i, 1 + i % 5, "abcdefgh");

		check (g_file_set_contents (path, path, -1, NULL));
	}
	/* Places beside the list view, the folder tree beside the others. */
	settings = g_strdup_printf ("preferences.default-folder-viewer: %s\n"
				    "preferences.quick-renames-with-pause-in-between: true\n"
				    "window-state.start-with-tree: %s\n", view,
				    g_strcmp0 (view, "list-view") == 0 ? "false" : "true");
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_HOLD_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_HOLD_VIEW", view, TRUE);
	envp = g_environ_setenv (envp, "NEMO_HOLD_FOLDER", "longpress", TRUE);
	pid = test_preload_start (exe, probe, "1250x860", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe stops itself at 60. Fewer results means a step never ran. */
	text = test_preload_wait (pid, out, 70);
	test_preload_results (view, text, expected);
	test_stop (pid);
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

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run_view (argv[1], argv[2], "list-view", 21);
	run_view (argv[1], argv[2], "icon-view", 20);
	run_view (argv[1], argv[2], "compact-view", 20);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
