/* For the tests that have thumbnails made for a real folder: the start, and waiting for a picture. */

#ifndef TEST_THUMBNAIL_H
#define TEST_THUMBNAIL_H

#include <gtk/gtk.h>

#include <libnemo-private/nemo-cache-db.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-private.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-scratch.h"

/* GTK and the preferences, with that many threads to make thumbnails, or 0 for as many as there are by default. After test_scratch_config_home. */
static inline void
test_thumbnail_start (int *argc, char ***argv, int threads)
{
	gtk_init_check (argc, argv);
	nemo_global_preferences_init ();

	/* Or the first files in a folder are asked about before anything is drawn, and none of them count as off screen. */
	nemo_config_set_int (nemo_preferences, NEMO_PREFERENCES_DEFERRED_ATTR_PRELOAD_LIMIT, 0);
	if (threads > 0) {
		nemo_config_set_int (nemo_preferences, NEMO_PREFERENCES_MAX_THUMBNAIL_THREADS, threads);
	}
}

/* Whether the file has a picture with a longer side of at least that, and none on its way. 0 for any size. */
static inline gboolean
test_thumbnail_ready (NemoFile *file, int longest)
{
	GdkPixbuf *held = file->details->thumbnail;

	return held != NULL && !file->details->is_thumbnailing && MAX (gdk_pixbuf_get_width (held), gdk_pixbuf_get_height (held)) >= longest;
}

/* Runs the main context until then, or for that many seconds, or more on a slow box. Whether it's ready. */
static inline gboolean
test_thumbnail_wait (NemoFile *file, int longest, double seconds)
{
	gint64 end = test_deadline (seconds);

	while (!test_thumbnail_ready (file, longest) && g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (1000);
		}
	}

	return test_thumbnail_ready (file, longest);
}

/* The same until the store has one. It waits on the thumbnail thread alone, never the main loop, so the view hears of no change and a job put off isn't tried again in here. */
static inline gboolean
test_thumbnail_stored (NemoCacheDb *db, const char *uri, double seconds)
{
	gint64 end = test_deadline (seconds);

	while (g_get_monotonic_time () < end) {
		if (nemo_cache_db_thumbnail_stats (db, uri, NULL, NULL)) {
			return TRUE;
		}
		g_usleep (10 * 1000);
	}

	return FALSE;
}

#endif /* TEST_THUMBNAIL_H */
