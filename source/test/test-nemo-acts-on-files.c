/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-acts-on-files.c - a command acts on the files it was given.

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

/* Runs the built program with a probe preloaded, in a scratch home, and reads
 * the probe's "ok" and "FAIL" lines. The case says which probe and which
 * folder it gets:
 *
 *   chooser   Move to and Copy to take the files selected when the chooser
 *             opened, not the ones selected when it's answered.
 *   group     Select All in search results grouped by folder takes the
 *             matches, never the folder rows, so Delete leaves the files that
 *             didn't match. Enter still opens a folder row's folder.
 *   pin       Pin File puts the file first and the menu then offers Unpin
 *             File, and Unpin File undoes both.
 *
 * Needs the built program (argv[1]), the probe (argv[2]), the case (argv[3])
 * and a display. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#include "test-preload.h"

static void
put_file (const char *dir, const char *relative)
{
	char *path = g_build_filename (dir, relative, NULL);
	char *parent = g_path_get_dirname (path);

	g_mkdir_with_parents (parent, 0700);
	check (g_file_set_contents (path, relative, -1, NULL));
	g_free (parent);
	g_free (path);
}

/* Returns the settings file's text and the number of results the probe gives. */
static const char *
set_up_case (const char *which, const char *folder, const char *dest, int *expected)
{
	if (strcmp (which, "chooser") == 0) {
		put_file (folder, "a.txt");
		put_file (folder, "b.txt");
		put_file (folder, "c.txt");
		put_file (folder, "d.txt");
		g_mkdir_with_parents (dest, 0700);
		*expected = 2;
		return "preferences.default-folder-viewer: icon-view\n"
		       "preferences.always-use-browser: true\n";
	}
	if (strcmp (which, "group") == 0) {
		put_file (folder, "sub1/x_match.txt");
		put_file (folder, "sub1/keep1.txt");
		put_file (folder, "sub2/y_match.txt");
		put_file (folder, "sub2/keep2.txt");
		put_file (folder, "top_other.txt");
		*expected = 6;
		return "preferences.default-folder-viewer: list-view\n"
		       "preferences.always-use-browser: true\n"
		       "search.group-by-folder: true\n";
	}
	if (strcmp (which, "pin") == 0) {
		put_file (folder, "a.txt");
		put_file (folder, "b.txt");
		put_file (folder, "c.txt");
		*expected = 3;
		return "preferences.default-folder-viewer: list-view\n"
		       "preferences.always-use-browser: true\n";
	}
	return NULL;
}

static void
run_case (const char *exe, const char *probe, const char *which)
{
	g_autofree char *root = test_scratch_dir ("nemo-actson-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "start", NULL);
	g_autofree char *dest = g_build_filename (root, "target", NULL);
	g_autofree char *out = g_build_filename (root, "actson.txt", NULL);
	g_autofree char *text = NULL;
	const char *settings;
	char **envp;
	GPid pid;
	int expected = 0;

	settings = set_up_case (which, folder, dest, &expected);
	if (settings == NULL) {
		g_printerr ("FAIL %s: no such case\n", which);
		failures++;
		return;
	}
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	/* The group case deletes for real, inside its own scratch folder. */
	envp = g_environ_setenv (envp, "NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);
	envp = g_environ_setenv (envp, "NEMO_ACTSON_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ACTSON_FOLDER", folder, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ACTSON_DEST", dest, TRUE);
	pid = test_preload_start (exe, probe, "800x600", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe gives each step about 10 seconds at most. */
	text = test_preload_wait (pid, out, 90);
	test_preload_results (which, text, expected);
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
	if (argc < 4) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module> <case>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run_case (argv[1], argv[2], argv[3]);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
