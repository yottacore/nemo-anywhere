/* Listing a plain folder shouldn't log anything at critical or warning level.
 * A file's name isn't filled in until late in the same update that first
 * applies its info, so anything reading the name earlier - the drive-root
 * naming did - builds a location out of NULL and gets a critical per file. */

#include <config.h>

#include <stdlib.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>

#include "test-scratch.h"
#include "test-check.h"

static int logged = 0;

static GLogWriterOutput
counting_writer (GLogLevelFlags   level,
		 const GLogField *fields,
		 gsize            n_fields,
		 gpointer         user_data)
{
	gsize i;

	if (level & (G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING)) {
		logged++;
		for (i = 0; i < n_fields; i++) {
			if (g_strcmp0 (fields[i].key, "MESSAGE") == 0) {
				g_printerr ("  logged: %s\n", (const char *) fields[i].value);
			}
		}
	}

	return g_log_writer_default (level, fields, n_fields, user_data);
}

/* Zero until the listing is in, then its length with 1 added. */
static guint listed;

static void
directory_ready (G_GNUC_UNUSED NemoDirectory *directory, GList *files, G_GNUC_UNUSED gpointer callback_data)
{
	listed = g_list_length (files) + 1;
}

/* How many files are in path, once it's listed, or -1 after that many seconds, which is a failure. So is anything logged on the way. */
static int
list_folder (const char *path, guint seconds)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	NemoDirectory *directory = nemo_directory_get_by_uri (uri);
	gint64 end = test_deadline (seconds);

	g_assert_nonnull (directory);
	listed = 0;
	nemo_directory_call_when_ready (directory, NEMO_FILE_ATTRIBUTE_INFO, TRUE, directory_ready, NULL);
	while (listed == 0 && g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (1000);
		}
	}
	if (listed == 0) {
		g_printerr ("FAIL %s never became ready\n", path);
		failures++;
	}
	check (logged == 0);
	nemo_directory_unref (directory);

	return (int) listed - 1;
}

int
main (int argc, char **argv)
{
	/* the directory engine reads prefs, and a run by hand mustn't read the real ones */
	char *config_home = test_scratch_config_home ("nemo-dirload-home-XXXXXX");
	char *tmp;
	int i;

	/* With no monitor GDK logs criticals of its own, which this would count. */
	if (gtk_init_check (&argc, &argv) &&
	    gdk_display_get_n_monitors (gdk_display_get_default ()) == 0) {
		g_print ("SKIP: no monitor\n");
		g_free (config_home);
		return 77;
	}

	tmp = test_scratch_dir ("nemo-dirload-XXXXXX", NULL);
	if (tmp == NULL) {
		g_printerr ("FAIL could not make a temp dir\n");
		return EXIT_FAILURE;
	}
	for (i = 0; i < 8; i++) {
		char *path = g_strdup_printf ("%s/file-%d.txt", tmp, i);
		check (g_file_set_contents (path, "x\n", 2, NULL));
		g_free (path);
	}

	/* Installed after the temp files, so nothing before the listing counts.
	   Glib only allows this once, so there is no putting it back afterwards. */
	g_log_set_writer_func (counting_writer, NULL, NULL);

	check (list_folder (tmp, 20) == 8);

#ifdef G_OS_WIN32
	/* A drive root has entries Windows won't stat, such as the page and swap
	   files, and their info comes back with no type on it at all. */
	{
		g_autofree char *root = g_strndup (tmp, 3);   /* "C:/" */

		list_folder (root, 30);
	}
#endif

	g_free (tmp);
	g_free (config_home);

	if (failures == 0)
		g_print ("nemo-directory-load-clean: all checks passed\n");

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
