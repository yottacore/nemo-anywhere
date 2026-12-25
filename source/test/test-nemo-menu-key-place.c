/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-menu-key-place.c - where a menu opened from the keyboard shows.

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

/* Shift+F10 and the Menu key opened the menu at the pane's top left, however
 * far away the selected item was. It now opens just below the item, in the
 * list, icon and compact views and in the tree pane. With nothing selected it
 * still opens at the top left, and a right click still opens it at the
 * pointer. The built program runs once per view, with
 * test-nemo-menu-key-place-probe preloaded to open the menus and measure.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own, since a menu on show takes the pointer. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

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
	g_autofree char *root = test_scratch_dir ("nemo-menu-key-place-XXXXXX", NULL);
	/* Deep enough that the open folder's row sits well down the tree. */
	g_autofree char *folder = g_build_filename (root, "one", "two", "three", "menukeys", NULL);
	g_autofree char *out = g_build_filename (root, "menus.txt", NULL);
	g_autofree char *settings = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < 16; i++) {
		g_autofree char *path = g_strdup_printf ("%s/file-%02d-%.*s.txt", folder, i, 1 + i % 5, "abcdefgh");

		check (g_file_set_contents (path, path, -1, NULL));
	}
	settings = g_strdup_printf ("preferences.default-folder-viewer: %s\n"
				    "window-state.start-with-tree: true\n", view);
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_MENU_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_MENU_VIEW", view, TRUE);
	envp = g_environ_setenv (envp, "NEMO_MENU_FOLDER", "menukeys", TRUE);
	pid = test_preload_start (exe, probe, "900x640", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe stops itself at 50. Fewer results means a step never ran. */
	text = test_preload_wait (pid, out, 60);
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

	run_view (argv[1], argv[2], "list-view", 5);
	run_view (argv[1], argv[2], "icon-view", 3);
	run_view (argv[1], argv[2], "compact-view", 3);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
