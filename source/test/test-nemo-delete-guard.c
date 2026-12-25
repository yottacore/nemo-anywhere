/* The delete guard's floor, checked with no display: home, the folders above it
 * and a mount are never removed, a tree removal never walks through a link, and
 * one job can't take most of home. */

#include <config.h>

#include <unistd.h>
#include <sys/stat.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>

#include "libnemo-private/nemo-delete-guard.h"

#include "test-scratch.h"
#include "test-check.h"
#include "test-guard-common.h"

static char *root, *home, *outside;

static void
check_protected (void)
{
	g_autofree char *docs = make_dir (home, "Documents");
	g_autofree char *notes = make_file (home, "notes.txt");
	GStatBuf proc_st, top_st;

	check (protected_path (home));
	check (protected_path (root));
	check (protected_path ("/"));
	check (!protected_path (docs));
	check (!protected_path (notes));

	if (g_lstat ("/proc", &proc_st) == 0 && S_ISDIR (proc_st.st_mode) &&
	    g_stat ("/", &top_st) == 0 && proc_st.st_dev != top_st.st_dev) {
		check (protected_path ("/proc"));
	}
}

/* FALSE when there's no link to check the rest with. */
static gboolean
check_links (void)
{
	g_autofree char *home_link = g_build_filename (root, "home-link", NULL);
	gboolean linked = symlink (home, home_link) == 0;

	check (linked);
	if (!linked) {
		return FALSE;
	}
	check (!protected_path (home_link));
	check (!real_folder (home_link));

	return TRUE;
}

/* What a link inside a removed tree points at stays. */
static void
check_remove_tree (void)
{
	g_autofree char *docs = g_build_filename (home, "Documents", NULL);
	g_autofree char *notes = g_build_filename (home, "notes.txt", NULL);
	g_autofree char *precious = make_file (outside, "precious.txt");
	g_autofree char *tree = make_dir (root, "tree");
	g_autofree char *inner = make_dir (tree, "inner");
	g_autofree char *link = g_build_filename (tree, "link-out", NULL);

	g_free (make_file (inner, "scratch.txt"));
	check (symlink (outside, link) == 0);

	/* What every tree walk asks before going in. */
	check (real_folder (tree));
	check (!real_folder (link));
	check (!real_folder (notes));

	check (removes (tree));
	check (exists (precious));
	check (!exists (tree));

	/* Pointed at home, it removes nothing at all. */
	check (!removes (home));
	check (exists (notes));
	check (exists (docs));
}

/* Goes by how much is in home by now. */
static void
check_sweeps (void)
{
	g_autofree char *home_link = g_build_filename (root, "home-link", NULL);

	/* Eight shown entries in home and 2 hidden ones. */
	make_files (home, "item", 0, 6);
	g_free (make_file (home, ".hidden1"));
	g_free (make_file (home, ".hidden2"));
	check (sweeps (home, "item", 5));
	check (!sweeps (home, "item", 3));
	check (sweeps (home_link, "item", 5));

	make_files (outside, "item", 0, 5);
	check (!sweeps (outside, "item", 5));

	/* Five of 20 isn't most of it. */
	make_files (home, "item", 6, 18);
	check (!sweeps (home, "item", 5));
}

static void
check_must_ask (void)
{
	check (nemo_delete_guard_must_ask (FALSE, 1, 0));
	check (!nemo_delete_guard_must_ask (TRUE, 1, 20));
	check (nemo_delete_guard_must_ask (TRUE, 20, 20));
	check (!nemo_delete_guard_must_ask (TRUE, 500, 0));
}

static void
check_grace (void)
{
	static int ours, other;	/* stand in for 2 windows */
	gint64 now = g_get_monotonic_time ();

	check (nemo_delete_guard_in_grace (now - G_USEC_PER_SEC / 10, now));
	check (!nemo_delete_guard_in_grace (now - G_USEC_PER_SEC * 5, now));
	check (!nemo_delete_guard_in_grace (0, now));

	/* Focus back from another of our windows starts no grace, from the same
	   window or long after it does. */
	check (nemo_delete_guard_handed_back (now - G_USEC_PER_SEC / 10, &other, &ours, now));
	check (!nemo_delete_guard_handed_back (now - G_USEC_PER_SEC / 10, &ours, &ours, now));
	check (!nemo_delete_guard_handed_back (now - G_USEC_PER_SEC * 5, &other, &ours, now));
	check (!nemo_delete_guard_handed_back (0, NULL, &ours, now));
}

int
main (void)
{
	root = test_scratch_dir ("nemo-guard-XXXXXX", NULL);
	home = make_dir (root, "home");
	g_setenv ("HOME", home, TRUE);

	if (g_strcmp0 (g_get_home_dir (), home) != 0) {
		g_printerr ("SKIP: the home folder was read before HOME could be moved\n");
		return 77;
	}
	outside = make_dir (root, "outside");

	check_protected ();
	if (!check_links ()) {
		return 1;
	}
	check_remove_tree ();
	check_sweeps ();
	check_must_ask ();
	check_grace ();

	g_free (outside);
	g_free (home);
	g_free (root);

	return failures == 0 ? 0 : 1;
}
