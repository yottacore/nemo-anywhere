/* Exercises the Recycle Bin trash:/// backend end to end: enumeration with trash
 * attributes, per-item delete, and restore via move, including metadata-sibling
 * cleanup in the XDG trash wine maps the bin onto. Windows-only.
 *
 * The seeded cases need wine, since they write straight into that XDG trash. The
 * rest recycle files of their own through the shell, so they run on either, and a
 * native run is where the recycle-bin behavior is observable: a listed
 * name that keeps its extension, an original location worth restoring to, a 64-bit
 * deletion timestamp, and a uri from outside the bin being refused. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include <windows.h>
#include <shellapi.h>

#include <libnemo-private/nemo-link-win32.h>
#include <libnemo-private/nemo-trash-win32.h>
#include "test-check.h"

/* Cleared only when the shell bin itself couldn't be worked, so a run that
 * proved nothing is reported as a skip rather than a pass. */
static gboolean real_bin_ran = FALSE;

static char *trash_files_dir;
static char *trash_info_dir;

/* In every name and marker a case recycles, so an item an earlier run left in
 * the bin is never taken for this run's own. Purging that one is a delete
 * outside the test, which the fence refuses. Fixed width, so the size check
 * in the bin scan can't tell 2 runs apart either. */
static char run_tag[25];

static void
make_tag (char tag[sizeof run_tag])
{
	g_snprintf (tag, sizeof run_tag, "%016llx%08x",
		    (unsigned long long) g_get_real_time (), g_random_int ());
}

/* The tag goes before the first dot, so "report.2026.txt" keeps its form. */
static char *
tagged (const char *name)
{
	const char *dot = strchr (name, '.');

	if (dot == NULL) {
		return g_strconcat (name, "-", run_tag, NULL);
	}
	return g_strdup_printf ("%.*s-%s%s", (int) (dot - name), name, run_tag, dot);
}

static char *
fresh_marker (const char *tag)
{
	return g_strconcat ("nemoverify-fresh-parent-marker-", tag, NULL);
}

/* A fixture that quietly failed to be written would make every check after it
 * meaningless, so say so instead. */
static void
write_fixture (const char *path, const char *contents)
{
	if (!g_file_set_contents (path, contents, -1, NULL)) {
		g_printerr ("FAIL could not write %s\n", path);
		failures++;
	}
}

static void
seed_item (const char *name, const char *content)
{
	char *path, *info_path, *info_content;

	path = g_build_filename (trash_files_dir, name, NULL);
	write_fixture (path, content);
	g_free (path);

	info_path = g_strdup_printf ("%s%c%s.trashinfo",
				     trash_info_dir, G_DIR_SEPARATOR, name);
	info_content = g_strdup_printf ("[Trash Info]\nPath=/root/%s\nDeletionDate=2026-07-20T10:00:00\n",
					name);
	write_fixture (info_path, info_content);
	g_free (info_content);
	g_free (info_path);
}

static gboolean
item_seeded_exists (const char *name)
{
	char *path;
	gboolean exists;

	path = g_build_filename (trash_files_dir, name, NULL);
	exists = g_file_test (path, G_FILE_TEST_EXISTS);
	g_free (path);
	return exists;
}

static gboolean
trashinfo_exists (const char *name)
{
	char *path;
	gboolean exists;

	path = g_strdup_printf ("%s%c%s.trashinfo",
				trash_info_dir, G_DIR_SEPARATOR, name);
	exists = g_file_test (path, G_FILE_TEST_EXISTS);
	g_free (path);
	return exists;
}

/* find an item by display name; returns its trash uri or NULL */
static char *
find_item_uri (const char *display_name)
{
	GFile *root;
	GFileEnumerator *enumerator;
	GFileInfo *info;
	char *uri = NULL;

	root = g_file_new_for_uri ("trash:///");
	enumerator = g_file_enumerate_children (root, "standard::*,trash::*",
						0, NULL, NULL);
	if (enumerator != NULL) {
		while (uri == NULL &&
		       (info = g_file_enumerator_next_file (enumerator, NULL, NULL)) != NULL) {
			if (g_strcmp0 (g_file_info_get_display_name (info), display_name) == 0) {
				GFile *child;

				child = g_file_get_child (root, g_file_info_get_name (info));
				uri = g_file_get_uri (child);
				g_object_unref (child);
			}
			g_object_unref (info);
		}
		g_object_unref (enumerator);
	}
	g_object_unref (root);

	return uri;
}

/* An item's name is its escaped backing path, so a uri can be built for any path
 * at all - which is the point of the containment case below. */
#define TRASH_ROOT_URI "trash:///"

static char *
uri_for_real_path (const char *real_path)
{
	char *escaped, *uri;

	escaped = g_uri_escape_string (real_path, NULL, TRUE);
	uri = g_strconcat (TRASH_ROOT_URI, escaped, NULL);
	g_free (escaped);

	return uri;
}

static char *
real_path_for_uri (const char *uri)
{
	return g_uri_unescape_string (uri + strlen (TRASH_ROOT_URI), NULL);
}

/* Recycles the way a delete in the app does, so the tests exercise the real one. */
static gboolean
recycle_quietly (const char *path)
{
	GFile *file;
	gboolean ok;

	file = g_file_new_for_path (path);
	ok = nemo_trash_win32_recycle (file, NULL);
	g_object_unref (file);

	return ok;
}

/* Walks a trash location the way the pre-delete count does, returning how many
 * entries it saw. Also checks that each child points back at its parent. */
