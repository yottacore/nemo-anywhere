/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-open-time.c - going into a folder shows its rows at once.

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

/* Going into a small folder showed its rows about 200 ms after it was listed.
 * The view held them for the timer that batches a big folder's load, and once
 * the folder was all in it waited that long again, so the sub-folders' item
 * counts could come in first (2026101419191454). The built program starts in
 * the list view on a folder of folders, and test-nemo-open-time-probe,
 * preloaded, goes into each and back up, and times its rows. The probe holds
 * back each batch of a listing after the first, so the batches come in the
 * same order on any box. Each kind below has a bar it has to come in under:
 *
 * - LEVELS folders of varied files, pictures and a sub-folder among them,
 *   listed a little slower than a local disk does: the best time to all rows.
 *   The first isn't checked against the bar alone, since it's where the thumbnail
 *   store is opened, and the pictures among a folder's first files still wait
 *   on their lookup.
 * - PLAIN folders of text files only, listed the same way: the best time to
 *   all rows. Nothing in them changes after it's listed, so only the end of
 *   the listing can put the last rows in.
 * - "slow pictures", varied files listed a second per batch, like a share
 *   might be: the time to the first row. Its first rows wait on the pictures'
 *   lookups, then go in.
 * - "slow plain", text files listed the same way: the time to the first row,
 *   with no lookups or other changes to set it off.
 *
 * Each folder's row has to show its item count too, and so does the
 * sub-folder in each of LEVELS, since the counts no longer get a head start on
 * the rows.
 *
 * A sanitizer build checks all but the time bars, through TEST_TIME_BARS_HOLD.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-varied-files.h"
#include "test-check.h"

#define LEVELS 4
#define PLAIN  3

/* More than one batch of the listing, so the last rows come in apart from
   the first. */
#define FILES  120

/* Files in the sub-folder of each of LEVELS. */
#define INNER_FILES 3

/* What the probe holds each later batch of a slow listing for. */
#define HOLD_MS 1000.0

/* The old wait was a 200 ms timer started when the first rows came in, so it
 * could never come in under this. A fixed build took 35 to 95 ms to all rows
 * and 10 to 20 to the first, and with every core busy, at best 57 to 140 and
 * 16 to 82. */
#define BAR_MS  180.0

#if defined (__linux__) || defined (__FreeBSD__)
/* The best of each kind, in milliseconds, and -1 until there is one. */
typedef struct {
	double levels_all;
	double plain_all;
	double slow_pictures_first;
	double slow_plain_first;
} Times;

/* Makes top and all the folders in it, and adds their names to steps, for the probe. */
static void
make_folders (const char *top, GString *steps)
{
	g_autofree char *loose = g_build_filename (top, "loose file.txt", NULL);
	g_autofree char *slow_pictures = g_build_filename (top, "slow pictures", NULL);
	g_autofree char *slow_plain = g_build_filename (top, "slow plain", NULL);
	int i;

	check (g_mkdir_with_parents (top, 0700) == 0);
	check (g_file_set_contents (loose, "loose", -1, NULL));
	for (i = 0; i < LEVELS; i++) {
		g_autofree char *name = g_strdup_printf ("level %d", i);
		g_autofree char *folder = g_build_filename (top, name, NULL);
		g_autofree char *inner = g_build_filename (folder, "inner", NULL);

		test_varied_files (folder, i, FILES - 1, TRUE);
		test_varied_files (inner, i, INNER_FILES, FALSE);
		g_string_append_printf (steps, "%s|", name);
	}
	for (i = 0; i < PLAIN; i++) {
		g_autofree char *name = g_strdup_printf ("plain %d", i);
		g_autofree char *folder = g_build_filename (top, name, NULL);

		test_varied_files (folder, LEVELS + i, FILES, FALSE);
		g_string_append_printf (steps, "%s|", name);
	}
	test_varied_files (slow_pictures, 10, FILES, TRUE);
	test_varied_files (slow_plain, 11, FILES, FALSE);
	g_string_append (steps, "slow pictures|slow plain");
}

/* Lowest of a kind so far, or -1. */
static void
keep_best (double *best, double value)
{
	if (*best < 0 || value < *best) {
		*best = value;
	}
}

static void
check_bar (const char *what, double value)
{
	if (value < 0 || value >= BAR_MS) {
		g_printerr ("FAIL: %s took %.1f ms, the bar is %.0f ms\n", what, value, BAR_MS);
		failures++;
	}
}

static void
cant_read (const char *line)
{
	g_printerr ("FAIL: can't read \"%s\"\n", line);
	failures++;
}

