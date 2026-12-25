/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-command-launch-win32.c - how a program run from a command line,
   such as a script from the Scripts menu, is started on Windows.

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

/* Scripts went through GLib's app launch, which starts a program through
 * GLib's spawn helper, so a console script got a console window. Run the way
 * the Scripts menu runs one: the script's path quoted, the selected names as
 * parameters, from the folder in view. A console program or batch file runs
 * from the app with no window, and in a console of its own when a terminal is
 * asked for. A batch file at a path with spaces never started, and cmd would
 * have run what follows a & in a file name. */

#include <config.h>

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <windows.h>

#include <libnemo-private/nemo-program-choosing.h>
#include <libnemo-private/nemo-user-text.h>

#include "test-gui.h"
#include "test-scratch.h"
#include "test-check.h"
#include "test-wine.h"

static char *dir;
static char *self_name;

/* Returns: (transfer full) */
static char *
report_of (const char *tool)
{
	g_autofree char *name = g_strconcat (tool, ".report", NULL);
	g_autofree char *path = g_build_filename (dir, name, NULL);
	char *text = NULL;

	return g_file_get_contents (path, &text, NULL, NULL) ? text : g_strdup ("");
}

static gboolean
reported (const char *tool, const char *line)
{
	g_autofree char *text = report_of (tool);
	g_autofree char *wanted = g_strdup_printf ("%s\n", line);

	return strstr (text, wanted) != NULL;
}

/* The last line it writes is its last argument. */
static gboolean
wait_for_report (const char *tool, const char *last)
{
	gint64 end = test_deadline (10);

	while (g_get_monotonic_time () < end) {
		if (reported (tool, last)) {
			return TRUE;
		}
		g_usleep (50 * 1000);
	}
	g_printerr ("no report from %s\n", tool);
	return FALSE;
}

static gboolean
started_by (const char *tool, const char *parent)
{
	g_autofree char *report = report_of (tool);
	g_autofree char *text = g_ascii_strdown (report, -1);
	g_autofree char *line = g_ascii_strdown (parent, -1);
	g_autofree char *wanted = g_strdup_printf ("\nparent=%s\n", line);

	return strstr (text, wanted) != NULL;
}

static gboolean
started_by_broker (const char *tool)
{
	g_autofree char *report = report_of (tool);
	g_autofree char *text = g_ascii_strdown (report, -1);

	return strstr (text, "\nparent=explorer.exe\n") != NULL ||
	       strstr (text, "\nparent=wmiprvse.exe\n") != NULL;
}

static void
place (const char *from_path, const char *name)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);
	g_autoptr (GFile) from = g_file_new_for_path (from_path);
	g_autoptr (GFile) to = g_file_new_for_path (path);

	check (g_file_copy (from, to, G_FILE_COPY_NONE, NULL, NULL, NULL, NULL));
}

static const char *const names[] = { "two words", "C:\\plain\\path", "R&D %PATH% 100%", "it's", NULL };

typedef struct {
	const char *what;
	/* In the folder of scripts. */
	const char *program;
	gboolean    terminal;
	/* Hands over the first name alone. */
	gboolean    one_name;
	const char *report;
	/* NULL for a start through the desktop's broker. */
	const char *parent;
	/* NULL when it isn't checked. */
	const char *window;
} Launch;

/* The Scripts menu runs a script from the folder in view, which is folder, with the selected names as they are there. */
static void
check_launch (const Launch *row, const char *folder)
{
	g_autofree char *path = g_build_filename (dir, row->program, NULL);
	g_autofree char *quoted = nemo_user_text_quote (path);
	g_autofree char *folder_line = g_strdup_printf ("cwd=%s", folder);
	g_autofree char *last = NULL;
	int count = row->one_name ? 1 : (int) g_strv_length ((char **) names);
	int i;

	g_print ("%s\n", row->what);
	if (row->one_name) {
		nemo_launch_application_from_command (gdk_screen_get_default (), quoted, row->terminal, names[0], NULL);
	} else {
		nemo_launch_application_from_command_array (gdk_screen_get_default (), quoted, row->terminal, names);
	}

	last = g_strconcat ("arg=", names[count - 1], NULL);
	check (wait_for_report (row->report, last));
	for (i = 0; i < count; i++) {
		g_autofree char *line = g_strconcat ("arg=", names[i], NULL);

		check (reported (row->report, line));
	}
	check (reported (row->report, folder_line));
	check (row->window == NULL || reported (row->report, row->window));
	check (row->parent != NULL ? started_by (row->report, row->parent) : started_by_broker (row->report));
}

