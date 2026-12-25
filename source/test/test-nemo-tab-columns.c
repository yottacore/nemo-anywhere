/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tab-columns.c - a folder opened in a new tab gets its column widths.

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

/* A middle click on a bookmark opens it in a tab behind the current one, and
 * when that tab came to the front its Name column was too narrow until F5. The
 * tab was given its size while it was hidden, before its tree view had a
 * window, so the layout put off then never ran, and the same size coming back
 * on show read as one already laid out. The built program opens one folder
 * with a bookmark to another, and test-nemo-tab-columns-probe, preloaded,
 * opens that bookmark in a new tab, goes to it, and checks its Name column
 * against the same folder opened in the first tab.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define RESULTS 2

/* Names of many lengths, so Name has a width of its own to get wrong. */
static const char *second_names[] = {
	"a.txt", "bb.txt", "notes.txt", "a-longer-name.txt",
	"quarterly report draft.txt", "x.txt", "readme.txt",
	"a name long enough to be the widest of the lot by far.txt",
};
static const guint second_count = G_N_ELEMENTS (second_names);

static void
make_folder (const char *root, const char *name, const char * const *names, guint count)
{
	char *folder = g_build_filename (root, name, NULL);
	guint i;

	g_mkdir_with_parents (folder, 0700);
	for (i = 0; i < count; i++) {
		char *path = g_build_filename (folder, names[i], NULL);

		check (g_file_set_contents (path, names[i], -1, NULL));
		g_free (path);
	}
	g_free (folder);
}

#endif

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	static const char *first_names[] = { "apple.txt", "banana.txt", "cherry.txt" };
	g_autofree char *root = NULL;
	g_autofree char *first = NULL;
	g_autofree char *second = NULL;
	g_autofree char *second_uri = NULL;
	g_autofree char *gtk_config = NULL;
	g_autofree char *bookmarks = NULL;
	g_autofree char *line = NULL;
	g_autofree char *out = NULL;
	g_autofree char *rows = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-tab-columns-XXXXXX", NULL);
	g_assert_nonnull (root);
	make_folder (root, "first", first_names, G_N_ELEMENTS (first_names));
	make_folder (root, "second", second_names, second_count);
	first = g_build_filename (root, "first", NULL);
	second = g_build_filename (root, "second", NULL);
	second_uri = g_filename_to_uri (second, NULL, NULL);

	gtk_config = g_build_filename (root, "config", "gtk-3.0", NULL);
	g_mkdir_with_parents (gtk_config, 0700);
	bookmarks = g_build_filename (gtk_config, "bookmarks", NULL);
	line = g_strdup_printf ("%s Second\n", second_uri);
	check (g_file_set_contents (bookmarks, line, -1, NULL));
	out = g_build_filename (root, "columns.txt", NULL);
	rows = g_strdup_printf ("%u", second_count);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_TABCOL_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_TABCOL_PLACE", second_uri, TRUE);
	envp = g_environ_setenv (envp, "NEMO_TABCOL_FIRST", "first", TRUE);
	envp = g_environ_setenv (envp, "NEMO_TABCOL_SECOND", "second", TRUE);
	envp = g_environ_setenv (envp, "NEMO_TABCOL_ROWS", rows, TRUE);
	pid = test_preload_start (argv[1], argv[2], "800x600", first, envp);
	if (pid != 0) {
		/* The probe gives each of its 5 steps 20. */
		text = test_preload_wait (pid, out, 110);
		test_preload_results (NULL, text, RESULTS);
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
