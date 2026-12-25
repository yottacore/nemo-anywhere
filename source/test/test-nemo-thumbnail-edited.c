/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-thumbnail-edited.c - a picture edited before its thumbnail is made.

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

/* A thumbnail job has the size and time the view last saw. When the file
 * changed after that, the job checksummed the new contents and stored the
 * checksum under the old size. Only the checksum is unique, so every later
 * store of those contents, under any name, was refused, and the picture was
 * made again on every visit.
 *
 * The main loop isn't run between the edit and the store, so the view never
 * hears of the edit and the job keeps the old size and time. */

#include <config.h>

#include <string.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-cache-db.h>
#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-file-digest.h>
#include <libnemo-private/nemo-file-private.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-thumbnails.h>

#include "test-file.h"
#include "test-pixbuf.h"
#include "test-thumbnail.h"
#include "test-scratch.h"
#include "test-check.h"

static gboolean
stat_id (GFile *location, NemoFileId *id)
{
	g_autoptr (GFileInfo) info = g_file_query_info (location,
							G_FILE_ATTRIBUTE_TIME_MODIFIED ","
							G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC ","
							G_FILE_ATTRIBUTE_STANDARD_SIZE,
							G_FILE_QUERY_INFO_NONE, NULL, NULL);

	memset (id, 0, sizeof (*id));
	if (info == NULL)
		return FALSE;

	id->bytes = g_file_info_get_size (info);
	id->mtime = (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED) * G_USEC_PER_SEC
		    + g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC);

	return TRUE;
}

static void
test_edited_before_made (NemoFile *file, const char *path)
{
	g_autofree char *uri = nemo_file_get_uri (file);
	g_autofree char *copy_uri = NULL;
	g_autoptr (GFile) location = g_file_new_for_path (path);
	g_autoptr (GBytes) image = g_bytes_new_static ("stand-in", 8);
	NemoCacheDb *db = nemo_cache_db_get ();
	NemoThumbnailRecord record = { 0 };
	NemoFileId seen, now;
	guint8 back[NEMO_CACHE_DIGEST_LEN];

	check (db != NULL);
	if (db == NULL) {
		return;
	}

	nemo_thumbnail_file_id (file, &seen);
	check (seen.bytes > 0 && seen.mtime > 0);

	/* A bigger picture, so the size moves as well as the time. */
	test_picture_save (path, "png", 900, 700, 0x993366ff);
	check (test_set_mtime (path, g_get_real_time () / G_USEC_PER_SEC - 1800));
	check (stat_id (location, &now));
	check (now.bytes != seen.bytes);
	check (now.mtime != seen.mtime);

	nemo_create_thumbnail (file, 128);
	check (test_thumbnail_stored (db, uri, 20));

	/* No checksum may stand for the size and time the job was queued with,
	 * since that isn't what was read. */
	check (!nemo_cache_db_lookup_digest (db, uri, seen.bytes, seen.mtime, back));

	/* What the user sees: the new contents, found at their real size under
	 * another name, go into the store. */
	check (nemo_file_digest_file (location, now.digest, NULL, NULL));
	now.has_digest = TRUE;
	copy_uri = g_strconcat (uri, ".copy", NULL);
	record.size = record.width = record.height = 128;
	record.format = NEMO_THUMBNAIL_FORMAT_PNG;
	check (nemo_cache_db_thumbnail_store (db, copy_uri, &now, &record, image));
}

int
main (int argc, char **argv)
{
	g_autofree char *tmp = NULL;
	g_autofree char *dir = NULL;
	g_autofree char *path = NULL;
	g_autofree char *file_uri = NULL;
	NemoDirectory *directory;
	NemoFile *file;

	tmp = test_scratch_config_home ("nemo-thumbnail-edited-XXXXXX");

	test_thumbnail_start (&argc, &argv, 1);

	dir = g_build_filename (tmp, "pictures", NULL);
	check (g_mkdir (dir, 0755) == 0);

	path = g_build_filename (dir, "photo.png", NULL);
	test_picture_save (path, "png", 300, 200, 0x336699ff);
	/* Back far enough that the job doesn't wait out the just-changed delay. */
	check (test_set_mtime (path, g_get_real_time () / G_USEC_PER_SEC - 3600));

	directory = test_directory_loaded (dir, NEMO_FILE_ATTRIBUTES_FOR_ICON);

	file_uri = g_filename_to_uri (path, NULL, NULL);
	// codeql[cpp/inconsistent-null-check] a file: URI always gets a file
	file = nemo_file_get_by_uri (file_uri);

	/* The job has to take the size and time from the view, not read them
	 * itself, or it would see the edit. */
	check (file->details->got_file_info && file->details->file_info_is_up_to_date);
	check (nemo_can_thumbnail_internally (file));

	test_edited_before_made (file, path);

	nemo_file_unref (file);
	test_directory_release (directory);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return 1;
	}

	g_print ("OK\n");
	return 0;
}
