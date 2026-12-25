/* A search run through a search folder, the way a window runs one: the folder
 * is handed a query, a monitor starts it, and the hits come back as the folder's
 * own files. A search page brought back by its URI searches what it did before,
 * and one with no folder searches nothing. The engine underneath has a test of
 * its own. */

#include <config.h>

#include <stdlib.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-search-directory.h>

#include "test-scratch.h"
#include "test-check.h"

static int loads = 0;
static int client;

static void
done_loading (G_GNUC_UNUSED NemoDirectory *directory, G_GNUC_UNUSED gpointer data)
{
	loads++;
}

static gboolean
wait_for_load (int want)
{
	gint64 deadline = test_deadline (30);

	while (loads < want && g_get_monotonic_time () < deadline) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (1000);
	}

	return loads >= want;
}

static gboolean
listed (NemoDirectory *directory, const char *name)
{
	GList *files, *l;
	gboolean hit = FALSE;

	files = nemo_directory_get_file_list (directory);
	for (l = files; l != NULL && !hit; l = l->next) {
		char *file_name = nemo_file_get_name (l->data);

		hit = g_strcmp0 (file_name, name) == 0;
		check (nemo_directory_contains_file (directory, l->data));
		g_free (file_name);
	}
	nemo_file_list_free (files);

	return hit;
}

static guint
count (NemoDirectory *directory)
{
	GList *files = nemo_directory_get_file_list (directory);
	guint n = g_list_length (files);

	nemo_file_list_free (files);
	return n;
}

static void
write_file (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	if (!g_file_set_contents (path, "nothing to see\n", -1, NULL)) {
		g_printerr ("FAIL could not write %s\n", path);
		failures++;
	}

	g_free (path);
}

/* What starts the search. */
static void
watch (NemoDirectory *directory)
{
	nemo_directory_file_monitor_add (directory, &client, TRUE, NEMO_FILE_ATTRIBUTE_INFO, NULL, NULL);
}

static void
unwatch (NemoDirectory *directory)
{
	nemo_directory_file_monitor_remove (directory, &client);
}

/* A forced reload on its own doesn't start the search again. The window drops
   its monitor and adds it back straight after, and that is what does. */
static void
reload (NemoDirectory *directory)
{
	nemo_directory_force_reload (directory);
	unwatch (directory);
	watch (directory);
}

static void
check_first_search (NemoDirectory *directory, const char *uri)
{
	NemoQuery *query = nemo_query_new ();

	nemo_query_set_location (query, uri);
	nemo_query_set_file_pattern (query, "needle");
	nemo_query_set_recurse (query, TRUE);
	nemo_search_directory_set_query (NEMO_SEARCH_DIRECTORY (directory), query);
	g_object_unref (query);

	g_signal_connect (directory, "done-loading", G_CALLBACK (done_loading), NULL);
	watch (directory);
	check (wait_for_load (1));
	check (listed (directory, "needle-top.txt"));
	check (listed (directory, "needle-deep.txt"));
	check (!listed (directory, "haystack.txt"));
	check (!listed (directory, ".needle-hidden.txt"));
	check (count (directory) == 2);
}

/* A reload starts the list over rather than adding the same hits again. */
static void
check_reload (NemoDirectory *directory)
{
	reload (directory);
	check (wait_for_load (2));
	check (count (directory) == 2);
}

/* The folder reads the hidden-files preference each time a search starts. */
static void
check_hidden (NemoDirectory *directory)
{
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_SHOW_HIDDEN_FILES, TRUE);
#ifdef G_OS_WIN32
	nemo_config_set_boolean (nemo_windows_preferences, NEMO_PREFERENCES_SHOW_DOT_FILES, TRUE);
#endif
	reload (directory);
	check (wait_for_load (3));
	check (listed (directory, ".needle-hidden.txt"));
	check (count (directory) == 3);
}

/* Back and Forward bring a search page back after its folder object went,
   and it searches what it did before. */
static void
check_brought_back (const char *search_uri, const char *uri)
{
	g_autofree char *folder_uri = nemo_search_directory_get_folder_uri (search_uri);
	NemoDirectory *directory = nemo_directory_get_by_uri (search_uri);
	NemoQuery *query;

	check (g_strcmp0 (folder_uri, uri) == 0);
	g_assert_nonnull (directory);
	query = nemo_search_directory_get_query (NEMO_SEARCH_DIRECTORY (directory));
	check (query != NULL);
	if (query != NULL) {
		g_autofree char *location = nemo_query_get_location (query);
		g_autofree char *pattern = nemo_query_get_file_pattern (query);

		check (g_strcmp0 (location, uri) == 0);
		check (g_strcmp0 (pattern, "needle") == 0);
		g_object_unref (query);
	}
	watch (directory);
	g_signal_connect (directory, "done-loading", G_CALLBACK (done_loading), NULL);
	check (wait_for_load (4));
	check (listed (directory, "needle-top.txt"));
	unwatch (directory);
	nemo_directory_unref (directory);
}

/* A query with no folder would search from the root of the disk, so a page
   handed one has nothing to search. */
static void
check_no_folder (void)
{
	g_autofree char *search_uri = nemo_search_directory_generate_new_uri ();
	NemoDirectory *directory = nemo_directory_get_by_uri (search_uri);
	NemoQuery *query = nemo_query_new ();

	g_assert_nonnull (directory);
	nemo_query_set_file_pattern (query, "needle");
	nemo_search_directory_set_query (NEMO_SEARCH_DIRECTORY (directory), query);
	g_object_unref (query);
	query = nemo_search_directory_get_query (NEMO_SEARCH_DIRECTORY (directory));
	check (query == NULL);
	g_clear_object (&query);
	check (nemo_search_directory_get_folder_uri (search_uri) == NULL);
	watch (directory);
	check (nemo_directory_are_all_files_seen (directory));
	check (count (directory) == 0);
	unwatch (directory);
	nemo_directory_unref (directory);
}

int
main (int argc, char *argv[])
{
	NemoDirectory *directory;
	char *scratch, *dir, *sub, *uri, *search_uri;
	gpointer gone;

	scratch = test_scratch_config_home ("nemo-search-folder-home-XXXXXX");

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	dir = test_scratch_dir ("nemo-search-folder-XXXXXX", NULL);
	sub = g_build_filename (dir, "deeper", NULL);
	g_mkdir_with_parents (sub, 0755);

	write_file (dir, "needle-top.txt");
	write_file (sub, "needle-deep.txt");
	write_file (dir, "haystack.txt");
	write_file (dir, ".needle-hidden.txt");
	uri = g_filename_to_uri (dir, NULL, NULL);

	search_uri = nemo_search_directory_generate_new_uri ();
	directory = nemo_directory_get_by_uri (search_uri);
	g_assert_nonnull (directory);
	check (NEMO_IS_SEARCH_DIRECTORY (directory));
	if (!NEMO_IS_SEARCH_DIRECTORY (directory)) {
		return EXIT_FAILURE;
	}

	check_first_search (directory, uri);
	check_reload (directory);
	check_hidden (directory);

	unwatch (directory);
	gone = directory;
	g_object_add_weak_pointer (G_OBJECT (gone), &gone);
	nemo_directory_unref (directory);
	check (gone == NULL);
	if (gone != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (gone), &gone);
	}

	check_brought_back (search_uri, uri);
	check_no_folder ();

	g_free (search_uri);
	g_free (uri);
	g_free (sub);
	g_free (dir);
	g_free (scratch);

	if (failures == 0) {
		g_print ("nemo-search-folder: all checks passed\n");
	}

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
