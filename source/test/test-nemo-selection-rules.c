/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-selection-rules.c - what each click and key selects and focuses,
   per folder view and in the folder tree.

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

/* Pins a selection model, "Nemo Anywhere v1" unless argv[3] names another:
 * what each click and key does to the selection and the focus, in the list,
 * icon and compact views and in the folder tree beside them. Another model
 * must not change these. The built program runs once per view, with
 * test-nemo-selection-rules-probe preloaded to click, type and check. Drags
 * are test-nemo-drag-select's. The "nemo-classic" results are upstream
 * 6.6.4's own, seen there, but for the ones the probe marks
 * (#2026102016594200). "nemo-anywhere" expects v1's results but where its
 * own rules are in (#2026102019174440), and has more list and icon view
 * checks.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own, since menus take the pointer. Linux and FreeBSD
 * only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

/* Few enough that the list leaves room below its rows, and enough for more than one row or column of icons. */
static void
make_files (const char *folder, int count)
{
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < count; i++) {
		g_autofree char *path = g_strdup_printf ("%s/file-%02d-%.*s.txt", folder, i, 1 + i % 5, "abcdefgh");

		check (g_file_set_contents (path, path, -1, NULL));
	}
}

static void
run_view (const char *exe, const char *probe, const char *model, const char *view, int files, int expected)
{
	g_autofree char *root = test_scratch_dir ("nemo-sel-rules-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "selrules", NULL);
	g_autofree char *data = g_build_filename (root, "data", NULL);
	g_autofree char *cache = g_build_filename (root, "cache", NULL);
	g_autofree char *out = g_build_filename (root, "rules.txt", NULL);
	g_autofree char *text = NULL;
	g_autofree char *settings = g_strdup_printf ("preferences.default-folder-viewer: %s\n"
						     "preferences.selection-model: %s\n"
						     "window-state.start-with-tree: true\n"
						     "window-state.sidebar-tree-width: 260\n", view, model);
	char **envp;
	GPid pid;

	make_files (folder, files);
	test_preload_settings (root, settings);
	/* Every folder the XDG variables point at, so the home folder
	   lists the same on every box. Something may still add one, so the
	   probe finds its folders by name (#2026102821124143). */
	check (g_mkdir_with_parents (data, 0700) == 0);
	check (g_mkdir_with_parents (cache, 0700) == 0);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_SEL_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SEL_VIEW", view, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SEL_MODEL", model, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SEL_FOLDER", "selrules", TRUE);
	pid = test_preload_start (exe, probe, "1250x860", folder, envp);
	if (pid != 0) {
		/* A run takes about 15 seconds. The probe gives up on a step after 10, and 3 views at this cap still fit the test's timeout. */
		text = test_preload_wait (pid, out, 90);
		/* Fewer results means a step never ran. */
		test_preload_results (view, text, expected);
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
	const char *model = argc > 3 ? argv[3] : "nemo-anywhere-v1";

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module> [selection model]\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run_view (argv[1], argv[2], model, "list-view", 10,
		  strcmp (model, "nemo-anywhere") == 0 ? 108 : 76);
	run_view (argv[1], argv[2], model, "icon-view", 24,
		  strcmp (model, "nemo-anywhere") == 0 ? 118 : 79);
	run_view (argv[1], argv[2], model, "compact-view", 60,
		  strcmp (model, "nemo-anywhere") == 0 ? 117 : 79);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
