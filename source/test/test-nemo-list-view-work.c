/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-list-view-work.c - the list view's work per row, counted.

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

/* The list view measures every row as it arrives and again as its details
 * fill in, and shades rows from the cell data funcs, so what each costs is
 * paid per row or per cell across a whole folder. The built program opens a
 * folder of FILES files in the list view, once with shading off and once with
 * it on, with test-nemo-list-view-counts preloaded to count the calls behind
 * that work. Each count is compared with the cells measured, so none depends
 * on how fast the box is or how many frames it drew:
 *
 * - "No background" goes to a renderer once, not once per cell.
 * - Where a row sits is asked once per row, not once per cell.
 * - The column list and the 2 theme sizes are kept, not asked per row.
 *
 * The bars and what the counts came to are at the checks below. Needs the built
 * program (argv[1]), the counting module (argv[2]) and a display. Linux and
 * FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define FILES 2000

typedef struct {
	gint64 cells;
	gint64 plain;
	gint64 tinted;
	gint64 areas;
	gint64 column_lists;
	gint64 style_reads;
} Counts;

static gboolean
read_counts (const char *path, Counts *counts)
{
	const struct {
		const char *name;
		gint64     *field;
	} names[] = {
		{ "cells", &counts->cells },
		{ "plain", &counts->plain },
		{ "tinted", &counts->tinted },
		{ "areas", &counts->areas },
		{ "column_lists", &counts->column_lists },
		{ "style_reads", &counts->style_reads },
	};
	g_autofree char *text = NULL;
	g_auto (GStrv) lines = NULL;
	guint i, j;

	if (!g_file_get_contents (path, &text, NULL, NULL)) {
		return FALSE;
	}

	memset (counts, 0, sizeof *counts);
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		g_auto (GStrv) pair = g_strsplit (lines[i], " ", 2);

		for (j = 0; g_strv_length (pair) == 2 && j < G_N_ELEMENTS (names); j++) {
			if (strcmp (pair[0], names[j].name) == 0) {
				*names[j].field = g_ascii_strtoll (pair[1], NULL, 10);
			}
		}
	}

	return TRUE;
}

/* Opens the folder, waits for the measuring to finish, and reads the counts. FALSE when the folder never finished loading. */
static gboolean
count_one_load (const char *exe, const char *module, gboolean shading, Counts *counts)
{
	g_autofree char *root = test_scratch_dir ("nemo-list-work-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "folder", NULL);
	g_autofree char *out = g_build_filename (root, "counts.txt", NULL);
	char **envp;
	GPid pid;
	gint64 end, last = -1;
	int i, still = 0;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < FILES; i++) {
		g_autofree char *name = g_strdup_printf ("file-%04d.txt", i);
		g_autofree char *path = g_build_filename (folder, name, NULL);

		check (g_file_set_contents (path, name, -1, NULL));
	}
	test_preload_settings (root, shading ? "list-view.row-shading: true\n" : "list-view.row-shading: false\n");

	envp = g_environ_setenv (test_scratch_environ (root), "NEMO_COUNTS_OUT", out, TRUE);
	pid = test_preload_start (exe, module, "800x600", folder, envp);
	if (pid == 0) {
		return FALSE;
	}

	/* Every row is measured at least once, so FILES cells is the least a finished load has done. After that, done is when nothing moves. */
	end = test_deadline (60);
	while (still < 20 && test_alive (pid) && g_get_monotonic_time () < end) {
		g_usleep (100 * 1000);
		if (!read_counts (out, counts)) {
			continue;
		}
		still = counts->cells >= FILES && counts->cells == last ? still + 1 : 0;
		last = counts->cells;
	}
	if (still < 20) {
		g_printerr ("shading %s: the folder never finished loading (%" G_GINT64_FORMAT " cells measured)\n", shading ? "on" : "off", last);
	}
	test_stop (pid);

	return still >= 20;
}

static void
print_counts (const char *label, const Counts *c)
{
	g_print ("%s: cells %" G_GINT64_FORMAT ", plain %" G_GINT64_FORMAT ", tinted %" G_GINT64_FORMAT
		 ", row places %" G_GINT64_FORMAT ", column lists %" G_GINT64_FORMAT
		 ", theme size reads %" G_GINT64_FORMAT "\n",
		 label, c->cells, c->plain, c->tinted, c->areas, c->column_lists, c->style_reads);
}

#endif

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: counts through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	Counts off, on;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <counting module>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	/* About 16,000 cells measured. Once per renderer, per column set and per
	   theme came to 18, 6 and 2; once per cell or per row came to 18,588,
	   2,005 and 18,002. The bar is one per 20 cells. */
	if (count_one_load (argv[1], argv[2], FALSE, &off)) {
		print_counts ("shading off", &off);
		/* none at all means a hook went dead, not that the work went */
		check (off.plain > 0 && off.column_lists > 0 && off.style_reads > 0);
		check (off.plain * 20 <= off.cells);
		check (off.column_lists * 20 <= off.cells);
		check (off.style_reads * 20 <= off.cells);
	} else {
		failures++;
	}

	/* Once per row came to 2,036, and once per cell to 18,588, against the
	   same 16,000 cells. The bar is one per 2 cells. */
	if (count_one_load (argv[1], argv[2], TRUE, &on)) {
		print_counts ("shading on", &on);
		check (on.tinted > 0 && on.areas > 0);
		check (on.areas * 2 <= on.cells);
	} else {
		failures++;
	}

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
