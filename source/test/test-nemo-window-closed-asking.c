/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-window-closed-asking.c - a window that closes while the program waits for an answer.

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


/* Runs the real program once per case, with the preloaded probe that closes the window while a question is up, or before the clipboard has answered. What came back used to go to the freed window, tab or tree. Freed memory is filled, so a use of it crashes the program.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs on an X server of its own, with a window manager where there is one. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <unistd.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

static void
run_probe (const char *exe, const char *probe, const char *what, int results)
{
	g_autofree char *root = test_scratch_dir ("nemo-window-closed-asking-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "asking", NULL);
	g_autofree char *out = g_build_filename (root, "asked.txt", NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	if (g_str_equal (what, "broken")) {
		g_autofree char *link = g_build_filename (folder, "nowhere", NULL);

		check (symlink ("not-there", link) == 0);
	} else {
		/* Past the number that opens without a question. */
		for (i = 0; i < 8; i++) {
			g_autofree char *name = g_strdup_printf ("folder %d", i);
			g_autofree char *path = g_build_filename (folder, name, NULL);

			check (g_mkdir (path, 0700) == 0);
		}
	}
	/* The tree has an Open of its own, so it's only there for its case. */
	test_preload_settings (root, g_str_equal (what, "tree") ? "window-state.start-with-tree: true\n" : "");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_ASKCLOSED_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ASKCLOSED_CASE", what, TRUE);
	envp = g_environ_setenv (envp, "MALLOC_PERTURB_", "165", TRUE);
	pid = test_preload_start (exe, probe, "900x600", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe stops itself at 60. */
	text = test_preload_wait (pid, out, 70);
	test_preload_results (what, text, results);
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
	GPid wm = 0;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	if (g_getenv ("NEMO_TEST_OWN_DISPLAY") != NULL) {
		wm = test_preload_window_manager ();
	}
	run_probe (argv[1], argv[2], "broken", 4);
	run_probe (argv[1], argv[2], "many", 4);
	run_probe (argv[1], argv[2], "tabs", 4);
	run_probe (argv[1], argv[2], "tree", 3);
	test_stop (wm);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
