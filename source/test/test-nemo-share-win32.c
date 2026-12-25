/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-share-win32.c - what may cost a trip over the network, and a link that leads nowhere.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu).

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; version 2 of the
   License.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public
   License along with this program; if not, write to the
   Free Software Foundation, Inc., 51 Franklin Street, Suite 500,
   Boston, MA 02110-1335, USA.
*/

/* Two ways a folder of links used to stall a listing for minutes on Windows.
 *
 * share: the share check has to decide from the name alone. It is asked for
 * every file on every pass of the async loop, so a lookup that went to the
 * host would cost the very timeout it exists to avoid. A file in a folder on a
 * mapped drive counts, like one on a UNC path. Set
 * NEMO_PROBE_DEAD_SHARE to an unused address on the local subnet to time it
 * against one that doesn't respond.
 *
 * dangling: the listing doesn't follow links, so a junction whose folder is
 * gone is still listed, as a link, and the load finishes. With
 * NEMO_PROBE_DEAD_SHARE set and symlinks allowed, a link to that share is in
 * the folder too, and the listing must not wait on it: following it costs
 * about 20 seconds. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-dir-enum.h>
#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-private.h>
#include <libnemo-private/nemo-link-win32.h>
#include <libnemo-private/nemo-share.h>

#include "test-check.h"
#include "test-file.h"
#include "test-scratch.h"

static gboolean
share_by_uri (const char *uri)
{
	NemoFile *file = nemo_file_get_by_uri (uri);
	gboolean on_share;

	if (file == NULL) {
		g_printerr ("  no NemoFile for %s\n", uri);
		failures++;
		return FALSE;
	}

	on_share = nemo_file_is_on_a_share (file);
	nemo_file_unref (file);
	return on_share;
}

/* A link the way the listing hands it over, with no trip to where it points. */
static gboolean
link_on_share (const char *dir, const char *name, const char *target)
{
	NemoFile *link = test_file_listed (dir, name, G_FILE_TYPE_DIRECTORY, target, FALSE);
	gboolean on_share = nemo_file_is_on_a_share (link);

	nemo_file_unref (link);
	return on_share;
}

static gboolean
file_on_share (const char *dir, const char *name)
{
	NemoFile *file = test_file_listed (dir, name, G_FILE_TYPE_REGULAR, NULL, FALSE);
	gboolean on_share = nemo_file_is_on_a_share (file);

	nemo_file_unref (file);
	return on_share;
}

/* Too quick to have asked the host. */
static gboolean
quick (gint64 started)
{
	return (g_get_monotonic_time () - started) / 1000000.0 < 0.5;
}

/* An address in TEST-NET-1 when no dead one is given. That fails fast
   on its own, so without the variable the timing proves only that the
   result is right. */
static void
check_addresses (const char *dead)
{
	g_autofree char *far = g_build_filename (dead != NULL ? dead : "\\\\192.0.2.1\\share", "deep", "file.txt", NULL);
	g_autoptr (GFile) location = g_file_new_for_path (far);
	g_autofree char *host_uri = g_file_get_uri (location);
	gint64 started;

	g_print ("  far file: %s\n", host_uri);

	started = g_get_monotonic_time ();
	check (share_by_uri (host_uri));
	check (share_by_uri ("file:////192.0.2.1/share/x"));
	g_print ("  two share answers took %.3fs\n", (g_get_monotonic_time () - started) / 1000000.0);
	check (quick (started));

	check (!share_by_uri ("file:///C:/Windows/notepad.exe"));

	/* Commented out 20261005: a folder on a mapped drive now counts as a
	   share, per 20261005 on 2026093010493450, so this was only true while
	   Z: wasn't mapped on the box. The mapped case is check_mapped_folder.
	check (!share_by_uri ("file:///Z:/mapped/file.txt"));
	*/
}

/* The connecting sign names the server, from the path alone. */
static void
check_host_named (void)
{
	g_autoptr (GFile) unc = g_file_new_for_path ("\\\\192.0.2.1\\share\\deep");
	g_autoptr (GFile) local = g_file_new_for_path ("C:\\Windows");
	g_autofree char *host = nemo_share_host_to_reach (unc);
	g_autofree char *none = nemo_share_host_to_reach (local);

	check (g_strcmp0 (host, "192.0.2.1") == 0);
	check (none == NULL);
}

static void
check_links (const char *dir, const char *dead)
{
	gint64 started = g_get_monotonic_time ();

	check (link_on_share (dir, "far-link", dead != NULL ? dead : "\\\\192.0.2.1\\share"));
	check (quick (started));

	/* Reparse targets come back spelled the NT way. */
	check (link_on_share (dir, "nt-link", "\\??\\UNC\\192.0.2.1\\share"));

	check (!link_on_share (dir, "local-link", "C:\\Windows"));
}

/* The listing describes a link as itself here, never following it,
   so it needs no mark: its type is right already. */
static void
check_junction_listed (const char *dir, const char *inside)
{
	g_autofree char *junction = g_build_filename (dir, "into-nas", NULL);
	g_autoptr (GFile) junction_file = g_file_new_for_path (junction);
	g_autoptr (GFileInfo) info = NULL;
	g_autoptr (GError) error = NULL;

	if (!nemo_win32_link_create (inside, junction, NULL, NEMO_LINK_JUNCTION, &error)) {
		g_print ("  note: no junction here: %s\n", error->message);
		return;
	}
	info = nemo_query_listing_info (junction_file, "standard::*", FALSE, NULL, NULL);
	check (info != NULL && g_file_info_get_is_symlink (info) &&
	       nemo_dir_enum_file_type (info) == G_FILE_TYPE_DIRECTORY &&
	       !g_file_info_get_attribute_boolean (info, NEMO_FILE_ATTRIBUTE_LINK_UNFOLLOWED));
}

