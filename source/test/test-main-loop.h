/* The main loop with a deadline, for a job that ends it with gtk_main_quit. Without one, a hang sits in the suite until meson's own timeout. */

#ifndef TEST_MAIN_LOOP_H
#define TEST_MAIN_LOOP_H

#include <gtk/gtk.h>

#include "test-check.h"
#include "test-scratch.h"

/* Clears the caller's id, since a source that ran is gone and removing it again is a critical. */
static gboolean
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

#endif /* TEST_MAIN_LOOP_H */
