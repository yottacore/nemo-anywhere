/* Pin File stores the pin, the file says it's pinned right away and after its
 * info reloads, and it sorts first. Unpin takes the key out again. A metadata
 * write also has to update the kept favorite answer. */

#include <config.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-metadata.h>
#include <libnemo-private/nemo-metadata-store.h>

#include "test-scratch.h"
#include "test-check.h"

static gboolean ready_flag;

static void
ready_cb (G_GNUC_UNUSED NemoFile *file, G_GNUC_UNUSED gpointer data)
{
	ready_flag = TRUE;
}

/* What a folder reload does to the file: its info is read again, and the kept pin and favorite answers with it. */
static void
reload (NemoFile *file)
{
	ready_flag = FALSE;
	nemo_file_invalidate_attributes (file, NEMO_FILE_ATTRIBUTE_INFO);
	nemo_file_call_when_ready (file, NEMO_FILE_ATTRIBUTE_INFO, ready_cb, NULL);
	while (!ready_flag) {
		g_main_context_iteration (NULL, TRUE);
	}
}

static NemoFile *
make_file (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);
	char *uri;
	NemoFile *file;

	check (g_file_set_contents (path, name, -1, NULL));
	uri = g_filename_to_uri (path, NULL, NULL);
	file = nemo_file_get_by_uri (uri);
	reload (file);
	g_free (uri);
	g_free (path);
	return file;
}

static gboolean
stored_is (NemoFile *file, const char *key, const char *expected)
{
	char *uri = nemo_file_get_uri (file);
	char *value = nemo_metadata_store_get_string (uri, key);
	gboolean same = g_strcmp0 (value, expected) == 0;

	if (!same) {
		g_printerr ("  %s stored %s, wanted %s\n", key, value ? value : "(none)", expected ? expected : "(none)");
	}
	g_free (value);
	g_free (uri);
	return same;
}

static int
by_name (NemoFile *first, NemoFile *second)
{
	return nemo_file_compare_for_sort (first, second, NEMO_FILE_SORT_BY_DISPLAY_NAME, FALSE, FALSE, FALSE, NULL);
}

int
main (int argc, char *argv[])
{
	char *dir, *scratch_config, *top;
	NemoFile *a, *b;
	gboolean favorite;

	dir = test_scratch_dir ("nemo-pinfile-XXXXXX", NULL);
	g_assert (dir != NULL);

	scratch_config = g_build_filename (dir, "config", NULL);
	g_mkdir_with_parents (scratch_config, 0700);
	test_scratch_point_config_at (scratch_config);

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	top = g_build_filename (dir, "top", NULL);
	g_mkdir_with_parents (top, 0700);
	a = make_file (top, "a.txt");
	b = make_file (top, "b.txt");

	check (!nemo_file_get_pinning (b));
	check (by_name (a, b) < 0);

	/* Pin */
	nemo_file_set_pinning (b, TRUE);
	check (stored_is (b, NEMO_METADATA_KEY_PINNED, "true"));
	check (nemo_file_get_pinning (b));
	check (by_name (b, a) < 0);
	reload (b);
	check (nemo_file_get_pinning (b));
	check (by_name (b, a) < 0);

	/* Unpin leaves nothing behind, since not pinned is the default */
	nemo_file_set_pinning (b, FALSE);
	check (stored_is (b, NEMO_METADATA_KEY_PINNED, NULL));
	check (!nemo_file_get_pinning (b));
	check (by_name (a, b) < 0);
	reload (b);
	check (!nemo_file_get_pinning (b));

	/* The favorite answer is kept the same way, so a write has to update it too. */
	check (!nemo_file_get_is_favorite (a));
	nemo_file_set_boolean_metadata (a, NEMO_METADATA_KEY_FAVORITE, FALSE, TRUE);
	favorite = nemo_file_get_is_favorite (a);
	check (favorite);
	nemo_file_set_boolean_metadata (a, NEMO_METADATA_KEY_FAVORITE, FALSE, FALSE);
	check (!nemo_file_get_is_favorite (a));

	nemo_metadata_store_flush ();
	nemo_file_unref (a);
	nemo_file_unref (b);
	g_free (top);
	g_free (scratch_config);
	g_free (dir);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return 1;
	}

	return 0;
}