static int
walk_trash_tree (GFile *dir)
{
	GFileEnumerator *enumerator;
	GFileInfo *info;
	GError *error = NULL;
	int seen = 0;

	enumerator = g_file_enumerate_children (dir,
						G_FILE_ATTRIBUTE_STANDARD_NAME ","
						G_FILE_ATTRIBUTE_STANDARD_TYPE,
						G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
						NULL, &error);
	if (enumerator == NULL) {
		g_printerr ("  listing failed: %s\n", error != NULL ? error->message : "?");
		g_clear_error (&error);
		return -1;
	}

	while ((info = g_file_enumerator_next_file (enumerator, NULL, NULL)) != NULL) {
		GFile *child, *back;

		child = g_file_get_child (dir, g_file_info_get_name (info));
		seen++;

		check (g_file_has_prefix (child, dir));
		back = g_file_get_parent (child);
		check (back != NULL && g_file_equal (back, dir));
		g_clear_object (&back);

		if (g_file_info_get_file_type (info) == G_FILE_TYPE_DIRECTORY) {
			int below = walk_trash_tree (child);

			if (below > 0) {
				seen += below;
			}
		}

		g_object_unref (child);
		g_object_unref (info);
	}

	g_file_enumerator_close (enumerator, NULL, NULL);
	g_object_unref (enumerator);

	return seen;
}

/* a trashed folder must list its contents and delete as a unit */

static void
test_trashed_folder (void)
{
	char *dir, *base, *nested, *uri;
	GFile *item;
	GError *error = NULL;
	g_autofree char *name = tagged ("nemo-trashdir-test");

	/* Under the home rather than the temp dir - a volume or folder the bin does
	 * not cover would recycle nothing and the case would prove nothing. */
	dir = g_build_filename (g_get_home_dir (), name, NULL);
	nested = g_build_filename (dir, "inner", NULL);
	g_mkdir_with_parents (nested, 0700);

	base = g_build_filename (dir, "top.txt", NULL);
	write_fixture (base, "top");
	g_free (base);
	base = g_build_filename (nested, "deep.txt", NULL);
	write_fixture (base, "deep");
	g_free (base);
	g_free (nested);

	if (!recycle_quietly (dir)) {
		g_printerr ("SKIP trashed-folder: could not recycle %s\n", dir);
		/* the real home, so nothing stays behind */
		base = g_build_filename (dir, "inner", "deep.txt", NULL);
		g_unlink (base);
		g_free (base);
		base = g_build_filename (dir, "inner", NULL);
		g_rmdir (base);
		g_free (base);
		base = g_build_filename (dir, "top.txt", NULL);
		g_unlink (base);
		g_free (base);
		g_rmdir (dir);
		g_free (dir);
		return;
	}
	g_free (dir);

	uri = find_item_uri (name);
	check (uri != NULL);

	/* The pre-delete count walks in here, so a trashed folder that refuses to
	 * list stops a permanent delete before it starts. top.txt, inner, deep.txt. */
	if (uri != NULL) {
		GCancellable *off = g_cancellable_new ();
		GFileEnumerator *listing;
		guint scans = nemo_trash_win32_scans ();

		item = g_file_new_for_uri (uri);
		check (walk_trash_tree (item) == 3);
		/* The bin was listed just above, and a scan of a full one is slow. */
		check (nemo_trash_win32_scans () == scans);

		/* A listing that was stopped is an error, never a short list. */
		g_cancellable_cancel (off);
		listing = g_file_enumerate_children (item, G_FILE_ATTRIBUTE_STANDARD_NAME, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, off, &error);
		check (listing == NULL);
		check (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED));
		g_clear_error (&error);
		g_clear_object (&listing);
		g_object_unref (off);
		g_object_unref (item);
	}

	/* Without the whole tree coming out this is NOT_EMPTY, which is where both
	 * "Empty Trash" and permanently deleting the folder used to stop. */
	while (uri != NULL) {
		item = g_file_new_for_uri (uri);
		check (g_file_delete (item, NULL, &error));
		if (error != NULL) {
			g_printerr ("  delete said: %s\n", error->message);
			g_clear_error (&error);
			g_object_unref (item);
			g_free (uri);
			return;
		}
		g_object_unref (item);
		g_free (uri);

		uri = find_item_uri (name);
	}
}

/* --- a junction goes to the bin and out of it as a link ---
 *
 * GIO calls a junction a folder, so taking a trashed folder out of the bin
 * walked into one and deleted what it pointed at, until 20260918. A junction
 * recycled on its own is checked too, since that is the shell's walk, not ours. */

static void
remove_items_named (const char *name)
{
	char *uri;

	while ((uri = find_item_uri (name)) != NULL) {
		GFile *item = g_file_new_for_uri (uri);
		GError *error = NULL;
		gboolean gone;

		gone = g_file_delete (item, NULL, &error);
		check (gone);
		if (error != NULL) {
			g_printerr ("  delete said: %s\n", error->message);
			g_error_free (error);
		}
		g_object_unref (item);
		g_free (uri);
		if (!gone) {
			return;
		}
	}
}

static void
test_junction_in_bin (void)
{
	char *outside, *precious, *dir, *link, *bare;
	g_autofree char *dir_name = tagged ("nemo-trashjunc-test");
	g_autofree char *bare_name = tagged ("nemo-trashjunc-bare");

	outside = g_build_filename (g_get_home_dir (), "nemo-trashjunc-outside", NULL);
	precious = g_build_filename (outside, "precious.txt", NULL);
	dir = g_build_filename (g_get_home_dir (), dir_name, NULL);
	link = g_build_filename (dir, "link-out", NULL);
	bare = g_build_filename (g_get_home_dir (), bare_name, NULL);

	g_mkdir_with_parents (outside, 0700);
	g_mkdir_with_parents (dir, 0700);
	write_fixture (precious, "keep me");

	if (!nemo_win32_link_create (outside, link, NULL, NEMO_LINK_JUNCTION, NULL) ||
	    !nemo_win32_link_create (outside, bare, NULL, NEMO_LINK_JUNCTION, NULL)) {
		g_printerr ("SKIP junction-in-bin: no junctions under home\n");
		goto out;
	}

	if (!recycle_quietly (dir) || !recycle_quietly (bare)) {
		g_printerr ("SKIP junction-in-bin: could not recycle\n");
		goto out;
	}
	check (g_file_test (precious, G_FILE_TEST_EXISTS));

	remove_items_named (dir_name);
	check (g_file_test (precious, G_FILE_TEST_EXISTS));

	remove_items_named (bare_name);
	check (g_file_test (precious, G_FILE_TEST_EXISTS));

	real_bin_ran = TRUE;

 out:
	/* Whatever is left here is ours: the links, then the folder they pointed at. */
	g_rmdir (link);
	g_rmdir (dir);
	g_rmdir (bare);
	g_remove (precious);
	g_rmdir (outside);
	g_free (bare);
	g_free (link);
	g_free (dir);
	g_free (precious);
	g_free (outside);
}

