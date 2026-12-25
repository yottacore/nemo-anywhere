/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-cache-quit.c - what a quit leaves in the file cache.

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

/* Draw counts are kept in memory for up to 30 s before they are written, so a
 * quit has to write them, and fold the journal back into the file. The built
 * program opens a folder of pictures and quits soon after, the way a user ends
 * it. First a folder of big pictures, closed while thumbnails are still being
 * made. Then a small one, closed once its thumbnails are made, then again,
 * when they are drawn from the store, and a third time through --quit from
 * another copy. After each the journal is empty, and after the last 2 the
 * counts went up. A --version run, which never uses the store, leaves none
 * behind.
 *
 * Counts are read with nemo_cache_db_thumbnail_stats, which only reads. Needs
 * the built program (argv[1]) and a display; without a display it skips. The
 * --quit run needs a session bus, and starts one if the environment has none.
 * POSIX: the window is found and closed through X. */

#include <config.h>

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <X11/Xlib.h>

#include <libnemo-private/nemo-cache-db.h>

#include "test-preload.h"
#include "test-bus.h"
#include "test-scratch.h"
#include "test-x11-window.h"
#include "test-check.h"

#define PICTURES 12

/* Enough big pictures that some are still being made when the window closes. */
#define BUSY_PICTURES 64

/* Well under the 30 s the counts wait in memory, and long enough for the
 * thumbnails to come back from the store and be drawn. */
#define DRAW_WAIT_SECS 4

/* Scaled for a slow box, but kept well inside the 30 s. */
static void
wait_for_draws (void)
{
	g_usleep ((gulong) (MIN (DRAW_WAIT_SECS * test_slowness (), 20.0) * G_USEC_PER_SEC));
}

/* A quit isn't timed here, and a loaded box folding the journal back in has
   gone past 20 s (2026101513290717). */
#define EXIT_SECS 60

/* What a copy that won't quit is doing, so a failure says where it hangs
   (2026102411433800): each thread's name, state and CPU time, then every
   stack when gdb is there. */
static void
report_stuck (GPid pid)
{
#ifdef __linux__
	char *tasks = g_strdup_printf ("/proc/%d/task", (int) pid);
	GDir *dir = g_dir_open (tasks, 0, NULL);
	const char *tid;
	char *gdb, *timeout;

	g_printerr ("pid %d still running; its threads, as name, state and CPU ticks:\n", (int) pid);
	while (dir != NULL && (tid = g_dir_read_name (dir)) != NULL) {
		char *path = g_build_filename (tasks, tid, "stat", NULL);
		char *line = NULL;
		char *close_paren;

		/* comm is in parentheses and may contain spaces; state, then utime and
		   stime as fields 12 and 13 after it. */
		if (g_file_get_contents (path, &line, NULL, NULL) &&
		    (close_paren = strrchr (line, ')')) != NULL) {
			char **fields = g_strsplit (close_paren + 2, " ", 14);
			char *open_paren = strchr (line, '(');

			*close_paren = '\0';
			if (g_strv_length (fields) >= 13) {
				g_printerr ("  %s %s %s %s+%s\n", tid, open_paren != NULL ? open_paren + 1 : "?",
					    fields[0], fields[11], fields[12]);
			}
			g_strfreev (fields);
		}
		g_free (line);
		g_free (path);
	}
	if (dir != NULL) {
		g_dir_close (dir);
	}
	g_free (tasks);

	gdb = g_find_program_in_path ("gdb");
	timeout = g_find_program_in_path ("timeout");
	if (gdb != NULL && timeout != NULL) {
		char *pid_text = g_strdup_printf ("%d", (int) pid);
		char *gdb_argv[] = { timeout, (char *) "120", gdb, (char *) "-p", pid_text, (char *) "-batch",
				     (char *) "-nx", (char *) "-ex", (char *) "thread apply all bt 16", NULL };
		char *out = NULL;

		if (g_spawn_sync (NULL, gdb_argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, NULL,
				  NULL) && out != NULL) {
			g_printerr ("%s", out);
		}
		g_free (out);
		g_free (pid_text);
	}
	g_free (timeout);
	g_free (gdb);
#else
	g_printerr ("pid %d still running\n", (int) pid);
#endif
}

/* TRUE when it went away inside the time with a clean exit. One that didn't
   is reported and killed, so it can't keep the store locked through the next run. */
