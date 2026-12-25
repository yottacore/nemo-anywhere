/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-thumbnail-future.c - a picture dated ahead of the clock gets a thumbnail.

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

/* A file changed in the last 2 seconds isn't thumbnailed yet, and is looked
 * at again 2 seconds later. A date in the future always read as just changed,
 * so such a picture was looked at every 2 seconds for as long as it was shown
 * and never got a thumbnail (2026101419191455). One dated next year has to be
 * stored, and one written this second still has to wait. */

#include <config.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-cache-db.h>
#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-thumbnails.h>

#include "test-file.h"
#include "test-pixbuf.h"
#include "test-thumbnail.h"
#include "test-scratch.h"
#include "test-check.h"

static NemoFile *
loaded_file (const char *path)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);

	return nemo_file_get_by_uri (uri);
}

int
main (int argc, char **argv)
{
	g_autofree char *tmp = NULL;
	g_autofree char *dir = NULL;
	g_autofree char *ahead = NULL;
	g_autofree char *fresh = NULL;
	g_autofree char *ahead_uri = NULL;
	g_autofree char *fresh_uri = NULL;
	NemoDirectory *directory;
	NemoFile *ahead_file, *fresh_file;
	NemoCacheDb *db;
	gint64 saved_at;

	tmp = test_scratch_config_home ("nemo-thumbnail-future-XXXXXX");

	test_thumbnail_start (&argc, &argv, 1);

	dir = g_build_filename (tmp, "pictures", NULL);
	check (g_mkdir (dir, 0755) == 0);
	ahead = g_build_filename (dir, "next year.png", NULL);
	fresh = g_build_filename (dir, "just saved.png", NULL);
	test_picture_save (ahead, "png", 300, 200, 0x336699ff);
	test_picture_save (fresh, "png", 300, 200, 0x993366ff);
	check (test_set_mtime (ahead, g_get_real_time () / G_USEC_PER_SEC + 365 * 24 * 3600));
	/* a second ahead, so it stays new 3 s rather than 2 */
	check (test_set_mtime (fresh, g_get_real_time () / G_USEC_PER_SEC + 1));
	saved_at = g_get_monotonic_time ();

	directory = test_directory_loaded (dir, NEMO_FILE_ATTRIBUTES_FOR_ICON);

	ahead_file = loaded_file (ahead);
	fresh_file = loaded_file (fresh);
	ahead_uri = nemo_file_get_uri (ahead_file);
	fresh_uri = nemo_file_get_uri (fresh_file);
	check (nemo_can_thumbnail_internally (ahead_file));

	db = nemo_cache_db_get ();
	check (db != NULL);
	if (db != NULL) {
		/* Fresh goes first, so by the time next year's is stored the
		   thread has already passed it over. */
		/* Seconds are whole, so past 1.5 s it may no longer count as new. */
		gboolean still_new = g_get_monotonic_time () - saved_at < 3 * G_USEC_PER_SEC / 2;

		nemo_create_thumbnail (fresh_file, 128);
		nemo_create_thumbnail (ahead_file, 128);
		check (test_thumbnail_stored (db, ahead_uri, 20));
		if (still_new) {
			check (!nemo_cache_db_thumbnail_stats (db, fresh_uri, NULL, NULL));
		} else {
			g_print ("SKIP: the folder took too long to load to tell a new picture from an old one\n");
		}
	}

	nemo_file_unref (fresh_file);
	nemo_file_unref (ahead_file);
	test_directory_release (directory);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return 1;
	}

	g_print ("OK\n");
	return 0;
}
