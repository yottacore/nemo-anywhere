/* Exercises the app-owned metadata store: set/unset, GFileInfo overlay,
 * move re-keying with directory descendants, and the on-disk
 * round trip. Runs against a throwaway config root. First, before anything
 * has loaded the store, a damaged file is found in its place.
 * "windows", "burst" and "deleted" run copies of this program as other windows' processes, which share the file. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-metadata.h>
#include <libnemo-private/nemo-metadata-store.h>

#include "test-scratch.h"
#include "test-check.h"

static char *
info_string (const char *uri, const char *key)
{
	GFileInfo *info;
	char *attr, *result;

	info = g_file_info_new ();
	nemo_metadata_store_apply_to_info (uri, info);

	attr = g_strconcat ("metadata::", key, NULL);
	result = g_strdup (g_file_info_get_attribute_string (info, attr));

	g_free (attr);
	g_object_unref (info);

	return result;
}

/* A file that doesn't parse has every folder's view, zoom, sort, and layout
 * all the same. It used to leave an empty store that the next change wrote
 * straight over it. It is set aside whole instead, and the next save starts a
 * new file beside it. The warning it logs is expected. */
static void
test_damaged_file_set_aside (void)
{
	const char *damaged = "{ \"file:///tmp/kept\": { \"nemo-icon-view-zoom\": ";
	char *dir, *store_file, *aside, *contents = NULL, *value;

	/* Under Library/Application Support on macOS, not the scratch home itself. */
	dir = nemo_get_user_directory ();
	store_file = g_build_filename (dir, "metadata.json", NULL);
	aside = g_strconcat (store_file, ".bad", NULL);
	check (g_mkdir_with_parents (dir, 0700) == 0);
	check (g_file_set_contents (store_file, damaged, -1, NULL));

	/* The first use loads it. */
	nemo_metadata_store_set_string ("file:///tmp/new", "new-key", "n");
	nemo_metadata_store_flush ();

	check (g_file_get_contents (aside, &contents, NULL, NULL));
	check (g_strcmp0 (contents, damaged) == 0);
	g_free (contents);

	contents = NULL;
	check (g_file_get_contents (store_file, &contents, NULL, NULL));
	check (contents != NULL && strstr (contents, "file:///tmp/new") != NULL);
	g_free (contents);

	value = info_string ("file:///tmp/new", "new-key");
	check (g_strcmp0 (value, "n") == 0);
	g_free (value);

	nemo_metadata_store_set_string ("file:///tmp/new", "new-key", NULL);
	g_remove (aside);
	g_free (aside);
	g_free (store_file);
	g_free (dir);
}

/* One value that isn't UTF-8 would make the whole file one that doesn't parse. It's refused, and the rest is saved as usual. The warnings it logs are expected. */
static void
test_bad_text (void)
{
	char *list[] = { (char *) "fine", (char *) "caf\xe9", NULL };
	char *dir, *store_file, *aside, *contents = NULL, *value;

	dir = nemo_get_user_directory ();
	store_file = g_build_filename (dir, "metadata.json", NULL);
	aside = g_strconcat (store_file, ".bad", NULL);

	nemo_metadata_store_set_string ("file:///tmp/good", "zoom", "first");
	nemo_metadata_store_set_string ("file:///tmp/bad", "icon", "caf\xe9.png");
	nemo_metadata_store_set_stringv ("file:///tmp/bad", "list", list);
	nemo_metadata_store_flush ();
	check (g_file_get_contents (store_file, &contents, NULL, NULL));
	check (contents != NULL && g_utf8_validate (contents, -1, NULL));
	check (contents != NULL && strstr (contents, "first") != NULL && strstr (contents, "file:///tmp/bad") == NULL);
	g_free (contents);

	/* The next save reads the file first. */
	nemo_metadata_store_set_string ("file:///tmp/good", "zoom", "second");
	nemo_metadata_store_flush ();
	contents = NULL;
	check (g_file_get_contents (store_file, &contents, NULL, NULL));
	check (contents != NULL && strstr (contents, "second") != NULL);
	check (!g_file_test (aside, G_FILE_TEST_EXISTS));
	g_free (contents);

	value = info_string ("file:///tmp/bad", "icon");
	check (value == NULL);
	g_free (value);

	nemo_metadata_store_set_string ("file:///tmp/good", "zoom", NULL);
	g_remove (aside);
	g_free (aside);
	g_free (store_file);
	g_free (dir);
}

