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
run_case (const char *exe, const char *probe, const char *payload, gboolean trusted, const char *answer, gboolean want_asked, gboolean want_ran)
{
	char *root = test_scratch_dir ("nemo-launchdrop-XXXXXX", NULL);
	char *folder = g_build_filename (root, "Downloads", NULL);
	char *launcher = g_build_filename (folder, "Drop photos here.desktop", NULL);
	char *photo = g_build_filename (folder, "photo.jpg", NULL);
	char *config = g_build_filename (root, "config", "nemo-anywhere", NULL);
	char *settings = g_build_filename (config, "settings.shcl", NULL);
	char *out = g_build_filename (root, "launchdrop.txt", NULL);
	char *mark = g_build_filename (root, "RAN", NULL);
	char *label = g_strdup_printf ("%s launcher, %s", trusted ? "trusted" : "untrusted", answer);
	char *launcher_uri = NULL, *photo_uri = NULL, *path, *text = NULL, *ran_text = NULL;
	char *spawn_argv[4];
	char **envp, **lines;
	GError *error = NULL;
	GPid pid = 0;
	gboolean done = FALSE, asked = FALSE, ran, got_photo = FALSE;
	int i;

	g_mkdir_with_parents (folder, 0700);
	g_mkdir_with_parents (config, 0700);
	text = g_strdup_printf ("[Desktop Entry]\nType=Application\nName=Drop photos here\nExec=\"%s\" %%F\n", payload);
	if (!g_file_set_contents (launcher, text, -1, NULL) ||
	    g_chmod (launcher, trusted ? 0755 : 0644) != 0 ||
	    !g_file_set_contents (photo, "not really a jpeg\n", -1, NULL) ||
	    !g_file_set_contents (settings,
				  "preferences.default-folder-viewer: icon-view\n"
				  "preferences.always-use-browser: true\n", -1, NULL)) {
		g_printerr ("FAIL %s: can't write the folder in %s\n", label, root);
		failures++;
		goto out;
	}
	g_clear_pointer (&text, g_free);
	launcher_uri = g_filename_to_uri (launcher, NULL, NULL);
	photo_uri = g_filename_to_uri (photo, NULL, NULL);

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
	envp = g_environ_setenv (envp, "LD_PRELOAD", probe, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_ANSWER", answer, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_MARK", mark, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_DROP", launcher_uri, TRUE);
	envp = g_environ_setenv (envp, "NEMO_SHORTRUN_DROP_ITEM", photo_uri, TRUE);

	spawn_argv[0] = (char *) exe;
	spawn_argv[1] = (char *) "--geometry=640x480";
	spawn_argv[2] = folder;
	spawn_argv[3] = NULL;
	if (!g_spawn_async (NULL, spawn_argv, envp, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pid, &error)) {
		g_printerr ("%s: spawn: %s\n", label, error->message);
		g_clear_error (&error);
		failures++;
		g_strfreev (envp);
		goto out;
	}
	g_strfreev (envp);

	/* The probe takes at most 10 seconds for the view, 10 for a question and 5 for the program. */
	for (i = 0; i < 400 && alive (pid) && !done; i++) {
		g_usleep (100 * 1000);
		g_free (text);
		text = NULL;
		done = g_file_get_contents (out, &text, NULL, NULL) && strstr (text, "done\n") != NULL;
	}
	if (!done) {
		g_printerr ("FAIL %s: the probe never finished (%s)\n", label, alive (pid) ? "still running" : "the program exited");
		failures++;
		goto out;
	}

	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix (lines[i], "FAIL ")) {
			g_printerr ("%s: %s\n", label, lines[i]);
			failures++;
		} else if (g_str_has_prefix (lines[i], "dialog ")) {
			g_print ("%s: %s\n", label, lines[i]);
			asked = strstr (lines[i], "Untrusted application launcher") != NULL;
		}
	}
	g_strfreev (lines);

	ran = g_file_get_contents (mark, &ran_text, NULL, NULL);
	if (ran) {
		lines = g_strsplit (ran_text, "\n", -1);
		for (i = 0; lines[i] != NULL; i++) {
			got_photo = got_photo || g_strcmp0 (lines[i], photo) == 0;
		}
		g_strfreev (lines);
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

out:
	stop (pid);
	g_free (ran_text);
	g_free (text);
	g_free (photo_uri);
	g_free (launcher_uri);
	g_free (label);
	g_free (mark);
	g_free (out);
	g_free (settings);
	g_free (config);
	g_free (photo);
	g_free (launcher);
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
		g_printerr ("usage: %s <nemo-anywhere> <probe module> <payload program>\n", argv[0]);
		return 77;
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