/* --- a real bin item: listed name, original location and date survive a restore ---
 *
 * The seeded cases further down plant files into wine's XDG trash, so on real
 * Windows this is the only coverage listing, trash attributes and restore get.
 * The fixture name has a dot before its extension on purpose, since that's the
 * kind of name that breaks when a shortened name is repaired by looking for a dot. */
static void
test_real_bin_roundtrip (void)
{
	char *dir, *orig, *uri, *listed_path, *contents;
	const char *orig_path, *date;
	GFile *item, *dest;
	GFileInfo *info;
	GError *error = NULL;
	g_autofree char *name = tagged ("report.2026.txt");

	/* Under the home, not the temp dir: a volume the bin doesn't cover would
	 * recycle nothing and the case would prove nothing. */
	dir = g_build_filename (g_get_home_dir (), "nemoverify-trash", NULL);
	g_mkdir_with_parents (dir, 0700);
	orig = g_build_filename (dir, name, NULL);
	write_fixture (orig, "round trip");

	if (!recycle_quietly (orig)) {
		g_printerr ("SKIP real-bin round trip: could not recycle %s\n", orig);
		g_unlink (orig);
		g_rmdir (dir);
		g_free (orig);
		g_free (dir);
		return;
	}
	real_bin_ran = TRUE;

	/* Found by its full name at all is the first half of the claim: the shell's
	 * in-folder name is what the listing shows and what a restore writes. */
	uri = find_item_uri (name);
	check (uri != NULL);
	if (uri == NULL) {
		g_free (orig);
		g_free (dir);
		return;
	}

	item = g_file_new_for_uri (uri);
	info = g_file_query_info (item, "standard::*,trash::*", 0, NULL, &error);
	check (info != NULL);
	if (info != NULL) {
		check (g_strcmp0 (g_file_info_get_display_name (info), name) == 0);

		/* The restore target. A wrong one here is how a file comes back under
		 * the wrong name or into the wrong folder. */
		orig_path = g_file_info_get_attribute_byte_string (info, "trash::orig-path");
		check (orig_path != NULL);
		if (orig_path != NULL) {
			check (g_ascii_strcasecmp (orig_path, orig) == 0);
			if (g_ascii_strcasecmp (orig_path, orig) != 0) {
				g_printerr ("  orig-path: %s\n  expected:  %s\n", orig_path, orig);
			}
		}

		/* Formatted from a 64-bit shell timestamp; a truncated one falls
		 * outside this century rather than merely being wrong. Read back the way undo reads it, it has to be within minutes of now, or undo's match misses it. */
		date = g_file_info_get_attribute_string (info, "trash::deletion-date");
		check (date != NULL);
		if (date != NULL) {
			gint64 off = G_MAXINT32;

			check (g_str_has_prefix (date, "20"));
			G_GNUC_BEGIN_IGNORE_DEPRECATIONS
			{
				GTimeVal when = { 0, 0 };

				if (g_time_val_from_iso8601 (date, &when)) {
					off = (gint64) when.tv_sec - g_get_real_time () / G_USEC_PER_SEC;
				}
			}
			G_GNUC_END_IGNORE_DEPRECATIONS
			check (off > -600 && off < 600);
			if (!g_str_has_prefix (date, "20") || off <= -600 || off >= 600) {
				g_printerr ("  deletion-date: %s, %" G_GINT64_FORMAT " s from now\n", date, off);
			}
		}

		g_object_unref (info);
	}
	g_clear_error (&error);

	/* The backing file keeps the real extension whatever the listing says, so a
	 * name that lost it would show up as a mismatch rather than a failed move. */
	listed_path = real_path_for_uri (uri);
	check (listed_path != NULL && g_str_has_suffix (listed_path, ".txt"));
	g_free (listed_path);

	/* --- restore, the way the view does it --- */
	dest = g_file_new_for_path (orig);
	check (g_file_move (item, dest, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, &error));
	if (error != NULL) {
		g_printerr ("  restore said: %s\n", error->message);
		g_clear_error (&error);
	}

	contents = NULL;
	check (g_file_get_contents (orig, &contents, NULL, NULL));
	check (g_strcmp0 (contents, "round trip") == 0);
	g_free (contents);

	g_object_unref (dest);
	g_object_unref (item);
	g_free (uri);

	g_unlink (orig);
	g_rmdir (dir);
	g_free (orig);
	g_free (dir);
}

/* --- a uri that names a file outside the bin is refused by every operation ---
 *
 * The path comes out of a uri any local process can hand over, so delete, move and
 * read each have to prove bin membership first. A "\.." inside a real bin item is
 * the second half: the shell resolves it, so the check has to resolve it too. */
