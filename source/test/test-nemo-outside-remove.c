/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-outside-remove.c - a file another program removes takes nothing
   else out of the selection, and leaves no focus behind, in the real window.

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

/* Opens a folder of f01 to f12 in the view argv[3] names, list-view unless it's icon-view, with test-nemo-outside-remove-probe preloaded, which removes files from under the view and checks what stays selected and focused. */

/* Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs the program under its own HOME and XDG dirs. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define LIST_RESULTS 8
#define ICON_RESULTS 13

static void
make_file (const char *folder, const char *name)
{
	char *path = g_build_filename (folder, name, NULL);

	check (g_file_set_contents (path, name, -1, NULL));
	g_free (path);
}

#endif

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
	const char *view;
	char **envp;
	GPid pid;
	int i;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module> [list-view|icon-view]\n", argv[0]);
		return 1;
	}
	view = argc > 3 ? argv[3] : "list-view";

	test_own_display (argc, argv, "1280x900x24");
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-outside-remove-XXXXXX", NULL);
	g_assert_nonnull (root);
	folder = g_build_filename (root, "outremove", NULL);
	out = g_build_filename (root, "outremove.txt", NULL);
	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 1; i <= 12; i++) {
		g_autofree char *name = g_strdup_printf ("f%02d", i);

		make_file (folder, name);
	}
	settings = g_strdup_printf ("preferences.default-folder-viewer: %s\n", view);
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_OUTREMOVE_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_OUTREMOVE_FOLDER", folder, TRUE);
	envp = g_environ_setenv (envp, "NEMO_OUTREMOVE_VIEW", view, TRUE);
	pid = test_preload_start (argv[1], argv[2], "900x600", folder, envp);
	if (pid != 0) {
		text = test_preload_wait (pid, out, 100);
		test_preload_results (NULL, text, strcmp (view, "icon-view") == 0 ? ICON_RESULTS : LIST_RESULTS);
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
