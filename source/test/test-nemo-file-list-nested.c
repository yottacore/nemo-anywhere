/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-file-list-nested.c - a list of files without the ones inside
   another one of them.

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

/* Properties leaves a selected file out of its totals when the folder it's in is selected too. Telling which ones must not get slower per file as the selection grows (2026112815520069). None of the files need to exist. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <gtk/gtk.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-scratch.h"
#include "test-check.h"

/* Returns: (transfer full): unref with nemo_file_unref */
static NemoFile *
file_at (const char *base, const char *rel)
{
	g_autofree char *path = g_build_filename (base, rel, NULL);
	g_autoptr (GFile) location = g_file_new_for_path (path);

	return nemo_file_get (location);
}

/* The names in both lists are split at spaces, and an underscore stands for a slash. */
static void
check_kept (const char *base, const char *given, const char *wanted)
{
	g_auto (GStrv) names = g_strsplit (given, " ", -1);
	g_autoptr (GString) kept = g_string_new (NULL);
	GList *files = NULL, *outer, *l;
	int i;

	for (i = 0; names[i] != NULL; i++) {
		g_autofree char *rel = g_strdelimit (g_strdup (names[i]), "_", G_DIR_SEPARATOR);

		files = g_list_append (files, file_at (base, rel));
	}

	outer = nemo_file_list_without_nested (files);
	for (l = outer; l != NULL; l = l->next) {
		i = g_list_index (files, l->data);
		g_string_append_printf (kept, "%s%s", kept->len > 0 ? " " : "", i >= 0 ? names[i] : "?");
	}
	if (strcmp (kept->str, wanted) != 0) {
		g_printerr ("of \"%s\" it kept \"%s\", not \"%s\"\n", given, kept->str, wanted);
	}
	check (strcmp (kept->str, wanted) == 0);

	g_list_free (outer);
	nemo_file_list_free (files);
}

/* Everything is inside the top folder, which has no parent of its own. */
static void
check_top (const char *base)
{
	g_autoptr (GFile) top = g_file_new_for_path (base);
	GList *files = NULL, *outer;
	GFile *up;

	while ((up = g_file_get_parent (top)) != NULL) {
		g_object_unref (top);
		top = up;
	}
	files = g_list_append (files, file_at (base, "a"));
	files = g_list_append (files, nemo_file_get (top));

	outer = nemo_file_list_without_nested (files);
	check (g_list_length (outer) == 1 && outer->data == files->next->data);

	g_list_free (outer);
	nemo_file_list_free (files);
}

/* In microseconds, the best of 3. */
static double
cost_per_file (const char *base, int count)
{
	GList *files = NULL, *outer;
	gint64 start, best = G_MAXINT64;
	int i;

	for (i = 0; i < count; i++) {
		g_autofree char *name = g_strdup_printf ("file_%05d.txt", i);

		files = g_list_prepend (files, file_at (base, name));
	}
	for (i = 0; i < 3; i++) {
		start = g_get_monotonic_time ();
		outer = nemo_file_list_without_nested (files);
		best = MIN (best, g_get_monotonic_time () - start);
		check ((int) g_list_length (outer) == count);
		g_list_free (outer);
	}
	nemo_file_list_free (files);

	return (double) best / count;
}

/* The old way cost 8 times as much per file at the larger size. */
static void
check_cost (const char *base)
{
	double small = cost_per_file (base, 1000);
	double large = cost_per_file (base, 8000);

	g_print ("%.1f us a file at 1000 files, %.1f at 8000\n", small, large);
	check (!TEST_TIME_BARS_HOLD || large < small * 4);
}

int
main (int argc, char **argv)
{
	g_autofree char *tmp = test_scratch_config_home ("nemo-file-list-nested-XXXXXX");

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	check (nemo_file_list_without_nested (NULL) == NULL);
	check_kept (tmp, "b a c", "b a c");
	check_kept (tmp, "a a_x b", "a b");
	/* The folder after what's in it, and more than one level up. */
	check_kept (tmp, "a_x_y_z b_q a", "b_q a");
	check_kept (tmp, "a_x a_x_y a_z a_x_y_w", "a_x a_z");
	/* A name that only starts the same isn't a folder it's in. */
	check_kept (tmp, "ab abc abc_d a", "ab abc a");
	/* Files from the same folder, where only one of them is listed itself. */
	check_kept (tmp, "d_1 d_2 d_2_3 d_4", "d_1 d_2 d_4");
	check_top (tmp);
	check_cost (tmp);

	if (failures == 0) {
		g_print ("nemo-file-list-nested: all checks passed\n");
	}

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