static void
test_outside_bin_refused (void)
{
	char *outside, *uri, *bin_item, *escape_path, *dir, *bait, *dest_path;
	GFile *item, *dest;
	GFileInputStream *stream;
	GError *error = NULL;
	g_autofree char *bait_name = tagged ("bait.txt");

	outside = g_build_filename (g_get_home_dir (), "nemoverify-outside.txt", NULL);
	write_fixture (outside, "keep me");

	uri = uri_for_real_path (outside);
	item = g_file_new_for_uri (uri);

	/* Each arm re-seeds: the first one succeeding would otherwise take the file
	 * away and leave the next 2 passing because there was nothing left to act
	 * on. Three separate entry points, 3 separate claims. */
	check (!g_file_delete (item, NULL, &error));
	check (error != NULL);
	g_clear_error (&error);
	check (g_file_test (outside, G_FILE_TEST_EXISTS));

	write_fixture (outside, "keep me");
	dest_path = g_build_filename (g_get_home_dir (), "nemoverify-outside-moved.txt", NULL);
	g_unlink (dest_path);
	dest = g_file_new_for_path (dest_path);
	check (!g_file_move (item, dest, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, &error));
	check (error != NULL);
	g_clear_error (&error);
	check (!g_file_test (dest_path, G_FILE_TEST_EXISTS));
	g_unlink (dest_path);
	g_object_unref (dest);
	g_free (dest_path);

	write_fixture (outside, "keep me");
	stream = g_file_read (item, NULL, &error);
	check (stream == NULL);
	check (error != NULL);
	g_clear_error (&error);
	g_clear_object (&stream);

	g_object_unref (item);
	g_free (uri);

	/* --- the traversal half: a real bin item with "\..\.." walked off it --- */
	dir = g_build_filename (g_get_home_dir (), "nemoverify-bait", NULL);
	g_mkdir_with_parents (dir, 0700);
	bait = g_build_filename (dir, bait_name, NULL);
	write_fixture (bait, "bait");

	if (recycle_quietly (bait)) {
		uri = find_item_uri (bait_name);
		check (uri != NULL);

		if (uri != NULL) {
			bin_item = real_path_for_uri (uri);

			/* Three levels up is the drive root ($R file -> per-sid folder
			 * -> $Recycle.Bin -> C:\), then back down to a file the caller
			 * was never granted. The target is spelled drive-relative so
			 * the walk is what gets there. */
			escape_path = g_strconcat (bin_item, "\\..\\..\\..\\",
						   outside + (g_path_is_absolute (outside) ? 3 : 0),
						   NULL);
			g_free (bin_item);
			g_free (uri);

			uri = uri_for_real_path (escape_path);
			item = g_file_new_for_uri (uri);

			write_fixture (outside, "keep me");
			check (!g_file_delete (item, NULL, &error));
			check (error != NULL);
			g_clear_error (&error);
			check (g_file_test (outside, G_FILE_TEST_EXISTS));

			g_object_unref (item);
			g_free (uri);
			g_free (escape_path);
		}

		/* Take the bait back out of the bin, every match of it. */
		while ((uri = find_item_uri (bait_name)) != NULL) {
			item = g_file_new_for_uri (uri);
			g_file_delete (item, NULL, NULL);
			g_object_unref (item);
			g_free (uri);
		}
	} else {
		g_printerr ("SKIP traversal case: could not recycle %s\n", bait);
	}

	g_free (bait);
	g_rmdir (dir);
	g_free (dir);

	g_unlink (outside);
	g_free (outside);
}

/* The backing file of a bin item whose contents are exactly @marker, found by
 * reading the bin off disk. Going through the trash enumerator would refresh the
 * snapshot, which is the very thing the freshly-trashed case has to do without.
 * NULL if it isn't there, or if the per-user folder can't be read. Two matches
 * fail the test rather than pick one, since the wrong one isn't ours to purge. */
static char *
find_backing_by_contents (const char *data, gsize data_len)
{
	const char *bin_root = "C:\\$Recycle.Bin";
	GDir *sids;
	const char *sid;
	char *found = NULL;
	guint matches = 0;

	sids = g_dir_open (bin_root, 0, NULL);
	if (sids == NULL) {
		return NULL;
	}

	while ((sid = g_dir_read_name (sids)) != NULL) {
		char *sid_dir = g_build_filename (bin_root, sid, NULL);
		GDir *items = g_dir_open (sid_dir, 0, NULL);
		const char *name;

		if (items == NULL) {   /* another user's folder - not ours to read */
			g_free (sid_dir);
			continue;
		}

		while ((name = g_dir_read_name (items)) != NULL) {
			char *path, *contents = NULL;
			gsize length = 0;
			GStatBuf st;

			if (!g_str_has_prefix (name, "$R")) {
				continue;
			}

			/* Sized first: an admin reads every user's bin, gigabytes of it. */
			path = g_build_filename (sid_dir, name, NULL);
			if (g_stat (path, &st) == 0 && (guint64) st.st_size == data_len &&
			    g_file_test (path, G_FILE_TEST_IS_REGULAR) &&
			    g_file_get_contents (path, &contents, &length, NULL) &&
			    length == data_len &&
			    memcmp (contents, data, length) == 0) {
				matches++;
				g_free (found);
				found = path;
			} else {
				g_free (path);
			}
			g_free (contents);
		}

		g_dir_close (items);
		g_free (sid_dir);
	}

	g_dir_close (sids);

	if (matches > 1) {
		g_printerr ("FAIL %u bin items hold the same marker\n", matches);
		failures++;
		g_clear_pointer (&found, g_free);
	}
	return found;
}

/* Drop a backing file and the $I sidecar that names it, leaving the bin as it
 * was found. The sidecar shares the backing file's suffix after the "$R"/"$I". */
static void
purge_backing (const char *backing_path)
{
	char *dir, *base, *info_name, *info_path;

	if (backing_path == NULL) {
		return;
	}

	dir = g_path_get_dirname (backing_path);
	base = g_path_get_basename (backing_path);

	if (g_str_has_prefix (base, "$R")) {
		info_name = g_strconcat ("$I", base + 2, NULL);
		info_path = g_build_filename (dir, info_name, NULL);
		g_unlink (info_path);
		g_free (info_path);
		g_free (info_name);
	}

	g_unlink (backing_path);
	g_free (base);
	g_free (dir);
}

/* A bin entry hangs off the root the moment it is trashed, not once a poll has
 * caught up. The top-level check used to decide from a snapshot taken before the
 * item existed and, on the miss, treat it as something nested - so it was filed
 * under a parent folder that isn't in the bin at all. */
