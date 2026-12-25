/* A damaged bookmark-metadata file is kept when the bookmarks are saved.
 * "aside" has it moved to .bad. "aside-fails" puts a folder in the way of
 * .bad, so the file has to stay where it is and nothing may be saved over it.
 * "unreadable" has a bookmarks file that's there but can't be read, which
 * no change may save over until a load reads it.
 * "snapshot" holds up a save while bookmarks are deleted and moved. The save
 * writes the list as it was asked for, and its thread never reads the list.
 * "windows" runs a copy of this program as a second window, which adds a bookmark after this one saved one it hasn't seen. Neither is lost.
 * "inflight" adds a bookmark while a load of another window's save is still reading. Both are kept.
 * Each runs in a process of its own, since the block lasts until restart.
 * The warning each logs is expected. Runs against a throwaway config root. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#ifdef G_OS_UNIX
#include <unistd.h>
#endif

#include "test-scratch.h"
#include "test-check.h"
#include "nemo-bookmark-list.h"

/* Root reads a file whatever its mode says, and so does Windows with mode 0, so for those the test fails the bookmarks file's read itself. */
static gboolean fail_bookmarks_read = FALSE;
/* "inflight": the next read of the bookmarks file waits to be let go. */
static gint hold_next_load = 0;
static gint load_parked = 0;
static gint load_released = 0;

static gboolean
test_load_contents (GFile *file, GCancellable *cancellable, char **contents,
		    gsize *length, char **etag_out, GError **error)
{
	{
		char *base = g_file_get_basename (file);

		if (g_strcmp0 (base, "bookmarks") == 0 && g_atomic_int_compare_and_exchange (&hold_next_load, 1, 0)) {
			gint64 give_up_at = g_get_monotonic_time () + 30 * G_USEC_PER_SEC;

			g_atomic_int_set (&load_parked, 1);
			while (!g_atomic_int_get (&load_released) && g_get_monotonic_time () < give_up_at) {
				g_usleep (1000);
			}
		}
		g_free (base);
	}
	if (fail_bookmarks_read) {
		char *base = g_file_get_basename (file);
		gboolean hit = g_strcmp0 (base, "bookmarks") == 0;

		g_free (base);
		if (hit) {
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
					     "Permission denied");
			return FALSE;
		}
	}
	return g_file_load_contents (file, cancellable, contents, length, etag_out, error);
}

/* "snapshot": the save thread may not read the list or a bookmark, and one save is held up while the window deletes and moves bookmarks. */
static GThread *main_thread;
static gint off_thread_reads = 0;
static gint hold_next_save = 0;
static gint save_parked = 0;
static gint save_released = 0;
static GMutex written_lock;
static GPtrArray *save_writes;

static void
note_read (void)
{
	if (g_thread_self () != main_thread) {
		g_atomic_int_inc (&off_thread_reads);
	}
}

static const char *
test_get_name (NemoBookmark *bookmark)
{
	note_read ();
	return nemo_bookmark_get_name (bookmark);
}

static char *
test_get_uri (NemoBookmark *bookmark)
{
	note_read ();
	return nemo_bookmark_get_uri (bookmark);
}

static NemoBookmarkMetadata *
test_get_updated_metadata (NemoBookmark *bookmark)
{
	note_read ();
	return nemo_bookmark_get_updated_metadata (bookmark);
}

static gboolean
test_replace_contents (GFile *file, const char *contents, gsize length, const char *etag,
		       gboolean make_backup, GFileCreateFlags flags, char **new_etag,
		       GCancellable *cancellable, GError **error)
{
	if (g_atomic_int_compare_and_exchange (&hold_next_save, 1, 0)) {
		gint64 give_up_at = g_get_monotonic_time () + 30 * G_USEC_PER_SEC;

		g_atomic_int_set (&save_parked, 1);
		while (!g_atomic_int_get (&save_released) && g_get_monotonic_time () < give_up_at) {
			g_usleep (1000);
		}
	}
	g_mutex_lock (&written_lock);
	if (save_writes != NULL) {
		g_ptr_array_add (save_writes, g_strndup (contents, length));
	}
	g_mutex_unlock (&written_lock);
	return g_file_replace_contents (file, contents, length, etag, make_backup, flags, new_etag,
					cancellable, error);
}

