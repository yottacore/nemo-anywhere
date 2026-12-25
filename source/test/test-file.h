/* A NemoFile with its attributes read, or a folder with all its files in, for a test with no window to do it. */

#ifndef TEST_FILE_H
#define TEST_FILE_H

#include <gio/gio.h>

#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-private.h>
#include <libnemo-private/nemo-file-attributes.h>

#include "test-check.h"
#include "test-main-loop.h"
#include "test-scratch.h"

/* Waits for the attributes, up to 10 seconds, or more on a slow box, and it's a failure when they don't come. Returns: (transfer full): let go of with test_file_release */
static inline NemoFile *
test_file_loaded (const char *path, NemoFileAttributes attributes)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	NemoFile *file = nemo_file_get_by_uri (uri);
	gint64 end = test_deadline (10);

	nemo_file_monitor_add (file, file, attributes);
	while (!nemo_file_check_if_ready (file, attributes) && g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (1000);
		}
	}
	check (nemo_file_check_if_ready (file, attributes));

	return file;
}

static inline void
test_file_release (NemoFile *file)
{
	nemo_file_monitor_remove (file, file);
	nemo_file_unref (file);
}

static inline void
test_file_ready_cb (G_GNUC_UNUSED NemoFile *file, gpointer data)
{
	*(gboolean *) data = TRUE;
}

/* Asks for the attributes again, for a file that may have had them before, and waits for the answer, up to 20 seconds, or more on a slow box. FALSE, and a failure, when it doesn't come. */
static inline gboolean
test_file_wait_ready (NemoFile *file, NemoFileAttributes attributes)
{
	gint64 end = test_deadline (20);
	gboolean ready = FALSE;

	nemo_file_call_when_ready (file, attributes, test_file_ready_cb, &ready);
	while (!ready && g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (1000);
		}
	}
	if (!ready) {
		g_autofree char *name = nemo_file_get_name (file);

		nemo_file_cancel_call_when_ready (file, test_file_ready_cb, &ready);
		g_printerr ("FAIL: %s wasn't ready in time (attributes 0x%x)\n", name, (guint) attributes);
		failures++;
	}

	return ready;
}

typedef struct {
	gboolean  done;
	gboolean  given_up;
	GError   *error;
} TestFileChange;

/* Cancelling only asks, so this can still be called after the wait gave up. Then it's what frees the struct. */
static inline void
test_file_change_cb (G_GNUC_UNUSED NemoFile *file, G_GNUC_UNUSED GFile *result, GError *error, gpointer data)
{
	TestFileChange *change = data;

	if (change->given_up) {
		g_free (change);
		return;
	}
	change->error = error != NULL ? g_error_copy (error) : NULL;
	change->done = TRUE;
}

static inline gboolean
test_file_change_wait (NemoFile *file, TestFileChange *change, const char *what)
{
	gboolean ok;

	if (!test_main_wait (&change->done, 20, what)) {
		change->given_up = TRUE;
		nemo_file_cancel (file, test_file_change_cb, change);
		return FALSE;
	}
	ok = change->error == NULL;
	if (!ok) {
		g_printerr ("  %s failed: %s\n", what, change->error->message);
		g_error_free (change->error);
	}
	g_free (change);

	return ok;
}

/* Renames it and waits, up to 20 seconds, or more on a slow box. Whether it worked. */
static inline gboolean
test_file_rename (NemoFile *file, const char *name)
{
	TestFileChange *change = g_new0 (TestFileChange, 1);
	g_autofree char *what = g_strdup_printf ("rename to %s", name);

	nemo_file_rename (file, name, test_file_change_cb, change);
	return test_file_change_wait (file, change, what);
}

/* The same for attributes. */
static inline gboolean
test_file_set_attributes (NemoFile *file, GFileInfo *info)
{
	TestFileChange *change = g_new0 (TestFileChange, 1);

	nemo_file_set_attributes (file, info, test_file_change_cb, change);
	return test_file_change_wait (file, change, "setting the attributes");
}

/* What the file list asks for: about the link itself, never its target. Returns: (transfer full) (nullable) */
static inline GFileInfo *
test_link_info (const char *path)
{
	g_autoptr (GFile) file = g_file_new_for_path (path);
	GFileInfo *info = g_file_query_info (file, "standard::*,unix::*,time::*,id::filesystem", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);

	return info;
}

/* A NemoFile with that info, as the file list would have applied it. Returns: (transfer full): unref with nemo_file_unref */
static inline NemoFile *
test_link_file (const char *path)
{
	g_autoptr (GFile) location = g_file_new_for_path (path);
	g_autoptr (GFileInfo) info = test_link_info (path);
	NemoFile *file = nemo_file_get (location);

	if (file != NULL && info != NULL) {
		nemo_file_update_info (file, info);
	}

	return file;
}

/* The info a listing hands over, with no trip to the disk or to where a link points. target can be NULL. Returns: (transfer full): unref with nemo_file_unref */
static inline NemoFile *
test_file_listed (const char *dir, const char *name, GFileType type, const char *target, gboolean mountpoint)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);
	g_autoptr (GFile) location = g_file_new_for_path (path);
	g_autoptr (GFileInfo) info = g_file_info_new ();
	g_autoptr (GIcon) icon = g_themed_icon_new (type == G_FILE_TYPE_DIRECTORY ? "folder" : "text-x-generic");
	NemoFile *file = nemo_file_get (location);

	g_file_info_set_name (info, name);
	g_file_info_set_display_name (info, name);
	g_file_info_set_icon (info, icon);
	g_file_info_set_file_type (info, type);
	g_file_info_set_content_type (info, type == G_FILE_TYPE_DIRECTORY ? "inode/directory" : "text/plain");
	if (target != NULL) {
		g_file_info_set_is_symlink (info, TRUE);
		g_file_info_set_symlink_target (info, target);
	}
	g_file_info_set_attribute_boolean (info, G_FILE_ATTRIBUTE_UNIX_IS_MOUNTPOINT, mountpoint);
	nemo_file_update_info (file, info);

	return file;
}

/* The one with that name in a list of files, or NULL. */
static inline NemoFile *
test_file_named (GList *files, const char *name)
{
	GList *l;

	for (l = files; l != NULL; l = l->next) {
		if (g_strcmp0 (nemo_file_peek_name (l->data), name) == 0) {
			return l->data;
		}
	}

	return NULL;
}

/* The same as test_file_loaded for a folder, until all its files are in. It keeps its file list only while something watches it, which in the program is the view. Returns: (transfer full): let go of with test_directory_release */
static inline NemoDirectory *
test_directory_loaded (const char *path, NemoFileAttributes attributes)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	NemoDirectory *directory = nemo_directory_get_by_uri (uri);
	gint64 end = test_deadline (10);

	g_assert_nonnull (directory);
	nemo_directory_file_monitor_add (directory, directory, TRUE, attributes, NULL, NULL);
	while (!nemo_directory_are_all_files_seen (directory) && g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (1000);
		}
	}
	check (nemo_directory_are_all_files_seen (directory));

	return directory;
}

static inline void
test_directory_release (NemoDirectory *directory)
{
	nemo_directory_file_monitor_remove (directory, directory);
	nemo_directory_unref (directory);
}

#endif /* TEST_FILE_H */