static void
test_fresh_item_parent (void)
{
	g_autofree char *marker = fresh_marker (run_tag);
	char *fixture, *backing, *uri;
	GFile *root, *item, *parent;

	/* Warm the snapshot first, so the item below is one the cache
	 * has never seen, which is the whole condition being tested. */
	root = g_file_new_for_uri (TRASH_ROOT_URI);
	{
		GFileEnumerator *warm = g_file_enumerate_children (root, "standard::name",
								   0, NULL, NULL);
		g_clear_object (&warm);
	}

	fixture = g_build_filename (g_get_home_dir (), "nemoverify-fresh.txt", NULL);
	write_fixture (fixture, marker);

	if (!recycle_quietly (fixture)) {
		g_printerr ("SKIP fresh-parent case: could not recycle %s\n", fixture);
		g_unlink (fixture);
		g_free (fixture);
		g_object_unref (root);
		return;
	}

	backing = find_backing_by_contents (marker, strlen (marker));
	if (backing == NULL) {
		g_printerr ("SKIP fresh-parent case: could not find the backing file\n");
		g_free (fixture);
		g_object_unref (root);
		return;
	}

	real_bin_ran = TRUE;

	uri = uri_for_real_path (backing);
	item = g_file_new_for_uri (uri);

	parent = g_file_get_parent (item);
	check (parent != NULL);
	if (parent != NULL) {
		char *parent_uri = g_file_get_uri (parent);

		if (g_strcmp0 (parent_uri, TRASH_ROOT_URI) != 0) {
			g_printerr ("  parent came back as %s\n", parent_uri);
		}
		check (g_strcmp0 (parent_uri, TRASH_ROOT_URI) == 0);
		check (g_file_equal (parent, root));

		g_free (parent_uri);
		g_object_unref (parent);
	}

	check (g_file_has_parent (item, root));

	g_object_unref (item);
	g_free (uri);

	purge_backing (backing);
	g_free (backing);
	g_free (fixture);
	g_object_unref (root);
}

static void
note_monitor_fired (G_GNUC_UNUSED GFileMonitor *monitor, G_GNUC_UNUSED GFile *file, G_GNUC_UNUSED GFile *other,
		    G_GNUC_UNUSED GFileMonitorEvent event, gpointer user_data)
{
	*(gboolean *) user_data = TRUE;
}

/* A change that leaves the item count untouched still has to get to a watcher.
 * The poll compared counts alone, so an item replaced by another, or one going
 * as another arrives, was invisible until something else moved the count.
 *
 * Rewriting a backing file is no good as a stand-in: the shell reports the size
 * it recorded when the item was recycled, not what's in the file now, so that
 * changes nothing it can see. What does move it is one item leaving and a
 * differently-sized one arriving - the count comes back to where it started and
 * only the total size says anything happened. Both happen with the main loop
 * parked, so no poll can run in between and catch the count mid-swing. */
static void
test_same_count_change_noticed (void)
{
	g_autofree char *small = g_strconcat ("nemoverify-samecount-small-", run_tag, NULL);
	char *fixture_a, *fixture_b, *backing_a, *backing_b, *big;
	GFile *root;
	GFileMonitor *monitor;
	GError *error = NULL;
	gboolean fired = FALSE;
	gint64 deadline;
	gsize big_len = 200 * 1024;
	gsize i;

	fixture_a = g_build_filename (g_get_home_dir (), "nemoverify-samecount-a.txt", NULL);
	fixture_b = g_build_filename (g_get_home_dir (), "nemoverify-samecount-b.txt", NULL);

	big = g_malloc (big_len);
	for (i = 0; i < big_len; i++) {
		big[i] = (char) ('a' + (i % 26));
	}
	memcpy (big, run_tag, strlen (run_tag));

	write_fixture (fixture_a, small);
	if (!recycle_quietly (fixture_a)) {
		g_printerr ("SKIP same-count case: could not recycle %s\n", fixture_a);
		g_unlink (fixture_a);
		goto out;
	}

	backing_a = find_backing_by_contents (small, strlen (small));
	if (backing_a == NULL) {
		g_printerr ("SKIP same-count case: could not find the backing file\n");
		goto out;
	}

	real_bin_ran = TRUE;

	/* Let everything the cases above set going finish first. Deleting through
	 * the trash backend posts its notification to the main context, and that
	 * notification goes to whichever monitors are registered when it finally
	 * runs - including one created here, which never asked for it. */
	deadline = g_get_monotonic_time () + 2 * G_USEC_PER_SEC;
	while (g_get_monotonic_time () < deadline) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (20 * 1000);
	}

	root = g_file_new_for_uri (TRASH_ROOT_URI);
	monitor = g_file_monitor (root, G_FILE_MONITOR_NONE, NULL, &error);
	check (monitor != NULL);
	check (error == NULL);
	g_clear_error (&error);

	if (monitor != NULL) {
		/* The baseline is taken when the monitor is made, so the swap has
		 * to happen after that - not before. */
		g_signal_connect (monitor, "changed",
				  G_CALLBACK (note_monitor_fired), &fired);

		/* Quiet first, for long enough to cover a poll turn: a monitor that
		 * reports a change on every turn would otherwise be counted as a
		 * pass by the check below. */
		deadline = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;
		while (g_get_monotonic_time () < deadline) {
			g_main_context_iteration (NULL, FALSE);
			g_usleep (50 * 1000);
		}

		if (fired) {
			g_printerr ("  a change was reported before anything changed\n");
		}
		check (!fired);
		fired = FALSE;

		/* The swap, with the loop parked so no poll sees the halfway state. */
		purge_backing (backing_a);
		g_clear_pointer (&backing_a, g_free);

		if (!g_file_set_contents (fixture_b, big, big_len, NULL) ||
		    !recycle_quietly (fixture_b)) {
			g_printerr ("SKIP same-count case: could not recycle the replacement\n");
			g_unlink (fixture_b);
		} else {
			/* The poll runs every 3s; give it a few turns. */
			deadline = g_get_monotonic_time () + 15 * G_USEC_PER_SEC;
			while (!fired && g_get_monotonic_time () < deadline) {
				g_main_context_iteration (NULL, FALSE);
				g_usleep (50 * 1000);
			}

			if (!fired) {
				g_printerr ("  no change reported in 15s for a same-count swap\n");
			}
			check (fired);

			backing_b = find_backing_by_contents (big, big_len);
			purge_backing (backing_b);
			g_free (backing_b);
		}

		g_file_monitor_cancel (monitor);
		g_object_unref (monitor);
	}

	purge_backing (backing_a);
	g_free (backing_a);
	g_object_unref (root);

