/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-edit-keys.c - a delete leaves the item before it selected, and
   Ctrl+Shift+V pastes into the viewed folder, in the real window.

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

/* Opens a folder of sub/, a.txt, b.txt, bx.txt, c.txt and cx.txt in the view argv[3] names,
 * list-view unless it's icon-view, with test-nemo-edit-keys-probe preloaded.
 * sub/ has inner.txt in it.
 * The probe deletes bx.txt and cx.txt together and checks b.txt is left selected, then deletes b.txt for good and checks a.txt is left selected. In the
 * list view it then copies c.txt and, with sub selected and expanded, checks
 * that Ctrl+V pastes into sub and Ctrl+Shift+V into the viewed folder.
 * argv[4], when given, is the target setting. Under macos-dolphin Ctrl+V goes
 * into the viewed folder and Ctrl+Shift+V into sub. Under nemo-classic
 * Ctrl+Shift+V does nothing.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * the program under its own HOME and XDG dirs, with the delete test guard off
 * so the delete question is the program's own. Linux and FreeBSD only, since
 * it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define LIST_RESULTS 15
#define DOLPHIN_RESULTS 16
#define CLASSIC_RESULTS 13
#define ICON_RESULTS 7

static void
make_file (const char *folder, const char *name)
{
	char *path = g_build_filename (folder, name, NULL);

	check (g_file_set_contents (path, name, -1, NULL));
	g_free (path);
}

static int
entries_in (const char *dir)
{
	GDir *d = g_dir_open (dir, 0, NULL);
	int n = 0;

	if (d == NULL) {
		return -1;
	}
	while (g_dir_read_name (d) != NULL) {
		n++;
	}
	g_dir_close (d);
	return n;
}

static void
run (const char *exe, const char *probe, const char *view, const char *target)
{
	static const char *const deleted[] = { "b.txt", "bx.txt", "cx.txt" };
	gboolean list_mode = g_strcmp0 (view, "icon-view") != 0;
	gboolean dolphin = list_mode && g_strcmp0 (target, "macos-dolphin") == 0;
	gboolean classic = list_mode && g_strcmp0 (target, "nemo-classic") == 0;
	int expected = dolphin ? DOLPHIN_RESULTS : classic ? CLASSIC_RESULTS : list_mode ? LIST_RESULTS : ICON_RESULTS;
	g_autofree char *root = test_scratch_dir ("nemo-edit-keys-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "editkeys", NULL);
	g_autofree char *sub = g_build_filename (folder, "sub", NULL);
	g_autofree char *out = g_build_filename (root, "editkeys.txt", NULL);
	g_autofree char *settings = g_strdup_printf ("preferences.default-folder-viewer: %s\npreferences.paste-target: %s\n", view, target);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;
	guint i;

	check (g_mkdir_with_parents (sub, 0700) == 0);
	make_file (sub, "inner.txt");
	make_file (folder, "a.txt");
	make_file (folder, "b.txt");
	make_file (folder, "c.txt");
	make_file (folder, "bx.txt");
	make_file (folder, "cx.txt");
	test_preload_settings (root, settings);

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);
	envp = g_environ_setenv (envp, "NEMO_EDITKEYS_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_EDITKEYS_FOLDER", folder, TRUE);
	envp = g_environ_setenv (envp, "NEMO_EDITKEYS_VIEW", view, TRUE);
	envp = g_environ_setenv (envp, "NEMO_EDITKEYS_TARGET", target, TRUE);
	pid = test_preload_start (exe, probe, "900x600", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe stops itself at 90. */
	text = test_preload_wait (pid, out, 95);
	test_preload_results (NULL, text, expected);

	/* On disk, the 3 deleted are gone, and in the list view sub has the plain paste while the viewed folder took the other. */
	for (i = 0; i < G_N_ELEMENTS (deleted); i++) {
		g_autofree char *path = g_build_filename (folder, deleted[i], NULL);

		check (!g_file_test (path, G_FILE_TEST_EXISTS));
	}
	if (list_mode) {
		g_autofree char *path = g_build_filename (sub, "c.txt", NULL);

		check (g_file_test (path, G_FILE_TEST_EXISTS));
		check (entries_in (folder) == (classic ? 3 : 4));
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
	const char *view, *target;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module> [list-view|icon-view] [paste target]\n", argv[0]);
		return 1;
	}
	view = argc > 3 ? argv[3] : "list-view";
	target = argc > 4 ? argv[4] : "nemo-anywhere";

	test_own_display (argc, argv, "1280x900x24");
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run (argv[1], argv[2], view, target);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
