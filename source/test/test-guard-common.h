/* Shared by the 2 delete-guard tests, the POSIX one and the Windows one.
 * They ask the same questions of the same guard; only the spellings of a path
 * given to it differ. Needs check(), so include test-check.h first. */

#ifndef TEST_GUARD_COMMON_H
#define TEST_GUARD_COMMON_H

#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>

#include <libnemo-private/nemo-delete-guard.h>

static char *
make_file (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	check (g_file_set_contents (path, "x", -1, NULL));
	return path;
}

static char *
make_dir (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	check (g_mkdir (path, 0700) == 0);
	return path;
}

static gboolean
protected_path (const char *path)
{
	GFile *file = g_file_new_for_path (path);
	gboolean protected = nemo_delete_guard_is_protected (file);

	g_object_unref (file);
	return protected;
}

static gboolean
real_folder (const char *path)
{
	GFile *file = g_file_new_for_path (path);
	gboolean real = nemo_delete_guard_is_real_folder (file, NULL, NULL);

	g_object_unref (file);
	return real;
}

static gboolean
exists (const char *path)
{
	GStatBuf st;

	return g_lstat (path, &st) == 0;
}

static void
make_files (const char *dir, const char *prefix, int from, int to)
{
	int i;

	for (i = from; i < to; i++) {
		char *name = g_strdup_printf ("%s%d", prefix, i);

		g_free (make_file (dir, name));
		g_free (name);
	}
}

/* Whether the guard takes a delete of the first count of those files as most of home. */
static gboolean
sweeps (const char *dir, const char *prefix, int count)
{
	GList *list = NULL;
	gboolean swept;
	int i;

	for (i = 0; i < count; i++) {
		char *name = g_strdup_printf ("%s%d", prefix, i);
		char *path = g_build_filename (dir, name, NULL);

		list = g_list_prepend (list, g_file_new_for_path (path));
		g_free (path);
		g_free (name);
	}

	swept = nemo_delete_guard_sweeps_home (list);
	g_list_free_full (list, g_object_unref);

	return swept;
}

/* Whether the guard's own tree removal took it. */
static gboolean
removes (const char *path)
{
	GFile *file = g_file_new_for_path (path);
	gboolean removed = nemo_delete_guard_remove_tree (file, NULL);

	g_object_unref (file);
	return removed;
}

#endif /* TEST_GUARD_COMMON_H */
