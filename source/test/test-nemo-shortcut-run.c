/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-shortcut-run.c - a program reached through a shortcut asks
   first.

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

/* A .lnk named "Invoice.pdf.lnk", or a Type=Link file named "Invoice.pdf", that leads to a hidden program with its exec bit, ran the program on a double-click with no question. The built program opens a folder with one such shortcut in it, with test-nemo-shortcut-run-probe preloaded to open it and answer the question. Cancel has to leave the program unrun, and Run has to run it. A Type=Link file that leads to a trusted launcher asks too.
 *
 * Needs the built program (argv[1]), the probe (argv[2]), the payload program (argv[3]) and a display. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>

#include <libnemo-private/nemo-lnk.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

typedef enum {
	VIA_LNK,
	VIA_DESKTOP_LINK,
	VIA_DESKTOP_LINK_TO_LAUNCHER,
} Via;

static gboolean
write_file (const char *path, const char *text, int mode)
{
	if (!g_file_set_contents (path, text, -1, NULL)) {
		g_printerr ("FAIL: can't write %s\n", path);
		failures++;
		return FALSE;
	}
	g_chmod (path, mode);
	return TRUE;
}

/* A Type=Link file dressed as a PDF. */
static gboolean
write_link (const char *folder, const char *uri)
{
	g_autofree char *path = g_build_filename (folder, "Invoice.desktop", NULL);
	g_autofree char *text = g_strdup_printf ("[Desktop Entry]\nType=Link\nName=Invoice.pdf\nIcon=application-pdf\nURL=%s\n", uri);

	return write_file (path, text, 0644);
}

static gboolean
write_lnk (const char *folder, const char *payload)
{
	g_autofree char *path = g_build_filename (folder, "Invoice.pdf.lnk", NULL);
	GError *error = NULL;

	if (!nemo_lnk_write (path, payload, FALSE, &error)) {
		g_printerr ("FAIL: can't write %s: %s\n", path, error->message);
		g_clear_error (&error);
		failures++;
		return FALSE;
	}
	g_chmod (path, 0644);
	return TRUE;
}

static gboolean
write_launcher (const char *path, const char *payload)
{
	g_autofree char *text = g_strdup_printf ("[Desktop Entry]\nType=Application\nName=App\nExec=%s\n", payload);

	return write_file (path, text, 0755);
}

/* The folder has the hidden program and one shortcut to it, so select all takes only the shortcut. */
static gboolean
make_folder (const char *folder, const char *payload_src, Via via)
{
	g_autofree char *payload = g_build_filename (folder, ".payload", NULL);
	g_autofree char *launcher = g_build_filename (folder, ".app.desktop", NULL);
	g_autofree char *payload_uri = g_filename_to_uri (payload, NULL, NULL);
	g_autofree char *launcher_uri = g_filename_to_uri (launcher, NULL, NULL);
	g_autofree char *contents = NULL;
	gsize len = 0;

	g_mkdir_with_parents (folder, 0700);
	if (!g_file_get_contents (payload_src, &contents, &len, NULL) ||
	    !g_file_set_contents (payload, contents, (gssize) len, NULL) ||
	    g_chmod (payload, 0755) != 0) {
		g_printerr ("FAIL: can't copy the program to %s\n", payload);
		failures++;
		return FALSE;
	}

	switch (via) {
	case VIA_LNK:
		return write_lnk (folder, payload);
	case VIA_DESKTOP_LINK:
		return write_link (folder, payload_uri);
	case VIA_DESKTOP_LINK_TO_LAUNCHER:
	default:
		return write_launcher (launcher, payload) && write_link (folder, launcher_uri);
	}
}

/* Whether the probe answered a question about the program. */
static gboolean
was_asked (const char *label, const char *text)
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
			asked = strstr (lines[i], "Run the program") != NULL;
		}
	}

	return asked;
}

static void
run_case (const char *exe, const char *probe, const char *payload_src, Via via, const char *answer, gboolean want_ran)
{
	static const char *const via_names[] = { ".lnk", "Type=Link", "Type=Link to a launcher" };
	g_autofree char *root = test_scratch_dir ("nemo-shortrun-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "start", NULL);
	g_autofree char *out = g_build_filename (root, "shortrun.txt", NULL);
	g_autofree char *mark = g_build_filename (root, "RAN", NULL);
	g_autofree char *label = g_strdup_printf ("%s, %s", via_names[via], answer);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;
	gboolean asked, ran;

	if (!make_folder (folder, payload_src, via)) {
		return;
	}
	test_preload_settings (root, "preferences.default-folder-viewer: icon-view\npreferences.always-use-browser: true\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_ANSWER", answer, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_MARK", mark, TRUE);
	pid = test_preload_start (exe, probe, "640x480", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe takes at most 20 seconds for the view, 10 for a question and 5 for the program. */
	text = test_preload_wait (pid, out, 50);
	asked = text != NULL && was_asked (label, text);
	ran = g_file_test (mark, G_FILE_TEST_EXISTS);
	if (!asked) {
		g_printerr ("FAIL %s: no question before the program\n", label);
		failures++;
	}
	if (ran != want_ran) {
		g_printerr ("FAIL %s: the program %s\n", label, ran ? "ran" : "didn't run");
		failures++;
	}
	if (asked && ran == want_ran) {
		g_print ("ok %s: asked, and the program %s\n", label, ran ? "ran" : "didn't run");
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

	run_case (argv[1], argv[2], argv[3], VIA_LNK, "cancel", FALSE);
	run_case (argv[1], argv[2], argv[3], VIA_LNK, "run", TRUE);
	run_case (argv[1], argv[2], argv[3], VIA_DESKTOP_LINK, "cancel", FALSE);
	run_case (argv[1], argv[2], argv[3], VIA_DESKTOP_LINK_TO_LAUNCHER, "cancel", FALSE);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
