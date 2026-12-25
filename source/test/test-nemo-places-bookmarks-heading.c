/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-places-bookmarks-heading.c - no empty Bookmarks heading after a
   settings edit.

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

/* With no bookmarks, Places showed an empty Bookmarks heading once the
 * settings file was edited by hand. The window saves where its own Bookmarks
 * section starts, and an edit that leaves that line out puts the key back to
 * its "never set" value, which was then read as an index.
 *
 * The built program (argv[1]) opens a folder in a home with no bookmarks,
 * with test-nemo-places-bookmarks-heading-probe (argv[2]) preloaded to read
 * Places. Once the program has saved its settings, the file is rewritten the
 * way a person would, with that line gone and Desktop turned off so the probe
 * can tell the edit was read. Linux and FreeBSD only, since it works by
 * LD_PRELOAD. */

#include <config.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#define RESULTS 3

#if defined (__linux__) || defined (__FreeBSD__)

static gboolean
file_has (const char *path, const char *needle)
{
	char *text = NULL;
	gboolean found = g_file_get_contents (path, &text, NULL, NULL) && strstr (text, needle) != NULL;

	g_free (text);
	return found;
}

/* Until the file has that text. FALSE after that many seconds, or more on a slow box, or when the program ends first. */
static gboolean
wait_text (GPid pid, const char *path, const char *text, double seconds)
{
	gint64 end = test_deadline (seconds);

	while (!file_has (path, text)) {
		if (!test_alive (pid) || g_get_monotonic_time () > end) {
			return FALSE;
		}
		g_usleep (100 * 1000);
	}
	return TRUE;
}

/* In place, as an editor saving over the file does. */
static gboolean
hand_edit (const char *path, const char *text)
{
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	FILE *f = fopen (path, "w");
	gboolean written;

	if (f == NULL) {
		return FALSE;
	}
	written = fputs (text, f) >= 0;
	return fclose (f) == 0 && written;
}

#endif

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	g_autofree char *root = NULL;
	g_autofree char *home = NULL;
	g_autofree char *desktop = NULL;
	g_autofree char *out = NULL;
	g_autofree char *settings = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}
	test_own_display (argc, argv, NULL);
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-places-bmhead-XXXXXX", NULL);
	g_assert_nonnull (root);
	home = g_build_filename (root, "home", NULL);
	/* A home with a Desktop, since Places lists none for a home without one. */
	desktop = g_build_filename (home, "Desktop", NULL);
	check (g_mkdir_with_parents (desktop, 0700) == 0);
	out = g_build_filename (root, "places.txt", NULL);
	settings = g_build_filename (root, "config", "nemo-anywhere", "settings.shcl", NULL);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "HOME", home, TRUE);
	envp = g_environ_setenv (envp, "NEMO_BMHEAD_OUT", out, TRUE);
	pid = test_preload_start (argv[1], argv[2], "800x600", home, envp);
	if (pid != 0) {
		/* Edited before the save, the program would put the line back itself. */
		if (!wait_text (pid, out, "ready\n", 30)) {
			g_printerr ("FAIL: Places never listed Desktop\n");
			failures++;
		} else if (!wait_text (pid, settings, "sidebar-bookmark-breakpoint", 10)) {
			g_printerr ("FAIL: the program never saved where its Bookmarks section starts\n");
			failures++;
		} else if (!hand_edit (settings, "preferences:\n\tdesktop-is-home-dir: true\nlist-view:\n\trow-shading: true\n")) {
			g_printerr ("FAIL: could not edit %s\n", settings);
			failures++;
		}

		text = test_preload_wait (pid, out, 30);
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