/* Included for its static helpers and the pending op queue. Only the calls in it are renamed, since gio.h and the bookmark header are already in. */
#define g_file_load_contents test_load_contents
#define g_file_replace_contents test_replace_contents
#define nemo_bookmark_get_name test_get_name
#define nemo_bookmark_get_uri test_get_uri
#define nemo_bookmark_get_updated_metadata test_get_updated_metadata
#include "nemo-bookmark-list.c"
#undef g_file_load_contents
#undef g_file_replace_contents
#undef nemo_bookmark_get_name
#undef nemo_bookmark_get_uri
#undef nemo_bookmark_get_updated_metadata

#define OP_TIMEOUT_SECONDS 30

static const char *damaged = "[Scratch\nIconEmblems=emblem-important;\n";

static void
wait_for_ops (NemoBookmarkList *bookmarks)
{
	gint64 give_up_at = g_get_monotonic_time () + OP_TIMEOUT_SECONDS * G_USEC_PER_SEC;

	while (!g_queue_is_empty (bookmarks->pending_ops)) {
		if (g_get_monotonic_time () > give_up_at) {
			g_printerr ("FAIL: a bookmarks load or save didn't finish within %d seconds\n",
				    OP_TIMEOUT_SECONDS);
			failures++;
			return;
		}
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (2000);
		}
	}
}

static char *
read_file (const char *path)
{
	char *text = NULL;

	if (!g_file_get_contents (path, &text, NULL, NULL)) {
		return NULL;
	}
	return text;
}

static void
set_readable (const char *path, gboolean readable)
{
#ifdef G_OS_UNIX
	if (geteuid () != 0) {
		check (g_chmod (path, readable ? 0600 : 0) == 0);
		return;
	}
#else
	(void) path;
#endif
	fail_bookmarks_read = !readable;
}

static void
append_bookmark (NemoBookmarkList *bookmarks, const char *name)
{
	GFile *location = g_file_new_for_path (g_get_tmp_dir ());
	NemoBookmark *bookmark = nemo_bookmark_new (location, name, NULL, NULL);

	/* The list takes a copy. */
	nemo_bookmark_list_append (bookmarks, bookmark);
	g_object_unref (bookmark);
	g_object_unref (location);
	wait_for_ops (bookmarks);
}

static void
check_unreadable (const char *path, const char *line)
{
	char *metadata = bookmark_metadata_path ();
	char *dir = g_path_get_dirname (metadata);
	const char *emblems = "[Scratch]\nIconEmblems=emblem-important;\n";
	NemoBookmarkList *bookmarks;
	char *text;

	check (g_mkdir_with_parents (dir, 0700) == 0);
	check (g_file_set_contents (metadata, emblems, -1, NULL));
	set_readable (path, FALSE);
	g_print ("bookmarks file made unreadable by %s\n",
		 fail_bookmarks_read ? "a failed read" : "its mode");

	bookmarks = nemo_bookmark_list_get_default ();
	wait_for_ops (bookmarks);
	check (nemo_bookmark_list_length (bookmarks) == 0);

	append_bookmark (bookmarks, "Added");
	check (nemo_bookmark_list_length (bookmarks) == 1);

	/* Neither file was saved over. */
	set_readable (path, TRUE);
	text = read_file (path);
	check (g_strcmp0 (text, line) == 0);
	g_free (text);
	text = read_file (metadata);
	check (g_strcmp0 (text, emblems) == 0);
	g_free (text);

	/* Once a load reads it, changes save again. */
	nemo_bookmark_list_load_file (bookmarks);
	wait_for_ops (bookmarks);
	check (nemo_bookmark_list_length (bookmarks) == 1);
	append_bookmark (bookmarks, "Later");
	text = read_file (path);
	check (text != NULL && strstr (text, "Scratch") != NULL && strstr (text, "Later") != NULL);
	g_free (text);

	g_remove (metadata);
	g_free (dir);
	g_free (metadata);
}

/* As the bookmark list writes it. macOS's temp folder ends in a slash, which a GFile drops. */
static char *
tmp_dir_uri (void)
{
	GFile *tmp = g_file_new_for_path (g_get_tmp_dir ());
	char *uri = g_file_get_uri (tmp);

	g_object_unref (tmp);
	return uri;
}

