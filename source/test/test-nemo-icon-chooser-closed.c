/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-icon-chooser-closed.c - Properties closing while its icon chooser is open, in the real program.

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

/* Properties' custom icon chooser ran its own loop with the window in a plain pointer. A window closed meanwhile was freed, and the chooser stayed up with its answer bound for it (2026112815520121). The built program runs with test-nemo-icon-chooser-closed-probe preloaded, which opens the chooser and then closes Properties under it.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs on an X server of its own, with a window manager where there is one. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <gio/gio.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define RESULTS 9

static void
run_probe (const char *exe, const char *probe)
{
	g_autofree char *root = test_scratch_dir ("nemo-icon-chooser-closed-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "keepers", NULL);
	g_autofree char *victim = g_build_filename (folder, "alpha.txt", NULL);
	g_autofree char *picture = g_build_filename (root, "icon.png", NULL);
	g_autofree char *out = g_build_filename (root, "iconchooser.txt", NULL);
	g_autofree char *text = NULL;
	GdkPixbuf *pixbuf;
	char **envp;
	GPid pid;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	check (g_file_set_contents (victim, "alpha\n", -1, NULL));
	pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 32, 32);
	gdk_pixbuf_fill (pixbuf, 0xcc3300ff);
	check (gdk_pixbuf_save (pixbuf, picture, "png", NULL, NULL));
	g_object_unref (pixbuf);
	test_preload_settings (root, "");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_ICONCHOOSER_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ICONCHOOSER_FOLDER", folder, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ICONCHOOSER_PICTURE", picture, TRUE);
	pid = test_preload_start (exe, probe, "900x600", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe stops itself at 60. */
	text = test_preload_wait (pid, out, 70);
	test_preload_results (NULL, text, RESULTS);

	/* A chooser answer sent to the freed window crashes the program, so it has to still be running. */
	g_usleep (G_USEC_PER_SEC);
	if (!test_alive (pid)) {
		g_printerr ("FAIL the program exited\n");
		failures++;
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
		wm = test_preload_window_manager ();
	}
	run_probe (argv[1], argv[2]);
	test_stop (wm);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
