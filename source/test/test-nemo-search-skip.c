/* The search skip list names folders, so an entry covers that folder and what's
 * under it, never a sibling that only starts with the same letters: /dev isn't
 * /devel. The walk is run end to end with a skip entry set, then the shared test
 * is asked directly, Windows' case and slash rules included. The walk also
 * stays off shares it wasn't started on: a link onto one is a hit by name and
 * no more, and a share mounted inside the folder isn't entered. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-search-engine-advanced.h>
#include <libnemo-private/nemo-query.h>
#include <libnemo-private/nemo-share.h>
#ifdef G_OS_WIN32
#include <libnemo-private/nemo-link-win32.h>
#else
#include <unistd.h>
#endif

#include "test-scratch.h"
#include "test-check.h"

static gboolean done;
static GList *found;

static void
hits_added_cb (G_GNUC_UNUSED NemoSearchEngine *engine, GList *hits, G_GNUC_UNUSED gpointer data)
{
	for (GList *l = hits; l != NULL; l = l->next) {
		FileSearchResult *result = l->data;
		found = g_list_prepend (found, g_path_get_basename (result->uri));
		file_search_result_free (result);
	}
}

static void
finished_cb (G_GNUC_UNUSED NemoSearchEngine *engine, G_GNUC_UNUSED gpointer data)
{
	done = TRUE;
}

static gboolean
was_found (const char *name)
{
	for (GList *l = found; l != NULL; l = l->next) {
		if (g_strcmp0 (l->data, name) == 0) {
			return TRUE;
		}
	}

	return FALSE;
}

static void
put (const char *dir, const char *rel)
{
	g_autofree char *path = g_build_filename (dir, rel, NULL);
	g_autofree char *parent = g_path_get_dirname (path);

	g_mkdir_with_parents (parent, 0755);
	if (!g_file_set_contents (path, "x", -1, NULL)) {
		g_printerr ("FAIL: could not write %s\n", path);
		exit (1);
	}
}

/* A recursive name search for "needle" from root, with skip as the whole skip list. */
static gboolean
search (const char *root, const char *const *skip)
{
	NemoSearchEngine *engine;
	NemoQuery *query;
	char *uri;
	int spins = 0;

	nemo_config_set_strv (nemo_search_preferences, NEMO_PREFERENCES_SEARCH_SKIP_FOLDERS, skip);

	g_list_free_full (found, g_free);
	found = NULL;
	done = FALSE;

	engine = nemo_search_engine_advanced_new ();
	g_signal_connect (engine, "hits-added", G_CALLBACK (hits_added_cb), NULL);
	g_signal_connect (engine, "finished", G_CALLBACK (finished_cb), NULL);

	query = nemo_query_new ();
	uri = g_filename_to_uri (root, NULL, NULL);
	nemo_query_set_location (query, uri);
	g_free (uri);
	nemo_query_set_file_pattern (query, "needle");
	nemo_query_set_recurse (query, TRUE);
	nemo_search_engine_set_query (engine, query);
	g_object_unref (query);

	nemo_search_engine_start (engine);

	while (!done && spins++ < 500 * test_slowness ()) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (10000);
	}

	g_object_unref (engine);

	if (!done) {
		g_printerr ("FAIL: search of %s never finished\n", root);
		failures++;
	}

	return done;
}

static void
check_walk (const char *scratch_dir)
{
#ifdef G_OS_WIN32
	g_autofree char *dir = g_canonicalize_filename (scratch_dir, NULL);
#else
	/* The walk compares resolved paths, so the entries have to be resolved too. */
	char *resolved = realpath (scratch_dir, NULL);
	g_autofree char *dir = g_strdup (resolved);
	free (resolved);
#endif
	g_autofree char *proj = g_build_filename (dir, "proj", NULL);
	g_autofree char *build = g_build_filename (proj, "build", NULL);
	g_autofree char *build_slash = g_strconcat (build, G_DIR_SEPARATOR_S, NULL);

	put (dir, "proj/build/needle-built.txt");
	put (dir, "proj/build-tools/needle-tool.txt");
	put (dir, "proj/buildfile-needle.txt");
	put (dir, "proj/node_modules/needle-dep.txt");
	put (dir, "proj/node_modules_old/needle-old.txt");

	const char *by_path[] = { build, NULL };
	if (search (dir, by_path)) {
		check (!was_found ("needle-built.txt"));
		check (was_found ("needle-tool.txt"));
		check (was_found ("buildfile-needle.txt"));
	}

	const char *by_path_slash[] = { build_slash, NULL };
	if (search (dir, by_path_slash)) {
		check (!was_found ("needle-built.txt"));
		check (was_found ("needle-tool.txt"));
	}

	const char *by_name[] = { "node_modules", NULL };
	if (search (dir, by_name)) {
		check (!was_found ("needle-dep.txt"));
		check (was_found ("needle-old.txt"));
	}

	/* An entry over the search root is ignored. */
	if (search (build, by_path)) {
		check (was_found ("needle-built.txt"));
	}
}

