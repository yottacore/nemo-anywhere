/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-held-view.c - a closed tab's view, still held, and the settings.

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

/* A view whose tab has closed can stay in memory while an unmount, eject or
 * rename still has a ref on it. Its widgets are gone by then, so no handler on a
 * settings group may still have the view or a widget inside it as its data.
 * One that did called into a freed tree view the next time row shading was
 * changed.
 *
 * The built program (argv[1]) opens 2 folders in tabs with
 * test-nemo-held-view-hooks (argv[2]) preloaded, which keeps each view the
 * program destroys and reports any handler left. A tab is closed with Ctrl+W.
 * In the list view, row shading, its color, and folder expansion are then
 * changed in settings.shcl, and each change has to get to the open tab with
 * the program still running. Rows drawn shaded show that row shading is on.
 * The path separator is changed last, and the window has to write its path
 * again, which takes the path bar's buttons down. The icon view gets the
 * handler checks only.
 *
 * A handler connected once for the whole process, with no data or a static,
 * has to outlive the tab. Freeing the icon view's container used to remove
 * the ones for its captions and label lengths from every other icon view.
 *
 * Runs on an X server of its own, since it types into the window. Linux and
 * FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <glib.h>
#include <glib/gstdio.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

/* The settings code has the one copy of the library. */
#include "shcl.h"

#include "test-preload.h"
#include "test-scratch.h"
#include "test-x11-window.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

/* The program under test, with its 2 tabs. */
typedef struct {
	const char *viewer;
	GPid        pid;
	char       *settings;
	GString    *lines;	/* what settings.shcl was last given */
	char       *report;	/* what the hooks write */
} Tabs;

static Display *display;

/* The title starts with the folder's name; what follows is the program's. */
static gboolean
title_shows (Window window, const char *folder)
{
	Atom type;
	int format;
	unsigned long count, after;
	unsigned char *data = NULL;
	size_t len = strlen (folder);
	gboolean shows = FALSE;

	if (XGetWindowProperty (display, window, XInternAtom (display, "_NET_WM_NAME", False),
				0, 1024, False, XInternAtom (display, "UTF8_STRING", False),
				&type, &format, &count, &after, &data) == Success && data != NULL) {
		shows = count >= len && strncmp ((const char *) data, folder, len) == 0 &&
			(count == len || data[len] == ' ');
	}
	if (data != NULL) {
		XFree (data);
	}

	return shows;
}

static void
press (KeySym modifier, KeySym key)
{
	KeyCode mod_code = modifier != NoSymbol ? XKeysymToKeycode (display, modifier) : 0;
	KeyCode key_code = XKeysymToKeycode (display, key);

	if (mod_code != 0) {
		XTestFakeKeyEvent (display, mod_code, True, CurrentTime);
	}
	XTestFakeKeyEvent (display, key_code, True, CurrentTime);
	XTestFakeKeyEvent (display, key_code, False, CurrentTime);
	if (mod_code != 0) {
		XTestFakeKeyEvent (display, mod_code, False, CurrentTime);
	}
	XFlush (display);
	g_usleep (300 * 1000);
}

static void
make_folder (const char *root, const char *name)
{
	char *path = g_build_filename (root, name, "sub", NULL);
	char *file = g_build_filename (root, name, "notes.txt", NULL);

	g_mkdir_with_parents (path, 0700);
	check (g_file_set_contents (file, name, -1, NULL));
	g_free (file);
	g_free (path);
}

static char *
read_report (const char *path)
{
	char *text = NULL;

	return g_file_get_contents (path, &text, NULL, NULL) ? text : g_strdup ("");
}

static int
lines_starting (const char *text, const char *start)
{
	char **lines = g_strsplit (text, "\n", -1);
	int i, n = 0;

	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix (lines[i], start)) {
			n++;
		}
	}
	g_strfreev (lines);

	return n;
}

static gint64
count_of (const char *path, const char *name)
{
	char *report = read_report (path);
	char *text = g_strconcat ("\n", report, NULL);
	char *prefix = g_strconcat ("\n", name, " ", NULL);
	char *at = strstr (text, prefix);
	gint64 value = at != NULL ? g_ascii_strtoll (at + strlen (prefix), NULL, 10) : -1;

	g_free (prefix);
	g_free (text);
	g_free (report);

	return value;
}

static int
destroyed_views (const char *path)
{
	char *text = read_report (path);
	int n = lines_starting (text, "destroyed ");

	g_free (text);

	return n;
}

/* Every line of the report that starts so, printed. Returns how many. */
static int
report_left (const char *path, const char *viewer, const char *start, const char *what)
{
	g_autofree char *text = read_report (path);
	g_auto (GStrv) lines = g_strsplit (text, "\n", -1);
	int i, left = 0;

	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix (lines[i], start)) {
			g_printerr ("%s view: %s: %s\n", viewer, what, lines[i] + strlen (start));
			left++;
		}
	}

	return left;
}

