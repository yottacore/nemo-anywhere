/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-action-args.c - each name or URI an action puts in its command.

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

/* Every token, under every Quote, with and without quotes of the action's own
 * around it, has to get to the program as one argument per file, unchanged.
 * Only paths were escaped, so an apostrophe stopped %U and a space split %N.
 * A label shows names as they are. An action run in a terminal from its own
 * folder has a space in its path. POSIX: the programs are shell scripts. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-action.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-scratch.h"
#include "test-check.h"

static const char *const names[] = {
	"plain one.txt",
	"John's report.txt",
	"say \"hi\".txt",
	"back\\slash.txt",
	"100%done.txt",
	"#tag $HOME `x`.txt",
	NULL
};

typedef enum { EACH_PATH, EACH_URI, FIRST_NAME, FIRST_STEM, PARENT_PATH, PARENT_URI, PARENT_NAME } Want;

static const struct {
	const char *token;
	Want want;
} tokens[] = {
	{ "%F", EACH_PATH },
	{ "%U", EACH_URI },
	{ "%f", FIRST_NAME },
	{ "%N", FIRST_NAME },
	{ "%e", FIRST_STEM },
	{ "%P", PARENT_PATH },
	{ "%R", PARENT_URI },
	{ "%p", PARENT_NAME },
};

static char *dir, *out;

/* What an action is run on. */
typedef struct {
	GList *selection;
	NemoFile *parent;
	char **paths;		/* of the selection, in order */
	guint count;
} Target;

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
	int i, tries = (int) (100 * test_slowness ());

	for (i = 0; i < tries && !g_file_test (path, G_FILE_TEST_EXISTS); i++) {
		g_usleep (50 * 1000);
	}
	return g_file_test (path, G_FILE_TEST_EXISTS);
}

static char **
read_args (void)
{
	char *text = NULL;
	gsize len = 0, i, start = 0;
	GPtrArray *args = g_ptr_array_new ();

	if (wait_for (out) && g_file_get_contents (out, &text, &len, NULL)) {
		for (i = 0; i < len; i++) {
			if (text[i] == '\0') {
				g_ptr_array_add (args, g_strdup (text + start));
				start = i + 1;
			}
		}
	}
	g_ptr_array_add (args, NULL);
	g_free (text);
	g_unlink (out);

	return (char **) g_ptr_array_free (args, FALSE);
}

static NemoAction *
load_action (const char *name, const char *exec, const char *extra)
{
	char *file = g_strdup_printf ("%s.nemo_action", name);
	char *path = g_build_filename (dir, file, NULL);
	char *text = g_strdup_printf ("[Nemo Action]\nName=Run %%N\nExec=%s\n"
				      "Selection=any\nExtensions=any;\n%s", exec, extra);
	NemoAction *action;

	check (g_file_set_contents (path, text, -1, NULL));
	action = nemo_action_new (name, path);
	check (action != NULL);
	g_unlink (path);
	g_free (text);
	g_free (path);
	g_free (file);

	return action;
}

static char *
uri_for (const char *path)
{
	GFile *file = g_file_new_for_path (path);
	char *uri = g_file_get_uri (file);

	g_object_unref (file);
	return uri;
}

static char **
expected (Want want, const Target *on)
{
	GPtrArray *args = g_ptr_array_new ();
	guint i;

	switch (want) {
	case EACH_PATH:
		for (i = 0; i < on->count; i++) {
			g_ptr_array_add (args, g_strdup (on->paths[i]));
		}
		break;
	case EACH_URI:
		for (i = 0; i < on->count; i++) {
			g_ptr_array_add (args, uri_for (on->paths[i]));
		}
		break;
	case FIRST_NAME:
		g_ptr_array_add (args, g_path_get_basename (on->paths[0]));
		break;
	case FIRST_STEM: {
		char *base = g_path_get_basename (on->paths[0]);

		*strrchr (base, '.') = '\0';
		g_ptr_array_add (args, base);
		break;
	}
	case PARENT_PATH:
		g_ptr_array_add (args, g_strdup (dir));
		break;
	case PARENT_URI:
		g_ptr_array_add (args, uri_for (dir));
		break;
	case PARENT_NAME:
		g_ptr_array_add (args, g_path_get_basename (dir));
		break;
	default:
		break;
	}
	g_ptr_array_add (args, NULL);

	return (char **) g_ptr_array_free (args, FALSE);
}

static void
check_args (const char *what, char **got, char **want)
{
	guint i;

	for (i = 0; want[i] != NULL || got[i] != NULL; i++) {
		if (got[i] == NULL || want[i] == NULL || strcmp (got[i], want[i]) != 0) {
			g_printerr ("FAIL %s: argument %u is [%s], wanted [%s]\n", what, i,
				    got[i] != NULL ? got[i] : "(none)", want[i] != NULL ? want[i] : "(none)");
			failures++;
			return;
		}
	}
}

