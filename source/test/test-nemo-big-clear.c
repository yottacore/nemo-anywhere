/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-big-clear.c - reloading a big folder in the list view doesn't
   stall the window, in the real program.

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

/* Opens a folder of ROWS files and a sub-folder of KIDS in the list view with test-nemo-big-clear-probe preloaded, which reloads it with the cursor on the first row, then opens the sub-folder and moves it away with the cursor inside, and checks what each removal cost. */

/* Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs the program under its own HOME and XDG dirs. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

/* The old clear grew with the square of the rows: 0.4 s at 10,000, 2.6 s at 30,000. */
#define ROWS 30000
#define KIDS 10000
#define CLEAR_CPU_MS 500
#define RESULTS 8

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
	char *root, *folder, *sub, *config, *settings, *out, *path, *text = NULL;
	char *spawn_argv[4];
	char **envp, **lines;
	char number[32];
	GError *error = NULL;
	GPid pid = 0;
	gboolean done = FALSE;
	char body[97];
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

	root = test_scratch_dir ("nemo-big-clear-XXXXXX", NULL);
	folder = g_build_filename (root, "bigclear", NULL);
	sub = g_build_filename (folder, "aaa_sub", NULL);
	config = g_build_filename (root, "config", "nemo-anywhere", NULL);
	settings = g_build_filename (config, "settings.shcl", NULL);
	out = g_build_filename (root, "bigclear.txt", NULL);
	g_mkdir_with_parents (sub, 0700);
	g_mkdir_with_parents (config, 0700);
	memset (body, 'y', sizeof body);
	/* Varied names and sizes, so the sort has work to do. No pictures, so no thumbnailer starts. */
	for (i = 0; i < ROWS; i++) {
		char *name = g_strdup_printf ("file_%05d_%.*s.%s", (i * 7919) % ROWS, i % 13, "xxxxxxxxxxxxx",
					      (const char *[]) { "txt", "c", "md", "log" }[i % 4]);

		path = g_build_filename (folder, name, NULL);
		check (g_file_set_contents (path, body, i % 97, NULL));
		g_free (path);
		g_free (name);
	}
	for (i = 0; i < KIDS; i++) {
		char *name = g_strdup_printf ("kid_%05d.txt", i);

		path = g_build_filename (sub, name, NULL);
		check (g_file_set_contents (path, body, i % 97, NULL));
		g_free (path);
		g_free (name);
	}
	check (g_file_set_contents (settings, "preferences.default-folder-viewer: list-view\n", -1, NULL));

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
	envp = test_scratch_tmp_environ (envp, root);
	envp = g_environ_setenv (envp, "DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);
	envp = g_environ_setenv (envp, "LD_PRELOAD", argv[2], TRUE);
	envp = g_environ_setenv (envp, "NEMO_BIGCLEAR_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_BIGCLEAR_FOLDER", folder, TRUE);
	g_snprintf (number, sizeof number, "%d", ROWS + 1);
	envp = g_environ_setenv (envp, "NEMO_BIGCLEAR_ROWS", number, TRUE);
	g_snprintf (number, sizeof number, "%d", KIDS);
	envp = g_environ_setenv (envp, "NEMO_BIGCLEAR_KIDS", number, TRUE);
	g_snprintf (number, sizeof number, "%d", (int) (CLEAR_CPU_MS * test_slowness ()));
	envp = g_environ_setenv (envp, "NEMO_BIGCLEAR_CPU_MS", number, TRUE);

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

	for (i = 0; i < 2900 && alive (pid) && !done; i++) {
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

out:
	stop (pid);
	g_strfreev (envp);
	g_free (text);
	g_free (out);
	g_free (settings);
	g_free (config);
	g_free (sub);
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