/* Setting what is already there, or taking out what isn't, saves nothing. Text and a list in the same key each replace the other. */
static void
test_no_change_no_save (void)
{
	const char *uri = "file:///tmp/same";
	char *one[] = { (char *) "x", NULL };
	char *none[] = { NULL };
	char *dir, *store_file, *held, *value;
	char **values;

	dir = nemo_get_user_directory ();
	store_file = g_build_filename (dir, "metadata.json", NULL);
	held = g_strconcat (store_file, ".held", NULL);

	nemo_metadata_store_set_string (uri, "text", "x");
	nemo_metadata_store_set_stringv (uri, "list", one);
	nemo_metadata_store_set_stringv (uri, "empty", none);
	nemo_metadata_store_flush ();

	/* With the file out of the way, a save would make a new one. */
	check (g_rename (store_file, held) == 0);
	nemo_metadata_store_set_string (uri, "text", "x");
	nemo_metadata_store_set_stringv (uri, "list", one);
	nemo_metadata_store_set_stringv (uri, "empty", none);
	nemo_metadata_store_set_string (uri, "never-set", NULL);
	nemo_metadata_store_set_stringv ("file:///tmp/never-seen", "list", NULL);
	nemo_metadata_store_flush ();
	check (!g_file_test (store_file, G_FILE_TEST_EXISTS));
	check (g_rename (held, store_file) == 0);

	nemo_metadata_store_set_stringv (uri, "text", one);
	value = nemo_metadata_store_get_string (uri, "text");
	values = nemo_metadata_store_get_stringv (uri, "text");
	check (value == NULL && values != NULL && g_strcmp0 (values[0], "x") == 0);
	g_free (value);
	g_strfreev (values);

	nemo_metadata_store_set_string (uri, "text", "x");
	value = nemo_metadata_store_get_string (uri, "text");
	values = nemo_metadata_store_get_stringv (uri, "text");
	check (g_strcmp0 (value, "x") == 0 && values == NULL);
	g_free (value);
	g_strfreev (values);

	nemo_metadata_store_remove (uri);
	nemo_metadata_store_flush ();
	g_free (held);
	g_free (store_file);
	g_free (dir);
}

/* When the damaged file can't be moved aside, it's still the only copy, so
 * nothing may be saved over it. A folder already named .bad makes the move
 * fail on every platform. Run in a process of its own, since the store loads
 * once. The warning it logs is expected. */
static void
test_damaged_file_aside_fails (void)
{
	const char *damaged = "{ \"file:///tmp/kept\": { \"nemo-icon-view-zoom\": ";
	char *dir, *store_file, *aside, *blocker, *contents = NULL, *value;

	dir = nemo_get_user_directory ();
	store_file = g_build_filename (dir, "metadata.json", NULL);
	aside = g_strconcat (store_file, ".bad", NULL);
	blocker = g_build_filename (aside, "in-the-way", NULL);
	check (g_mkdir_with_parents (aside, 0700) == 0);
	check (g_file_set_contents (blocker, "x", -1, NULL));
	check (g_file_set_contents (store_file, damaged, -1, NULL));

	nemo_metadata_store_set_string ("file:///tmp/new", "new-key", "n");
	nemo_metadata_store_flush ();

	check (g_file_get_contents (store_file, &contents, NULL, NULL));
	check (g_strcmp0 (contents, damaged) == 0);
	g_free (contents);

	/* The change still applies for this run. */
	value = info_string ("file:///tmp/new", "new-key");
	check (g_strcmp0 (value, "n") == 0);
	g_free (value);

	g_remove (blocker);
	g_rmdir (aside);
	g_remove (store_file);
	g_free (blocker);
	g_free (aside);
	g_free (store_file);
	g_free (dir);
}

static char *self_path = NULL;


/* Another window: one set, or an unset for "-", then its save. */
static void
run_window (const char *uri, const char *key, const char *value)
{
	GSubprocess *proc;
	GError *error = NULL;

	proc = g_subprocess_new (G_SUBPROCESS_FLAGS_NONE, &error, self_path, "child-set", uri, key, value, NULL);
	check (proc != NULL);
	if (proc != NULL) {
		check (g_subprocess_wait_check (proc, NULL, &error));
		g_object_unref (proc);
	}
	if (error != NULL) {
		g_printerr ("  child: %s\n", error->message);
		g_clear_error (&error);
	}
}

