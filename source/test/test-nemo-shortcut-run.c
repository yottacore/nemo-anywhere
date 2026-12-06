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

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-lnk.h>

#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

typedef enum {
	VIA_LNK,
	VIA_DESKTOP_LINK,
	VIA_DESKTOP_LINK_TO_LAUNCHER,
} Via;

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

/* The folder has the hidden program and one shortcut to it, so select all takes only the shortcut. */
static gboolean
make_folder (const char *folder, const char *payload_src, Via via)
{
	char *payload = g_build_filename (folder, ".payload", NULL);
	char *contents = NULL, *path, *uri, *text;
	gsize len = 0;
	GError *error = NULL;
	gboolean ok;

	g_mkdir_with_parents (folder, 0700);
	ok = g_file_get_contents (payload_src, &contents, &len, NULL) &&
	     g_file_set_contents (payload, contents, (gssize) len, NULL) &&
	     g_chmod (payload, 0755) == 0;
	g_free (contents);
	if (!ok) {
		g_printerr ("FAIL: can't copy the program to %s\n", payload);
		failures++;
		g_free (payload);
		return FALSE;
	}

	uri = g_filename_to_uri (payload, NULL, NULL);
	switch (via) {
	case VIA_LNK:
		path = g_build_filename (folder, "Invoice.pdf.lnk", NULL);
		ok = nemo_lnk_write (path, payload, FALSE, &error);
		if (!ok) {
			g_printerr ("FAIL: can't write %s: %s\n", path, error->message);
			g_clear_error (&error);
			failures++;
		} else {
			g_chmod (path, 0644);
		}
		break;
	case VIA_DESKTOP_LINK:
		path = g_build_filename (folder, "Invoice.desktop", NULL);
		text = g_strdup_printf ("[Desktop Entry]\nType=Link\nName=Invoice.pdf\nIcon=application-pdf\nURL=%s\n", uri);
		ok = write_file (path, text, 0644);
		g_free (text);
		break;
	case VIA_DESKTOP_LINK_TO_LAUNCHER:
	default:
		{
			char *launcher = g_build_filename (folder, ".app.desktop", NULL);
			char *launcher_uri = g_filename_to_uri (launcher, NULL, NULL);

			text = g_strdup_printf ("[Desktop Entry]\nType=Application\nName=App\nExec=%s\n", payload);
			ok = write_file (launcher, text, 0755);
			g_free (text);
			path = g_build_filename (folder, "Invoice.desktop", NULL);
			text = g_strdup_printf ("[Desktop Entry]\nType=Link\nName=Invoice.pdf\nIcon=application-pdf\nURL=%s\n", launcher_uri);
			ok = ok && write_file (path, text, 0644);
			g_free (text);
			g_free (launcher_uri);
			g_free (launcher);
		}
		break;
	}

	g_free (path);
	g_free (uri);
	g_free (payload);
	return ok;
}

static void
run_case (const char *exe, const char *probe, const char *payload_src, Via via, const char *answer, gboolean want_ran)
{
	static const char *const via_names[] = { ".lnk", "Type=Link", "Type=Link to a launcher" };
	char *root = test_scratch_dir ("nemo-shortrun-XXXXXX", NULL);
	char *folder = g_build_filename (root, "start", NULL);
	char *config = g_build_filename (root, "config", "nemo-anywhere", NULL);
	char *settings = g_build_filename (config, "settings.shcl", NULL);
	char *out = g_build_filename (root, "shortrun.txt", NULL);
	char *mark = g_build_filename (root, "RAN", NULL);
	char *label = g_strdup_printf ("%s, %s", via_names[via], answer);
	char *path, *text = NULL;
	char *spawn_argv[4];
	char **envp, **lines;
	GError *error = NULL;
	GPid pid = 0;
	gboolean done = FALSE, asked = FALSE, ran;
	int i;

	if (!make_folder (folder, payload_src, via)) {
		goto out;
	}
	g_mkdir_with_parents (config, 0700);
	check (g_file_set_contents (settings,
				    "preferences.default-folder-viewer: icon-view\n"
				    "preferences.always-use-browser: true\n", -1, NULL));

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
			asked = strstr (lines[i], "Run the program") != NULL;
		}
	}
	g_strfreev (lines);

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

out:
	stop (pid);
	g_free (text);
	g_free (label);
	g_free (mark);
	g_free (out);
	g_free (settings);
	g_free (config);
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
