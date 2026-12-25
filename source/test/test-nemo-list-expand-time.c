/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-list-expand-time.c - a folder opened by its expander shows its rows at once.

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

/* A small folder opened by its list view expander took about 200 ms to show
 * its rows, though it was listed in a few. The view held the rows for the
 * timer that batches a big folder's load, nothing cut the wait short once the
 * folder was all in, and pictures waited for their thumbnails first
 * (2026101417352261). The built program opens a folder of sub-folders in the
 * list view, and test-nemo-list-expand-time-probe, preloaded, opens each by
 * its expander and times its rows. The probe holds back each batch of a
 * listing after the first, so the batches come in the same order on any box:
 *
 * - FOLDERS folders listed a little slower than a local disk does: the best
 *   time to all rows in has to be under the bar, and so does the first
 *   folder's. The first is where the thumbnail store is opened, which is what
 *   the pictures in it used to wait on.
 * - SLOW folders listed a second per batch, like a share might be: the best
 *   time to the first row has to be under the bar, so they show what they have.
 *
 * A sanitizer build checks all but the time bars, through TEST_TIME_BARS_HOLD.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-fake-png.h"
#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#define FOLDERS 4
#define SLOW    2

/* More than one batch of the listing, so the last rows come in apart from
   the first. */
#define FILES   120

/* What the probe holds each later batch of a slow listing for. */
#define HOLD_MS 1000.0

/* The old wait was a 200 ms timer started when the first rows came in, so it
 * could never come in under this. A fixed build took 60 to 110 ms to all rows,
 * and 10 to 35 to the first. */
#define BAR_MS  180.0

#define RUNS    3

#if defined (__linux__) || defined (__FreeBSD__)
/* In milliseconds, and -1 until there is one. */
typedef struct {
	double best_all;
	double best_first;
	double first_folder_all;
} Times;

/* Names, sizes and dates that differ, so no 2 rows measure or sort alike.
   A few are pictures, which wait for a thumbnail in a folder's first load. */
static void
make_folder (const char *root, const char *kind, int number)
{
	static const char *stems[] = { "alpha", "Bravo", "charlie notes", "delta_7", "Echo", "foxtrot (2)" };
	static const char *exts[] = { ".txt", ".c", ".md", ".log", "", ".csv", ".png" };
	char *name = g_strdup_printf ("%s %d", kind, number);
	char *folder = g_build_filename (root, name, NULL);
	int i;

	g_mkdir_with_parents (folder, 0700);
	for (i = 0; i < FILES; i++) {
		const char *stem = stems[(i + number) % G_N_ELEMENTS (stems)];
		const char *ext = exts[i % G_N_ELEMENTS (exts)];
		char *file = g_strdup_printf ("%s %d%s", stem, i, ext);
		char *path = g_build_filename (folder, file, NULL);
		char *text = g_strnfill ((gsize) (i * 37 + number) % 5000, 'x');
		GFile *location = g_file_new_for_path (path);
		guint64 when = 1600000000 + (guint64) (i * 86400 * 7 + number * 3600);

		/* One of them a folder, so a row in there has an expander too. */
		if (i == FILES - 1) {
			g_mkdir_with_parents (path, 0700);
		} else if (g_str_has_suffix (file, ".png")) {
			check (g_file_set_contents (path, (const char *) fake_png, sizeof fake_png, NULL));
		} else {
			check (g_file_set_contents (path, text, -1, NULL));
		}
		g_file_set_attribute_uint64 (location, G_FILE_ATTRIBUTE_TIME_MODIFIED, when,
					     G_FILE_QUERY_INFO_NONE, NULL, NULL);
		g_object_unref (location);
		g_free (text);
		g_free (path);
		g_free (file);
	}
	g_free (folder);
	g_free (name);
}