out:
	g_free (big);
	g_free (fixture_a);
	g_free (fixture_b);
}

static void
count_monitor_fired (G_GNUC_UNUSED GFileMonitor *monitor, G_GNUC_UNUSED GFile *file, G_GNUC_UNUSED GFile *other,
		     G_GNUC_UNUSED GFileMonitorEvent event, gpointer user_data)
{
	(*(int *) user_data)++;
}

/* Every item of this run whose name starts with @start, from one listing. */
static void
delete_items_starting (const char *start)
{
	GFile *root = g_file_new_for_uri (TRASH_ROOT_URI);
	GFileEnumerator *enumerator = g_file_enumerate_children (root, "standard::*", 0, NULL, NULL);
	GFileInfo *info;

	check (enumerator != NULL);
	while (enumerator != NULL && (info = g_file_enumerator_next_file (enumerator, NULL, NULL)) != NULL) {
		if (g_str_has_prefix (g_file_info_get_display_name (info), start)) {
			GFile *item = g_file_get_child (root, g_file_info_get_name (info));

			check (g_file_delete (item, NULL, NULL));
			g_object_unref (item);
		}
		g_object_unref (info);
	}
	g_clear_object (&enumerator);
	g_object_unref (root);
}

/* Each event has every drive's bin measured, on the window's thread, so many files going at once are one event. */
static void
test_burst_is_one_event (void)
{
	g_autofree char *start = tagged ("nemoverify-burst");
	GFile *root = g_file_new_for_uri (TRASH_ROOT_URI);
	GFileMonitor *monitor;
	gint64 deadline;
	int events = 0;
	int done = 0;
	int i;

	/* What the cases above set going finishes first. */
	deadline = g_get_monotonic_time () + 2 * G_USEC_PER_SEC;
	while (g_get_monotonic_time () < deadline) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (20 * 1000);
	}

	monitor = g_file_monitor (root, G_FILE_MONITOR_NONE, NULL, NULL);
	check (monitor != NULL);
	if (monitor == NULL) {
		g_object_unref (root);
		return;
	}
	g_signal_connect (monitor, "changed", G_CALLBACK (count_monitor_fired), &events);

	for (i = 0; i < 20; i++) {
		g_autofree char *name = g_strdup_printf ("%s-%02d.txt", start, i);
		g_autofree char *path = g_build_filename (g_get_home_dir (), name, NULL);

		write_fixture (path, "burst");
		if (recycle_quietly (path)) {
			done++;
		} else {
			g_unlink (path);
		}
	}

	if (done < 20) {
		g_printerr ("SKIP burst case: only %d of 20 could be recycled\n", done);
	} else {
		deadline = g_get_monotonic_time () + G_USEC_PER_SEC;
		while (g_get_monotonic_time () < deadline) {
			g_main_context_iteration (NULL, FALSE);
			g_usleep (20 * 1000);
		}
		if (events < 1 || events > 2) {
			g_printerr ("  %d events for 20 files\n", events);
		}
		/* 2 when the 3 s poll came due while the files went. */
		check (events >= 1 && events <= 2);
	}

	g_file_monitor_cancel (monitor);
	g_object_unref (monitor);
	g_object_unref (root);
	delete_items_starting (start);
}

/* Takes an item out of the bin behind the app's back, on Windows or in wine's XDG trash, so only the poll can tell. */
static gboolean
poll_reports_removal (GFileMonitor *monitor, const char *uri)
{
	g_autofree char *backing = real_path_for_uri (uri);
	g_autofree char *base = g_path_get_basename (backing);
	g_autofree char *info = g_strconcat (base, ".trashinfo", NULL);
	g_autofree char *files_dir = g_path_get_dirname (backing);
	g_autofree char *trash_dir = g_path_get_dirname (files_dir);
	g_autofree char *info_path = g_build_filename (trash_dir, "info", info, NULL);
	gint64 deadline = g_get_monotonic_time () + 15 * G_USEC_PER_SEC;
	int events = 0;
	gulong id = g_signal_connect (monitor, "changed", G_CALLBACK (count_monitor_fired), &events);

	purge_backing (backing);
	if (g_file_test (info_path, G_FILE_TEST_EXISTS)) {   /* wine's; the fence refuses the name on Windows */
		g_unlink (info_path);
	}
	while (events == 0 && g_get_monotonic_time () < deadline) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (50 * 1000);
	}
	g_signal_handler_disconnect (monitor, id);
	return events > 0;
}

