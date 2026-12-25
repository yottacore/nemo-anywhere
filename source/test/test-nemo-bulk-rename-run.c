/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-bulk-rename-run.c - what a bulk renamer is handed.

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

/* F2 with several files selected starts the bulk renamer with the files after
 * its command. On Linux they went as file:// addresses, which a renamer that
 * takes a list of files can't open. The built program runs with a stand-in
 * renamer that writes down what it got, and with
 * test-nemo-bulk-rename-run-probe preloaded to press the keys.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own. Linux and FreeBSD only, since it works by
 * LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

/* A space, a percent sign and a quote, so the quoting shows. */
static const char *const names[] = { "100% done.txt", "it's here.txt", "plain.txt" };

static int
compare_names (gconstpointer a, gconstpointer b)
{
	return g_strcmp0 (*(const char *const *) a, *(const char *const *) b);
}

static void
make_folder (const char *folder)
{
	guint i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		g_autofree char *path = g_build_filename (folder, names[i], NULL);

		check (g_file_set_contents (path, names[i], -1, NULL));
	}
}

/* A stand-in that writes what it was handed to got, all at once, and the settings that name it. */
static void
make_renamer (const char *root, const char *got)
{
	g_autofree char *renamer = g_build_filename (root, "renamer.sh", NULL);
	g_autofree char *script = g_strdup_printf ("#!/bin/sh\nfor a in \"$@\"; do printf '%%s\\n' \"$a\"; done > '%s.part'\nmv '%s.part' '%s'\n", got, got, got);
	g_autofree char *settings = g_strdup_printf ("preferences.default-folder-viewer: list-view\npreferences.bulk-rename-tool: %s --flag\n", renamer);

	check (g_file_set_contents (renamer, script, -1, NULL));
	check (g_chmod (renamer, 0755) == 0);
	test_preload_settings (root, settings);
}

/* What the renamer was handed, or NULL and a failure. Returns: (transfer full) (nullable): free with g_free */
static char *
wait_for_renamer (GPid pid, const char *out, const char *got)
{
	int limit = (int) (400 * test_slowness ());
	char *args = NULL;
	int tries;

	for (tries = 0; tries < limit && test_alive (pid) && args == NULL; tries++) {
		g_autofree char *text = NULL;

		g_usleep (100 * 1000);
		if (g_file_get_contents (out, &text, NULL, NULL) && g_str_has_prefix (text, "FAIL")) {
			g_printerr ("%s", text);
			failures++;
			break;
		}
		if (!g_file_get_contents (got, &args, NULL, NULL)) {
			args = NULL;
		}
	}
	if (args == NULL) {
		g_printerr ("FAIL the renamer never ran (%s)\n", test_alive (pid) ? "still running" : "the program exited");
		failures++;
	}

	return args;
}

static void
check_handed (const char *args, const char *folder)
{
	char **lines = g_strsplit (args, "\n", -1);
	guint i;

	check (g_strv_length (lines) == G_N_ELEMENTS (names) + 2);
	if (g_strv_length (lines) == G_N_ELEMENTS (names) + 2) {
		check (g_strcmp0 (lines[0], "--flag") == 0);
		qsort (lines + 1, G_N_ELEMENTS (names), sizeof (char *), compare_names);
		for (i = 0; i < G_N_ELEMENTS (names); i++) {
			g_autofree char *path = g_build_filename (folder, names[i], NULL);

			if (g_strcmp0 (lines[i + 1], path) != 0) {
				g_printerr ("FAIL file %u went as \"%s\", wanted \"%s\"\n", i, lines[i + 1], path);
				failures++;
			} else {
				g_print ("ok %s\n", path);
			}
		}
	}
	g_strfreev (lines);
}

static void
run_bulk_rename (const char *exe, const char *probe)
{
	g_autofree char *root = test_scratch_dir ("nemo-bulk-rename-run-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "my notes", NULL);
	g_autofree char *out = g_build_filename (root, "probe.txt", NULL);
	g_autofree char *got = g_build_filename (root, "got.txt", NULL);
	g_autofree char *args = NULL;
	char **envp;
	GPid pid;

	make_folder (folder);
	make_renamer (root, got);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_BRUN_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_BRUN_FOLDER", "my notes", TRUE);
	pid = test_preload_start (exe, probe, "900x600", folder, envp);
	if (pid == 0) {
		return;
	}

	args = wait_for_renamer (pid, out, got);
	if (args != NULL) {
		check_handed (args, folder);
	}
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

	run_bulk_rename (argv[1], argv[2]);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