/* The probe's lines. Returns how many folders it opened. */
static int
read_times (const char *text, Times *times)
{
	g_auto (GStrv) lines = g_strsplit (text, "\n", -1);
	int i, opened = 0;

	for (i = 0; lines[i] != NULL; i++) {
		g_auto (GStrv) fields = NULL;
		double first, all;

		if (g_str_has_prefix (lines[i], "FAIL ")) {
			g_printerr ("%s\n", lines[i]);
			failures++;
			continue;
		}
		if (!g_str_has_prefix (lines[i], "opened ")) {
			continue;
		}
		fields = g_strsplit (lines[i] + 7, "|", 3);
		if (g_strv_length (fields) != 3) {
			g_printerr ("FAIL: can't read \"%s\"\n", lines[i]);
			failures++;
			continue;
		}
		first = g_ascii_strtod (fields[1], NULL);
		all = g_ascii_strtod (fields[2], NULL);
		g_print ("%s: first row %.1f ms, all %.1f ms\n", fields[0], first, all);
		if (g_str_has_prefix (fields[0], "slow ")) {
			/* Else the hold never happened and the check below proves nothing. */
			check (all >= HOLD_MS);
			if (times->best_first < 0 || first < times->best_first) {
				times->best_first = first;
			}
		} else {
			if (times->first_folder_all < 0) {
				times->first_folder_all = all;
			}
			if (times->best_all < 0 || all < times->best_all) {
				times->best_all = all;
			}
		}
		opened++;
	}

	return opened;
}

/* Starts the program on top with a home of its own, so no run finds the thumbnails or view settings an earlier one left, and reads the probe's times back. A wrong count or a FAIL from the probe is a failure here; the times are left to the caller. */
static Times
open_all (const char *nemo, const char *probe, const char *root, int run, const char *top)
{
	g_autofree char *home = g_strdup_printf ("%s/run %d", root, run);
	g_autofree char *out = g_build_filename (root, "expand.txt", NULL);
	g_autofree char *wanted = g_strdup_printf ("%d", FILES);
	g_autofree char *text = NULL;
	Times times = { -1, -1, -1 };
	char **envp;
	GPid pid;
	int opened;

	g_unlink (out);

	envp = test_scratch_environ (home);
	envp = g_environ_setenv (envp, "NEMO_EXPAND_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_EXPAND_FILES", wanted, TRUE);
	pid = test_preload_start (nemo, probe, "900x700", top, envp);
	if (pid == 0) {
		return times;
	}

	/* Ten seconds a folder at most, plus the start. */
	text = test_preload_wait (pid, out, 90);
	if (text != NULL) {
		opened = read_times (text, &times);
		if (strstr (text, "done\n") != NULL && opened != FOLDERS + SLOW) {
			g_printerr ("FAIL: %d folders opened, expected %d\n", opened, FOLDERS + SLOW);
			failures++;
		}
	}
	test_stop (pid);

	return times;
}
#endif

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	char *root, *top, *path;
	Times times;
	int i, run;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-expand-time-XXXXXX", NULL);
	g_assert_nonnull (root);
	top = g_build_filename (root, "top", NULL);
	for (i = 0; i < FOLDERS; i++) {
		make_folder (top, "folder", i);
	}
	for (i = 0; i < SLOW; i++) {
		make_folder (top, "slow", i);
	}
	path = g_build_filename (top, "loose file.txt", NULL);
	check (g_file_set_contents (path, "loose", -1, NULL));
	g_free (path);

	/* A loaded box can go over the bar now and then (2026101613310525).
	   The old timer can't come in under it at all, so it fails every run. */
	for (run = 1; run <= RUNS; run++) {
		int before = failures;

		times = open_all (argv[1], argv[2], root, run, top);
		if (failures > before || !TEST_TIME_BARS_HOLD ||
		    (times.best_all < BAR_MS && times.first_folder_all < BAR_MS && times.best_first < BAR_MS)) {
			break;
		}
		if (run < RUNS) {
			g_print ("over the bar on run %d of %d, once more\n", run, RUNS);
		}
	}
	if (!TEST_TIME_BARS_HOLD) {
		g_print ("time bars not held in a sanitizer build\n");
	} else {
		if (times.best_all >= BAR_MS) {
			g_printerr ("FAIL: the quickest folder took %.1f ms to show all its rows, the bar is %.0f ms\n", times.best_all, BAR_MS);
			failures++;
		}
		if (times.first_folder_all >= BAR_MS) {
			g_printerr ("FAIL: the first folder took %.1f ms to show all its rows, the bar is %.0f ms\n", times.first_folder_all, BAR_MS);
			failures++;
		}
		if (times.best_first >= BAR_MS) {
			g_printerr ("FAIL: the quickest slow folder took %.1f ms to show a row, the bar is %.0f ms\n", times.best_first, BAR_MS);
			failures++;
		}
	}

	g_free (top);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
