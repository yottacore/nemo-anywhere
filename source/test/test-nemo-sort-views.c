/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-sort-views.c - the list and icon views share one sort.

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

/* A list sorted by Size opened a picture folder, which switches to icons,
 * sorted by name. The icon view kept a sort of its own. The built program runs
 * with per-folder settings off and on, then with only the sort kept per folder, and test-nemo-sort-views-probe
 * preloaded to sort, move between folders and views, and look.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own. Linux and FreeBSD only, since it works by
 * LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-fake-png.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define RESULTS 5

/* Starts with head, and zeros from there on. */
static void
fill (const char *folder, const char *name, const void *head, gsize head_size, gsize size)
{
	char *path = g_build_filename (folder, name, NULL);
	guchar *bytes = g_malloc0 (size);

	memcpy (bytes, head, MIN (head_size, size));
	check (g_file_set_contents (path, (const char *) bytes, (gssize) size, NULL));
	g_free (bytes);
	g_free (path);
}

/* Size order isn't name order or type order, so each sort shows. The pictures are real, so their folder counts as mostly images, and readers ignore what's after the end chunk, which gives each one its own size. */
static void
make_files (const char *folder)
{
	static const struct { const char *name; gsize size; } files[] = {
		{ "apple.txt", 30 }, { "banana.dat", 3000 }, { "cherry.md", 300 },
	};
	static const struct { const char *name; gsize size; } pictures[] = {
		{ "a.png", 2000 }, { "b.png", 200 }, { "c.png", 900 },
	};
	g_autofree char *pics = g_build_filename (folder, "pics", NULL);
	guint i;

	check (g_mkdir_with_parents (pics, 0700) == 0);
	for (i = 0; i < G_N_ELEMENTS (files); i++) {
		fill (folder, files[i].name, "", 0, files[i].size);
	}
	for (i = 0; i < G_N_ELEMENTS (pictures); i++) {
		fill (pics, pictures[i].name, fake_png, sizeof fake_png, pictures[i].size);
	}
}

static void
run (const char *exe, const char *probe, gboolean remember, gboolean sort_only)
{
	g_autofree char *root = test_scratch_dir ("nemo-sort-views-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "sortme", NULL);
	g_autofree char *out = g_build_filename (root, "sort.txt", NULL);
	g_autofree char *settings = g_strdup_printf ("preferences.default-folder-viewer: list-view\n"
						     "preferences.remember-folder-settings: %s\n"
						     "preferences.remember-folder-sort: %s\n",
						     remember ? "true" : "false", sort_only ? "true" : "false");
	const char *label = sort_only ? "sort per folder" : remember ? "per-folder on" : "per-folder off";
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	make_files (folder);
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_SORTSW_OUT", out, TRUE);
	/* With only the sort kept per folder the probe looks for what it does with every setting kept. */
	envp = g_environ_setenv (envp, "NEMO_SORTSW_REMEMBER", remember || sort_only ? "true" : "false", TRUE);
	pid = test_preload_start (exe, probe, "900x600", folder, envp);
	if (pid != 0) {
		/* The probe gives the start 20 seconds, and the 5 steps after it 10 each. */
		text = test_preload_wait (pid, out, 70);
		test_preload_results (label, text, RESULTS);
		test_stop (pid);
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

	run (argv[1], argv[2], FALSE, FALSE);
	run (argv[1], argv[2], TRUE, FALSE);
	run (argv[1], argv[2], FALSE, TRUE);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
