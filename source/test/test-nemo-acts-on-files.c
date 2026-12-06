/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-acts-on-files.c - a command acts on the files it was given.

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

/* Runs the built program with a probe preloaded, in a scratch home, and reads
 * the probe's "ok" and "FAIL" lines. The case says which probe and which
 * folder it gets:
 *
 *   chooser   Move to and Copy to take the files selected when the chooser
 *             opened, not the ones selected when it's answered.
 *   group     Select All in search results grouped by folder takes the
 *             matches, never the folder rows, so Delete leaves the files that
 *             didn't match. Enter still opens a folder row's folder.
 *   pin       Pin File puts the file first and the menu then offers Unpin
 *             File, and Unpin File undoes both.
 *
 * Needs the built program (argv[1]), the probe (argv[2]), the case (argv[3])
 * and a display. Linux and FreeBSD only, since it works by LD_PRELOAD. */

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

static void
put_file (const char *dir, const char *relative)
{
	char *path = g_build_filename (dir, relative, NULL);
	char *parent = g_path_get_dirname (path);

	g_mkdir_with_parents (parent, 0700);
	check (g_file_set_contents (path, relative, -1, NULL));
	g_free (parent);
	g_free (path);
}

/* Returns the settings file's text and the number of results the probe gives. */
static const char *
set_up_case (const char *which, const char *folder, const char *dest, int *expected)
{
	if (strcmp (which, "chooser") == 0) {
		put_file (folder, "a.txt");
		put_file (folder, "b.txt");
		put_file (folder, "c.txt");
		put_file (folder, "d.txt");
		g_mkdir_with_parents (dest, 0700);
		*expected = 2;
		return "preferences.default-folder-viewer: icon-view\n"
		       "preferences.always-use-browser: true\n";
	}
	if (strcmp (which, "group") == 0) {
		put_file (folder, "sub1/x_match.txt");
		put_file (folder, "sub1/keep1.txt");
		put_file (folder, "sub2/y_match.txt");
		put_file (folder, "sub2/keep2.txt");
		put_file (folder, "top_other.txt");
		*expected = 6;
		return "preferences.default-folder-viewer: list-view\n"
		       "preferences.always-use-browser: true\n"
		       "search.group-by-folder: true\n";
	}
	if (strcmp (which, "pin") == 0) {
		put_file (folder, "a.txt");
		put_file (folder, "b.txt");
		put_file (folder, "c.txt");
		*expected = 3;
		return "preferences.default-folder-viewer: list-view\n"
		       "preferences.always-use-browser: true\n";
	}
	return NULL;
}

static void
run_case (const char *exe, const char *probe, const char *which)
{
	char *root = test_scratch_dir ("nemo-actson-XXXXXX", NULL);
	char *folder = g_build_filename (root, "start", NULL);
	char *dest = g_build_filename (root, "target", NULL);
	char *config = g_build_filename (root, "config", "nemo-anywhere", NULL);
	char *settings = g_build_filename (config, "settings.shcl", NULL);
	char *out = g_build_filename (root, "actson.txt", NULL);
	const char *body;
	char *path, *text = NULL;
	char *spawn_argv[4];
	char **envp, **lines;
	GError *error = NULL;
	GPid pid = 0;
	gboolean done = FALSE;
	int i, results = 0, expected = 0;

	g_mkdir_with_parents (folder, 0700);
	g_mkdir_with_parents (config, 0700);
	body = set_up_case (which, folder, dest, &expected);
	if (body == NULL) {
		g_printerr ("FAIL %s: no such case\n", which);
		failures++;
		goto out;
	}
	check (g_file_set_contents (settings, body, -1, NULL));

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
	/* The group case deletes for real, inside its own scratch folder. */
	envp = g_environ_setenv (envp, "NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);
	envp = g_environ_setenv (envp, "LD_PRELOAD", probe, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ACTSON_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ACTSON_FOLDER", folder, TRUE);
	envp = g_environ_setenv (envp, "NEMO_ACTSON_DEST", dest, TRUE);

	spawn_argv[0] = (char *) exe;
	spawn_argv[1] = (char *) "--geometry=800x600";
	spawn_argv[2] = folder;
	spawn_argv[3] = NULL;
	if (!g_spawn_async (NULL, spawn_argv, envp, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL,
			    &pid, &error)) {
		g_printerr ("%s: spawn: %s\n", which, error->message);
		g_clear_error (&error);
		g_strfreev (envp);
		failures++;
		goto out;
	}
	g_strfreev (envp);

	/* The probe gives each step about 10 seconds at most. */
	for (i = 0; i < 900 && alive (pid) && !done; i++) {
		g_usleep (100 * 1000);
		g_free (text);
		text = NULL;
		done = g_file_get_contents (out, &text, NULL, NULL) && strstr (text, "done\n") != NULL;
	}
	if (!done) {
		g_printerr ("FAIL %s: the probe never finished (%s)\n", which,
			    alive (pid) ? "still running" : "the program exited");
		failures++;
	}

	if (text != NULL) {
		lines = g_strsplit (text, "\n", -1);
		for (i = 0; lines[i] != NULL; i++) {
			if (g_str_has_prefix (lines[i], "FAIL ")) {
				g_printerr ("%s: %s\n", which, lines[i]);
				failures++;
				results++;
			} else if (g_str_has_prefix (lines[i], "ok ")) {
				g_print ("%s: %s\n", which, lines[i]);
				results++;
			}
		}
		g_strfreev (lines);
	}
	if (done && results != expected) {
		g_printerr ("FAIL %s: %d results, expected %d\n", which, results, expected);
		failures++;
	}

out:
	stop (pid);
	g_free (text);
	g_free (out);
	g_free (settings);
	g_free (config);
	g_free (dest);
	g_free (folder);
	g_free (root);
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
	if (argc < 4) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module> <case>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	run_case (argv[1], argv[2], argv[3]);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
