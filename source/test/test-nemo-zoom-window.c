/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-zoom-window.c - a keyboard zoom takes the window size with it.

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

/* Zoom In and Zoom Out from the keyboard resize the window by about as much as
 * the contents grew, unless preferences.zoom-resizes-window is off. The built
 * program runs once per view with it on, and once with it off, where only the
 * icons grow, with test-nemo-zoom-window-probe preloaded to press the keys and measure.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

static void
make_files (const char *folder)
{
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < 6; i++) {
		g_autofree char *name = g_strdup_printf ("file-%d.txt", i);
		g_autofree char *path = g_build_filename (folder, name, NULL);

		check (g_file_set_contents (path, name, -1, NULL));
	}
}

static void
run_view (const char *exe, const char *probe, const char *view, gboolean resize)
{
	g_autofree char *root = test_scratch_dir ("nemo-zoom-window-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "zoomme", NULL);
	g_autofree char *out = g_build_filename (root, "zoom.txt", NULL);
	g_autofree char *label = g_strdup_printf ("%s, resize %s", view, resize ? "on" : "off");
	g_autofree char *settings = g_strdup_printf ("preferences.default-folder-viewer: %s\n"
						     "preferences.zoom-resizes-window: %s\n",
						     view, resize ? "true" : "false");
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	make_files (folder);
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_ZOOMWIN_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ZOOMWIN_EXPECT", resize ? "grow" : "stay", TRUE);
	pid = test_preload_start (exe, probe, "640x480", folder, envp);
	if (pid != 0) {
		/* The probe gives each step 10 seconds, and there are 3. */
		text = test_preload_wait (pid, out, 50);
		test_preload_results (label, text, resize ? 2 : 4);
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
	static const char *const views[] = { "list-view", "icon-view", "compact-view" };
	guint v;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	for (v = 0; v < G_N_ELEMENTS (views); v++) {
		run_view (argv[1], argv[2], views[v], TRUE);
	}
	run_view (argv[1], argv[2], "icon-view", FALSE);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
