/* Filename search through the front door - nemo_search_engine_new(), whichever
 * backend that picks. Content search is covered separately.
 *
 * On Windows that front door can be the search index rather than a walk, and an
 * index doesn't see a file created a moment ago, so these checks want another
 * look before the Windows suite is switched on.
 *
 * The engine walks the tree itself where there is no index, so a query with no
 * location starts at the filesystem root and takes as long as the box is big.
 * Every search here is pointed at a throwaway directory.
 */

#include <config.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-search-engine.h>

#include "test-check.h"
#include "test-scratch.h"
#include "test-search.h"

static char **
search (const char *dir, const char *pattern, gboolean recurse)
{
	NemoQuery *query = test_search_query (dir);

	nemo_query_set_file_pattern (query, pattern);
	nemo_query_set_recurse (query, recurse);

	return test_search_run (nemo_search_engine_new (), query, 20);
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

static void
remove_file (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	g_unlink (path);
	g_free (path);
}

int
main (int argc, char *argv[])
{
	char *scratch, *dir, *sub;
	char **names;

	scratch = test_scratch_config_home ("nemo-search-engine-home-XXXXXX");

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	dir = test_scratch_dir ("nemo-search-engine-XXXXXX", NULL);
	sub = g_build_filename (dir, "deeper", NULL);
	g_mkdir_with_parents (sub, 0755);

	write_file (dir, "needle-top.txt");
	write_file (sub, "needle-deep.txt");
	write_file (dir, "haystack.txt");

	names = search (dir, "needle", TRUE);
	check (test_search_found (names, "needle-top.txt"));
	check (test_search_found (names, "needle-deep.txt"));
	check (!test_search_found (names, "haystack.txt"));
	g_strfreev (names);

	/* Without recursion the search has to stop at the top directory. */
	names = search (dir, "needle", FALSE);
	check (test_search_found (names, "needle-top.txt"));
	check (!test_search_found (names, "needle-deep.txt"));
	g_strfreev (names);

	/* A pattern nothing matches still has to come back, or the view that
	   asked for it shows a spinner forever. */
	names = search (dir, "no-such-file-anywhere", TRUE);
	check (names != NULL && test_search_count (names) == 0);
	g_strfreev (names);

	remove_file (dir, "needle-top.txt");
	remove_file (dir, "haystack.txt");
	remove_file (sub, "needle-deep.txt");
	g_rmdir (sub);
	g_rmdir (dir);

	g_free (sub);
	g_free (dir);
	g_free (scratch);

	if (failures == 0) {
		g_print ("nemo-search-engine: all checks passed\n");
	}

	return failures == 0 ? 0 : 1;
}
