/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tooltip-focus.c - no tooltip while another program has the focus.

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

/* A tooltip is always on top, so one the app showed while another program
 * had the focus sat over that program's window. Now the app shows none while
 * none of its windows has the focus, and one already up goes when the focus
 * leaves. The built program runs with test-nemo-tooltip-focus-probe preloaded,
 * which hovers a toolbar button, a place, an icon, and a list row, first
 * focused and then with this program, run again as --thief, taking the focus.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Runs
 * on an X server of its own, with no window manager, so focus moves only when
 * asked. Linux and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#if defined (__linux__) || defined (__FreeBSD__)

#define RESULTS 12

static gboolean
keep_focus (gpointer data)
{
	GtkWidget *thief_window = data;

	if (!gtk_window_is_active (GTK_WINDOW (thief_window))) {
		gdk_window_focus (gtk_widget_get_window (thief_window), GDK_CURRENT_TIME);
	}
	return G_SOURCE_CONTINUE;
}

static gboolean
give_up (G_GNUC_UNUSED gpointer data)
{
	gtk_main_quit ();
	return G_SOURCE_REMOVE;
}

/* The other program: a small window clear of the app's, keeping the focus
   until it is stopped, or for a minute at most. */
static int
run_thief (int argc, char *argv[])
{
	GtkWidget *thief_window;

	if (!gtk_init_check (&argc, &argv)) {
		return EXIT_FAILURE;
	}
	thief_window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title (GTK_WINDOW (thief_window), "thief");
	gtk_window_set_default_size (GTK_WINDOW (thief_window), 200, 120);
	gtk_window_move (GTK_WINDOW (thief_window), 1040, 740);
	gtk_widget_show (thief_window);
	g_timeout_add (100, keep_focus, thief_window);
	g_timeout_add_seconds (60, give_up, NULL);
	gtk_main ();
	gtk_widget_destroy (thief_window);
	return EXIT_SUCCESS;
}

static void
make_files (const char *folder)
{
	static const char *names[] = { "notes for monday.txt", "b.txt", "a longer name than the others.txt", "zz.txt" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		char *path = g_build_filename (folder, names[i], NULL);

		check (g_file_set_contents (path, names[i], -1, NULL));
		g_free (path);
	}
}

#endif

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return 77;
#else
	g_autofree char *root = NULL;
	g_autofree char *folder = NULL;
	g_autofree char *out = NULL;
	g_autofree char *self = NULL;
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	if (argc >= 2 && strcmp (argv[1], "--thief") == 0) {
		return run_thief (argc, argv);
	}

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	root = test_scratch_dir ("nemo-tooltip-focus-XXXXXX", NULL);
	g_assert_nonnull (root);
	folder = g_build_filename (root, "tips", NULL);
	out = g_build_filename (root, "tips.txt", NULL);
	self = g_canonicalize_filename (argv[0], NULL);

	g_mkdir_with_parents (folder, 0700);
	make_files (folder);
	test_preload_settings (root, "preferences.default-folder-viewer: icon-view\n"
				     "preferences.tooltips-in-icon-view: true\n"
				     "preferences.tooltips-in-list-view: true\n");

	envp = test_scratch_environ (root);
	envp = g_environ_setenv (envp, "NEMO_TIP_OUT", out, TRUE);
	envp = g_environ_setenv (envp, "NEMO_TIP_FOLDER", "tips", TRUE);
	envp = g_environ_setenv (envp, "NEMO_TIP_THIEF", self, TRUE);
	pid = test_preload_start (argv[1], argv[2], "900x600+0+0", folder, envp);
	if (pid != 0) {
		/* The probe stops itself at 80. */
		text = test_preload_wait (pid, out, 100);
		test_preload_results (NULL, text, RESULTS);
		test_stop (pid);
	}

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
