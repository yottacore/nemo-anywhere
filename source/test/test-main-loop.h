/* The main loop with a deadline, for a job that ends it with gtk_main_quit, or for a set time. Without a deadline, a hang sits in the suite until meson's own timeout. */

#ifndef TEST_MAIN_LOOP_H
#define TEST_MAIN_LOOP_H

#include <gtk/gtk.h>

#include "test-check.h"
#include "test-scratch.h"

/* Clears the caller's id, since a source that ran is gone and removing it again is a critical. */
static inline gboolean
test_main_give_up (gpointer data)
{
	*(guint *) data = 0;
	gtk_main_quit ();

	return G_SOURCE_REMOVE;
}

/* Runs the main loop until something quits it. FALSE, and a failure, when nothing did within that many seconds, or more on a slow box. */
static inline gboolean
test_main_until (guint seconds, const char *what)
{
	guint limit = (guint) (seconds * test_slowness ());
	guint timeout_id = 0;

	timeout_id = g_timeout_add_seconds (limit, test_main_give_up, &timeout_id);
	gtk_main ();
	if (timeout_id != 0) {
		g_source_remove (timeout_id);
		return TRUE;
	}

	g_printerr ("FAIL: %s did not finish within %u seconds\n", what, limit);
	failures++;
	return FALSE;
}

/* Runs the main context until *done is set. It isn't a gtk_main, so it needs no display. FALSE, and a failure, when that took more than that many seconds, or more on a slow box. */
static inline gboolean
test_main_wait (const gboolean *done, guint seconds, const char *what)
{
	gint64 end = test_deadline (seconds);

	while (!*done && g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (1000);
		}
	}
	if (!*done) {
		g_printerr ("FAIL: %s did not finish within %.0f seconds\n", what, seconds * test_slowness ());
		failures++;
	}

	return *done;
}

/* For a late event that should change nothing, which can't be waited for. */
static inline void
test_main_run_for (guint ms)
{
	gint64 end = g_get_monotonic_time () + ms * G_TIME_SPAN_MILLISECOND;

	while (g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (10000);
		}
	}
}

#endif /* TEST_MAIN_LOOP_H */
