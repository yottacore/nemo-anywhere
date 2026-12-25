/* An invalid filename regex must not crash the search. The advanced engine
 * left the compiled pattern NULL but kept regex mode on, then per file passed
 * that NULL to g_regex_match and unref'd an uninitialized match. Here we run
 * a real search over a temp dir with a deliberately broken pattern and only
 * require the engine to finish. Without the fix the worker thread faults. */

#include <config.h>

#include <gtk/gtk.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-search-engine-advanced.h>
#include <libnemo-private/nemo-query.h>

#include "test-check.h"
#include "test-scratch.h"
#include "test-search.h"

static int criticals;

/* The walk is on a thread of its own. */
static void
count_criticals (const char *domain, GLogLevelFlags level, const char *message, gpointer data)
{
	if ((level & G_LOG_LEVEL_CRITICAL) != 0) {
		g_atomic_int_inc (&criticals);
	}
	g_log_default_handler (domain, level, message, data);
}

static void
put (const char *dir, const char *name, const char *text)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);

	check (g_file_set_contents (path, text, -1, NULL));
}

/* An unbalanced bracket, which g_regex_new fails to compile. What it finds doesn't matter, only that it ends. */
static void
check_broken_pattern (const char *dir)
{
	NemoQuery *query = test_search_query (dir);
	g_auto (GStrv) names = NULL;

	nemo_query_set_use_file_regex (query, TRUE);
	nemo_query_set_file_pattern (query, "[");
	names = test_search_run (nemo_search_engine_advanced_new (), query, 20);
	check (names != NULL);
}

/* A name that isn't UTF-8 matches nothing, in either mode, rather than
 * crashing the search. */
static gboolean
bad_name_matches (gboolean regex)
{
	NemoQuery *query = nemo_query_new ();
	NemoSearchNameMatcher *matcher;
	gboolean hit;

	nemo_query_set_use_file_regex (query, regex);
	nemo_query_set_file_pattern (query, "file");
	matcher = nemo_search_name_matcher_new (query);
	hit = nemo_search_name_matcher_matches (matcher, "some\xff" "file");
	nemo_search_name_matcher_free (matcher);
	g_object_unref (query);

	return hit;
}

int
main (int argc, char *argv[])
{
	char *home;
	g_autofree char *dir = NULL;

	/* Without the settings store the pattern is compiled with no format and the walk has no skip list, which the program never does. */
	home = test_scratch_config_home ("nemo-search-regex-home-XXXXXX");
	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();
	g_log_set_default_handler (count_criticals, NULL);

	/* A directory with a file or 2 to iterate over. */
	dir = test_scratch_dir ("nemo-search-regex-XXXXXX", NULL);
	g_assert_nonnull (dir);
	put (dir, "somefile.txt", "x");
	put (dir, "another.txt", "y");

	check_broken_pattern (dir);
	check (!bad_name_matches (FALSE));
	check (!bad_name_matches (TRUE));
	check (g_atomic_int_get (&criticals) == 0);
	g_free (home);

	if (failures > 0) {
		return 1;
	}
	g_print ("nemo-search-regex: all checks passed\n");
	return 0;
}