static gboolean
wait_exit (GPid pid, int seconds)
{
	gint64 start = g_get_monotonic_time ();
	int i, status = 0;
	int tenths = (int) (seconds * 10 * test_slowness ());

	/* It never started. waitpid and kill take 0 for this whole process group. */
	if (pid <= 0) {
		return FALSE;
	}

	for (i = 0; i < tenths; i++) {
		pid_t got = waitpid (pid, &status, WNOHANG);

		if (got == pid) {
			g_print ("pid %d gone in %.1f s\n", (int) pid,
				 (double) (g_get_monotonic_time () - start) / G_USEC_PER_SEC);
			return WIFEXITED (status) && WEXITSTATUS (status) == 0;
		}
		if (got < 0) {
			return FALSE;
		}
		g_usleep (100 * 1000);
	}

	report_stuck (pid);
	kill (pid, SIGKILL);
	waitpid (pid, &status, 0);

	return FALSE;
}

typedef struct {
	const char  *exe;
	Display     *display;
	NemoCacheDb *db;
	char        *db_path;
} Run;

static Run run;

static GPid
launch (const char *arg)
{
	char *argv[] = { (char *) run.exe, (char *) arg, NULL };
	GError *error = NULL;
	GPid pid = 0;

	if (!g_spawn_async (NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pid, &error)) {
		g_printerr ("spawn: %s\n", error->message);
		g_error_free (error);
	}

	return pid;
}

