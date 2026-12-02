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

/* Properties' custom icon chooser ran its own loop with the window in a plain pointer. A window closed meanwhile was freed, and the chooser stayed
 * up with its answer bound for it (2026112815520121). This runs the built program with test-nemo-icon-chooser-closed-probe preloaded, which opens
 * the chooser and then closes Properties under it.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs on an X server of its own, with openbox where there is one. Linux and
 * FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <gio/gio.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>

#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define RESULTS 9

static gboolean
alive (GPid pid)
{
	int status;

	return pid > 0 && waitpid (pid, &status, WNOHANG) == 0;
}

static void
stop (GPid pid)
{
	int i;

	if (pid <= 0) {
		return;
	}
	if (alive (pid)) {
		kill (pid, SIGTERM);
		for (i = 0; i < 50 && alive (pid); i++) {
			g_usleep (100 * 1000);
		}
		if (alive (pid)) {
			kill (pid, SIGKILL);
			waitpid (pid, NULL, 0);
		}
	}
	g_spawn_close_pid (pid);
}

#endif

int
main (int argc, char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	(void) argc;
	(void) argv;
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	char *root, *folder, *victim, *picture, *out, *path, *text = NULL;
	GdkPixbuf *pixbuf;
	char *spawn_argv[4];
	char *wm_argv[] = { (char *) "openbox", NULL };
	char **envp, **lines;
	GError *error = NULL;
	GPid pid = 0, wm = 0;
	gboolean done = FALSE;
	int i, results = 0;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	if (g_getenv ("NEMO_TEST_OWN_DISPLAY") != NULL &&
	    g_spawn_async (NULL, wm_argv, NULL,
			   G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD |
			   G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
			   NULL, NULL, &wm, NULL)) {
		g_usleep (G_USEC_PER_SEC);
	}

	root = test_scratch_dir ("nemo-icon-chooser-closed-XXXXXX", NULL);
	folder = g_build_filename (root, "keepers", NULL);
	victim = g_build_filename (folder, "alpha.txt", NULL);
	picture = g_build_filename (root, "icon.png", NULL);
	out = g_build_filename (root, "iconchooser.txt", NULL);

	g_mkdir_with_parents (folder, 0700);
	check (g_file_set_contents (victim, "alpha\n", -1, NULL));
	pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 32, 32);
	gdk_pixbuf_fill (pixbuf, 0xcc3300ff);
	check (gdk_pixbuf_save (pixbuf, picture, "png", NULL, NULL));
	g_object_unref (pixbuf);
	path = g_build_filename (root, "config", "nemo-anywhere", NULL);
	g_mkdir_with_parents (path, 0700);
	g_free (path);

	envp = g_get_environ ();
	envp = g_environ_setenv (envp, "HOME", root, TRUE);
	path = g_build_filename (root, "config", NULL);
	envp = g_environ_setenv (envp, "XDG_CONFIG_HOME", path, TRUE);
	g_free (path);
	path = g_build_filename (root, "data", NULL);
	envp = g_environ_setenv (envp, "XDG_DATA_HOME", path, TRUE);
	g_free (path);
	path = g_build_filename (root, "cache", NULL);
	envp = g_environ_setenv (envp, "XDG_CACHE_HOME", path, TRUE);
	g_free (path);
	envp = g_environ_setenv (envp, "DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);
	envp = g_environ_setenv (envp, "LD_PRELOAD", argv[2], TRUE);
	envp = g_environ_setenv (envp, "NEMO_ICONCHOOSER_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ICONCHOOSER_FOLDER", folder, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ICONCHOOSER_PICTURE", picture, TRUE);

	spawn_argv[0] = argv[1];
	spawn_argv[1] = (char *) "--geometry=900x600";
	spawn_argv[2] = folder;
	spawn_argv[3] = NULL;
	if (!g_spawn_async (NULL, spawn_argv, envp, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL,
			    &pid, &error)) {
		g_printerr ("spawn: %s\n", error->message);
		g_clear_error (&error);
		failures++;
		goto out;
	}

	for (i = 0; i < 600 && alive (pid) && !done; i++) {
		g_usleep (100 * 1000);
		g_free (text);
		text = NULL;
		done = g_file_get_contents (out, &text, NULL, NULL) && strstr (text, "done\n") != NULL;
	}
	if (!done) {
		g_printerr ("FAIL the probe never finished (%s)\n",
			    alive (pid) ? "still running" : "the program exited");
		failures++;
	}

	if (text != NULL) {
		lines = g_strsplit (text, "\n", -1);
		for (i = 0; lines[i] != NULL; i++) {
			if (g_str_has_prefix (lines[i], "FAIL ")) {
				g_printerr ("%s\n", lines[i]);
				failures++;
				results++;
			} else if (g_str_has_prefix (lines[i], "ok ")) {
				g_print ("%s\n", lines[i]);
				results++;
			}
		}
		g_strfreev (lines);
	}
	if (done && results != RESULTS) {
		g_printerr ("FAIL %d results, expected %d\n", results, RESULTS);
		failures++;
	}

	/* A chooser answer that reached the freed window crashes the program, so it has to still be running. */
	g_usleep (G_USEC_PER_SEC);
	if (!alive (pid)) {
		g_printerr ("FAIL the program exited\n");
		failures++;
	}

out:
	stop (pid);
	stop (wm);
	g_strfreev (envp);
	g_free (text);
	g_free (out);
	g_free (victim);
	g_free (picture);
	g_free (folder);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
