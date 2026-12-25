/* A NemoFile with its attributes read, for a test with no window to do it. */

#ifndef TEST_FILE_H
#define TEST_FILE_H

#include <glib.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>

#include "test-check.h"
#include "test-scratch.h"

/* Waits for the attributes, up to 10 seconds, or more on a slow box, and it's a failure when they don't come. Returns: (transfer full): let go of with test_file_release */
static inline NemoFile *
test_file_loaded (const char *path, NemoFileAttributes attributes)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	NemoFile *file = nemo_file_get_by_uri (uri);
	gint64 end = test_deadline (10);

	nemo_file_monitor_add (file, file, attributes);
	while (!nemo_file_check_if_ready (file, attributes) && g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (1000);
		}
	}
	check (nemo_file_check_if_ready (file, attributes));

	return file;
}

static inline void
test_file_release (NemoFile *file)
{
	nemo_file_monitor_remove (file, file);
	nemo_file_unref (file);
}

#endif /* TEST_FILE_H */
