/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-startup-clean.c - what a plain start leaves behind.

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

/* Starting with no session bus has to bring a window up with nothing logged at critical level, and without making a Desktop folder in a home that has none. It used to log a dozen pairs of "invalid (NULL) pointer instance" criticals: signals connected to settings groups that weren't open yet, since the store never opened without a bus. With a bus, a start writes the D-Bus activation file into the user's own service folder, naming the program this copy runs from, and leaves one that already does alone. Needs the built program (argv[1]) and a display; without a display it skips. The activation half needs a session bus, and starts one if the environment has none. POSIX: the window is found through X by its pid. */

#include <config.h>

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <glib/gstdio.h>

#include "test-bus.h"
#include "test-check.h"
#include "test-preload.h"
#include "test-scratch.h"
#include "test-x11-window.h"

#define SERVICE_NAME "org.NemoAnywhere.service"

static Display *display;

/* No bus, or this process's. */
static char **
child_environ (const char *root, gboolean with_bus)
{
	char **envp = test_scratch_environ (root);

	if (with_bus) {
		const char *address = g_getenv ("DBUS_SESSION_BUS_ADDRESS");

		return address != NULL ? g_environ_setenv (envp, "DBUS_SESSION_BUS_ADDRESS", address, TRUE) : g_environ_unsetenv (envp, "DBUS_SESSION_BUS_ADDRESS");
	}

	return g_environ_setenv (envp, "G_DEBUG", "fatal-criticals", TRUE);
}

/* Started on a folder of its own, stderr into a file. */
static GPid
launch (const char *exe, const char *root, gboolean with_bus, const char *err_path)
{
	char *folder = g_build_filename (root, "folder", NULL);
	char *argv[] = { (char *) exe, folder, NULL };
	char **envp = child_environ (root, with_bus);
	GError *error = NULL;
	GPid pid = 0;
	int err_fd;

	g_mkdir_with_parents (folder, 0700);
	err_fd = open (err_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);

	if (err_fd < 0 ||
	    !g_spawn_async_with_fds (NULL, argv, envp, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL,
				     &pid, -1, -1, err_fd, &error)) {
		g_printerr ("spawn: %s\n", error != NULL ? error->message : g_strerror (errno));
		g_clear_error (&error);
		pid = 0;
	}

	if (err_fd >= 0) {
		close (err_fd);
	}
	g_strfreev (envp);
	g_free (folder);

	return pid;
}

static gboolean
wait_window (GPid pid, guint seconds)
{
	gint64 end = test_deadline (seconds);

	while (test_alive (pid) && g_get_monotonic_time () < end) {
		if (test_x11_window_of (display, pid) != None) {
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	return FALSE;
}

static void
check_no_bus (const char *exe)
{
	char *root = test_scratch_dir ("nemo-startup-nobus-XXXXXX", NULL);
	char *err_path = g_build_filename (root, "stderr.txt", NULL);
	char *services = g_build_filename (root, "data", "dbus-1", NULL);
	char *desktop = g_build_filename (root, "Desktop", NULL);
	char *err = NULL;
	GPid pid;

	pid = launch (exe, root, FALSE, err_path);
	check (pid > 0);

	check (wait_window (pid, 30));

	/* Criticals are fatal here, so one that comes late ends the process. */
	g_usleep (3 * G_USEC_PER_SEC);
	check (test_alive (pid));
	test_stop (pid);

	if (g_file_get_contents (err_path, &err, NULL, NULL)) {
		check (strstr (err, "CRITICAL") == NULL);
		check (strstr (err, "invalid (NULL) pointer instance") == NULL);
		if (strstr (err, "CRITICAL") != NULL) {
			g_printerr ("%s", err);
		}
	}

	/* Nothing would read an activation file with no bus to read it. */
	check (!g_file_test (services, G_FILE_TEST_EXISTS));

	/* A home with no Desktop gets none from opening a window: the path bar and the sidebar both look it up. */
	check (!g_file_test (desktop, G_FILE_TEST_EXISTS));

	g_free (err);
	g_free (desktop);
	g_free (services);
	g_free (err_path);
	g_free (root);
}

static char *
wanted_service (const char *exe)
{
	char *real = realpath (exe, NULL);
	char *text = g_strdup_printf ("[D-BUS Service]\nName=org.NemoAnywhere\n"
				      "Exec=%s --no-default-window\n", real != NULL ? real : exe);

	free (real);
	return text;
}

static gboolean
wait_contents (const char *path, const char *want, guint seconds)
{
	gint64 end = test_deadline (seconds);
	char *got = NULL;

	while (g_get_monotonic_time () < end) {
		g_clear_pointer (&got, g_free);
		if (g_file_get_contents (path, &got, NULL, NULL) && g_strcmp0 (got, want) == 0) {
			g_free (got);
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	g_printerr ("%s holds:\n%s\n", path, got != NULL ? got : "(nothing)");
	g_free (got);

	return FALSE;
}

static void
check_activation_file (const char *exe)
{
	char *root = test_scratch_dir ("nemo-startup-bus-XXXXXX", NULL);
	char *err_path = g_build_filename (root, "stderr.txt", NULL);
	char *dir = g_build_filename (root, "data", "dbus-1", "services", NULL);
	char *path = g_build_filename (dir, SERVICE_NAME, NULL);
	char *want = wanted_service (exe);
	GStatBuf before, after;
	GPid pid;

	/* One left by a copy somewhere else, which has to be replaced. */
	g_mkdir_with_parents (dir, 0700);
	check (g_file_set_contents (path, "[D-BUS Service]\nName=org.NemoAnywhere\n"
				    "Exec=/nowhere/nemo-anywhere --no-default-window\n", -1, NULL));

	pid = launch (exe, root, TRUE, err_path);
	check (pid > 0);
	check (wait_contents (path, want, 30));
	test_stop (pid);

	/* One that already names this copy stays as it is. */
	check (test_set_mtime (path, 978307200));	/* 2001-01-01 */
	check (g_stat (path, &before) == 0);

	pid = launch (exe, root, TRUE, err_path);
	check (pid > 0);
	check (wait_window (pid, 30));
	test_stop (pid);

	check (g_stat (path, &after) == 0);
	check (after.st_mtime == before.st_mtime);
	check (wait_contents (path, want, 1));

	g_free (want);
	g_free (path);
	g_free (dir);
	g_free (err_path);
	g_free (root);
}

int
main (int argc, char *argv[])
{
	gboolean with_bus;

	if (argc < 2) {
		g_printerr ("usage: %s <nemo-anywhere>\n", argv[0]);
		return 1;
	}

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	/* It may start the test again, so it comes first. */
	with_bus = test_session_bus (argc, argv);

	XSetErrorHandler (test_x11_ignore_error);
	display = XOpenDisplay (NULL);
	if (display == NULL) {
		g_printerr ("FAIL: can't open the display\n");
		return EXIT_FAILURE;
	}

	if (with_bus) {
		check_activation_file (argv[1]);
	} else {
		g_print ("no session bus: the activation file not checked\n");
	}

	check_no_bus (argv[1]);
	XCloseDisplay (display);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