/* "name|size text". FALSE when it isn't that. */
static gboolean
check_count (const char *line)
{
	g_auto (GStrv) fields = g_strsplit (line, "|", 2);
	g_autofree char *want = NULL;

	if (g_strv_length (fields) != 2) {
		return FALSE;
	}
	want = g_strdup_printf ("%d items", strcmp (fields[0], "inner") == 0 ? INNER_FILES : FILES);
	g_print ("%s: %s\n", fields[0], fields[1]);
	if (strcmp (fields[1], want) != 0) {
		g_printerr ("FAIL: %s shows \"%s\" for its size, expected \"%s\"\n", fields[0], fields[1], want);
		failures++;
	}

	return TRUE;
}

/* "name|first ms|all ms". FALSE when it isn't that. */
static gboolean
read_opened (const char *line, Times *times)
{
	g_auto (GStrv) fields = g_strsplit (line, "|", 3);
	double first, all;

	if (g_strv_length (fields) != 3) {
		return FALSE;
	}
	first = g_ascii_strtod (fields[1], NULL);
	all = g_ascii_strtod (fields[2], NULL);
	g_print ("%s: first row %.1f ms, all %.1f ms\n", fields[0], first, all);
	if (g_str_has_prefix (fields[0], "slow ")) {
		/* Else the hold never happened and the check proves nothing. */
		check (all >= HOLD_MS);
		keep_best (strcmp (fields[0], "slow plain") == 0 ? &times->slow_plain_first : &times->slow_pictures_first, first);
	} else if (g_str_has_prefix (fields[0], "plain ")) {
		keep_best (&times->plain_all, all);
	} else {
		keep_best (&times->levels_all, all);
	}

	return TRUE;
}

/* The probe's lines. How many there are of each kind is checked once it's done. */
static void
read_lines (const char *text, Times *times)
{
	g_auto (GStrv) lines = g_strsplit (text, "\n", -1);
	int i, opened = 0, counts = 0;

	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix (lines[i], "FAIL ")) {
			g_printerr ("%s\n", lines[i]);
			failures++;
		} else if (g_str_has_prefix (lines[i], "count ")) {
			if (check_count (lines[i] + strlen ("count "))) {
				counts++;
			} else {
				cant_read (lines[i]);
			}
		} else if (g_str_has_prefix (lines[i], "opened ")) {
			if (read_opened (lines[i] + strlen ("opened "), times)) {
				opened++;
			} else {
				cant_read (lines[i]);
			}
		}
	}
	if (strstr (text, "done\n") == NULL) {
		return;
	}
	if (opened != LEVELS + PLAIN + 2) {
		g_printerr ("FAIL: %d folders opened, expected %d\n", opened, LEVELS + PLAIN + 2);
		failures++;
	}
	if (counts != 2 * LEVELS + PLAIN + 2) {
		g_printerr ("FAIL: %d item counts read, expected %d\n", counts, 2 * LEVELS + PLAIN + 2);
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
	g_autoptr (GString) steps = g_string_new (NULL);
	g_autofree char *root = NULL;
	g_autofree char *top = NULL;
	g_autofree char *out = NULL;
	g_autofree char *wanted = g_strdup_printf ("%d", FILES);
	g_autofree char *text = NULL;
	Times times = { -1, -1, -1, -1 };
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

	root = test_scratch_dir ("nemo-open-time-XXXXXX", NULL);
	g_assert_nonnull (root);
	top = g_build_filename (root, "top", NULL);
	out = g_build_filename (root, "open.txt", NULL);
	make_folders (top, steps);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_OPEN_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_OPEN_FILES", wanted, TRUE);
	envp = g_environ_setenv (envp, "NEMO_OPEN_STEPS", steps->str, TRUE);
	pid = test_preload_start (argv[1], argv[2], "900x700", top, envp);
	if (pid != 0) {
		/* Ten seconds a folder at most, plus the start. */
		text = test_preload_wait (pid, out, 100);
		test_stop (pid);
	}
	if (text != NULL) {
		read_lines (text, &times);
	}
	if (text != NULL && strstr (text, "done\n") != NULL) {
		if (!TEST_TIME_BARS_HOLD) {
			g_print ("time bars not held in a sanitizer build\n");
		} else {
			check_bar ("the quickest of the varied folders to show all its rows", times.levels_all);
			check_bar ("the quickest of the plain folders to show all its rows", times.plain_all);
			check_bar ("the slow folder with pictures to show a row", times.slow_pictures_first);
			check_bar ("the slow plain folder to show a row", times.slow_plain_first);
		}
	}

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
