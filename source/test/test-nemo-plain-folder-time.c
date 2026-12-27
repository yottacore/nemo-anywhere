/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-plain-folder-time.c - a big folder with no pictures costs about the same for each file as a small one.

*/

/* Each file's finished check used to look through the whole work queue for a picture to look up, so 40,000 text files kept the window's thread busy for 47 s (2026112815520071). */

#include <config.h>

#include <fcntl.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-file.h"
#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"

/* What finish_loading in nemo-view.c asks for. */
#define VIEW_ATTRIBUTES (NEMO_FILE_ATTRIBUTES_FOR_ICON | NEMO_FILE_ATTRIBUTE_DIRECTORY_ITEM_COUNT | NEMO_FILE_ATTRIBUTE_MOUNT | NEMO_FILE_ATTRIBUTE_EXTENSION_INFO | NEMO_FILE_ATTRIBUTE_FAVORITE_CHECK)

static void
make_plain_files (const char *folder, int count)
{
	int i;

	check (g_mkdir (folder, 0755) == 0);
	for (i = 0; i < count; i++) {
		g_autofree char *path = g_strdup_printf ("%s/f%06d.txt", folder, i);
		int fd = g_open (path, O_CREAT | O_WRONLY, 0600);

		check (fd >= 0);
		if (fd >= 0) {
			close (fd);
		}
	}
}

static gboolean
low_priority_turn (gpointer data)
{
	*(gboolean *) data = TRUE;

	return G_SOURCE_REMOVE;
}

/* What the window's thread spends on each file of a folder of that many, in microseconds, until low-priority work gets a turn. */
static double
cost_per_file (const char *tmp, int count)
{
	g_autofree char *name = g_strdup_printf ("plain-%d", count);
	g_autofree char *folder = g_build_filename (tmp, name, NULL);
	g_autofree char *uri = g_filename_to_uri (folder, NULL, NULL);
	g_autofree char *last_uri = g_strdup_printf ("%s/f%06d.txt", uri, count - 1);
	struct timespec before, after;
	gboolean turn = FALSE;
	NemoDirectory *directory;
	NemoFile *last;

	make_plain_files (folder, count);
	/* Listed first, since the view is busy adding rows while a folder lists and the files pile up on the queue. */
	directory = test_directory_loaded (folder, NEMO_FILE_ATTRIBUTE_INFO);

	clock_gettime (CLOCK_THREAD_CPUTIME_ID, &before);
	nemo_directory_file_monitor_add (directory, &turn, TRUE, VIEW_ATTRIBUTES, NULL, NULL);
	g_idle_add_full (G_PRIORITY_LOW, low_priority_turn, &turn, NULL);
	test_main_wait (&turn, 100, "the work on each file");
	clock_gettime (CLOCK_THREAD_CPUTIME_ID, &after);

	/* Or the turn came before the work was done, and the time means nothing. */
	last = nemo_file_get_by_uri (last_uri);
	check (nemo_file_check_if_ready (last, VIEW_ATTRIBUTES));
	nemo_file_unref (last);

	nemo_directory_file_monitor_remove (directory, &turn);
	test_directory_release (directory);

	return ((double) (after.tv_sec - before.tv_sec) * 1e9 + (double) (after.tv_nsec - before.tv_nsec)) / 1000.0 / count;
}

int
main (int argc, char **argv)
{
	g_autofree char *tmp = NULL;
	double small, large;

	/* before GTK, which reads its settings through the cached config dir */
	tmp = test_scratch_config_home ("nemo-plain-folder-time-XXXXXX");
	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	small = cost_per_file (tmp, 4000);
	large = cost_per_file (tmp, 30000);

	g_print ("%.1f us a file at 4000 files, %.1f at 30000\n", small, large);
	check (!TEST_TIME_BARS_HOLD || large < small * 3);

	if (failures == 0) {
		g_print ("nemo-plain-folder-time: all checks passed\n");
	}

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