static void
check_snapshot (const char *path, const char *line)
{
	char *tmp_uri = tmp_dir_uri ();
	char *held = g_strdup_printf ("%s%s B\n%s C\n", line, tmp_uri, tmp_uri);
	char *after = g_strdup_printf ("%s C\n%s B\n", tmp_uri, tmp_uri);
	gint64 give_up_at;
	NemoBookmarkList *bookmarks;
	char *text;

	bookmarks = nemo_bookmark_list_get_default ();
	wait_for_ops (bookmarks);
	append_bookmark (bookmarks, "B");
	append_bookmark (bookmarks, "C");
	append_bookmark (bookmarks, "D");
	check (nemo_bookmark_list_length (bookmarks) == 4);
	g_print ("bookmark reads off the main thread during plain saves: %d\n", g_atomic_int_get (&off_thread_reads));
	check (g_atomic_int_get (&off_thread_reads) == 0);

	g_mutex_lock (&written_lock);
	save_writes = g_ptr_array_new_with_free_func (g_free);
	g_mutex_unlock (&written_lock);

	/* As 2 quick Delete presses and a drag in the Bookmarks window, with the first delete's save still going. */
	g_atomic_int_set (&hold_next_save, 1);
	nemo_bookmark_list_delete_item_at (bookmarks, 3);
	give_up_at = g_get_monotonic_time () + OP_TIMEOUT_SECONDS * G_USEC_PER_SEC;
	while (!g_atomic_int_get (&save_parked) && g_get_monotonic_time () < give_up_at) {
		g_usleep (1000);
	}
	check (g_atomic_int_get (&save_parked));
	nemo_bookmark_list_delete_item_at (bookmarks, 0);
	nemo_bookmark_list_move_item (bookmarks, 0, 2);
	g_atomic_int_set (&save_released, 1);
	wait_for_ops (bookmarks);
	check (nemo_bookmark_list_length (bookmarks) == 2);

	g_print ("bookmark reads off the main thread in all: %d\n", g_atomic_int_get (&off_thread_reads));
	check (g_atomic_int_get (&off_thread_reads) == 0);

	/* The held save writes the list as it was when it was asked for, and the last one the list as it is now. */
	g_mutex_lock (&written_lock);
	check (save_writes->len >= 2);
	if (save_writes->len >= 2) {
		check (g_strcmp0 (g_ptr_array_index (save_writes, 0), held) == 0);
		check (g_strcmp0 (g_ptr_array_index (save_writes, save_writes->len - 1), after) == 0);
	}
	g_ptr_array_unref (save_writes);
	save_writes = NULL;
	g_mutex_unlock (&written_lock);
	text = read_file (path);
	check (g_strcmp0 (text, after) == 0);
	g_free (text);

	text = bookmark_metadata_path ();
	g_remove (text);
	g_free (text);
	g_free (after);
	g_free (held);
	g_free (tmp_uri);
}

static void
wait_flag (gint *flag)
{
	gint64 give_up_at = g_get_monotonic_time () + OP_TIMEOUT_SECONDS * G_USEC_PER_SEC;

	while (!g_atomic_int_get (flag) && g_get_monotonic_time () < give_up_at) {
		g_usleep (1000);
	}
	check (g_atomic_int_get (flag));
}

static gboolean
has_name (const char *text, const char *name)
{
	char *with_space = g_strdup_printf (" %s\n", name);
	gboolean found = text != NULL && strstr (text, with_space) != NULL;

	g_free (with_space);
	return found;
}

static gboolean
list_has (NemoBookmarkList *bookmarks, const char *name)
{
	guint i;

	for (i = 0; i < nemo_bookmark_list_length (bookmarks); i++) {
		if (g_strcmp0 (nemo_bookmark_get_name (nemo_bookmark_list_item_at (bookmarks, i)), name) == 0) {
			return TRUE;
		}
	}
	return FALSE;
}

