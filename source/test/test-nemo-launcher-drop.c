/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-launcher-drop.c - a drop on an untrusted launcher asks first.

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

/* A mode 644 Type=Application .desktop file, such as one in a downloaded folder, ran its Exec line with no question when a file was dropped on it. A double-click asks "Untrusted application launcher" first. The built program opens a folder with such a launcher and a photo in it, with test-nemo-shortcut-run-probe preloaded to drop the photo on the launcher and answer the question. Cancel has to leave the program unrun. Launch anyway has to run it with the photo. A launcher with its exec bit runs with the photo and no question.
 *
 * Needs the built program (argv[1]), the probe (argv[2]), the payload program (argv[3]) and a display. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

/* The probe's "dialog" and "FAIL" lines, printed. TRUE when the last question was the one about the launcher. */
static gboolean
read_asked (const char *label, const char *text)
{
	g_auto (GStrv) lines = g_strsplit (text, "\n", -1);
	gboolean asked = FALSE;
	int i;

	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix (lines[i], "FAIL ")) {
			g_printerr ("%s: %s\n", label, lines[i]);
			failures++;
		} else if (g_str_has_prefix (lines[i], "dialog ")) {
			g_print ("%s: %s\n", label, lines[i]);
			asked = strstr (lines[i], "Untrusted application launcher") != NULL;
		}
	}

	return asked;
}

static void
check_run (const char *label, const char *text, const char *mark, const char *photo, gboolean want_asked, gboolean want_ran)
{
	g_autofree char *ran_text = NULL;
	gboolean asked = read_asked (label, text);
	gboolean ran = g_file_get_contents (mark, &ran_text, NULL, NULL);
	gboolean got_photo = FALSE;

	if (ran) {
		g_auto (GStrv) lines = g_strsplit (ran_text, "\n", -1);

		got_photo = g_strv_contains ((const char * const *) lines, photo);
	}
	if (asked != want_asked) {
		g_printerr ("FAIL %s: %s\n", label, asked ? "asked, with the exec bit set" : "no question before the launcher ran");
		failures++;
	}
	if (ran != want_ran) {
		g_printerr ("FAIL %s: the program %s\n", label, ran ? "ran" : "didn't run");
		failures++;
	}
	if (ran && !got_photo) {
		g_printerr ("FAIL %s: the program didn't get %s\n", label, photo);
		failures++;
	}
	if (asked == want_asked && ran == want_ran && (!ran || got_photo)) {
		g_print ("ok %s: %s, and the program %s\n", label, asked ? "asked" : "no question", ran ? "ran with the photo" : "didn't run");
	}
}

static void
run_case (const char *exe, const char *probe, const char *payload, gboolean trusted, const char *answer, gboolean want_asked, gboolean want_ran)
{
	g_autofree char *root = test_scratch_dir ("nemo-launchdrop-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "Downloads", NULL);
	g_autofree char *launcher = g_build_filename (folder, "Drop photos here.desktop", NULL);
	g_autofree char *photo = g_build_filename (folder, "photo.jpg", NULL);
	g_autofree char *out = g_build_filename (root, "launchdrop.txt", NULL);
	g_autofree char *mark = g_build_filename (root, "RAN", NULL);
	g_autofree char *label = g_strdup_printf ("%s launcher, %s", trusted ? "trusted" : "untrusted", answer);
	g_autofree char *entry = g_strdup_printf ("[Desktop Entry]\nType=Application\nName=Drop photos here\nExec=\"%s\" %%F\n", payload);
	g_autofree char *launcher_uri = g_filename_to_uri (launcher, NULL, NULL);
	g_autofree char *photo_uri = g_filename_to_uri (photo, NULL, NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	if (g_mkdir_with_parents (folder, 0700) != 0 ||
	    !g_file_set_contents (launcher, entry, -1, NULL) ||
	    g_chmod (launcher, trusted ? 0755 : 0644) != 0 ||
	    !g_file_set_contents (photo, "not really a jpeg\n", -1, NULL)) {
		g_printerr ("FAIL %s: can't write the folder in %s\n", label, root);
		failures++;
		return;
	}
	test_preload_settings (root, "preferences.default-folder-viewer: icon-view\npreferences.always-use-browser: true\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_ANSWER", answer, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_MARK", mark, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_DROP", launcher_uri, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_DROP_ITEM", photo_uri, TRUE);
	pid = test_preload_start (exe, probe, "640x480", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe takes at most 10 seconds for the view, 10 for a question and 5 for the program. */
	text = test_preload_wait (pid, out, 40);
	if (text != NULL && strstr (text, "done\n") != NULL) {
		check_run (label, text, mark, photo, want_asked, want_ran);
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
	if (argc < 4) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module> <payload program>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run_case (argv[1], argv[2], argv[3], FALSE, "cancel", TRUE, FALSE);
	run_case (argv[1], argv[2], argv[3], FALSE, "run", TRUE, TRUE);
	run_case (argv[1], argv[2], argv[3], TRUE, "cancel", FALSE, TRUE);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
