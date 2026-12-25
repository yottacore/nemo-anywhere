/* An invalid filename regex must not crash the search. The advanced engine
 * left the compiled pattern NULL but kept regex mode on, then per file passed
 * that NULL to g_regex_match and unref'd an uninitialized match. Here we run
 * a real search over a temp dir with a deliberately broken pattern and only
 * require the engine to finish. Without the fix the worker thread faults. */

#include <config.h>

#include <string.h>
#include <gtk/gtk.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-search-engine-advanced.h>
#include <libnemo-private/nemo-query.h>

#include "test-scratch.h"

static gboolean done;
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

static gboolean
put (const char *dir, const char *name, const char *text)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);

	if (!g_file_set_contents (path, text, -1, NULL)) {
		g_printerr ("FAIL: could not write %s\n", path);
		return FALSE;
	}
	return TRUE;
}

static void
finished_cb (G_GNUC_UNUSED NemoSearchEngine *engine, G_GNUC_UNUSED gpointer data)
{
	done = TRUE;
}

/* A name that isn't UTF-8 matches nothing, in either mode, rather than
 * crashing the search. */
static gboolean
bad_name_misses (gboolean regex)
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

	if (hit) {
		g_printerr ("FAIL: a name that isn't UTF-8 matched (regex %d)\n", regex);
	}
	return !hit;
}

int
main (int argc, char *argv[])
{
	NemoSearchEngine *engine;
	NemoQuery        *query;
	char             *home, *dir, *uri;
	int               spins = 0;

	/* Without the settings store the pattern is compiled with no format and the walk has no skip list, which the program never does. */
	home = test_scratch_config_home ("nemo-search-regex-home-XXXXXX");
	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();
	g_log_set_default_handler (count_criticals, NULL);

	/* A directory with a file or 2 to iterate over. */
	dir = test_scratch_dir ("nemo-search-regex-XXXXXX", NULL);
	g_assert_nonnull (dir);
	if (!put (dir, "somefile.txt", "x") || !put (dir, "another.txt", "y")) {
		return 1;
	}

	engine = nemo_search_engine_advanced_new ();
	g_signal_connect (engine, "finished", G_CALLBACK (finished_cb), NULL);

	query = nemo_query_new ();
	uri = g_filename_to_uri (dir, NULL, NULL);
	nemo_query_set_location (query, uri);
	g_free (uri);
	nemo_query_set_use_file_regex (query, TRUE);
	/* Unbalanced bracket - g_regex_new fails to compile this. */
	nemo_query_set_file_pattern (query, "[");
	nemo_search_engine_set_query (engine, query);
	g_object_unref (query);

	nemo_search_engine_start (engine);

	/* pump the loop until the worker thread reports done (bounded) */
	while (!done && spins++ < 500 * test_slowness ()) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (10000);
	}

	g_object_unref (engine);
	g_free (dir);
	g_free (home);

	if (!done) {
		g_printerr ("FAIL: search never finished\n");
		return 1;
	}
	if (!bad_name_misses (FALSE) || !bad_name_misses (TRUE)) {
		return 1;
	}
	if (g_atomic_int_get (&criticals) > 0) {
		g_printerr ("FAIL: %d critical(s) from the search\n", criticals);
		return 1;
	}
	g_print ("nemo-search-regex: all checks passed\n");
	return 0;
}