static void
run_case (const char *exec, const char *extra, Want want, const Target *on)
{
	NemoAction *action = load_action ("args", exec, extra);
	char *what = g_strdup_printf ("%s %s", exec, extra);
	char **got, **wanted;

	if (action == NULL) {
		g_free (what);
		return;
	}
	nemo_action_activate (action, on->selection, on->parent, NULL);
	got = read_args ();
	wanted = expected (want, on);
	check_args (what, got, wanted);
	g_strfreev (wanted);
	g_strfreev (got);
	g_object_unref (action);
	g_free (what);
}

/* one is the second file alone. */
static void
check_tokens (const Target *all, const Target *one)
{
	static const char *const quotes[] = { "", "Quote=single\n", "Quote=double\n" };
	guint i, q;

	for (i = 0; i < G_N_ELEMENTS (tokens); i++) {
		char *exec = g_strdup_printf ("<dump.sh %s>", tokens[i].token);
		char *dq = g_strdup_printf ("<dump.sh \"%s\">", tokens[i].token);
		char *sq = g_strdup_printf ("<dump.sh '%s'>", tokens[i].token);

		for (q = 0; q < G_N_ELEMENTS (quotes); q++) {
			run_case (exec, quotes[q], tokens[i].want, all);
		}

		/* Quotes of the action's own around one file, the way set-as-background writes "%U". */
		run_case (dq, "", tokens[i].want, one);
		run_case (sq, "", tokens[i].want, one);
		g_free (sq);
		g_free (dq);
		g_free (exec);
	}
}

/* The label shows the name as it is, never escaped. */
static void
check_label (const Target *one)
{
	NemoAction *action = load_action ("label", "<dump.sh %N>", "Quote=double\n");

	if (action != NULL) {
		nemo_action_update_display_state (action, one->selection, one->parent, FALSE, NULL);
		check (g_strcmp0 (gtk_action_get_label (GTK_ACTION (action)), "Run John's report.txt") == 0);
		g_object_unref (action);
	}
}

/* Run in a terminal, from the action's own folder. */
static void
check_in_terminal (const char *fakebin, const Target *all)
{
	char *path_env = g_strconcat (fakebin, ":/usr/bin:/bin", NULL);
	char *term = g_build_filename (fakebin, "alacritty", NULL);

	write_script (term, "[ \"$1\" = -e ] || exit 1\nshift\nexec \"$@\"");
	g_setenv ("PATH", path_env, TRUE);
	run_case ("<dump.sh %F>", "Terminal=true\n", EACH_PATH, all);
	run_case ("<dump.sh %N>", "Terminal=true\nQuote=double\n", FIRST_NAME, all);
	g_free (term);
	g_free (path_env);
}

int
main (int argc, char *argv[])
{
	char *tmp, *fakebin, *uri, *paths[G_N_ELEMENTS (names)];
	Target all = { NULL, NULL, paths, 0 };
	Target one = { NULL, NULL, NULL, 0 };
	guint i;

	tmp = test_scratch_config_home ("nemo-action-args-XXXXXX");
	/* No desktop schema naming a terminal, so the fake one below is used. */
	g_setenv ("XDG_DATA_DIRS", "/nonexistent", TRUE);
	g_setenv ("GSETTINGS_SCHEMA_DIR", "/nonexistent", TRUE);
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	nemo_global_preferences_init ();

	dir = g_build_filename (tmp, "Bob's actions", NULL);
	fakebin = g_build_filename (tmp, "bin", NULL);
	g_mkdir_with_parents (dir, 0700);
	g_mkdir_with_parents (fakebin, 0700);
	out = g_build_filename (tmp, "args", NULL);

	{
		char *dump = g_build_filename (dir, "dump.sh", NULL);
		char *body = g_strdup_printf ("for a; do printf '%%s\\0' \"$a\"; done > '%s.part' && mv '%s.part' '%s'", out, out, out);

		write_script (dump, body);
		g_free (body);
		g_free (dump);
	}

	for (i = 0; names[i] != NULL; i++) {
		paths[i] = g_build_filename (dir, names[i], NULL);
		check (g_file_set_contents (paths[i], "", 0, NULL));
		uri = g_filename_to_uri (paths[i], NULL, NULL);
		all.selection = g_list_append (all.selection, nemo_file_get_by_uri (uri));
		g_free (uri);
	}
	all.count = i;
	paths[i] = NULL;
	uri = g_filename_to_uri (dir, NULL, NULL);
	all.parent = nemo_file_get_by_uri (uri);
	g_free (uri);

	one.selection = g_list_append (NULL, all.selection->next->data);
	one.parent = all.parent;
	one.paths = paths + 1;
	one.count = 1;

	check_tokens (&all, &one);
	check_label (&one);
	check_in_terminal (fakebin, &all);

	g_list_free (one.selection);
	nemo_file_list_free (all.selection);
	nemo_file_unref (all.parent);
	for (i = 0; i < all.count; i++) {
		g_free (paths[i]);
	}
	g_free (out);
	g_free (fakebin);
	g_free (dir);
	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
