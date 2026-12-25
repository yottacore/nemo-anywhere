/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-menus-freed.c - a menu built each time it opens goes when it
   closes.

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

/* The tab menu, the Back button's history menu and the list header's column
 * menu are made new on every open. They were never freed, so each open left
 * a menu behind for the life of the window or the program, and the tab menu
 * kept a ref on its tab. Up made an empty menu it never showed. A menu is a
 * window of its own, so the probe opens and closes each one a few times and
 * counts the windows left over.
 *
 * Needs the built program (argv[1]), test-nemo-tab-move-probe (argv[2]) and a
 * display. Linux and FreeBSD only, for the preload. */

#include <config.h>

#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#define TIMES 5

#if defined (__linux__) || defined (__FreeBSD__)

/* What the probe wrote to path, once that has text in it, or once there's a file at all with NULL. After that many seconds, or more on a slow box, or when the program ends first, it's what there is by then. Returns: (transfer full) (nullable): free with g_free */
static char *
wait_text (GPid pid, const char *path, const char *text, double seconds)
{
	gint64 end = test_deadline (seconds);
	char *got = NULL;

	while (test_alive (pid) && g_get_monotonic_time () < end) {
		g_free (got);
		got = NULL;
		if (g_file_get_contents (path, &got, NULL, NULL) && (text == NULL || strstr (got, text) != NULL)) {
			break;
		}
		g_usleep (100 * 1000);
	}

	return got;
}

static int
value_of (const char *report, const char *key)
{
	char *line = g_strdup_printf ("%s=", key);
	const char *at = strstr (report, line);
	int value = at != NULL ? atoi (at + strlen (line)) : -1000;

	g_free (line);
	return value;
}

/* want_shown is how many of the opens should show a menu. */
static void
check_menu (const char *report, const char *name, const char *what, int want_shown)
{
	char *taken_key = g_strdup_printf ("%s-taken", name);
	char *shown_key = g_strdup_printf ("%s-shown", name);
	char *left_key = g_strdup_printf ("%s-left", name);
	int taken = value_of (report, taken_key);
	int shown = value_of (report, shown_key);
	int left = value_of (report, left_key);

	g_print ("%s: taken %d and shown %d of %d, %d left over\n", what, taken, shown,
	         TIMES, left);
	if (taken != TIMES) {
		g_printerr ("FAIL the %s was not reached each time\n", what);
		failures++;
	} else if (shown != want_shown) {
		g_printerr ("FAIL the %s showed %d times, not %d\n", what, shown, want_shown);
		failures++;
	} else if (left > 0) {
		g_printerr ("FAIL the %s left %d windows behind\n", what, left);
		failures++;
	}
	g_free (taken_key);
	g_free (shown_key);
	g_free (left_key);
}

static void
check_menus (const char *exe, const char *probe)
{
	const char *shows_folder = "title=folder - Nemo Anywhere\nview=list\n";
	g_autofree char *root = test_scratch_dir ("nemo-menus-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "folder", NULL);
	g_autofree char *probe_dir = g_build_filename (root, "probe", NULL);
	g_autofree char *state_path = NULL;
	g_autofree char *do_path = NULL;
	g_autofree char *menus_path = NULL;
	g_autofree char *state = NULL;
	g_autofree char *command = g_strdup_printf ("menus %d", TIMES);
	g_autofree char *report = NULL;
	char **envp;
	GPid pid;

	check (g_mkdir (folder, 0755) == 0);
	check (g_mkdir (probe_dir, 0700) == 0);
	envp = g_environ_setenv (test_scratch_environ (root), "NEMO_TABMOVE_OUT", probe_dir, TRUE);
	pid = test_preload_start (exe, probe, "800x500", folder, envp);
	if (pid == 0) {
		return;
	}
	state_path = g_strdup_printf ("%s/%d", probe_dir, (int) pid);
	do_path = g_strdup_printf ("%s/%d.do", probe_dir, (int) pid);
	menus_path = g_strdup_printf ("%s/%d.menus", probe_dir, (int) pid);

	/* The window is up once the probe sees it showing the folder. */
	state = wait_text (pid, state_path, shows_folder, 20);
	if (state == NULL || strstr (state, shows_folder) == NULL) {
		g_printerr ("FAIL the window never showed the folder in the list view:\n%s", state != NULL ? state : "nothing\n");
		failures++;
		test_stop (pid);
		return;
	}

	check (g_file_set_contents (do_path, command, -1, NULL));
	check (kill (pid, SIGUSR2) == 0);
	report = wait_text (pid, menus_path, NULL, 60);
	if (report != NULL) {
		check_menu (report, "tab", "tab menu", TIMES);
		check_menu (report, "back", "Back history menu", TIMES);
		check_menu (report, "up", "right-click on Up", 0);
		check_menu (report, "columns", "column menu", TIMES);
		check (test_alive (pid));
	} else {
		g_printerr ("FAIL the probe never reported on the menus\n");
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
	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	check_menus (argv[1], argv[2]);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
