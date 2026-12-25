/* Where our config directory goes. GLib returns XDG on every platform, which
 * is right on Linux and BSD but puts Windows settings in the local, machine-
 * bound AppData and macOS settings in a hidden dotfile dir. This covers the
 * platform's own path and the one-time move of a directory an older build left
 * behind. Env is set before the first call because both GLib and we cache. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-file-utilities.h>

#include "test-scratch.h"
#include "test-check.h"

static void
write_marker (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	g_mkdir_with_parents (dir, 0755);
	if (!g_file_set_contents (path, "marker", -1, NULL)) {
		g_printerr ("could not write %s - the test cannot mean anything\n", path);
		exit (EXIT_FAILURE);
	}
	g_free (path);
}

static gboolean
has_marker (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);
	gboolean found = g_file_test (path, G_FILE_TEST_IS_REGULAR);

	g_free (path);
	return found;
}

static gboolean
has_file (const char *dir, const char *sub, const char *name)
{
	char *path = g_build_filename (dir, sub, name, NULL);
	gboolean found = g_file_test (path, G_FILE_TEST_IS_REGULAR);

	g_free (path);
	return found;
}

/* Lays out a profile as an older build left it in a folder that is also the data and cache folder. */
static void
write_shared_profile (const char *legacy)
{
	char *searches = g_build_filename (legacy, "searches", NULL);
	char *actions  = g_build_filename (legacy, NEMO_USER_DATA_ACTIONS, NULL);
	char *scripts  = g_build_filename (legacy, NEMO_USER_DATA_SCRIPTS, NULL);
	char *helpers  = g_build_filename (legacy, NEMO_USER_DATA_SEARCH_HELPERS, NULL);
	char *wal      = g_strconcat (NEMO_CACHE_DB_FILE_NAME, "-wal", NULL);

	write_marker (legacy, "settings.shcl");
	write_marker (legacy, "accels");
	write_marker (legacy, "metadata.json");
	write_marker (searches, "s1.savedSearch");
	write_marker (actions, "a.nemo_action");
	write_marker (scripts, "s.sh");
	write_marker (helpers, "h.nemo_search_helper");
	write_marker (legacy, NEMO_CACHE_DB_FILE_NAME);
	write_marker (legacy, wal);

	g_free (wal);
	g_free (helpers);
	g_free (scripts);
	g_free (actions);
	g_free (searches);
}

/* Settings and their kin move. Actions, scripts, search helpers and the file cache stay where the app reads them. */
static void
check_shared_split (const char *legacy, const char *user_dir)
{
	char *wal = g_strconcat (NEMO_CACHE_DB_FILE_NAME, "-wal", NULL);
	char *staging = g_strconcat (user_dir, ".moving", NULL);
	const char *kept[] = { NEMO_USER_DATA_ACTIONS, NEMO_USER_DATA_SCRIPTS, NEMO_USER_DATA_SEARCH_HELPERS };

	check (has_marker (user_dir, "settings.shcl"));
	check (has_marker (user_dir, "accels"));
	check (has_marker (user_dir, "metadata.json"));
	check (has_file (user_dir, "searches", "s1.savedSearch"));
	check (!has_marker (legacy, "settings.shcl"));
	check (!has_marker (legacy, "accels"));

	check (has_file (legacy, NEMO_USER_DATA_ACTIONS, "a.nemo_action"));
	check (has_file (legacy, NEMO_USER_DATA_SCRIPTS, "s.sh"));
	check (has_file (legacy, NEMO_USER_DATA_SEARCH_HELPERS, "h.nemo_search_helper"));
	check (has_marker (legacy, NEMO_CACHE_DB_FILE_NAME));
	check (has_marker (legacy, wal));
	check (!has_marker (user_dir, NEMO_CACHE_DB_FILE_NAME));
	check (!g_file_test (staging, G_FILE_TEST_EXISTS));

	/* Where the app reads each kept folder is where it stayed. */
	for (gsize i = 0; i < G_N_ELEMENTS (kept); i++) {
		char *read_from = nemo_get_user_data_subdir (kept[i]);
		char *stayed = g_build_filename (legacy, kept[i], NULL);

		check (g_strcmp0 (read_from, stayed) == 0);
		check (g_file_test (read_from, G_FILE_TEST_IS_DIR));
		g_free (stayed);
		g_free (read_from);
	}

	g_free (staging);
	g_free (wal);
}

/* The move on its own, on every platform: a shared folder splits, a move that can't start leaves the old folder whole, and a side folder left by a start cut short is finished. */
static void
check_shared_move (const char *sandbox)
{
	char *legacy = g_build_filename (g_get_user_data_dir (), NEMO_APP_SLUG, NULL);
	char *target = g_build_filename (sandbox, "split", NEMO_APP_SLUG, NULL);
	char *staging = g_strconcat (target, ".moving", NULL);

	write_shared_profile (legacy);

	/* A file where the side folder goes stops the move before anything moves. */
	{
		char *parent = g_path_get_dirname (target);

		write_marker (parent, "placeholder");
		g_free (parent);
	}
	check (g_file_set_contents (staging, "in the way", -1, NULL));
	nemo_move_old_config_dir_for_test (legacy, target);
	check (!g_file_test (target, G_FILE_TEST_EXISTS));
	check (has_marker (legacy, "settings.shcl"));
	check (has_marker (legacy, "accels"));
	g_remove (staging);

	nemo_move_old_config_dir_for_test (legacy, target);
	check_shared_split (legacy, target);

	/* A start cut short after the settings file went to the side folder: the next start puts it back and moves it all again. */
	check (test_scratch_remove_tree (target));
	write_marker (staging, "settings.shcl");
	write_marker (staging, "accels");
	nemo_move_old_config_dir_for_test (legacy, target);
	check (has_marker (target, "settings.shcl"));
	check (has_marker (target, "accels"));
	check (!g_file_test (staging, G_FILE_TEST_EXISTS));
	check (!has_marker (legacy, "settings.shcl"));
	check (has_file (legacy, NEMO_USER_DATA_ACTIONS, "a.nemo_action"));

	check (test_scratch_remove_tree (target));
	check (test_scratch_remove_tree (legacy));
	g_free (staging);
	g_free (target);
	g_free (legacy);
}

