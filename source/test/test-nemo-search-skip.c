/* The search skip list names folders, so an entry covers that folder and what's
 * under it, never a sibling that only starts with the same letters: /dev isn't
 * /devel. The walk is run end to end with a skip entry set, then the shared test
 * is asked directly, Windows' case and slash rules included. The walk also
 * stays off shares it wasn't started on: a link onto one is a hit by name and
 * no more, and a share mounted inside the folder isn't entered. */

#include <config.h>

#include <stdlib.h>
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

#include "test-check.h"
#include "test-scratch.h"
#include "test-search.h"

static void
put (const char *dir, const char *rel)
{
	g_autofree char *path = g_build_filename (dir, rel, NULL);
	g_autofree char *parent = g_path_get_dirname (path);

	g_mkdir_with_parents (parent, 0755);
	if (!g_file_set_contents (path, "x", -1, NULL)) {
		g_printerr ("FAIL: couldn't write %s\n", path);
		exit (1);
	}
}

/* A recursive name search for "needle" from root, with skip as the whole skip list. */
static char **
search (const char *root, const char *const *skip)
{
	NemoQuery *query = test_search_query (root);

	nemo_config_set_strv (nemo_search_preferences, NEMO_PREFERENCES_SEARCH_SKIP_FOLDERS, skip);
	nemo_query_set_file_pattern (query, "needle");
	nemo_query_set_recurse (query, TRUE);

	return test_search_run (nemo_search_engine_advanced_new (), query, 20);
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
	const char *by_path_slash[] = { build_slash, NULL };
	const char *by_name[] = { "node_modules", NULL };

	g_auto (GStrv) without_build = search (dir, by_path);
	check (!test_search_found (without_build, "needle-built.txt"));
	check (test_search_found (without_build, "needle-tool.txt"));
	check (test_search_found (without_build, "buildfile-needle.txt"));

	g_auto (GStrv) without_build_slash = search (dir, by_path_slash);
	check (!test_search_found (without_build_slash, "needle-built.txt"));
	check (test_search_found (without_build_slash, "needle-tool.txt"));

	g_auto (GStrv) without_name = search (dir, by_name);
	check (!test_search_found (without_name, "needle-dep.txt"));
	check (test_search_found (without_name, "needle-old.txt"));

	/* An entry over the search root is ignored. */
	g_auto (GStrv) from_build = search (build, by_path);
	check (test_search_found (from_build, "needle-built.txt"));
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

	g_auto (GStrv) from_work = search (work, none);
	check (test_search_found (from_work, "needle-near.txt"));
	check (test_search_found (from_work, "needle-link"));
	check (!test_search_found (from_work, "needle-far.txt"));
	check (!test_search_found (from_work, "needle-mounted.txt"));

	/* Gone to by hand, a share is walked, a link onto itself included. */
	g_auto (GStrv) from_share = search (pics, none);
	check (test_search_found (from_share, "needle-far.txt"));
	check (test_search_found (from_share, "needle-other.txt"));

	g_auto (GStrv) from_mount = search (mounted, none);
	check (test_search_found (from_mount, "needle-mounted.txt"));

	nemo_share_set_roots_for_test (NULL);

	/* A local folder behind a link is still followed. */
	g_auto (GStrv) all_local = search (work, none);
	check (test_search_found (all_local, "needle-far.txt"));
	check (test_search_found (all_local, "needle-mounted.txt"));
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

	g_free (dir);
	g_free (scratch);

	if (failures > 0) {
		return 1;
	}

	g_print ("search exclusions: all checks passed\n");
	return 0;
}
