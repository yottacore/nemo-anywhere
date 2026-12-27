/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-folder-bar-view.c - the bars above a folder follow a switch of
   view type.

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

/* Needs the built program (argv[1]), the probe (argv[2]) and a display. The probe switches the view type in a stand-in trash and in the scripts folder, then uses the bar's button (2026112815520063). Each run has its own HOME and XDG dirs. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

static void
run_probe (char *argv[], const char *label, const char *root, const char *folder, char **envp, int expected)
{
	g_autofree char *out = g_build_filename (root, "folderbar.txt", NULL);
	g_autofree char *text = NULL;
	GPid pid;

	test_preload_settings (root, "preferences.default-folder-viewer: icon-view\n");
	envp = g_environ_setenv (envp, "NEMO_FOLDERBAR_OUT", out, TRUE);
	/* The move back asks the guard otherwise. */
	envp = g_environ_setenv (envp, "NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);
	/* glibc fills freed memory, so a read of the old view fails every time. */
	envp = g_environ_setenv (envp, "MALLOC_PERTURB_", "165", TRUE);
	pid = test_preload_start (argv[1], argv[2], "900x600", folder, envp);
	if (pid != 0) {
		text = test_preload_wait (pid, out, 60);
		test_preload_results (label, text, expected);
		test_stop (pid);
	}
}

static void
restore_in_trash (char *argv[])
{
	g_autofree char *root = test_scratch_dir ("nemo-folder-bar-XXXXXX", NULL);
	g_autofree char *bin = g_build_filename (root, "bin", NULL);
	g_autofree char *back = g_build_filename (root, "back", NULL);
	g_autofree char *one = g_build_filename (bin, "one.txt", NULL);
	g_autofree char *two = g_build_filename (bin, "two.txt", NULL);
	char **envp;

	check (g_mkdir_with_parents (bin, 0700) == 0);
	check (g_mkdir_with_parents (back, 0700) == 0);
	check (g_file_set_contents (one, "one", -1, NULL));
	check (g_file_set_contents (two, "two", -1, NULL));

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_FOLDERBAR_BIN", bin, TRUE);
	envp = g_environ_setenv (envp, "NEMO_FOLDERBAR_BACK", back, TRUE);
	run_probe (argv, "trash", root, bin, envp, 6);
}

/* Markdown opens in a stand-in that leaves the address it was given. */
static void
more_info_in_scripts (char *argv[])
{
	g_autofree char *root = test_scratch_dir ("nemo-folder-bar-XXXXXX", NULL);
	g_autofree char *scripts = NULL;
	g_autofree char *apps = NULL;
	g_autofree char *entry = NULL;
	g_autofree char *list = NULL;
	g_autofree char *reader = g_build_filename (root, "reader.sh", NULL);
	g_autofree char *opened = g_build_filename (root, "opened.txt", NULL);
	g_autofree char *script = g_strdup_printf ("#!/bin/sh\nprintf '%%s' \"$1\" > '%s.part'\nmv '%s.part' '%s'\n", opened, opened, opened);
	g_autofree char *desktop = g_strdup_printf ("[Desktop Entry]\nType=Application\nName=Reader\nExec=%s %%f\nMimeType=text/markdown;text/plain;\n", reader);
	g_autofree char *text = NULL;
	char **envp = test_scratch_environ (root);
	const char *data = g_environ_getenv (envp, "XDG_DATA_HOME");

	scripts = g_build_filename (data, "nemo-anywhere", "scripts", NULL);
	apps = g_build_filename (data, "applications", NULL);
	entry = g_build_filename (apps, "reader.desktop", NULL);
	list = g_build_filename (apps, "mimeapps.list", NULL);
	check (g_mkdir_with_parents (scripts, 0700) == 0);
	check (g_mkdir_with_parents (apps, 0700) == 0);
	check (g_file_set_contents (reader, script, -1, NULL));
	check (g_chmod (reader, 0700) == 0);
	check (g_file_set_contents (entry, desktop, -1, NULL));
	check (g_file_set_contents (list, "[Default Applications]\ntext/markdown=reader.desktop\ntext/plain=reader.desktop\n", -1, NULL));

	envp = g_environ_setenv (envp, "NEMO_FOLDERBAR_OPENED", opened, TRUE);
	run_probe (argv, "scripts", root, scripts, envp, 4);

	if (!g_file_get_contents (opened, &text, NULL, NULL) || !g_str_has_suffix (text, "script-info.md")) {
		g_printerr ("FAIL scripts: More info opened %s\n", text != NULL ? text : "nothing");
		failures++;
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
	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	restore_in_trash (argv);
	more_info_in_scripts (argv);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
