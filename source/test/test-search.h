/* One search through an engine, waited for, and the names it found. */

#ifndef TEST_SEARCH_H
#define TEST_SEARCH_H

#include <gio/gio.h>

#include <libnemo-private/nemo-query.h>
#include <libnemo-private/nemo-search-engine.h>

#include "test-main-loop.h"

typedef struct {
	GPtrArray *names;
	gboolean   done;
} TestSearch;

/* The hits belong to whoever is handed them. In the program that's the search directory. */
static inline void
test_search_hits_cb (G_GNUC_UNUSED NemoSearchEngine *engine, GList *hits, gpointer data)
{
	TestSearch *search = data;
	GList *l;

	for (l = hits; l != NULL; l = l->next) {
		FileSearchResult *hit = l->data;

		g_ptr_array_add (search->names, g_path_get_basename (hit->uri));
		file_search_result_free (hit);
	}
}

static inline void
test_search_finished_cb (G_GNUC_UNUSED NemoSearchEngine *engine, gpointer data)
{
	((TestSearch *) data)->done = TRUE;
}

/* For that folder. The caller sets what to look for. Returns: (transfer full): test_search_run takes it */
static inline NemoQuery *
test_search_query (const char *dir)
{
	g_autofree char *uri = g_filename_to_uri (dir, NULL, NULL);
	NemoQuery *query = nemo_query_new ();

	nemo_query_set_location (query, uri);
	return query;
}

/* Takes both. The name of every hit, or NULL, and a failure, when the search wasn't finished within that many seconds, or more on a slow box. Returns: (transfer full) (nullable): free with g_strfreev */
static inline char **
test_search_run (NemoSearchEngine *engine, NemoQuery *query, guint seconds)
{
	TestSearch search = { g_ptr_array_new_with_free_func (g_free), FALSE };
	g_autofree char *file_pattern = nemo_query_get_file_pattern (query);
	g_autofree char *content_pattern = nemo_query_get_content_pattern (query);
	g_autofree char *what = g_strdup_printf ("the search for '%s'", content_pattern != NULL && content_pattern[0] != '\0' ? content_pattern : file_pattern != NULL ? file_pattern : "");

	g_signal_connect (engine, "hits-added", G_CALLBACK (test_search_hits_cb), &search);
	g_signal_connect (engine, "finished", G_CALLBACK (test_search_finished_cb), &search);
	nemo_search_engine_set_query (engine, query);
	g_object_unref (query);

	nemo_search_engine_start (engine);
	if (!test_main_wait (&search.done, seconds, what)) {
		nemo_search_engine_stop (engine);
	}
	/* The walk is on a thread of its own, and what these point at is about to go. */
	g_signal_handlers_disconnect_by_data (engine, &search);
	g_object_unref (engine);

	if (!search.done) {
		g_ptr_array_unref (search.names);
		return NULL;
	}
	g_ptr_array_add (search.names, NULL);

	return (char **) g_ptr_array_free (search.names, FALSE);
}

/* names can be NULL. */
static inline gboolean
test_search_found (char **names, const char *name)
{
	return names != NULL && g_strv_contains ((const char *const *) names, name);
}

static inline guint
test_search_count (char **names)
{
	return names != NULL ? g_strv_length (names) : 0;
}

#endif /* TEST_SEARCH_H */
