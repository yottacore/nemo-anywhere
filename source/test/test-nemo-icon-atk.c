/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-icon-atk.c - an icon's accessible object knows where it is.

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

/* In the icon and compact views, an icon's accessible object had no extents,
 * and asking for its picture's place logged a critical. Now both work, and
 * the extents are where the icon is drawn. The built program runs once per
 * view, and once more in the icon view scrolled part way down, with
 * test-nemo-icon-atk-probe preloaded to ask and measure. Each run also
 * deletes one file and checks that the container's accessible object says
 * which child went.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own. Linux and FreeBSD only, since it works by
 * LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

static void
run_view (const char *exe, const char *probe, const char *view, int files, gboolean scroll)
{
	g_autofree char *root = test_scratch_dir ("nemo-icon-atk-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "iconatk", NULL);
	g_autofree char *out = g_build_filename (root, "atk.txt", NULL);
	g_autofree char *settings = g_strdup_printf ("preferences.default-folder-viewer: %s\n", view);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	/* Names of different lengths, so labels differ in width and wrap. */
	for (i = 0; i < files; i++) {
		g_autofree char *path = g_strdup_printf ("%s/file-%02d-%.*s.txt", folder, i, 1 + (i * 7) % 23, "abcdefghijklmnopqrstuvwxyz");

		check (g_file_set_contents (path, path, -1, NULL));
	}
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_ATK_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ATK_FOLDER", "iconatk", TRUE);
	envp = g_environ_setenv (envp, "NEMO_ATK_DIR", folder, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ATK_VIEW", view, TRUE);
	if (scroll) {
		envp = g_environ_setenv (envp, "NEMO_ATK_SCROLL", "1", TRUE);
	}
	pid = test_preload_start (exe, probe, "900x640", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The preloaded side waits up to 30 seconds for the icons and 5 for the removal. */
	text = test_preload_wait (pid, out, 45);
	test_preload_results (view, text, scroll ? 8 : 7);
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

	run_view (argv[1], argv[2], "icon-view", 16, FALSE);
	run_view (argv[1], argv[2], "compact-view", 16, FALSE);
	run_view (argv[1], argv[2], "icon-view", 150, TRUE);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
