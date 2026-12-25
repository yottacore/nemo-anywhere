/* Which properties window a selection gets on Windows. The shell's own sheet
 * only knows real paths that share one folder, so everything else has to fall
 * back to ours - and falling back silently is the failure that matters, because
 * it reads as the Properties item doing nothing at all. Windows-only. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-file.h>

#include "nemo-properties-win32.h"

#include "test-scratch.h"
#include "test-check.h"

/* For a selection of one file, or 2. */
static gboolean
can_show (const char *first, const char *second)
{
	const char *paths[] = { first, second };
	GList *files = NULL;
	gboolean can;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (paths) && paths[i] != NULL; i++) {
		GFile *location = g_file_new_for_path (paths[i]);

		files = g_list_append (files, nemo_file_get (location));
		g_object_unref (location);
	}
	can = nemo_properties_win32_can_show (files);
	nemo_file_list_free (files);

	return can;
}

static gboolean
can_show_uri (const char *uri)
{
	GList *files = g_list_append (NULL, nemo_file_get_by_uri (uri));
	gboolean can = nemo_properties_win32_can_show (files);

	nemo_file_list_free (files);

	return can;
}

static char *
write_file (const char *dir,
	    const char *name)
{
	char *path = g_build_filename (dir, name, NULL);
	gboolean written = g_file_set_contents (path, "x", 1, NULL);

	check (written);

	return path;
}

int
main (void)
{
	g_autofree char *root = test_scratch_dir ("nemo-props-XXXXXX", NULL);
	g_autofree char *nest = NULL;
	g_autofree char *alpha = NULL;
	g_autofree char *beta = NULL;
	g_autofree char *deep = NULL;
	g_autofree char *missing = NULL;

	g_assert (root != NULL);

	nest = g_build_filename (root, "nest", NULL);
	g_mkdir_with_parents (nest, 0755);

	alpha = write_file (root, "alpha.txt");
	beta = write_file (root, "beta.txt");
	deep = write_file (nest, "gamma.txt");
	missing = g_build_filename (root, "never-written.txt", NULL);

	/* One real file is the ordinary case, and the whole point of the item. */
	check (can_show (alpha, NULL));

	/* Several, as long as they're all in one folder, since the shell's multi-item sheet only takes that. */
	check (can_show (alpha, beta));

	/* A folder is an object like any other. */
	check (can_show (nest, NULL));

	/* Two folders deep is where a search result set sits, and the sheet can't show it - ours has to. */
	check (!can_show (alpha, deep));

	/* Gone between the click and the sheet: ours reports it, the shell would refuse from a worker thread with nowhere to say so. */
	check (!can_show (missing, NULL));

	/* Virtual locations have no path at all. */
	check (!can_show_uri ("trash:///"));
	check (!can_show_uri ("network:///"));

	/* Nothing selected isn't something to hand the shell either. */
	check (!nemo_properties_win32_can_show (NULL));

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");

	return EXIT_SUCCESS;
}