static gboolean
stored_is (const char *uri, const char *key, const char *expected)
{
	char *value = nemo_metadata_store_get_string (uri, key);
	gboolean same = g_strcmp0 (value, expected) == 0;

	if (!same) {
		g_printerr ("  %s %s is %s, wanted %s\n", uri, key, value != NULL ? value : "(none)", expected != NULL ? expected : "(none)");
	}
	g_free (value);

	return same;
}

static gboolean
file_has (const char *text)
{
	char *dir = nemo_get_user_directory ();
	char *path = g_build_filename (dir, "metadata.json", NULL);
	char *contents = NULL;
	gboolean found;

	found = g_file_get_contents (path, &contents, NULL, NULL) && strstr (contents, text) != NULL;
	g_free (contents);
	g_free (path);
	g_free (dir);

	return found;
}

/* A file that won't read isn't damaged, so it stays where it is and nothing is saved over it, until a read works. A folder in its place fails the read for root too. On Windows a scanner that had the file open after another window's save failed the read the same way, and the good file went to .bad. */
static void
test_unreadable_file (void)
{
	char *dir, *store_file, *aside, *inside, *value;

	dir = nemo_get_user_directory ();
	store_file = g_build_filename (dir, "metadata.json", NULL);
	aside = g_strconcat (store_file, ".bad", NULL);
	inside = g_build_filename (store_file, "in-the-way", NULL);
	check (g_mkdir_with_parents (store_file, 0700) == 0);
	check (g_file_set_contents (inside, "x", -1, NULL));

	nemo_metadata_store_set_string ("file:///tmp/new", "new-key", "n");
	nemo_metadata_store_flush ();
	check (g_file_test (inside, G_FILE_TEST_IS_REGULAR));
	check (!g_file_test (aside, G_FILE_TEST_EXISTS));

	value = info_string ("file:///tmp/new", "new-key");
	check (g_strcmp0 (value, "n") == 0);
	g_free (value);

	/* Once the file reads, the change made here is saved. */
	check (g_remove (inside) == 0 && g_rmdir (store_file) == 0);
	nemo_metadata_store_set_string ("file:///tmp/new", "other-key", "o");
	nemo_metadata_store_flush ();
	check (file_has ("new-key") && file_has ("other-key"));

	g_free (inside);
	g_free (aside);
	g_free (store_file);
	g_free (dir);
}

static char *seen_uri = NULL;
static char *seen_value = NULL;

/* What the program passes, plus a note of it. */
static void
seen (const char *uri, const char *key, const char *value, char **values)
{
	nemo_file_take_stored_metadata (uri, key, value, values);
	g_free (seen_uri);
	g_free (seen_value);
	seen_uri = g_strdup (uri);
	seen_value = g_strdup (value);
}

/* 2 windows share metadata.json. Each one's save used to write its own whole copy over the file, so whatever the other had saved since its load was gone, and a key the other took out came back. */
static void
test_two_windows (void)
{
	gint64 until;
	NemoFile *shown;
	char *shown_note;

	nemo_metadata_store_set_string ("file:///tmp/a", "note", "a");
	nemo_metadata_store_flush ();

	/* B loads the file with A's note in it and adds its own. */
	run_window ("file:///tmp/b", "note", "b");

	/* A's next save keeps B's note, and A sees it. */
	nemo_metadata_store_set_string ("file:///tmp/c", "note", "c");
	nemo_metadata_store_flush ();
	check (file_has ("file:///tmp/a") && file_has ("file:///tmp/b") && file_has ("file:///tmp/c"));
	check (stored_is ("file:///tmp/b", "note", "b"));

	/* B takes A's first note out, and A's next save doesn't put it back. */
	run_window ("file:///tmp/a", "note", "-");
	nemo_metadata_store_set_string ("file:///tmp/d", "note", "d");
	nemo_metadata_store_flush ();
	check (!file_has ("file:///tmp/a\""));
	check (stored_is ("file:///tmp/a", "note", NULL));
	check (file_has ("file:///tmp/d"));

	/* A change here that isn't saved yet stays, beside B's newer one. */
	nemo_metadata_store_set_string ("file:///tmp/c", "note", "c2");
	run_window ("file:///tmp/b", "note", "b2");
	nemo_metadata_store_flush ();
	check (stored_is ("file:///tmp/c", "note", "c2"));
	check (stored_is ("file:///tmp/b", "note", "b2"));
	check (file_has ("\"c2\"") && file_has ("\"b2\""));

	/* With the watch on, B's save shows here without a save of A's, on a file already shown too. */
	shown = nemo_file_get_by_uri ("file:///tmp/e");
	nemo_metadata_store_watch (seen);
	run_window ("file:///tmp/e", NEMO_METADATA_KEY_ANNOTATION, "e");
	until = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;
	while (seen_uri == NULL && g_get_monotonic_time () < until) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (10 * 1000);
	}
	check (g_strcmp0 (seen_uri, "file:///tmp/e") == 0 && g_strcmp0 (seen_value, "e") == 0);
	check (stored_is ("file:///tmp/e", NEMO_METADATA_KEY_ANNOTATION, "e"));
	shown_note = nemo_file_get_metadata (shown, NEMO_METADATA_KEY_ANNOTATION, NULL);
	check (g_strcmp0 (shown_note, "e") == 0);
	g_free (shown_note);
	nemo_file_unref (shown);
}