/* A folder standing in for a mapped drive. A link onto it from here is
   on a share, and so is anything inside it. A link from inside it to
   elsewhere on it still doesn't leave for a share. */
static void
check_mapped_folder (const char *dir)
{
	g_autofree char *nas = g_build_filename (dir, "nas", NULL);
	g_autofree char *inside = g_build_filename (nas, "inside", NULL);
	g_autofree char *beside = g_build_filename (nas, "beside", NULL);
	/* An absolute path that climbs back onto it, as the archive scan
	   asks after each hop of a link. */
	g_autofree char *climb = g_build_filename (dir, "elsewhere", "..", "nas", "beside", NULL);
	const char *roots[] = { nas, NULL };
	gint64 started;

	g_mkdir_with_parents (inside, 0700);
	nemo_share_set_roots_for_test (roots);

	check (link_on_share (dir, "to-nas", beside));

	/* Commented out 20261005: a folder on a mapped drive now counts as a
	   share, per 20261005 on 2026093010493450, so a file there is
	   on it whatever it points at.
	check (!link_on_share (inside, "within-nas", beside));
	*/
	check (link_on_share (inside, "within-nas", beside));
	check (!nemo_share_link_leaves_for_a_share (inside, beside));

	check (link_on_share (dir, "nas-rel", "nas\\beside"));

	check (nemo_share_link_leaves_for_a_share (dir, climb));
	check (!nemo_share_link_leaves_for_a_share (inside, climb));

	/* Anything in a folder on it, the same as a UNC path. */
	started = g_get_monotonic_time ();
	check (file_on_share (inside, "plain.txt"));
	check (!file_on_share (dir, "home.txt"));
	check (quick (started));

	check_junction_listed (dir, inside);

	nemo_share_set_roots_for_test (NULL);
}

static void
run_share (const char *dead)
{
	g_autofree char *dir = test_scratch_dir ("nemo-share-XXXXXX", NULL);

	g_assert (dir != NULL);
	check_addresses (dead);
	check_host_named ();
	check_links (dir, dead);
	check_mapped_folder (dir);
}

static void
check_listed (NemoDirectory *directory, gboolean with_share)
{
	GList *files = nemo_directory_get_file_list (directory);
	NemoFile *file = test_file_named (files, "to-gone");

	check (test_file_named (files, "kept") != NULL);
	if (with_share) {
		check (test_file_named (files, "to-share") != NULL);
	}

	check (file != NULL);
	if (file != NULL) {
		g_autofree char *type = nemo_file_get_type_as_string (file);

		check (nemo_file_is_symbolic_link (file));
		check (!nemo_file_is_gone (file));
		g_print ("  to-gone reads as '%s'\n", type ? type : "(null)");
	}
	nemo_file_list_free (files);
}

/* Ends the run with a skip where there's no junction to be had. */
static void
run_dangling (const char *dead)
{
	g_autofree char *dir = test_scratch_dir ("nemo-dangling-XXXXXX", NULL);
	g_autofree char *gone = g_build_filename (dir, "gone", NULL);
	g_autofree char *kept = g_build_filename (dir, "kept", NULL);
	g_autofree char *link = g_build_filename (dir, "to-gone", NULL);
	g_autofree char *share_link = g_build_filename (dir, "to-share", NULL);
	g_autoptr (GError) error = NULL;
	gboolean with_share = FALSE;
	NemoDirectory *directory;
	gint64 started;
	double seconds;

	g_assert (dir != NULL);
	g_mkdir (gone, 0755);
	g_mkdir (kept, 0755);

	if (!nemo_win32_link_create (gone, link, NULL, NEMO_LINK_JUNCTION, &error)) {
		g_print ("SKIP: no junction here: %s\n", error->message);
		exit (77);
	}
	check (g_rmdir (gone) == 0);

	if (dead != NULL) {
		with_share = nemo_win32_link_create (dead, share_link, NULL, NEMO_LINK_DIR_SYMLINK, &error);
		if (!with_share) {
			g_print ("  note: no link to the dead share: %s\n", error->message);
		}
	}

	started = g_get_monotonic_time ();
	directory = test_directory_loaded (dir, NEMO_FILE_ATTRIBUTES_FOR_ICON | NEMO_FILE_ATTRIBUTE_INFO | NEMO_FILE_ATTRIBUTE_LINK_INFO);
	seconds = (g_get_monotonic_time () - started) / 1000000.0;
	g_print ("  listing took %.2fs\n", seconds);
	check (seconds < 5.0);

	check_listed (directory, with_share);
	test_directory_release (directory);
}

int
main (int argc, char *argv[])
{
	const char *mode = argc > 1 ? argv[1] : "";
	const char *dead = g_getenv ("NEMO_PROBE_DEAD_SHARE");

	gtk_init_check (&argc, &argv);

	if (strcmp (mode, "share") == 0) {
		run_share (dead);
	} else if (strcmp (mode, "dangling") == 0) {
		run_dangling (dead);
	} else {
		g_printerr ("usage: %s share|dangling\n", argv[0]);
		return EXIT_FAILURE;
	}

	if (failures > 0) {
		return EXIT_FAILURE;
	}
	g_print ("%s: all checks passed\n", mode);
	return EXIT_SUCCESS;
}