/* The monitors share one poll, which has to outlast the first of them and start again after the last. */
static void
test_poll_follows_monitors (void)
{
	g_autofree char *start = tagged ("nemoverify-poll");
	GFile *root = g_file_new_for_uri (TRASH_ROOT_URI);
	char *uris[2] = { NULL, NULL };
	int i;

	for (i = 0; i < 2; i++) {
		g_autofree char *name = g_strdup_printf ("%s-%d.txt", start, i);
		g_autofree char *path = g_build_filename (g_get_home_dir (), name, NULL);

		write_fixture (path, "poll");
		if (recycle_quietly (path)) {
			uris[i] = find_item_uri (name);
			check (uris[i] != NULL);
		} else {
			g_unlink (path);
		}
	}

	if (uris[0] == NULL || uris[1] == NULL) {
		g_printerr ("SKIP poll case: could not recycle and find 2 files\n");
	} else {
		gint64 deadline = g_get_monotonic_time () + G_USEC_PER_SEC;
		GFileMonitor *first, *second;

		/* The event for the 2 files goes by first. */
		while (g_get_monotonic_time () < deadline) {
			g_main_context_iteration (NULL, FALSE);
			g_usleep (20 * 1000);
		}

		first = g_file_monitor (root, G_FILE_MONITOR_NONE, NULL, NULL);
		second = g_file_monitor (root, G_FILE_MONITOR_NONE, NULL, NULL);
		g_file_monitor_cancel (first);
		g_object_unref (first);
		check (poll_reports_removal (second, uris[0]));
		g_file_monitor_cancel (second);
		g_object_unref (second);

		first = g_file_monitor (root, G_FILE_MONITOR_NONE, NULL, NULL);
		check (poll_reports_removal (first, uris[1]));
		g_file_monitor_cancel (first);
		g_object_unref (first);
	}

	delete_items_starting (start);
	g_free (uris[0]);
	g_free (uris[1]);
	g_object_unref (root);
}

/* Something that has left the bin must not be listed as a healthy readable file.
 *
 * The entry list is snapshotted when the enumeration starts and each entry's
 * details are worked out only as it is read, so an item can be gone by
 * the time anyone asks about it. The fallback used to invent a plain readable
 * file in that case, which is how a folder came back as a file and how something
 * already deleted still looked present until the next full refresh. */
/* However the shell named it. */
static void
take_out_of_bin (const char *name)
{
	char *uri;

	while ((uri = find_item_uri (name)) != NULL) {
		GFile *item = g_file_new_for_uri (uri);
		gboolean gone = g_file_delete (item, NULL, NULL);

		g_object_unref (item);
		g_free (uri);
		/* or the same name comes back forever */
		if (!gone) {
			return;
		}
	}
}

static void
test_vanished_item_not_healthy (void)
{
	g_autofree char *marker = g_strconcat ("nemoverify-vanish-marker-", run_tag, NULL);
	g_autofree char *folder_name = tagged ("nemoverify-vanish-dir");
	char *fixture, *backing, *wanted_name;
	GFile *root;
	GFileEnumerator *enumerator;
	GFileInfo *info;
	gboolean seen = FALSE;
	gboolean folder_seen = FALSE;
	char *folder_fixture, *inner;

	/* A folder alongside it, to confirm the other half of the same check: a
	 * directory in the bin is reported as a directory. */
	folder_fixture = g_build_filename (g_get_home_dir (), folder_name, NULL);
	inner = g_build_filename (folder_fixture, "inner.txt", NULL);
	g_mkdir_with_parents (folder_fixture, 0700);
	write_fixture (inner, "inner");
	g_free (inner);

	fixture = g_build_filename (g_get_home_dir (), "nemoverify-vanish.txt", NULL);
	write_fixture (fixture, marker);

	if (!recycle_quietly (folder_fixture)) {
		g_printerr ("SKIP vanished-item case: could not recycle the folder\n");
		inner = g_build_filename (folder_fixture, "inner.txt", NULL);
		g_unlink (inner);
		g_free (inner);
		g_rmdir (folder_fixture);
		g_unlink (fixture);
		g_free (fixture);
		g_free (folder_fixture);
		return;
	}

	if (!recycle_quietly (fixture)) {
		g_printerr ("SKIP vanished-item case: could not recycle %s\n", fixture);
		g_unlink (fixture);
		take_out_of_bin (folder_name);
		g_free (fixture);
		g_free (folder_fixture);
		return;
	}

	backing = find_backing_by_contents (marker, strlen (marker));
	if (backing == NULL) {
		g_printerr ("SKIP vanished-item case: could not find the backing file\n");
		take_out_of_bin (folder_name);
		g_free (fixture);
		g_free (folder_fixture);
		return;
	}

	real_bin_ran = TRUE;
	wanted_name = g_uri_escape_string (backing, NULL, TRUE);

	root = g_file_new_for_uri (TRASH_ROOT_URI);
	enumerator = g_file_enumerate_children (root, "standard::*,access::*,trash::*",
						0, NULL, NULL);
	check (enumerator != NULL);

	if (enumerator != NULL) {
		/* Listed a moment ago, gone now - without ever telling the backend. */
		g_unlink (backing);

		while ((info = g_file_enumerator_next_file (enumerator, NULL, NULL)) != NULL) {
			const char *name = g_file_info_get_name (info);

			if (g_strcmp0 (name, wanted_name) == 0) {
				seen = TRUE;

				/* Not presented as something that can be opened.
				 * Said outright, not left unset: an absent
				 * attribute reads as false anyway, so only an
				 * explicit one shows the case was recognized. */
				check (g_file_info_has_attribute (
					info, G_FILE_ATTRIBUTE_ACCESS_CAN_READ));
				check (!g_file_info_get_attribute_boolean (
					info, G_FILE_ATTRIBUTE_ACCESS_CAN_READ));
				check (g_file_info_get_attribute_boolean (
					info, G_FILE_ATTRIBUTE_STANDARD_IS_VIRTUAL));
			}

			if (g_strcmp0 (g_file_info_get_display_name (info), folder_name) == 0) {
				folder_seen = TRUE;
				check (g_file_info_get_file_type (info) == G_FILE_TYPE_DIRECTORY);
			}

			g_object_unref (info);
		}

		g_file_enumerator_close (enumerator, NULL, NULL);
		g_object_unref (enumerator);
	}

	if (!seen) {
		g_printerr ("  the vanished item was not in the listing at all\n");
	}
	check (seen);

	if (!folder_seen) {
		g_printerr ("  the trashed folder was not in the listing\n");
	}
	check (folder_seen);

	purge_backing (backing);
	take_out_of_bin (folder_name);

	g_free (wanted_name);
	g_free (backing);
	g_free (fixture);
	g_free (folder_fixture);
	g_object_unref (root);
}