#define BURST_SAVES 40

/* 2 windows saving over and over at once. Each save reads the file, adds its key and writes it, so without the lock between the read and the write one window's save can start from a copy the other is about to replace. */
static void
test_burst (void)
{
	GSubprocess *procs[2];
	const char *names[2] = { "x", "y" };
	int i, n;

	for (i = 0; i < 2; i++) {
		GError *error = NULL;

		procs[i] = g_subprocess_new (G_SUBPROCESS_FLAGS_NONE, &error, self_path, "child-burst", names[i], NULL);
		check (procs[i] != NULL);
		if (error != NULL) {
			g_printerr ("  window %s: %s\n", names[i], error->message);
			g_clear_error (&error);
		}
	}
	for (i = 0; i < 2; i++) {
		if (procs[i] != NULL) {
			check (g_subprocess_wait_check (procs[i], NULL, NULL));
			g_object_unref (procs[i]);
		}
	}

	for (i = 0; i < 2; i++) {
		int missing = 0;

		for (n = 0; n < BURST_SAVES; n++) {
			char *uri = g_strdup_printf ("file:///tmp/%s%d", names[i], n);
			char *value = nemo_metadata_store_get_string (uri, "note");

			missing += value == NULL;
			g_free (value);
			g_free (uri);
		}
		if (missing > 0) {
			g_printerr ("  window %s lost %d of %d saves\n", names[i], missing, BURST_SAVES);
		}
		check (missing == 0);
	}
}

