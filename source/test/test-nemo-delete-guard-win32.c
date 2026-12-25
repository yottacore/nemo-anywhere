/* The delete guard on Windows: home, the folders above it and a drive root are
 * never removed, however the path is spelled, and one job can't take most of
 * home. Case, slashes, a short 8.3 name and a junction on the way all count. */

#include <config.h>

#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>

#include <windows.h>

#include <libnemo-private/nemo-delete-guard.h>
#include <libnemo-private/nemo-link-win32.h>

#include "test-scratch.h"
#include "test-check.h"
#include "test-guard-common.h"

/* GetShortPathNameW with FALSE, or the long one with TRUE. */
static char *
respell (const char *path, gboolean long_form)
{
	gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);
	WCHAR buf[MAX_PATH];
	DWORD len = 0;
	char *spelled = NULL;

	if (wide != NULL) {
		len = long_form ? GetLongPathNameW ((LPCWSTR) wide, buf, G_N_ELEMENTS (buf))
				: GetShortPathNameW ((LPCWSTR) wide, buf, G_N_ELEMENTS (buf));
	}
	if (len > 0 && len < G_N_ELEMENTS (buf)) {
		spelled = g_utf16_to_utf8 ((gunichar2 *) buf, len, NULL, NULL, NULL);
	}

	g_free (wide);
	return spelled != NULL ? spelled : g_strdup (path);
}

static char *root, *home, *outside;

static void
check_protected (void)
{
	g_autofree char *docs = make_dir (home, "Documents");
	g_autofree char *notes = make_file (home, "notes.txt");
	g_autofree char *upper = g_utf8_strup (home, -1);
	g_autofree char *slashed = g_strdelimit (g_strdup (home), "\\", '/');
	g_autofree char *dotted = g_build_filename (home, "..", "home", NULL);
	g_autofree char *short_home = respell (home, FALSE);

	check (protected_path (home));
	check (protected_path (root));
	check (protected_path (upper));
	check (protected_path (slashed));
	check (protected_path (dotted));

	if (g_ascii_isalpha (home[0]) && home[1] == ':') {
		const char drive[] = { home[0], ':', '\\', '\0' };

		check (protected_path (drive));
	}

	check (!protected_path (docs));
	check (!protected_path (notes));

	if (g_ascii_strcasecmp (short_home, home) == 0) {
		g_print ("SKIP short names: none are made on this volume\n");
	} else {
		check (protected_path (short_home));
	}
}

/* A junction is a link, and never home itself. A path through one can be. FALSE with no junctions here. */
static gboolean
check_links (void)
{
	g_autofree char *up = g_build_filename (root, "up", NULL);
	g_autofree char *through = g_build_filename (up, "home", NULL);
	g_autofree char *docs = g_build_filename (through, "Documents", NULL);

	if (!nemo_win32_link_create (root, up, NULL, NEMO_LINK_JUNCTION, NULL)) {
		return FALSE;
	}
	check (!protected_path (up));
	check (protected_path (through));
	check (!protected_path (docs));

	return TRUE;
}

/* What a junction inside a removed tree points at stays. */
static void
check_remove_tree (void)
{
	g_autofree char *docs = g_build_filename (home, "Documents", NULL);
	g_autofree char *notes = g_build_filename (home, "notes.txt", NULL);
	g_autofree char *up = g_build_filename (root, "up", NULL);
	g_autofree char *through = g_build_filename (up, "home", NULL);
	g_autofree char *precious = make_file (outside, "precious.txt");
	g_autofree char *tree = make_dir (root, "tree");
	g_autofree char *inner = make_dir (tree, "inner");
	g_autofree char *link = g_build_filename (tree, "link-out", NULL);

	g_free (make_file (inner, "scratch.txt"));
	check (nemo_win32_link_create (outside, link, NULL, NEMO_LINK_JUNCTION, NULL));

	/* What every tree walk asks before going in. GIO calls both of the links
	   here a folder. */
	check (real_folder (tree));
	check (!real_folder (link));
	check (!real_folder (up));
	check (!real_folder (precious));

	check (removes (tree));
	check (exists (precious));
	check (!exists (tree));

	check (!removes (home));
	check (!removes (through));
	check (exists (notes));
	check (exists (docs));
}

/* Goes by how much is in home, so it's last. */
static void
check_sweeps (void)
{
	g_autofree char *upper = g_utf8_strup (home, -1);
	g_autofree char *through = g_build_filename (root, "up", "home", NULL);
	g_autofree char *short_home = respell (home, FALSE);
	g_autofree char *alias = g_build_filename (root, "alias", NULL);

	/* Eight entries in home: Documents, notes.txt and 6 items. */
	make_files (home, "item", 0, 6);
	check (sweeps (home, "item", 5));
	check (!sweeps (home, "item", 3));
	check (sweeps (upper, "item", 5));
	check (sweeps (through, "item", 5));
	if (g_ascii_strcasecmp (short_home, home) != 0) {
		check (sweeps (short_home, "item", 5));
	}

	check (nemo_win32_link_create (home, alias, NULL, NEMO_LINK_JUNCTION, NULL));
	check (sweeps (alias, "item", 5));

	make_files (outside, "item", 0, 5);
	check (!sweeps (outside, "item", 5));

	/* Five of 20 isn't most of it. */
	make_files (home, "item", 6, 18);
	check (!sweeps (home, "item", 5));
}

int
main (void)
{
	g_autofree char *made = test_scratch_dir ("nemo-guard-XXXXXX", NULL);

	/* TEMP is sometimes the short spelling, which would hide the 8.3 case. */
	root = respell (made, TRUE);
	home = make_dir (root, "home");
	g_assert (home != NULL);
	g_setenv ("HOME", home, TRUE);

	if (g_strcmp0 (g_get_home_dir (), home) != 0) {
		g_printerr ("SKIP: the home folder was read before HOME could be moved\n");
		return 77;
	}
	outside = make_dir (root, "outside");

	check_protected ();
	if (!check_links ()) {
		g_printerr ("SKIP: no junctions on this volume\n");
		return failures > 0 ? 1 : 77;
	}
	check_remove_tree ();
	check_sweeps ();

	g_free (outside);
	g_free (home);
	g_free (root);

	return failures == 0 ? 0 : 1;
}
