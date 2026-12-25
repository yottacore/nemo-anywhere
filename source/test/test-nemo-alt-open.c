/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-alt-open.c - an alternate open with no current event.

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

/* The icon view's alternate open, Shift+Return or a middle click, read the current event without a NULL check and never freed it. The built program runs in the icon view with test-nemo-alt-open-probe preloaded, which sends Shift+Return from a timeout, where GTK has no current event. The program has to stay up and open the folder.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

static void
run_alt_open (const char *exe, const char *probe)
{
	g_autofree char *root = test_scratch_dir ("nemo-alt-open-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "start", NULL);
	g_autofree char *inner = g_build_filename (folder, "inner-folder", NULL);
	g_autofree char *out = g_build_filename (root, "altopen.txt", NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	check (g_mkdir_with_parents (inner, 0700) == 0);
	test_preload_settings (root, "preferences.default-folder-viewer: icon-view\npreferences.always-use-browser: true\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_ALTOPEN_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ALTOPEN_NAME", "inner-folder", TRUE);
	pid = test_preload_start (exe, probe, "640x480", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe gives each of its 2 steps 10 seconds. */
	text = test_preload_wait (pid, out, 30);
	test_preload_results ("icon view", text, 1);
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
	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run_alt_open (argv[1], argv[2]);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