/* A file the program deletes or trashes takes its metadata with it, so a new file of the same name starts clean, and the file doesn't grow with every name. The trash keeps it aside for a restore. Another window that loaded the file before the delete doesn't bring it back with its next save (2026112815520026). */
static void
test_deleted (void)
{
	nemo_metadata_store_set_string ("file:///tmp/report.txt", NEMO_METADATA_KEY_ANNOTATION, "old note");
	nemo_metadata_store_set_string ("file:///tmp/dir", "dir-key", "d");
	nemo_metadata_store_set_string ("file:///tmp/dir/child", "child-key", "c");
	nemo_metadata_store_set_string ("file:///tmp/dir2", "sib-key", "s");
	nemo_metadata_store_flush ();

	/* A permanent delete, of a file and of a folder with what's in it. A sibling with the same start stays. */
	nemo_metadata_store_remove ("file:///tmp/report.txt");
	nemo_metadata_store_remove ("file:///tmp/dir");
	check (stored_is ("file:///tmp/report.txt", NEMO_METADATA_KEY_ANNOTATION, NULL));
	check (stored_is ("file:///tmp/dir", "dir-key", NULL));
	check (stored_is ("file:///tmp/dir/child", "child-key", NULL));
	check (stored_is ("file:///tmp/dir2", "sib-key", "s"));
	nemo_metadata_store_flush ();
	check (!file_has ("old note") && !file_has ("file:///tmp/dir/child") && file_has ("file:///tmp/dir2"));

	/* Another window that loaded the file before the delete saves a change of its own, and the deleted entry stays gone. */
	nemo_metadata_store_set_string ("file:///tmp/gone", "note", "g");
	nemo_metadata_store_flush ();
	run_window ("file:///tmp/gone", "remove", "-");
	nemo_metadata_store_set_string ("file:///tmp/other", "note", "o");
	nemo_metadata_store_flush ();
	check (stored_is ("file:///tmp/gone", "note", NULL));
	check (!file_has ("file:///tmp/gone"));

	/* The trash sets it aside: a new file of the same name starts clean, and a restore brings it back. */
	nemo_metadata_store_set_string ("file:///tmp/t", "note", "first");
	nemo_metadata_store_set_string ("file:///tmp/t/in", "note", "inside");
	nemo_metadata_store_trash ("file:///tmp/t");
	check (stored_is ("file:///tmp/t", "note", NULL));
	check (stored_is ("file:///tmp/t/in", "note", NULL));
	nemo_metadata_store_untrash ("file:///tmp/t");
	check (stored_is ("file:///tmp/t", "note", "first"));
	check (stored_is ("file:///tmp/t/in", "note", "inside"));

	/* Trashed again, then a new one of that name trashed over it: the restore gets the newer one's, and none of the older one's. */
	nemo_metadata_store_trash ("file:///tmp/t");
	nemo_metadata_store_set_string ("file:///tmp/t", "note", "second");
	nemo_metadata_store_trash ("file:///tmp/t");
	nemo_metadata_store_rename ("trash:///t", "file:///tmp/t");
	check (stored_is ("file:///tmp/t", "note", "second"));
	check (stored_is ("file:///tmp/t/in", "note", NULL));

	/* A restore from another window's process, of what this one trashed. */
	nemo_metadata_store_trash ("file:///tmp/t");
	nemo_metadata_store_flush ();
	run_window ("file:///tmp/t", "untrash", "-");
	nemo_metadata_store_set_string ("file:///tmp/other", "note", "o2");
	nemo_metadata_store_flush ();
	check (stored_is ("file:///tmp/t", "note", "second"));

	/* Emptying the whole trash forgets what it set aside. */
	nemo_metadata_store_trash ("file:///tmp/t");
	nemo_metadata_store_flush ();
	check (file_has ("\"second\""));
	nemo_metadata_store_forget_trashed ();
	nemo_metadata_store_flush ();
	check (!file_has ("\"second\""));
	nemo_metadata_store_untrash ("file:///tmp/t");
	check (stored_is ("file:///tmp/t", "note", NULL));
}

static int
child_main (int argc, char **argv)
{
	int n;

	if (argc == 5 && strcmp (argv[1], "child-set") == 0) {
		if (strcmp (argv[3], "remove") == 0) {
			nemo_metadata_store_remove (argv[2]);
		} else if (strcmp (argv[3], "untrash") == 0) {
			nemo_metadata_store_untrash (argv[2]);
		} else {
			nemo_metadata_store_set_string (argv[2], argv[3], strcmp (argv[4], "-") == 0 ? NULL : argv[4]);
		}
		nemo_metadata_store_flush ();
		return EXIT_SUCCESS;
	}
	if (argc == 3 && strcmp (argv[1], "child-burst") == 0) {
		for (n = 0; n < BURST_SAVES; n++) {
			char *uri = g_strdup_printf ("file:///tmp/%s%d", argv[2], n);

			nemo_metadata_store_set_string (uri, "note", "n");
			nemo_metadata_store_flush ();
			g_free (uri);
		}
		return EXIT_SUCCESS;
	}

	return EXIT_FAILURE;
}