/* The second window: loads, says so, waits to be told, adds @name and saves. */
static int
child_add (const char *name, const char *loaded, const char *go)
{
	NemoBookmarkList *bookmarks = nemo_bookmark_list_get_default ();
	gint64 give_up_at = g_get_monotonic_time () + OP_TIMEOUT_SECONDS * G_USEC_PER_SEC;

	wait_for_ops (bookmarks);
	check (g_file_set_contents (loaded, "", 0, NULL));
	while (!g_file_test (go, G_FILE_TEST_EXISTS) && g_get_monotonic_time () < give_up_at) {
		g_usleep (2000);
	}
	/* Added any sooner, it isn't the late window's bookmark. */
	check (g_file_test (go, G_FILE_TEST_EXISTS));
	append_bookmark (bookmarks, name);

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* Window B loaded before A saved its new bookmark, then adds one of its own. B's save used to write its list over A's, and A's watch, off during its save, took B's file as it was. */
static void
check_windows (const char *self, const char *path)
{
	char *loaded = g_strconcat (path, ".loaded", NULL);
	char *go = g_strconcat (path, ".go", NULL);
	gint64 give_up_at;
	NemoBookmarkList *bookmarks;
	GSubprocess *child;
	GError *error = NULL;
	char *text;

	bookmarks = nemo_bookmark_list_get_default ();
	wait_for_ops (bookmarks);

	g_atomic_int_set (&hold_next_save, 1);
	{
		GFile *location = g_file_new_for_path (g_get_tmp_dir ());
		NemoBookmark *bookmark = nemo_bookmark_new (location, "A", NULL, NULL);

		nemo_bookmark_list_append (bookmarks, bookmark);
		g_object_unref (bookmark);
		g_object_unref (location);
	}
	wait_flag (&save_parked);

	child = g_subprocess_new (G_SUBPROCESS_FLAGS_NONE, &error, self, "child-add", "B", loaded, go, NULL);
	check (child != NULL);
	give_up_at = g_get_monotonic_time () + OP_TIMEOUT_SECONDS * G_USEC_PER_SEC;
	while (!g_file_test (loaded, G_FILE_TEST_EXISTS) && g_get_monotonic_time () < give_up_at) {
		g_usleep (2000);
	}
	check (g_file_test (loaded, G_FILE_TEST_EXISTS));

	g_atomic_int_set (&save_released, 1);
	wait_for_ops (bookmarks);
	check (g_file_set_contents (go, "", 0, NULL));
	if (child != NULL) {
		check (g_subprocess_wait_check (child, NULL, &error));
		g_object_unref (child);
	}
	if (error != NULL) {
		g_printerr ("  child: %s\n", error->message);
		g_clear_error (&error);
	}

	text = read_file (path);
	check (has_name (text, "A") && has_name (text, "B"));
	g_free (text);

	/* A sees B's bookmark, from its watch or at its next save, and keeps it. */
	append_bookmark (bookmarks, "C");
	give_up_at = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;
	while (!list_has (bookmarks, "B") && g_get_monotonic_time () < give_up_at) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
	wait_for_ops (bookmarks);
	check (list_has (bookmarks, "A") && list_has (bookmarks, "B") && list_has (bookmarks, "C"));
	text = read_file (path);
	check (has_name (text, "Scratch") && has_name (text, "A") && has_name (text, "B") && has_name (text, "C"));
	if (!(has_name (text, "A") && has_name (text, "B") && has_name (text, "C"))) {
		g_printerr ("  bookmarks file:\n%s", text != NULL ? text : "(none)\n");
	}
	g_free (text);

	g_remove (loaded);
	g_remove (go);
	g_free (loaded);
	g_free (go);
	text = bookmark_metadata_path ();
	g_remove (text);
	g_free (text);
}

/* Another window's save is read in while this window adds a bookmark. The load used to put the list it read over the one here. */
static void
check_inflight (const char *path, const char *line)
{
	char *tmp_uri = tmp_dir_uri ();
	char *theirs = g_strdup_printf ("%s%s X\n", line, tmp_uri);
	NemoBookmarkList *bookmarks;
	char *text;

	bookmarks = nemo_bookmark_list_get_default ();
	wait_for_ops (bookmarks);

	check (g_file_set_contents (path, theirs, -1, NULL));
	g_atomic_int_set (&hold_next_load, 1);
	nemo_bookmark_list_load_file (bookmarks);
	wait_flag (&load_parked);
	{
		GFile *location = g_file_new_for_path (g_get_tmp_dir ());
		NemoBookmark *bookmark = nemo_bookmark_new (location, "D", NULL, NULL);

		nemo_bookmark_list_append (bookmarks, bookmark);
		g_object_unref (bookmark);
		g_object_unref (location);
	}
	g_atomic_int_set (&load_released, 1);
	wait_for_ops (bookmarks);

	check (list_has (bookmarks, "X") && list_has (bookmarks, "D"));
	text = read_file (path);
	check (has_name (text, "Scratch") && has_name (text, "X") && has_name (text, "D"));
	g_free (text);

	text = bookmark_metadata_path ();
	g_remove (text);
	g_free (text);
	g_free (theirs);
	g_free (tmp_uri);
}

int
main (int argc, char **argv)
{
	g_autofree char *tmpdir = NULL;
	gboolean aside_fails, unreadable, snapshot;
	NemoBookmarkList *bookmarks;
	GFile *file, *parent;
	char *dir, *path, *uri, *line, *metadata, *aside, *blocker, *text;

	/* The second window of "windows", on the first one's config root. */
	if (argc == 5 && strcmp (argv[1], "child-add") == 0) {
		if (!gtk_init_check (&argc, &argv)) {
			return EXIT_FAILURE;
		}
		nemo_global_preferences_init ();
		return child_add (argv[2], argv[3], argv[4]);
	}

	if (argc < 2 || (strcmp (argv[1], "aside") != 0 && strcmp (argv[1], "aside-fails") != 0 &&
			 strcmp (argv[1], "unreadable") != 0 && strcmp (argv[1], "snapshot") != 0 &&
			 strcmp (argv[1], "windows") != 0 && strcmp (argv[1], "inflight") != 0)) {
		g_printerr ("Syntax: %s aside|aside-fails|unreadable|snapshot|windows|inflight\n", argv[0]);
		return EXIT_FAILURE;
	}
	aside_fails = strcmp (argv[1], "aside-fails") == 0;
	unreadable = strcmp (argv[1], "unreadable") == 0;
	snapshot = strcmp (argv[1], "snapshot") == 0;
	main_thread = g_thread_self ();

	tmpdir = test_scratch_config_home ("nemo-bookmark-metadata-XXXXXX");
	g_assert (tmpdir != NULL);

	/* A bookmark looks up its icon on the screen. */
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	nemo_global_preferences_init ();

	/* The metadata file is read only when there's a bookmarks file. */
	file = nemo_bookmark_list_get_file ();
	parent = g_file_get_parent (file);
	dir = g_file_get_path (parent);
	path = g_file_get_path (file);
	uri = g_filename_to_uri (tmpdir, NULL, NULL);
	line = g_strdup_printf ("%s Scratch\n", uri);
	check (g_mkdir_with_parents (dir, 0700) == 0);
	check (g_file_set_contents (path, line, -1, NULL));

	if (unreadable || snapshot || strcmp (argv[1], "windows") == 0 || strcmp (argv[1], "inflight") == 0) {
		if (unreadable) {
			check_unreadable (path, line);
		} else if (snapshot) {
			check_snapshot (path, line);
		} else if (strcmp (argv[1], "windows") == 0) {
			char *self = g_canonicalize_filename (argv[0], NULL);

			check_windows (self, path);
			g_free (self);
		} else {
			check_inflight (path, line);
		}
		g_remove (path);
		g_free (line);
		g_free (uri);
		g_free (path);
		g_free (dir);
		g_object_unref (parent);
		g_object_unref (file);
		if (failures == 0) {
			g_print ("bookmark-metadata %s: all checks passed\n", argv[1]);
		}
		return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
	}

	metadata = bookmark_metadata_path ();
	aside = g_strconcat (metadata, ".bad", NULL);
	blocker = g_build_filename (aside, "in-the-way", NULL);
	g_free (dir);
	dir = g_path_get_dirname (metadata);
	check (g_mkdir_with_parents (dir, 0700) == 0);
	check (g_file_set_contents (metadata, damaged, -1, NULL));
	if (aside_fails) {
		check (g_mkdir_with_parents (aside, 0700) == 0);
		check (g_file_set_contents (blocker, "x", -1, NULL));
	}

	bookmarks = nemo_bookmark_list_get_default ();
	wait_for_ops (bookmarks);
	check (nemo_bookmark_list_length (bookmarks) == 1);

	/* Any change saves the bookmarks, and the metadata file with them. */
	append_bookmark (bookmarks, "Added");
	check (nemo_bookmark_list_length (bookmarks) == 2);

	if (aside_fails) {
		text = read_file (metadata);
		check (g_strcmp0 (text, damaged) == 0);
		g_free (text);
		g_remove (blocker);
		g_rmdir (aside);
	} else {
		text = read_file (aside);
		check (g_strcmp0 (text, damaged) == 0);
		g_free (text);
		g_remove (aside);
	}

	/* The bookmarks themselves still save. */
	text = read_file (path);
	check (text != NULL && strstr (text, "Added") != NULL);
	g_free (text);

	g_remove (metadata);
	g_remove (path);
	g_free (blocker);
	g_free (aside);
	g_free (metadata);
	g_free (line);
	g_free (uri);
	g_free (path);
	g_free (dir);
	g_object_unref (parent);
	g_object_unref (file);

	if (failures == 0) {
		g_print ("bookmark-metadata %s: all checks passed\n", argv[1]);
	}
	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