/* An item an earlier run left behind: the fresh-parent case's fixture, with
 * that run's marker. Each case has to find its own item and leave this one be.
 * NULL where the bin can't be worked. */
static char *
plant_earlier_item (void)
{
	char earlier[sizeof run_tag];
	g_autofree char *marker = NULL;
	g_autofree char *fixture = NULL;

	make_tag (earlier);
	marker = fresh_marker (earlier);
	fixture = g_build_filename (g_get_home_dir (), "nemoverify-fresh.txt", NULL);
	write_fixture (fixture, marker);
	if (!recycle_quietly (fixture)) {
		g_unlink (fixture);
		return NULL;
	}
	return find_backing_by_contents (marker, strlen (marker));
}

/* meson reports this exit code as SKIP rather than a pass. */
#define TEST_SKIPPED 77

/* A bad escape names no real path. Matching such an item against another one
 * read a NULL path, and its parent came from a NULL folder name. */
static void
test_bad_escape (void)
{
	GFile *bad = g_file_new_for_uri ("trash:///%zz%5Cchild");
	GFile *other = g_file_new_for_uri ("trash:///C%3A%5Cnemoverify");
	GFile *parent;
	char *uri;

	check (!g_file_has_prefix (bad, other));
	check (!g_file_has_prefix (other, bad));

	parent = g_file_get_parent (bad);
	uri = parent != NULL ? g_file_get_uri (parent) : NULL;
	check (g_strcmp0 (uri, "trash:///") == 0);

	g_free (uri);
	g_clear_object (&parent);
	g_object_unref (other);
	g_object_unref (bad);
}

int
main (void)
{
	const char *wine_home;
	char *home_root, *uri, *dest_path, *contents;
	GFile *item, *dest;
	GFileInfo *info;
	char *earlier;

	nemo_trash_win32_register ();
	make_tag (run_tag);
	earlier = plant_earlier_item ();

	test_trashed_folder ();
	test_junction_in_bin ();
	test_real_bin_roundtrip ();
	test_outside_bin_refused ();
	test_fresh_item_parent ();
	test_same_count_change_noticed ();
	test_burst_is_one_event ();
	test_poll_follows_monitors ();
	test_vanished_item_not_healthy ();
	test_bad_escape ();

	if (earlier != NULL) {
		if (!g_file_test (earlier, G_FILE_TEST_IS_REGULAR)) {
			g_printerr ("  the earlier run's item left the bin\n");
		}
		check (g_file_test (earlier, G_FILE_TEST_IS_REGULAR));
		purge_backing (earlier);
		g_free (earlier);
	}

	/* The seeded cases plant files into wine's unix-style XDG trash layout, which
	 * doesn't exist on real Windows. Everything above works the shell bin itself,
	 * so a native run is a real result and says so; only the seeded half can't
	 * run here. Reporting the whole test as a skip is what let the recycle-bin
	 * divergences through before. */
	wine_home = g_getenv ("WINEHOMEDIR");
	if (wine_home == NULL) {
		g_printerr ("skipping the seeded cases: they need wine (WINEHOMEDIR unset)\n");
		if (failures != 0) {
			return EXIT_FAILURE;
		}
		if (!real_bin_ran) {
			g_printerr ("SKIP: the shell recycle bin could not be worked either\n");
			return TEST_SKIPPED;
		}
		g_print ("trash-win32: recycle bin checks passed\n");
		return EXIT_SUCCESS;
	}
	if (g_str_has_prefix (wine_home, "\\??\\")) {
		wine_home += 4;
	}
	home_root = g_strdup (wine_home);

	trash_files_dir = g_strdup_printf ("%s\\.local\\share\\Trash\\files", home_root);
	trash_info_dir = g_strdup_printf ("%s\\.local\\share\\Trash\\info", home_root);
	g_mkdir_with_parents (trash_files_dir, 0700);
	g_mkdir_with_parents (trash_info_dir, 0700);

	check (g_file_test (trash_files_dir, G_FILE_TEST_IS_DIR));

	/* --- enumerate: seeded item appears with trash attrs --- */
	seed_item ("trashtest-enum.txt", "enum");
	uri = find_item_uri ("trashtest-enum.txt");
	check (uri != NULL);

	if (uri != NULL) {
		item = g_file_new_for_uri (uri);
		info = g_file_query_info (item, "standard::*,trash::*", 0, NULL, NULL);
		check (info != NULL);
		if (info != NULL) {
			check (g_strcmp0 (g_file_info_get_display_name (info), "trashtest-enum.txt") == 0);
			check (g_file_info_get_attribute_string (info, "trash::deletion-date") != NULL);
			g_object_unref (info);
		}

		/* --- per-item delete removes backing file + trashinfo --- */
		check (g_file_delete (item, NULL, NULL));
		check (!item_seeded_exists ("trashtest-enum.txt"));
		check (!trashinfo_exists ("trashtest-enum.txt"));
		g_object_unref (item);
		g_free (uri);
	}

	/* --- restore: move out of the bin to a real location --- */
	seed_item ("trashtest-restore.txt", "restore me");
	uri = find_item_uri ("trashtest-restore.txt");
	check (uri != NULL);

	if (uri != NULL) {
		dest_path = g_strdup_printf ("%s\\trashtest-restored.txt", home_root);
		g_unlink (dest_path);

		item = g_file_new_for_uri (uri);
		dest = g_file_new_for_path (dest_path);
		check (g_file_move (item, dest, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, NULL));

		contents = NULL;
		check (g_file_get_contents (dest_path, &contents, NULL, NULL));
		check (g_strcmp0 (contents, "restore me") == 0);
		g_free (contents);

		check (!item_seeded_exists ("trashtest-restore.txt"));
		check (!trashinfo_exists ("trashtest-restore.txt"));

		g_unlink (dest_path);
		g_free (dest_path);
		g_object_unref (dest);
		g_object_unref (item);
		g_free (uri);
	}

	if (failures == 0) {
		g_print ("trash-win32: all checks passed\n");
	}

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