int
main (int argc, char **argv)
{
	g_autofree char *tmpdir = NULL;
	char *value;
	char *store_file;
	char *contents;
	char **listval;
	GFileInfo *info;

	/* A child is another window, on the parent's config root. */
	if (argc > 1 && g_str_has_prefix (argv[1], "child-")) {
		return child_main (argc, argv);
	}

	tmpdir = test_scratch_config_home ("nemo-metastore-test-XXXXXX");
	g_assert (tmpdir != NULL);
	self_path = g_canonicalize_filename (argv[0], NULL);

	if (argc > 1 && (strcmp (argv[1], "windows") == 0 || strcmp (argv[1], "burst") == 0 || strcmp (argv[1], "unreadable") == 0 || strcmp (argv[1], "deleted") == 0)) {
		if (strcmp (argv[1], "windows") == 0) {
			test_two_windows ();
		} else if (strcmp (argv[1], "deleted") == 0) {
			test_deleted ();
		} else if (strcmp (argv[1], "burst") == 0) {
			test_burst ();
		} else {
			test_unreadable_file ();
		}
		if (failures == 0) {
			g_print ("metadata-store %s: all checks passed\n", argv[1]);
		}
		g_free (self_path);
		return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
	}

	if (argc > 1 && strcmp (argv[1], "aside-fails") == 0) {
		test_damaged_file_aside_fails ();
		if (failures == 0) {
			g_print ("metadata-store aside-fails: all checks passed\n");
		}
		return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
	}

	test_damaged_file_set_aside ();
	test_bad_text ();
	test_no_change_no_save ();

	/* set / read back */
	nemo_metadata_store_set_string ("file:///tmp/a", "test-key", "hello");
	value = info_string ("file:///tmp/a", "test-key");
	check (g_strcmp0 (value, "hello") == 0);
	g_free (value);

	/* overwrite */
	nemo_metadata_store_set_string ("file:///tmp/a", "test-key", "world");
	value = info_string ("file:///tmp/a", "test-key");
	check (g_strcmp0 (value, "world") == 0);
	g_free (value);

	/* list values survive as lists */
	{
		char *list[] = { "one", "two", NULL };
		nemo_metadata_store_set_stringv ("file:///tmp/a", "test-list", list);
	}
	info = g_file_info_new ();
	nemo_metadata_store_apply_to_info ("file:///tmp/a", info);
	listval = g_file_info_get_attribute_stringv (info, "metadata::test-list");
	check (listval != NULL && g_strv_length (listval) == 2 &&
	       strcmp (listval[0], "one") == 0 && strcmp (listval[1], "two") == 0);
	g_object_unref (info);

	/* unset */
	nemo_metadata_store_set_string ("file:///tmp/a", "test-key", NULL);
	value = info_string ("file:///tmp/a", "test-key");
	check (value == NULL);

	/* rename re-keys the entry and directory descendants */
	nemo_metadata_store_set_string ("file:///tmp/dir", "dir-key", "d");
	nemo_metadata_store_set_string ("file:///tmp/dir/child", "child-key", "c");
	nemo_metadata_store_rename ("file:///tmp/dir", "file:///tmp/moved");

	value = info_string ("file:///tmp/moved", "dir-key");
	check (g_strcmp0 (value, "d") == 0);
	g_free (value);

	value = info_string ("file:///tmp/moved/child", "child-key");
	check (g_strcmp0 (value, "c") == 0);
	g_free (value);

	value = info_string ("file:///tmp/dir", "dir-key");
	check (value == NULL);

	/* similarly-prefixed sibling isn't swept up by the descendant rewrite */
	nemo_metadata_store_set_string ("file:///tmp/sib", "own-key", "o");
	nemo_metadata_store_set_string ("file:///tmp/sib2", "sib-key", "s");
	nemo_metadata_store_set_string ("file:///tmp/sib2/x", "sib-key", "x");
	nemo_metadata_store_rename ("file:///tmp/sib", "file:///tmp/elsewhere");
	value = info_string ("file:///tmp/sib2", "sib-key");
	check (g_strcmp0 (value, "s") == 0);
	g_free (value);
	value = info_string ("file:///tmp/sib2/x", "sib-key");
	check (g_strcmp0 (value, "x") == 0);
	g_free (value);
	value = info_string ("file:///tmp/elsewhere2", "sib-key");
	check (value == NULL);
	g_free (value);

	/* flush writes the file; the content survives a reload cycle in a
	 * fresh process (approximated here by checking the JSON contains
	 * what we set - the loader is exercised on every app start) */
	nemo_metadata_store_flush ();
	{
		char *dir = nemo_get_user_directory ();

		store_file = g_build_filename (dir, "metadata.json", NULL);
		g_free (dir);
	}
	check (g_file_test (store_file, G_FILE_TEST_EXISTS));
	contents = NULL;
	check (g_file_get_contents (store_file, &contents, NULL, NULL));
	check (contents != NULL && strstr (contents, "test-list") != NULL &&
	       strstr (contents, "file:///tmp/moved/child") != NULL);
	g_free (contents);
	g_free (store_file);

	if (failures == 0) {
		g_print ("metadata-store: all checks passed\n");
	}

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