/* Before the first call: GLib caches its XDG path, and so do we. HOME too, since the macOS root is under it, and the move must not touch a real config folder. */
static void
point_env (const char *sandbox, const char *xdg, const char *roaming)
{
	g_setenv ("XDG_CONFIG_HOME", xdg, TRUE);
	g_setenv ("APPDATA", roaming, TRUE);
	g_setenv ("HOME", sandbox, TRUE);
#if defined(G_OS_WIN32)
	/* GLib's config and data dirs are both local AppData there, and so is our cache root: one folder for all 3. */
	g_setenv ("XDG_DATA_HOME", xdg, TRUE);
	g_setenv ("LOCALAPPDATA", xdg, TRUE);
#else
	{
		char *data = g_build_filename (sandbox, "data", NULL);

		g_setenv ("XDG_DATA_HOME", data, TRUE);
		g_setenv ("XDG_CACHE_HOME", data, TRUE);
		g_free (data);
	}
#endif
}

static void
check_native_root (const char *root, G_GNUC_UNUSED const char *xdg, G_GNUC_UNUSED const char *roaming)
{
	check (root != NULL && *root != '\0');

#if defined(G_OS_WIN32)
	/* Roaming AppData, not the local one GLib hands out - settings are small
	 * and worth following a user between machines. */
	check (g_strcmp0 (root, roaming) == 0);
	check (g_strcmp0 (root, g_get_user_config_dir ()) != 0);
#elif defined(__APPLE__)
	{
		char *support = g_build_filename (g_get_home_dir (), "Library", "Application Support", NULL);

		check (g_strcmp0 (root, support) == 0);
		g_free (support);
	}
#else
	/* Linux and BSD: XDG is the native path, so nothing changes there. */
	check (g_strcmp0 (root, g_get_user_config_dir ()) == 0);
	check (g_strcmp0 (root, xdg) == 0);
#endif
}

/* The XDG location is also the user data dir on Windows, where actions and scripts live. A directory there with no settings file isn't an old config and must stay where it is. */
static void
check_data_folder_stays (const char *legacy, const char *expected)
{
	char *actions = g_build_filename (legacy, "actions", NULL);
	char *user_dir, *moved;

	g_mkdir_with_parents (actions, 0700);
	user_dir = nemo_get_user_directory ();
	moved = g_build_filename (user_dir, "actions", NULL);

	check (g_strcmp0 (user_dir, expected) == 0);
	check (g_file_test (actions, G_FILE_TEST_IS_DIR));
	check (!g_file_test (moved, G_FILE_TEST_EXISTS));

	check (test_scratch_remove_tree (user_dir));
	g_free (user_dir);
	g_free (moved);
	g_free (actions);
}

/* A directory an older build left in the XDG location moves across rather than being ignored, which would read as settings lost. */
static void
check_old_folder_moves (const char *legacy, const char *expected, gboolean same_place)
{
	char *user_dir;

#if defined(G_OS_WIN32)
	write_shared_profile (legacy);
#else
	write_marker (legacy, "settings.shcl");
#endif

	user_dir = nemo_get_user_directory ();

	check (g_strcmp0 (user_dir, expected) == 0);
	check (g_file_test (user_dir, G_FILE_TEST_IS_DIR));
	check (has_marker (user_dir, "settings.shcl"));

	/* On a platform where the 2 are the same place, "moving" it must be a
	 * no-op and not lose the directory it was handed. On Windows the old place is also the data and cache folder, so only the settings leave it. */
	if (same_place) {
		check (g_strcmp0 (user_dir, legacy) == 0);
	} else {
#if defined(G_OS_WIN32)
		check_shared_split (legacy, user_dir);
#else
		check (!g_file_test (legacy, G_FILE_TEST_EXISTS));
#endif
	}

	g_free (user_dir);
}

int
main (void)
{
	char *sandbox, *xdg, *roaming, *legacy, *expected;
	const char *root;
	gboolean same_place;

	sandbox = test_scratch_dir ("nemo-config-root-XXXXXX", NULL);
	g_assert (sandbox != NULL);
	xdg     = g_build_filename (sandbox, "xdg", NULL);
	roaming = g_build_filename (sandbox, "roaming", NULL);
	point_env (sandbox, xdg, roaming);

	root = nemo_get_user_config_root ();
	check_native_root (root, xdg, roaming);

	same_place = g_strcmp0 (root, g_get_user_config_dir ()) == 0;
	legacy = g_build_filename (g_get_user_config_dir (), NEMO_APP_SLUG, NULL);
	expected = g_build_filename (root, NEMO_APP_SLUG, NULL);
	if (!same_place) {
		check_data_folder_stays (legacy, expected);
	}
	check_shared_move (sandbox);
	check_old_folder_moves (legacy, expected, same_place);

	g_free (expected);
	g_free (legacy);
	g_free (roaming);
	g_free (xdg);
	g_free (sandbox);

	if (failures == 0) {
		g_print ("config-root: all checks passed\n");
	}
	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
