/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-big-properties.c - Properties on thousands of selected files
   doesn't stall the window, in the real program.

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

/* Opens a folder of ROWS files and a sub-folder of KIDS with test-nemo-big-properties-probe preloaded, which selects everything, opens Properties on it, and checks the counts and what it cost (2026112815520069). */

/* Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs the program under its own HOME and XDG dirs. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

/* It took 7 s at 2,000 files and over 20 s at 4,000. */
#define ROWS 4000
#define KIDS 300
#define OPEN_CPU_MS 6000
#define RESULTS 4

static void
make_files (const char *folder, const char *prefix, int count)
{
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < count; i++) {
		g_autofree char *name = g_strdup_printf ("%s_%05d.txt", prefix, i);
		g_autofree char *path = g_build_filename (folder, name, NULL);

		check (g_file_set_contents (path, "some text", i % 10, NULL));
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
run_big_properties (const char *exe, const char *probe, int rows)
{
	g_autofree char *root = test_scratch_dir ("nemo-big-properties-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "bigprops", NULL);
	g_autofree char *sub = g_build_filename (folder, "aaa_sub", NULL);
	g_autofree char *out = g_build_filename (root, "bigprops.txt", NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	make_files (folder, "file", rows);
	make_files (sub, "kid", KIDS);
	test_preload_settings (root, "preferences.default-folder-viewer: list-view\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_BIGPROPS_OUT", out, TRUE);
	envp = set_number (envp, "NEMO_BIGPROPS_ROWS", rows + 1);
	envp = set_number (envp, "NEMO_BIGPROPS_FILES", rows + KIDS);
	envp = set_number (envp, "NEMO_BIGPROPS_CPU_MS", (int) (OPEN_CPU_MS * test_slowness ()));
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
		g_printerr ("usage: %s <nemo-anywhere> <probe module> [files]\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	/* A count by hand is for timing other sizes. */
	run_big_properties (argv[1], argv[2], argc > 3 ? atoi (argv[3]) : ROWS);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
