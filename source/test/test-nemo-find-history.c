/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-find-history.c - a search in the history comes back as it was
   left, and a search never starts without a folder.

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

/* A search went with its page, so Forward to it showed an empty "Search" page.
 * Leaving find mode from there stayed on that page, and the next search there
 * had no folder and searched the whole disk. The built program runs with
 * test-nemo-find-history-probe preloaded to search, go Back and Forward, leave,
 * go Back into the search, leave again, search for something else, and jump
 * back to the first search through the history menu.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define CHECKS 10

static void
run (const char *exe, const char *probe)
{
	static const struct { const char *name; gsize size; } files[] = {
		{ "apple.txt", 30 }, { "apple-pie.md", 3000 }, { "pear.c", 300 },
		{ "plum.h", 70 },
	};
	g_autofree char *root = test_scratch_dir ("nemo-find-history-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "findme", NULL);
	g_autofree char *out = g_build_filename (root, "find-history.txt", NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;
	guint f;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (f = 0; f < G_N_ELEMENTS (files); f++) {
		g_autofree char *fill = g_strnfill (files[f].size, 'x');
		g_autofree char *path = g_build_filename (folder, files[f].name, NULL);

		check (g_file_set_contents (path, fill, -1, NULL));
	}
	test_preload_settings (root, "");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_FIND_HISTORY_OUT", out, TRUE);
	pid = test_preload_start (exe, probe, "800x600", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe gives each of its 14 steps 10 seconds. */
	text = test_preload_wait (pid, out, 160);
	test_preload_results ("history", text, CHECKS);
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
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run (argv[1], argv[2]);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
