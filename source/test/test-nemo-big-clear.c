/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-big-clear.c - reloading a big folder in the list view doesn't
   stall the window, in the real program.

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

/* Opens a folder of ROWS files and a sub-folder of KIDS in the list view with test-nemo-big-clear-probe preloaded, which reloads it with the cursor on the first row, then opens the sub-folder and moves it away with the cursor inside, and checks what each removal cost. */

/* Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs the program under its own HOME and XDG dirs. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

/* The old clear grew with the square of the rows: 0.4 s at 10,000, 2.6 s at 30,000. */
#define ROWS 30000
#define KIDS 10000
#define CLEAR_CPU_MS 500
#define RESULTS 8

/* Varied names and sizes, so the sort has work to do. No pictures, so no thumbnailer starts. */
static void
make_folder (const char *folder)
{
	static const char *const suffixes[] = { "txt", "c", "md", "log" };
	g_autofree char *sub = g_build_filename (folder, "aaa_sub", NULL);
	char body[97];
	int i;

	check (g_mkdir_with_parents (sub, 0700) == 0);
	memset (body, 'y', sizeof body);
	for (i = 0; i < ROWS; i++) {
		g_autofree char *name = g_strdup_printf ("file_%05d_%.*s.%s", (i * 7919) % ROWS, i % 13, "xxxxxxxxxxxxx", suffixes[i % 4]);
		g_autofree char *path = g_build_filename (folder, name, NULL);

		check (g_file_set_contents (path, body, i % 97, NULL));
	}
	for (i = 0; i < KIDS; i++) {
		g_autofree char *name = g_strdup_printf ("kid_%05d.txt", i);
		g_autofree char *path = g_build_filename (sub, name, NULL);

		check (g_file_set_contents (path, body, i % 97, NULL));
	}
}

/* Returns: (transfer full): envp, which may have moved, as g_environ_setenv */
static char **
set_number (char **envp, const char *variable, int number)
{
	g_autofree char *text = g_strdup_printf ("%d", number);

	return g_environ_setenv (envp, variable, text, TRUE);
}

static void
run_big_clear (const char *exe, const char *probe)
{
	g_autofree char *root = test_scratch_dir ("nemo-big-clear-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "bigclear", NULL);
	g_autofree char *out = g_build_filename (root, "bigclear.txt", NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	make_folder (folder);
	test_preload_settings (root, "preferences.default-folder-viewer: list-view\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_BIGCLEAR_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_BIGCLEAR_FOLDER", folder, TRUE);
	envp = set_number (envp, "NEMO_BIGCLEAR_ROWS", ROWS + 1);
	envp = set_number (envp, "NEMO_BIGCLEAR_KIDS", KIDS);
	envp = set_number (envp, "NEMO_BIGCLEAR_CPU_MS", (int) (CLEAR_CPU_MS * test_slowness ()));
	pid = test_preload_start (exe, probe, "900x600", folder, envp);
	if (pid == 0) {
		return;
	}

	text = test_preload_wait (pid, out, 290);
	test_preload_results (NULL, text, RESULTS);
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

	run_big_clear (argv[1], argv[2]);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
