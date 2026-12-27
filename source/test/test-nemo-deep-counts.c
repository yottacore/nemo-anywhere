/* The folder properties dialog shows folders and files on rows of their own,
 * each with its own hidden count, so the walk has to keep hidden folders and
 * hidden files apart. It used to lump them into one number. A file with 2
 * names has its size counted once, and telling so must not get slower per file
 * as the folder grows (2026112815520070). */

#include <config.h>

#include <stdlib.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#ifdef G_OS_UNIX
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#endif

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-scratch.h"
#include "test-check.h"

static void
put (const char *base, const char *rel, const char *contents)
{
	g_autofree char *path = g_build_filename (base, rel, NULL);

	if (contents == NULL) {
		check (g_mkdir (path, 0755) == 0);
	} else {
		check (g_file_set_contents (path, contents, -1, NULL));
	}
}

typedef struct {
	guint dirs, files, unreadable, hidden_dirs, hidden_files;
	goffset size;
} Counts;

static void
count_folder (const char *path, Counts *counts)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	NemoFile *file = nemo_file_get_by_uri (uri);
	NemoRequestStatus status = NEMO_REQUEST_NOT_STARTED;
	gint64 end;

	*counts = (Counts) { 0 };
	nemo_file_monitor_add (file, &status, NEMO_FILE_ATTRIBUTE_INFO | NEMO_FILE_ATTRIBUTE_DEEP_COUNTS);

	/* Until its info is in, the file isn't known to be a folder and reports
	   zero counts as done. */
	end = test_deadline (10);
	while (!nemo_file_is_directory (file) && g_get_monotonic_time () < end) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
	check (nemo_file_is_directory (file));

	end = test_deadline (20);
	while (g_get_monotonic_time () < end) {
		status = nemo_file_get_deep_counts (file, &counts->dirs, &counts->files, &counts->unreadable,
						    &counts->hidden_dirs, &counts->hidden_files, &counts->size, TRUE);
		if (status == NEMO_REQUEST_DONE) {
			break;
		}
		if (status == NEMO_REQUEST_NOT_STARTED) {
			nemo_file_recompute_deep_counts (file);
		}
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
	check (status == NEMO_REQUEST_DONE);

	nemo_file_monitor_remove (file, &status);
	nemo_file_unref (file);
}

/* Windows gives no inode, so none of this is looked up there. */
#ifdef G_OS_UNIX

static void
check_hard_link (const char *tmp)
{
	g_autofree char *tree = g_build_filename (tmp, "linked", NULL);
	g_autofree char *big = g_build_filename (tree, "big.txt", NULL);
	g_autofree char *again = g_build_filename (tree, "sub", "again.txt", NULL);
	g_autofree char *body = g_strnfill (300000, 'x');
	Counts counts;

	check (g_mkdir (tree, 0755) == 0);
	put (tree, "sub", NULL);
	put (tree, "big.txt", body);
	if (link (big, again) != 0) {
		g_print ("no hard links here, so that part was left out\n");
		return;
	}

	count_folder (tree, &counts);
	check (counts.files == 2);
	check (counts.size >= 300000 && counts.size < 600000);
}

/* What the window's thread spends on each file of a folder of that many, in microseconds. */
static double
cost_per_file (const char *tmp, int count)
{
	g_autofree char *name = g_strdup_printf ("flat-%d", count);
	g_autofree char *folder = g_build_filename (tmp, name, NULL);
	struct timespec before, after;
	Counts counts;
	int i;

	check (g_mkdir (folder, 0755) == 0);
	for (i = 0; i < count; i++) {
		g_autofree char *path = g_strdup_printf ("%s/f%06d", folder, i);
		int fd = g_open (path, O_CREAT | O_WRONLY, 0600);

		check (fd >= 0);
		if (fd >= 0) {
			close (fd);
		}
	}

	clock_gettime (CLOCK_THREAD_CPUTIME_ID, &before);
	count_folder (folder, &counts);
	clock_gettime (CLOCK_THREAD_CPUTIME_ID, &after);
	check (counts.files == (guint) count);

	return ((after.tv_sec - before.tv_sec) * 1e9 + (after.tv_nsec - before.tv_nsec)) / 1000.0 / count;
}

/* The old lookup cost 6 times as much per file at the larger size. */
static void
check_cost (const char *tmp)
{
	double small = cost_per_file (tmp, 4000);
	double large = cost_per_file (tmp, 40000);

	g_print ("%.1f us a file at 4000 files, %.1f at 40000\n", small, large);
	check (!TEST_TIME_BARS_HOLD || large < small * 3);
}

#endif

int
main (int argc, char **argv)
{
	g_autofree char *tree = NULL;
	char *tmp;
	Counts counts;

	tmp = test_scratch_config_home ("nemo-deep-counts-XXXXXX");
	gtk_init_check (&argc, &argv);

	nemo_global_preferences_init ();

	tree = g_build_filename (tmp, "tree", NULL);
	check (g_mkdir (tree, 0755) == 0);
	put (tree, "sub", NULL);
	put (tree, "sub/a.txt", "abc");
	put (tree, "sub/.quiet.txt", "q");
	put (tree, "sub/deeper", NULL);
	put (tree, ".stash", NULL);
	put (tree, ".stash/.inside", NULL);
	put (tree, ".stash/x.txt", "xx");
	put (tree, "b.txt", "hello");

	count_folder (tree, &counts);
	/* The walk goes into a hidden folder too, and what is in there only
	   counts as hidden if it is hidden itself. */
	check (counts.dirs == 2);          /* sub, sub/deeper */
	check (counts.files == 3);         /* sub/a.txt, b.txt, .stash/x.txt */
	check (counts.hidden_dirs == 2);   /* .stash, .stash/.inside */
	check (counts.hidden_files == 1);  /* sub/.quiet.txt */
	check (counts.unreadable == 0);
	check (counts.size >= 3 + 1 + 2 + 5);

#ifdef G_OS_UNIX
	check_hard_link (tmp);
	check_cost (tmp);
#endif

	g_free (tmp);

	if (failures == 0)
		g_print ("nemo-deep-counts: all checks passed\n");

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
