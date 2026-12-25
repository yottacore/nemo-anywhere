/* What the archive tests share: finding 7-Zip, running a program in a folder, bytes to pack, and counting what a folder has. */

#ifndef TEST_ARCHIVE_TOOLS_H
#define TEST_ARCHIVE_TOOLS_H

#include <gio/gio.h>

#include <libnemo-private/nemo-dir-enum.h>

/* NULL where there's none. Returns: (transfer full): free with g_free */
static inline char *
test_find_seven_zip (void)
{
	static const char *const names[] = { "7z", "7zz", "7za", NULL };
	char *found = NULL;
	guint i;

	for (i = 0; names[i] != NULL && found == NULL; i++) {
		found = g_find_program_in_path (names[i]);
	}

	return found;
}

/* Prints what the program said when it failed. */
static inline gboolean
test_run_in (const char *dir, char **argv)
{
	char *out = NULL, *err = NULL;
	int status = -1;
	gboolean ok;

	ok = g_spawn_sync (dir, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL,
			   &out, &err, &status, NULL) &&
	     g_spawn_check_wait_status (status, NULL);
	if (!ok) {
		g_printerr ("%s said: %s%s\n", argv[0], out != NULL ? out : "", err != NULL ? err : "");
	}
	g_free (out);
	g_free (err);

	return ok;
}

/* Bytes that don't compress, so volumes come out the size asked for. Returns: (transfer full): free with g_free */
static inline char *
test_noise (gsize len, guint32 seed)
{
	GRand *rand = g_rand_new_with_seed (seed);
	char *bytes = g_malloc (len);
	gsize i;

	for (i = 0; i < len; i++) {
		bytes[i] = (char) g_rand_int_range (rand, 0, 256);
	}
	g_rand_free (rand);

	return bytes;
}

static inline guint
test_count_entries (const char *path)
{
	GFile *dir = g_file_new_for_path (path);
	GFileEnumerator *children;
	GFileInfo *info;
	guint n = 0;

	children = nemo_enumerate_children (dir, G_FILE_ATTRIBUTE_STANDARD_NAME,
					    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	if (children != NULL) {
		while ((info = g_file_enumerator_next_file (children, NULL, NULL)) != NULL) {
			n++;
			g_object_unref (info);
		}
		g_object_unref (children);
	}
	g_object_unref (dir);

	return n;
}

#endif /* TEST_ARCHIVE_TOOLS_H */
