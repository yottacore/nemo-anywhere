/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-drag-select.c - what a press and a drag do in each folder view.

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

/* In the list view a press on a blank part of a row, the first one on that
 * row, started a band instead of dragging the row. Now a plain drag from any
 * row drags files, and a band starts only from below the rows, with Ctrl or
 * Shift from an item not yet selected, or with the right button, whose menu
 * waits for the release. The icon and compact views band from the background
 * as before, and take the same new ways. Places and the tree pane open their
 * menus on the release too. The first press in the pane that isn't active
 * counts, where it used to only wake the pane. The built program runs once per view, with
 * test-nemo-drag-select-probe preloaded to press, drag and check. That is the
 * "Nemo Anywhere v1" selection model; argv[3] can name another. The
 * "nemo-classic" results are upstream 6.6.4's own, seen there, but for the
 * ones the probe marks (#2026102016594200). "nemo-anywhere" takes v1's
 * results for now (#2026102019174440), every drag from its checkmark
 * column bands (#2026110919315994), and a band leaves the focus and the
 * anchor on the last item it touched (#2026102407515573). Every band with
 * Ctrl held adds (#2026111707591589). A band from that column stays one
 * out across the other columns (#2026112610132091).
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own, since drags and menus take the pointer. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

static void
run_view (const char *exe, const char *probe, const char *model, const char *view, int expected)
{
	g_autofree char *root = test_scratch_dir ("nemo-drag-select-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "dragsel", NULL);
	g_autofree char *out = g_build_filename (root, "drags.txt", NULL);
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
				    "preferences.selection-model: %s\n"
				    "preferences.show-toggle-extra-pane-toolbar: true\n"
				    "window-state.start-with-tree: %s\n", view, model,
				    g_strcmp0 (view, "list-view") == 0 ? "false" : "true");
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_DRAG_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_DRAG_VIEW", view, TRUE);
	envp = g_environ_setenv (envp, "NEMO_DRAG_MODEL", model, TRUE);
	envp = g_environ_setenv (envp, "NEMO_DRAG_FOLDER", "dragsel", TRUE);
	pid = test_preload_start (exe, probe, "900x640", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe stops itself at 150. Fewer results means a step never ran. */
	text = test_preload_wait (pid, out, 170);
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

	/* Nemo Anywhere adds the checkmark column's bands, and checks where a
	   band leaves the focus and the anchor. */
	run_view (argv[1], argv[2], model, "list-view",
		  g_strcmp0 (model, "nemo-anywhere") == 0 ? 72 : 24);
	run_view (argv[1], argv[2], model, "icon-view",
		  g_strcmp0 (model, "nemo-anywhere") == 0 ? 27 : 15);
	run_view (argv[1], argv[2], model, "compact-view",
		  g_strcmp0 (model, "nemo-anywhere") == 0 ? 27 : 15);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