/* Waits for the count to stop moving, so a move after a change is the change. calm is FALSE when it never did, and then a move proves nothing. */
static gint64
settled (const char *path, const char *name, gboolean *calm)
{
	gint64 end = test_deadline (10);
	gint64 last = -2, now;
	int still = 0;

	while (still < 10 && g_get_monotonic_time () < end) {
		g_usleep (100 * 1000);
		now = count_of (path, name);
		still = now == last ? still + 1 : 0;
		last = now;
	}

	*calm = still >= 10;
	return last;
}

static gboolean
moved (const char *path, const char *name, gint64 before, GPid pid)
{
	gint64 end = test_deadline (10);

	while (g_get_monotonic_time () < end && test_alive (pid)) {
		if (count_of (path, name) > before) {
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	return FALSE;
}

static gboolean
file_has (const char *path, const char *line)
{
	char *text = NULL;
	gboolean has = g_file_get_contents (path, &text, NULL, NULL) && strstr (text, line) != NULL;

	g_free (text);

	return has;
}

/* A key already there is changed on its own line. A second line for it
   reads as a list, and the key then reads as its default. */
static void
set_line (GString *lines, const char *key, const char *line)
{
	char *text = g_strconcat ("\n", lines->str, NULL);
	char *start = g_strconcat ("\n", key, ":", NULL);
	char *at = strstr (text, start);

	if (at != NULL) {
		gssize pos = at - text;

		g_string_erase (lines, pos, strcspn (lines->str + pos, "\n") + 1);
		g_string_insert (lines, pos, line);
	} else {
		g_string_append (lines, line);
	}

	g_free (start);
	g_free (text);
}

/* Through the parser the program reads the file with, so a step whose text
   doesn't mean what it says fails here. */
static gboolean
reads_back (const char *text, const char *key, const char *value)
{
	shcl_doc *doc = shcl_parse (text, strlen (text));
	shcl_read_str read;
	gboolean same;

	if (doc == NULL) {
		return FALSE;
	}
	read = shcl_read_string (doc, key, strlen (key));
	same = shcl_diag_count (doc) == 0 && read.status == SHCL_GOOD &&
			read.value.n == strlen (value) &&
			memcmp (read.value.p, value, read.value.n) == 0;

	shcl_free (doc);

	return same;
}

/* The whole file each time, as a person editing it would leave it. The program's own debounced save can come between the write and the reload and put the old value back, which is a lost edit and not what this test is about, so that case writes again. A line still on disk that never got to the tab is a failure. */
static void
change_setting (Tabs *tabs, const char *key, const char *value, const char *count)
{
	g_autofree char *line = g_strdup_printf ("%s: %s\n", key, value);
	gboolean reached = FALSE;
	int tries;

	set_line (tabs->lines, key, line);
	if (!reads_back (tabs->lines->str, key, value)) {
		g_printerr ("%s view: settings.shcl does not read back %s as %s\n", tabs->viewer, key, value);
		failures++;
		return;
	}
	for (tries = 0; tries < 3 && !reached; tries++) {
		gboolean calm;
		gint64 before = settled (tabs->report, count, &calm);

		if (!calm) {
			g_printerr ("%s view: %s never stopped moving, so a change can't be told from it\n", tabs->viewer, count);
			failures++;
			break;
		}
		check (g_file_set_contents (tabs->settings, tabs->lines->str, -1, NULL));
		reached = moved (tabs->report, count, before, tabs->pid);
		if (!reached) {
			if (!test_alive (tabs->pid) || file_has (tabs->settings, line)) {
				break;
			}
			g_print ("%s view: settings.shcl was saved over by the program, writing it again\n", tabs->viewer);
		}
	}
	if (!reached) {
		g_printerr ("%s view: \"%s: %s\" never reached the open tab\n", tabs->viewer, key, value);
		failures++;
	}
}

static GPid
launch (const char *exe, const char *module, const char *root, const char *out,
	const char *err_path)
{
	char *alpha = g_build_filename (root, "alpha", NULL);
	char *beta = g_build_filename (root, "beta", NULL);
	char *argv[] = { (char *) exe, "--geometry=800x600", "--tabs", alpha, beta, NULL };
	char **envp = test_scratch_environ (root);
	GError *error = NULL;
	GPid pid = 0;
	int err_fd;

	envp = g_environ_setenv (envp, "LD_PRELOAD", module, TRUE);
	envp = g_environ_setenv (envp, "NEMO_HELD_VIEW_OUT", out, TRUE);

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
	g_free (beta);
	g_free (alpha);

	return pid;
}

/* The window, once it shows one of the folders. None, and a failure, when it never does. */
static Window
wait_for_window (const Tabs *tabs)
{
	gint64 end = test_deadline (30);
	Window window = None;

	while (g_get_monotonic_time () < end && test_alive (tabs->pid) && window == None) {
		window = test_x11_window_of (display, tabs->pid);
		if (window == None) {
			g_usleep (100 * 1000);
		}
	}
	end = test_deadline (10);
	while (window != None && g_get_monotonic_time () < end && test_alive (tabs->pid)) {
		if (title_shows (window, "alpha") || title_shows (window, "beta")) {
			return window;
		}
		g_usleep (100 * 1000);
	}

	g_printerr ("%s view: the window never showed either folder\n", tabs->viewer);
	failures++;
	return None;
}

/* With Ctrl+W. FALSE, and a failure, unless that destroyed one view and left the window. */
static gboolean
close_one_tab (const Tabs *tabs, Window window)
{
	int tries;

	XSetInputFocus (display, window, RevertToParent, CurrentTime);
	XSync (display, False);
	g_usleep (500 * 1000);

	for (tries = 0; tries < 2 && destroyed_views (tabs->report) == 0 && test_alive (tabs->pid); tries++) {
		gint64 end;

		press (XK_Control_L, XK_w);
		end = test_deadline (10);
		while (g_get_monotonic_time () < end && destroyed_views (tabs->report) == 0 && test_alive (tabs->pid)) {
			g_usleep (100 * 1000);
		}
	}
	if (destroyed_views (tabs->report) != 1) {
		g_printerr ("%s view: closing a tab destroyed %d views, not one\n", tabs->viewer, destroyed_views (tabs->report));
		failures++;
		return FALSE;
	}
	if (!test_alive (tabs->pid) || test_x11_window_of (display, tabs->pid) == None) {
		g_printerr ("%s view: the window went with the tab\n", tabs->viewer);
		failures++;
		return FALSE;
	}

	return TRUE;
}

static void
check_changes (Tabs *tabs)
{
	change_setting (tabs, "list-view.row-shading", "true", "shaded_rows");
	change_setting (tabs, "list-view.row-shading-color", "red", "draws");
	change_setting (tabs, "list-view.enable-folder-expansion", "false", "expander_sets");
	/* It's the window rather than the view, but this is where a running window is. */
	change_setting (tabs, "windows.path-separator", "slash", "pathbar_removes");
	g_usleep (500 * 1000);
	if (!test_alive (tabs->pid)) {
		g_printerr ("%s view: the program died after the settings changed\n", tabs->viewer);
		failures++;
	}
}

static void
check_held_view (const char *exe, const char *module, const char *viewer)
{
	g_autofree char *root = test_scratch_dir ("nemo-held-view-XXXXXX", NULL);
	g_autofree char *err_path = g_build_filename (root, "stderr.txt", NULL);
	gboolean list = strcmp (viewer, "list") == 0;
	int failed_before = failures;
	Window window;
	Tabs tabs;

	tabs.viewer = viewer;
	tabs.settings = g_build_filename (root, "config", "nemo-anywhere", "settings.shcl", NULL);
	tabs.lines = g_string_new (list ? "list-view.row-shading: false\n" : "preferences.default-folder-viewer: icon-view\n");
	tabs.report = g_build_filename (root, "report.txt", NULL);

	make_folder (root, "alpha");
	make_folder (root, "beta");
	test_preload_settings (root, tabs.lines->str);

	tabs.pid = launch (exe, module, root, tabs.report, err_path);
	check (tabs.pid > 0);

	window = wait_for_window (&tabs);
	if (window == None) {
		goto out;
	}
	/* Both tabs are made before the window is shown, so this is only the loading settling down. */
	g_usleep (1000 * 1000);
	check (destroyed_views (tabs.report) == 0);

	if (!close_one_tab (&tabs, window)) {
		goto out;
	}

	/* Read now, before any change can crash a build that still has them. */
	failures += report_left (tabs.report, viewer, "hit ", "handler left after its tab closed");
	if (list) {
		check_changes (&tabs);
	}

	/* A container can be freed a little after its view is destroyed. */
	g_usleep (1000 * 1000);
	failures += report_left (tabs.report, viewer, "lost ", "a handler for the whole process went with the tab");

out:
	if (failures > failed_before && !test_alive (tabs.pid)) {
		g_autofree char *err = NULL;

		if (g_file_get_contents (err_path, &err, NULL, NULL)) {
			g_printerr ("%s", err);
		}
	}
	test_stop (tabs.pid);
	g_string_free (tabs.lines, TRUE);
	g_free (tabs.settings);
	g_free (tabs.report);
}

#endif

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: keeps the view through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	int event, error, major, minor;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <hooks module>\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL || (display = XOpenDisplay (NULL)) == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	if (!XTestQueryExtension (display, &event, &error, &major, &minor)) {
		g_print ("SKIP: no XTest on this display\n");
		return 77;
	}

	XSetErrorHandler (test_x11_ignore_error);

	check_held_view (argv[1], argv[2], "list");
	check_held_view (argv[1], argv[2], "icon");

	XCloseDisplay (display);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