static gboolean
wait_window (GPid pid, int seconds)
{
	gint64 end = test_deadline (seconds);

	while (test_alive (pid) && g_get_monotonic_time () < end) {
		if (test_x11_window_of (run.display, pid) != None) {
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	return FALSE;
}

/* Sizes and shades differ, so no 2 are the same file. Dated well back, since
 * a file changed in the last moments isn't thumbnailed yet. */
static char **
make_pictures (const char *folder, int count, int scale)
{
	char **uris = g_new0 (char *, count + 1);
	int i;

	g_mkdir_with_parents (folder, 0700);

	for (i = 0; i < count; i++) {
		int width = (120 + 37 * (i % 12)) * scale + i;
		int height = (300 - 17 * (i % 12)) * scale;
		GdkPixbuf *pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, width, height);
		char *name = g_strdup_printf ("picture-%02d.png", i);
		char *path = g_build_filename (folder, name, NULL);

		gdk_pixbuf_fill (pixbuf, 0x10203000u + (guint32) i * 0x13110700u);
		check (gdk_pixbuf_save (pixbuf, path, "png", NULL, NULL));
		check (test_set_mtime (path, 978307200));	/* 2001-01-01 */
		uris[i] = g_filename_to_uri (path, NULL, NULL);

		g_object_unref (pixbuf);
		g_free (path);
		g_free (name);
	}

	return uris;
}

static gboolean
all_stored (char **uris)
{
	int i;

	for (i = 0; uris[i] != NULL; i++) {
		if (!nemo_cache_db_thumbnail_stats (run.db, uris[i], NULL, NULL)) {
			return FALSE;
		}
	}

	return TRUE;
}

static gboolean
wait_stored (char **uris, int seconds)
{
	gint64 end = test_deadline (seconds);

	while (g_get_monotonic_time () < end) {
		if (all_stored (uris)) {
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	return FALSE;
}

static gboolean
wait_any_stored (char **uris, int seconds)
{
	gint64 end = test_deadline (seconds);
	int j;

	while (g_get_monotonic_time () < end) {
		for (j = 0; uris[j] != NULL; j++) {
			if (nemo_cache_db_thumbnail_stats (run.db, uris[j], NULL, NULL)) {
				return TRUE;
			}
		}
		g_usleep (10 * 1000);
	}

	return FALSE;
}

/* Draws counted in the file for each picture. */
static void
read_counts (char **uris, gint64 *counts)
{
	int i;

	for (i = 0; uris[i] != NULL; i++) {
		counts[i] = -1;
		check (nemo_cache_db_thumbnail_stats (run.db, uris[i], &counts[i], NULL));
	}
}

static gboolean
all_went_up (const gint64 *before, const gint64 *after)
{
	int i;

	for (i = 0; i < PICTURES; i++) {
		if (after[i] <= before[i]) {
			g_printerr ("picture %d drawn %" G_GINT64_FORMAT " times, was %" G_GINT64_FORMAT "\n",
				    i, after[i], before[i]);
			return FALSE;
		}
	}

	return TRUE;
}

static gboolean
journal_empty (void)
{
	char *wal = g_strconcat (run.db_path, "-wal", NULL);
	GStatBuf info;
	gboolean empty;

	empty = g_stat (wal, &info) != 0 || info.st_size == 0;
	if (!empty) {
		g_printerr ("%s holds %" G_GINT64_FORMAT " bytes\n", wal, (gint64) info.st_size);
	}
	g_free (wal);

	return empty;
}

/* A run that never touches the store must not make one on its way out. */
static void
check_version_leaves_no_store (void)
{
	char *version_argv[] = { (char *) run.exe, (char *) "--version", NULL };
	int status = -1;

	check (g_spawn_sync (NULL, version_argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, &status, NULL));
	check (WIFEXITED (status) && WEXITSTATUS (status) == 0);
	check (!g_file_test (run.db_path, G_FILE_TEST_EXISTS));
}

static GPid
open_window (const char *folder)
{
	GPid pid = launch (folder);

	check (pid > 0);
	check (wait_window (pid, 30));

	return pid;
}

static void
closes_clean (GPid pid)
{
	check (wait_exit (pid, EXIT_SECS));
	check (journal_empty ());
}

/* Closed while thumbnails are still being made. The ones in hand are finished and stored on the way out, and the journal is folded in after them. */
static void
check_quit_while_busy (const char *folder, char **uris)
{
	GPid pid = open_window (folder);

	check (wait_any_stored (uris, 60));
	check (!all_stored (uris));
	check (test_x11_close (run.display, pid));
	closes_clean (pid);
}

/* The first run on the small set makes the thumbnails. Closing it with them stored leaves rows in the journal that only the quit folds back in. */
static void
check_quit_with_new (const char *folder, char **uris, gint64 *counts)
{
	GPid pid = open_window (folder);

	check (wait_stored (uris, 60));
	check (test_x11_close (run.display, pid));
	closes_clean (pid);
	read_counts (uris, counts);
}

/* The second draws them from the store and is closed the same way, well inside the time the counts would sit in memory. */
static void
check_quit_after_draws (const char *folder, char **uris, const gint64 *before, gint64 *counts)
{
	GPid pid = open_window (folder);

	wait_for_draws ();
	check (test_x11_close (run.display, pid));
	closes_clean (pid);
	read_counts (uris, counts);
	check (all_went_up (before, counts));
}

/* The third is taken down by another copy's --quit. */
static void
check_quit_from_another (const char *folder, char **uris, const gint64 *before)
{
	gint64 counts[PICTURES] = { 0 };
	GPid pid = open_window (folder);
	GPid quitter;

	wait_for_draws ();
	quitter = launch ("--quit");
	check (quitter > 0);
	check (wait_exit (quitter, EXIT_SECS));
	closes_clean (pid);
	read_counts (uris, counts);
	check (all_went_up (before, counts));
}

int
main (int argc, char *argv[])
{
	char *root, *folder, *busy_folder;
	char **uris, **busy_uris;
	gint64 made[PICTURES] = { 0 }, drawn[PICTURES] = { 0 };
	gboolean with_bus;

	if (argc < 2) {
		g_printerr ("usage: %s <nemo-anywhere>\n", argv[0]);
		return 1;
	}
	run.exe = argv[1];

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	with_bus = test_session_bus (argc, argv);

	/* The program run here inherits this, so its settings and cache are in
	 * the scratch dir too. */
	root = test_scratch_config_home ("nemo-cache-quit-XXXXXX");
	test_scratch_point_tmp_at (root);
	folder = g_build_filename (root, "pictures", NULL);
	uris = make_pictures (folder, PICTURES, 1);
	busy_folder = g_build_filename (root, "busy", NULL);
	busy_uris = make_pictures (busy_folder, BUSY_PICTURES, 6);
	run.db_path = nemo_cache_db_path ();
	check (run.db_path != NULL);
	if (run.db_path == NULL) {
		return EXIT_FAILURE;
	}

	XSetErrorHandler (test_x11_ignore_error);
	run.display = XOpenDisplay (NULL);
	if (run.display == NULL) {
		g_print ("SKIP: display will not open\n");
		return 77;
	}

	check_version_leaves_no_store ();

	/* Made before the program starts, so the program's own setup of a new
	 * file isn't part of what is timed here. */
	run.db = nemo_cache_db_get ();
	check (run.db != NULL);
	if (run.db != NULL) {
		check_quit_while_busy (busy_folder, busy_uris);
		check_quit_with_new (folder, uris, made);
		check_quit_after_draws (folder, uris, made, drawn);
		if (with_bus) {
			check_quit_from_another (folder, uris, drawn);
		} else {
			g_print ("no session bus: --quit not checked\n");
		}
	}

	XCloseDisplay (run.display);
	g_strfreev (uris);
	g_strfreev (busy_uris);
	g_free (busy_folder);
	g_free (run.db_path);
	g_free (folder);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
