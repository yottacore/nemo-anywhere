/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-command-launch.c - names reach a started program as they are.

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

/* Scripts, Run, Run in Terminal, the tree and a drop on an archive all start
 * a program through the shared command start. A % in a name was read as a
 * desktop file field code, so 100%done.txt reached a script as 100one.txt and
 * Run on run%fme.sh started runme.sh. In a terminal a space in the path got a
 * backslash inside a quoted line. POSIX: the Windows side is ddmbc. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-program-choosing.h>

#include "test-scratch.h"
#include "test-check.h"

static const char *const names[] = {
	"100%done.txt",
	"My%20Report.pdf",
	"%f%u%%.txt",
	"two words.txt",
	"John's report.txt",
	"say \"hi\".txt",
	"back\\slash.txt",
	"#tag $HOME `x`.txt",
	NULL
};

static void
write_script (const char *path, const char *body)
{
	char *text = g_strdup_printf ("#!/bin/sh\n%s\n", body);

	check (g_file_set_contents (path, text, -1, NULL));
	check (g_chmod (path, 0700) == 0);
	g_free (text);
}

static gboolean
wait_for (const char *path)
{
	int i, tries = (int) (200 * test_slowness ());

	for (i = 0; i < tries && !g_file_test (path, G_FILE_TEST_EXISTS); i++) {
		g_usleep (50 * 1000);
	}
	return g_file_test (path, G_FILE_TEST_EXISTS);
}

/* The arguments a dump wrote, NUL separated. */
static char **
read_args (const char *path)
{
	char *text = NULL;
	gsize len = 0, i, start = 0;
	GPtrArray *args = g_ptr_array_new ();

	if (wait_for (path) && g_file_get_contents (path, &text, &len, NULL)) {
		for (i = 0; i < len; i++) {
			if (text[i] == '\0') {
				g_ptr_array_add (args, g_strdup (text + start));
				start = i + 1;
			}
		}
	}
	g_ptr_array_add (args, NULL);
	g_free (text);
	g_unlink (path);

	return (char **) g_ptr_array_free (args, FALSE);
}

static void
check_args (const char *what, char **got, const char *const *want)
{
	guint i;

	for (i = 0; want[i] != NULL || (got != NULL && got[i] != NULL); i++) {
		if (got == NULL || got[i] == NULL || want[i] == NULL || strcmp (got[i], want[i]) != 0) {
			g_printerr ("FAIL %s: argument %u is [%s], wanted [%s]\n", what, i,
				    got != NULL && got[i] != NULL ? got[i] : "(none)",
				    want[i] != NULL ? want[i] : "(none)");
			failures++;
			return;
		}
	}
}

int
main (int argc, char *argv[])
{
	char *tmp, *scripts, *fakebin, *dump, *quoted, *out, *path, *mark, *wrong, *term_args;
	GdkScreen *screen;
	char **got;

	tmp = test_scratch_config_home ("nemo-command-launch-XXXXXX");
	/* No desktop schema naming a terminal, so the fake one below is used. */
	g_setenv ("XDG_DATA_DIRS", "/nonexistent", TRUE);
	g_setenv ("GSETTINGS_SCHEMA_DIR", "/nonexistent", TRUE);
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	screen = gdk_screen_get_default ();

	scripts = g_build_filename (tmp, "My Scripts", NULL);
	fakebin = g_build_filename (tmp, "bin", NULL);
	g_mkdir_with_parents (scripts, 0700);
	g_mkdir_with_parents (fakebin, 0700);
	out = g_build_filename (tmp, "args", NULL);

	/* Each argument as given, to a file the test reads. */
	dump = g_build_filename (scripts, "dump.sh", NULL);
	{
		char *body = g_strdup_printf ("for a; do printf '%%s\\0' \"$a\"; done > '%s.part' && mv '%s.part' '%s'", out, out, out);

		write_script (dump, body);
		g_free (body);
	}
	quoted = g_shell_quote (dump);

	/* Scripts menu: the selection as parameters. */
	nemo_launch_application_from_command_array (screen, quoted, FALSE, names);
	got = read_args (out);
	check_args ("script", got, names);
	g_strfreev (got);

	/* A command line from the settings, as the bulk renamer and the archive
	   drop build one, with each name quoted in it. */
	{
		GString *cmd = g_string_new (quoted);
		int i;

		for (i = 0; names[i] != NULL; i++) {
			char *q = g_shell_quote (names[i]);

			g_string_append_printf (cmd, " %s", q);
			g_free (q);
		}
		nemo_launch_application_from_command (screen, cmd->str, FALSE, NULL);
		got = read_args (out);
		check_args ("command line", got, names);
		g_strfreev (got);
		g_string_free (cmd, TRUE);
	}

	/* Run on run%fme.sh, with runme.sh beside it. */
	mark = g_build_filename (tmp, "ran-pct", NULL);
	wrong = g_build_filename (tmp, "ran-wrong", NULL);
	{
		char *body = g_strdup_printf (": > '%s'", mark);
		char *other = g_strdup_printf (": > '%s'", wrong);
		char *runme = g_build_filename (scripts, "runme.sh", NULL);
		char *q;

		path = g_build_filename (scripts, "run%fme.sh", NULL);
		write_script (path, body);
		write_script (runme, other);
		q = g_shell_quote (path);
		nemo_launch_application_from_command (screen, q, FALSE, NULL);
		check (wait_for (mark));
		check (!g_file_test (wrong, G_FILE_TEST_EXISTS));
		g_unlink (mark);
		g_free (q);
		g_free (runme);
		g_free (other);
		g_free (body);
	}

	/* Run in Terminal. The first terminal looked for, ahead of any the box
	   has, writes what it got and runs the rest the way a real one does. */
	{
		char *path_env = g_strconcat (fakebin, ":/usr/bin:/bin", NULL);
		char *term = g_build_filename (fakebin, "alacritty", NULL);
		char *body;

		term_args = g_build_filename (tmp, "term-args", NULL);
		body = g_strdup_printf ("for a; do printf '%%s\\0' \"$a\"; done > '%s.part' && mv '%s.part' '%s'\n"
					"[ \"$1\" = -e ] || exit 1\nshift\nexec \"$@\"", term_args, term_args, term_args);
		write_script (term, body);
		g_setenv ("PATH", path_env, TRUE);
		g_free (body);
		g_free (term);
		g_free (path_env);
	}
	{
		char *run = g_build_filename (scripts, "run.sh", NULL);
		char *body = g_strdup_printf (": > '%s'", mark);
		char *q = g_shell_quote (run);
		const char *want[] = { "-e", run, NULL };

		write_script (run, body);
		nemo_launch_application_from_command (screen, q, TRUE, NULL);
		got = read_args (term_args);
		check_args ("terminal", got, want);
		check (wait_for (mark));
		g_strfreev (got);
		g_free (q);
		g_free (body);
		g_free (run);
	}

	/* A script in a terminal, with parameters. */
	nemo_launch_application_from_command_array (screen, quoted, TRUE, names);
	got = read_args (out);
	check_args ("terminal script", got, names);
	g_strfreev (got);
	g_unlink (term_args);

	g_free (term_args);
	g_free (path);
	g_free (wrong);
	g_free (mark);
	g_free (quoted);
	g_free (dump);
	g_free (out);
	g_free (fakebin);
	g_free (scripts);
	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
