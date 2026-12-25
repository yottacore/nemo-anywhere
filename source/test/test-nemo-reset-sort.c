/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-reset-sort.c - "Reset view to defaults" puts the sort back.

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

/* With per-folder settings off, a list view sorted by Size stayed sorted by
 * Size after a reset, and only the direction went back. The built program runs
 * once per view, with per-folder settings off and on, and
 * test-nemo-reset-sort-probe preloaded to sort by Size, reset, and look.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define RESULTS 3

/* Size order isn't name order, so the 2 sorts differ. */
static void
make_files (const char *folder)
{
	static const struct { const char *name; gsize size; } files[] = {
		{ "apple.txt", 30 }, { "banana.txt", 3000 }, { "cherry.txt", 300 },
	};
	guint i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < G_N_ELEMENTS (files); i++) {
		g_autofree char *fill = g_strnfill (files[i].size, 'x');
		g_autofree char *path = g_build_filename (folder, files[i].name, NULL);

		check (g_file_set_contents (path, fill, -1, NULL));
	}
}

static void
run_view (const char *exe, const char *probe, const char *view, gboolean remember)
{
	g_autofree char *root = test_scratch_dir ("nemo-reset-sort-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "sortme", NULL);
	g_autofree char *out = g_build_filename (root, "reset.txt", NULL);
	g_autofree char *label = g_strdup_printf ("%s, per-folder %s", view, remember ? "on" : "off");
	g_autofree char *settings = g_strdup_printf ("preferences.default-folder-viewer: %s\npreferences.remember-folder-settings: %s\n", view, remember ? "true" : "false");
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	make_files (folder);
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_RESET_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_RESET_VIEW", view, TRUE);
	pid = test_preload_start (exe, probe, "800x600", folder, envp);
	if (pid != 0) {
		/* The probe gives the start 20 seconds, and the 2 steps after it 10 each. */
		text = test_preload_wait (pid, out, 60);
		test_preload_results (label, text, RESULTS);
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
		run_view (argv[1], argv[2], views[v], FALSE);
		run_view (argv[1], argv[2], views[v], TRUE);
	}

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