/* A junction on Windows, since that needs no rights there. */
static gboolean
make_link (const char *target, const char *path)
{
#ifdef G_OS_WIN32
	GError *error = NULL;

	if (!nemo_win32_link_create (target, path, NULL, NEMO_LINK_JUNCTION, &error)) {
		g_print ("note: no junction here: %s\n", error->message);
		g_clear_error (&error);
		return FALSE;
	}
	return TRUE;
#else
	return symlink (target, path) == 0;
#endif
}

/* Scratch folders stand in for the shares (2026112815520043). */
static void
check_shares (const char *scratch_dir)
{
#ifdef G_OS_WIN32
	g_autofree char *dir = g_canonicalize_filename (scratch_dir, NULL);
#else
	char *resolved = realpath (scratch_dir, NULL);
	g_autofree char *dir = g_strdup (resolved);
#endif
	g_autofree char *work = g_build_filename (dir, "work", NULL);
	g_autofree char *nas = g_build_filename (dir, "nas", NULL);
	g_autofree char *mounted = g_build_filename (work, "mnt", NULL);
	g_autofree char *pics = g_build_filename (nas, "pics", NULL);
	g_autofree char *other = g_build_filename (nas, "other", NULL);
	g_autofree char *to_nas = g_build_filename (work, "to-nas", NULL);
	g_autofree char *needle_link = g_build_filename (work, "needle-link", NULL);
	g_autofree char *back = g_build_filename (pics, "back", NULL);
	const char *roots[] = { nas, mounted, NULL };
	const char *none[] = { NULL };

#ifndef G_OS_WIN32
	free (resolved);
#endif
	put (work, "needle-near.txt");
	put (nas, "pics/needle-far.txt");
	put (nas, "other/needle-other.txt");
	put (mounted, "needle-mounted.txt");
	if (!make_link (pics, to_nas)) {
		return;
	}
	check (make_link (pics, needle_link));
	check (make_link (other, back));
#ifndef G_OS_WIN32
	{
		g_autofree char *hop = g_build_filename (work, "hop", NULL);

		/* A chain: the first link is local, the second leads onto the share. */
		check (symlink ("to-nas", hop) == 0);
	}
#endif

	nemo_share_set_roots_for_test (roots);

	if (search (work, none)) {
		check (was_found ("needle-near.txt"));
		check (was_found ("needle-link"));
		check (!was_found ("needle-far.txt"));
		check (!was_found ("needle-mounted.txt"));
	}

	/* Gone to by hand, a share is walked, a link onto itself included. */
	if (search (pics, none)) {
		check (was_found ("needle-far.txt"));
		check (was_found ("needle-other.txt"));
	}

	if (search (mounted, none)) {
		check (was_found ("needle-mounted.txt"));
	}

	nemo_share_set_roots_for_test (NULL);

	/* A local folder behind a link is still followed. */
	if (search (work, none)) {
		check (was_found ("needle-far.txt"));
		check (was_found ("needle-mounted.txt"));
	}
}

static void
check_rules (void)
{
	check (nemo_search_skip_path_covers ("/dev", "/dev"));
	check (nemo_search_skip_path_covers ("/dev", "/dev/shm"));
	check (nemo_search_skip_path_covers ("/dev/", "/dev/shm"));
	check (nemo_search_skip_path_covers ("/", "/home"));
	check (!nemo_search_skip_path_covers ("/dev", "/devel"));
	check (!nemo_search_skip_path_covers ("/dev", "/devices/x"));
	check (!nemo_search_skip_path_covers ("/dev/shm", "/dev"));
	check (!nemo_search_skip_path_covers ("", "/dev"));
	check (!nemo_search_skip_path_covers ("/dev", NULL));

	check (nemo_search_skip_name_equal (".git", ".git"));
	check (!nemo_search_skip_name_equal (".git", ".github"));

#ifdef G_OS_WIN32
	check (nemo_search_skip_path_covers ("c:/work/BUILD", "C:\\work\\build"));
	check (nemo_search_skip_path_covers ("c:/work/BUILD", "C:\\Work\\Build\\obj"));
	check (nemo_search_skip_path_covers ("C:\\work\\build\\", "c:/work/build/obj"));
	check (!nemo_search_skip_path_covers ("c:/work/build", "C:\\work\\build-tools"));
	check (nemo_search_skip_name_equal (".git", ".GIT"));
#else
	check (!nemo_search_skip_path_covers ("/Dev", "/dev"));
	check (!nemo_search_skip_path_covers ("/dev", "\\dev"));
	check (!nemo_search_skip_name_equal (".git", ".GIT"));
#endif
}

int
main (int argc, char *argv[])
{
	char *scratch = test_scratch_config_home ("nemo-search-skip-home-XXXXXX");
	char *dir;

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	check_rules ();

	dir = test_scratch_dir ("nemo-search-skip-XXXXXX", NULL);
	check_walk (dir);
	g_free (dir);
	dir = test_scratch_dir ("nemo-search-share-XXXXXX", NULL);
	check_shares (dir);

	g_list_free_full (found, g_free);
	g_free (dir);
	g_free (scratch);

	if (failures > 0) {
		return 1;
	}

	g_print ("search exclusions: all checks passed\n");
	return 0;
}