/* A start that fails says why, so a way of starting things that was missed is seen. It used to go only to a log nobody reads. */
static void
check_missing_program (void)
{
	g_autofree char *missing = g_build_filename (dir, "not here.exe", NULL);
	g_autofree char *quoted = nemo_user_text_quote (missing);
	g_autofree char *named = g_strdup_printf ("start \"%s\" ", missing);
	g_autofree char *said = NULL;

	g_print ("a program that is not there\n");
	g_free (test_take_messages ());
	nemo_launch_application_from_command_array (gdk_screen_get_default (), quoted, FALSE, names);
	said = test_take_messages ();
	check (strstr (said, "not here.exe") != NULL);
	/* The line already has its quotes. It was shown inside a second pair, as ""C:\...\not here.exe" ...". */
	check (strstr (said, named) != NULL);
}

int
main (int argc, char *argv[])
{
	g_autofree char *scratch = NULL, *work = NULL;
	g_autofree char *batch = NULL, *batch2 = NULL;
	g_autofree char *was = g_get_current_dir ();
	guint i;

	if (argc < 2) {
		g_printerr ("usage: %s <console stand-in.exe>\n", argv[0]);
		return 1;
	}

	scratch = test_scratch_config_home ("nemo-command-launch-XXXXXX");
	if (scratch == NULL) {
		g_printerr ("FAIL: no scratch folder\n");
		return 1;
	}
	self_name = g_path_get_basename (argv[0]);
	if (!g_str_has_suffix (self_name, ".exe")) {
		char *with = g_strconcat (self_name, ".exe", NULL);

		g_free (self_name);
		self_name = with;
	}

	dir = g_build_filename (scratch, "my scripts", NULL);
	work = g_build_filename (scratch, "the folder", NULL);
	check (g_mkdir (dir, 0755) == 0);
	check (g_mkdir (work, 0755) == 0);
	/* A broker start has the desktop's environment, and then the stand-in
	   writes beside itself, which is the same place. */
	g_setenv ("NEMO_FAKE_TOOL_DIR", dir, TRUE);

	place (argv[1], "quiet.exe");
	place (argv[1], "console.exe");
	place (argv[1], "viacmd.exe");
	batch = g_build_filename (dir, "run it.cmd", NULL);
	check (g_file_set_contents (batch, "@\"%~dp0viacmd.exe\" %*\r\n", -1, NULL));
	place (argv[1], "viacmd2.exe");
	batch2 = g_build_filename (dir, "run it too.cmd", NULL);
	check (g_file_set_contents (batch2, "@\"%~dp0viacmd2.exe\" %*\r\n", -1, NULL));

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	/* The app has no console of its own, which is when a program got one. */
	FreeConsole ();
	check (g_chdir (work) == 0);

	{
		const Launch launches[] = {
			{ "console program", "quiet.exe", FALSE, FALSE, "quiet", self_name, "window=0" },
			/* Wine gives a batch file's child a console window of its own. */
			{ "batch file", "run it.cmd", FALSE, FALSE, "viacmd", "cmd.exe", test_under_wine () ? NULL : "window=0" },
			{ "in a terminal", "console.exe", TRUE, TRUE, "console", NULL, "window=1" },
			{ "batch file in a terminal", "run it too.cmd", TRUE, FALSE, "viacmd2", "cmd.exe", "window=1" },
		};

		for (i = 0; i < G_N_ELEMENTS (launches); i++) {
			check_launch (&launches[i], work);
		}
	}
	check_missing_program ();

	/* Windows can't remove a process's current directory, so not back into
	   the scratch one. */
	g_chdir (was);
	g_free (self_name);
	g_free (dir);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return 1;
	}

	g_print ("OK\n");
	return 0;
}
