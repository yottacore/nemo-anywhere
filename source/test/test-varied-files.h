/* A folder's worth of files whose names, sizes and dates differ, so no 2 rows measure or sort alike. */

#ifndef TEST_VARIED_FILES_H
#define TEST_VARIED_FILES_H

#include <glib/gstdio.h>

#include "test-check.h"
#include "test-fake-png.h"
#include "test-scratch.h"

/* With varied, it's one of several kinds, a few of them pictures, or else it's text. Returns: (transfer full): free with g_free */
static inline char *
test_varied_name (int number, int i, gboolean varied)
{
	static const char *stems[] = { "alpha", "Bravo", "charlie notes", "delta_7", "Echo", "foxtrot (2)" };
	static const char *exts[] = { ".txt", ".c", ".md", ".log", "", ".csv", ".png" };
	const char *stem = stems[(guint) (i + number) % G_N_ELEMENTS (stems)];
	const char *ext = varied ? exts[(guint) i % G_N_ELEMENTS (exts)] : ".txt";

	return g_strdup_printf ("%s %d%s", stem, i, ext);
}

static inline gint64
test_varied_mtime (int number, int i)
{
	return 1600000000 + (gint64) (i * 86400 * 7 + number * 3600);
}

/* Makes the folder too. number sets one folder's files apart from the next one's. A picture waits for a thumbnail lookup in a folder's first load. */
static inline void
test_varied_files (const char *folder, int number, int count, gboolean varied)
{
	int i;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	for (i = 0; i < count; i++) {
		g_autofree char *name = test_varied_name (number, i, varied);
		g_autofree char *path = g_build_filename (folder, name, NULL);
		g_autofree char *text = g_strnfill ((gsize) (i * 37 + number) % 5000, 'x');

		if (g_str_has_suffix (name, ".png")) {
			check (g_file_set_contents (path, (const char *) fake_png, sizeof fake_png, NULL));
		} else {
			check (g_file_set_contents (path, text, -1, NULL));
		}
		check (test_set_mtime (path, test_varied_mtime (number, i)));
	}
}

#endif /* TEST_VARIED_FILES_H */
