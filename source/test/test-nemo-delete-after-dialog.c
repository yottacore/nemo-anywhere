/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-delete-after-dialog.c - one delete key is enough right after
   Properties closes, in the real window.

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

/* The delete guard ignores a delete key in the first second after a window
 * takes the focus, for keys meant for some other program. Focus coming back
 * from the program's own dialog isn't that, so the first press counts. This
 * runs the built program with test-nemo-delete-after-dialog-probe preloaded,
 * which opens Properties, closes it and presses the key at once.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own, with openbox where there is one. Linux and
 * FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define RESULTS 7

/* A window manager hands the focus back the way it does on a desktop. Without one the probe does it, so 0 is fine. */
static GPid
start_window_manager (void)
{
	char *argv[] = { (char *) "openbox", NULL };
	GPid pid = 0;

	if (!g_spawn_async (NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &pid, NULL)) {
		return 0;
	}
	g_usleep (G_USEC_PER_SEC);

	return pid;
}

static void
delete_after_dialog (const char *exe, const char *probe)
{
	g_autofree char *root = test_scratch_dir ("nemo-delete-after-dialog-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "keepers", NULL);
	g_autofree char *victim = g_build_filename (folder, "alpha.txt", NULL);
	g_autofree char *out = g_build_filename (root, "deldlg.txt", NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	check (g_file_set_contents (victim, "alpha\n", -1, NULL));
	test_preload_settings (root, "");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_DELDLG_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_DELDLG_FOLDER", folder, TRUE);
	pid = test_preload_start (exe, probe, "900x600", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe stops itself at 60. */
	text = test_preload_wait (pid, out, 70);
	test_preload_results (NULL, text, RESULTS);

	/* The question was canceled, so nothing is gone. */
	g_usleep (G_USEC_PER_SEC);
	check (g_file_test (victim, G_FILE_TEST_EXISTS));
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
	GPid wm = 0;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	if (g_getenv ("NEMO_TEST_OWN_DISPLAY") != NULL) {
		wm = start_window_manager ();
	}
	delete_after_dialog (argv[1], argv[2]);
	test_stop (wm);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
