/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-thumbnail-order.c - a folder's thumbnails are made in its order.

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

/* Scrolling to the bottom of a folder of pictures used to get the bottom
 * ones made first, and scrolling back up the ones there next. A file that
 * came into view jumped the queue. Now the folder goes top down whatever is
 * looked at, and a picture stored on an earlier visit waits its turn too.
 * One render thread, so the order things finish in is the queue's. */

#include <config.h>

#include <string.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-file-private.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-thumbnails.h>

#include "test-file.h"
#include "test-main-loop.h"
#include "test-pixbuf.h"
#include "test-thumbnail.h"
#include "test-scratch.h"
#include "test-check.h"

#define COUNT 16

static NemoFile *files[COUNT];
static int finished[COUNT];
static int finished_count;
static gboolean counting;

/* BMP, or a PNG with no compression where gdk-pixbuf has no BMP writer, as
   on FreeBSD. Either is the same size for any picture of the same
   dimensions. */
static const char *twin_ext = "bmp";

static void
file_changed (NemoFile *file, gpointer data)
{
	int i, n = GPOINTER_TO_INT (data);

	if (!counting || file->details->thumbnail == NULL || file->details->is_thumbnailing) {
		return;
	}

	for (i = 0; i < finished_count; i++) {
		if (finished[i] == n) {
			return;
		}
	}

	if (finished_count < COUNT) {
		finished[finished_count++] = n;
	}
}

static void
start_counting (void)
{
	finished_count = 0;
	counting = TRUE;
}

static gboolean
wait_for_all (void)
{
	gint64 end = test_deadline (10);

	while (finished_count < COUNT && g_get_monotonic_time () < end) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (1000);
		}
	}
	counting = FALSE;

	return finished_count == COUNT;
}

static gboolean
finished_in_order (void)
{
	int i;

	for (i = 0; i < finished_count; i++) {
		if (finished[i] != i) {
			g_printerr ("  finished %d at %d\n", finished[i], i);
			return FALSE;
		}
	}

	return finished_count == COUNT;
}

static GList *
all_files (void)
{
	GList *list = NULL;
	int i;

	for (i = COUNT - 1; i >= 0; i--) {
		list = g_list_prepend (list, files[i]);
	}

	return list;
}

/* The last files come into view while the folder is still being made, and
 * ask for their thumbnails, bottom one first. */
static void
test_scrolled_to_bottom (void)
{
	GList *list = all_files ();
	int i;

	for (i = 0; i < COUNT; i++) {
		check (nemo_file_wants_thumbnail_ahead (files[i]));
	}

	start_counting ();
	nemo_thumbnail_render_ahead (list, 128);
	g_list_free (list);

	for (i = 0; i < COUNT; i++) {
		nemo_file_set_load_deferred_attrs (files[i], NEMO_FILE_LOAD_DEFERRED_ATTRS_YES);
	}
	for (i = COUNT - 1; i >= COUNT - 4; i--) {
		nemo_create_thumbnail (files[i], 128);
	}

	check (wait_for_all ());
	check (finished_in_order ());
}

/* Zoomed in with every picture already drawn: each one asks for a bigger
 * one as it is drawn again, in whatever order that happens. They are made in
 * the folder's order, which placing the folder again set. */
static void
test_zoomed_in (void)
{
	static const int asked[COUNT] = { 0, 9, 3, 15, 1, 12, 7, 5, 14, 2, 11, 6, 13, 4, 10, 8 };
	GList *list = all_files ();
	int i;

	nemo_thumbnail_render_ahead (list, 256);
	g_list_free (list);

	for (i = 0; i < COUNT; i++) {
		check (!nemo_file_is_thumbnailing (files[i]));
	}

	start_counting ();
	for (i = 0; i < COUNT; i++) {
		nemo_create_thumbnail (files[asked[i]], 256);
	}

	check (wait_for_all ());
	check (finished_in_order ());
}

/* Stored on an earlier visit, but still waiting in the queue: scrolling to
 * it doesn't read it out of turn. */
static void
test_stored_waits_its_turn (void)
{
	NemoFile *file = files[COUNT - 1];

	nemo_file_forget_held_thumbnail (file);
	check (file->details->thumbnail == NULL);

	nemo_file_set_is_thumbnailing (file, TRUE);
	nemo_file_invalidate_attributes (file, NEMO_FILE_ATTRIBUTE_THUMBNAIL);
	test_main_run_for (300);
	check (file->details->thumbnail == NULL);

	/* Its turn came. */
	nemo_file_set_is_thumbnailing (file, FALSE);
	nemo_file_invalidate_attributes (file, NEMO_FILE_ATTRIBUTE_THUMBNAIL);
	check (test_thumbnail_wait (file, 0, 5));
}

static guint8
red_of (NemoFile *file)
{
	return gdk_pixbuf_read_pixels (file->details->thumbnail)[0];
}

/* Two pictures the same size to the byte and changed at the same moment,
 * which is only a guess that they are one file. A queued folder asks the
 * store about every file in it, and the second one must be made from its own
 * pixels rather than handed the first one's. */
static void
test_same_size_and_time (const char *dir_uri)
{
	g_autofree char *uri_red = g_strdup_printf ("%s/twin-a.%s", dir_uri, twin_ext);
	g_autofree char *uri_blue = g_strdup_printf ("%s/twin-b.%s", dir_uri, twin_ext);
	// codeql[cpp/inconsistent-null-check] a file: URI always gets a file
	NemoFile *red = nemo_file_get_by_uri (uri_red);
	// codeql[cpp/inconsistent-null-check] a file: URI always gets a file
	NemoFile *blue = nemo_file_get_by_uri (uri_blue);
	NemoThumbnailLoaded loaded = { 0 };
	NemoFileId id;
	GList *list;

	check (red->details->size == blue->details->size);
	check (red->details->mtime == blue->details->mtime);

	/* In view once queued, so what is made is held where it can be seen. */
	list = g_list_append (NULL, red);
	nemo_thumbnail_render_ahead (list, 128);
	g_list_free (list);
	nemo_file_set_load_deferred_attrs (red, NEMO_FILE_LOAD_DEFERRED_ATTRS_YES);
	check (test_thumbnail_wait (red, 0, 5));

	/* The draw path in a folder that isn't queued has no checksum, so it may show red's picture for blue. That guess mustn't stick (2026112815520014). */
	nemo_thumbnail_file_id (blue, &id);
	nemo_thumbnail_load (uri_blue, &id, NULL, 128, &loaded);
	g_clear_object (&loaded.pixbuf);

	list = g_list_append (NULL, blue);
	nemo_thumbnail_render_ahead (list, 128);
	g_list_free (list);
	nemo_file_set_load_deferred_attrs (blue, NEMO_FILE_LOAD_DEFERRED_ATTRS_YES);
	check (test_thumbnail_wait (blue, 0, 5));

	check (red->details->thumbnail != NULL && red_of (red) > 200);
	check (blue->details->thumbnail != NULL && red_of (blue) < 50);

	/* What the store has for each, as the draw path reads it back. */
	nemo_thumbnail_file_id (red, &id);
	nemo_thumbnail_load (uri_red, &id, NULL, 128, &loaded);
	check (loaded.pixbuf != NULL && gdk_pixbuf_read_pixels (loaded.pixbuf)[0] > 200);
	g_clear_object (&loaded.pixbuf);
	nemo_thumbnail_file_id (blue, &id);
	nemo_thumbnail_load (uri_blue, &id, NULL, 128, &loaded);
	check (loaded.pixbuf != NULL && gdk_pixbuf_read_pixels (loaded.pixbuf)[0] < 50);
	g_clear_object (&loaded.pixbuf);

	nemo_file_unref (red);
	nemo_file_unref (blue);
}

static void
make_shots (const char *dir)
{
	gint64 now = g_get_real_time () / G_USEC_PER_SEC;
	int i;

	for (i = 0; i < COUNT; i++) {
		g_autofree char *name = g_strdup_printf ("shot-%02d.png", i);
		g_autofree char *path = g_build_filename (dir, name, NULL);

		/* Big enough that making one takes a moment, and each one different, or the store takes them for copies of one file. */
		test_picture_save (path, "png", 600 + i, 400, 0x336699ff + ((guint32) i << 8));
		/* Back-dated, or a picture changed in the last 2 seconds is left alone in case it is still being written. */
		check (test_set_mtime (path, now - 3600 - i));
	}
}

/* For test_same_size_and_time. */
static void
make_twins (const char *dir)
{
	/* Both get one time read up front, or a second can tick over between them. */
	gint64 twin_time = g_get_real_time () / G_USEC_PER_SEC - 7200;
	int i;

	if (!test_pixbuf_writes ("bmp")) {
		twin_ext = "png";
	}
	for (i = 0; i < 2; i++) {
		g_autofree char *name = g_strdup_printf ("twin-%c.%s", i == 0 ? 'a' : 'b', twin_ext);
		g_autofree char *path = g_build_filename (dir, name, NULL);
		GdkPixbuf *pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 300, 200);

		gdk_pixbuf_fill (pixbuf, i == 0 ? 0xff0000ff : 0x0000ffff);
		if (strcmp (twin_ext, "bmp") == 0) {
			check (gdk_pixbuf_save (pixbuf, path, "bmp", NULL, NULL));
		} else {
			check (gdk_pixbuf_save (pixbuf, path, "png", NULL, "compression", "0", NULL));
		}
		g_object_unref (pixbuf);
		check (test_set_mtime (path, twin_time));
	}
}

int
main (int argc, char **argv)
{
	g_autofree char *tmp = NULL;
	g_autofree char *dir = NULL;
	g_autofree char *uri = NULL;
	NemoDirectory *directory;
	int i;

	/* before GTK, which reads its settings through the cached config dir */
	tmp = test_scratch_config_home ("nemo-thumbnail-order-XXXXXX");

	test_thumbnail_start (&argc, &argv, 1);

	dir = g_build_filename (tmp, "pictures", NULL);
	check (g_mkdir (dir, 0755) == 0);

	make_shots (dir);
	make_twins (dir);

	uri = g_filename_to_uri (dir, NULL, NULL);
	directory = test_directory_loaded (dir, NEMO_FILE_ATTRIBUTES_FOR_ICON);

	for (i = 0; i < COUNT; i++) {
		g_autofree char *name = g_strdup_printf ("%s/shot-%02d.png", uri, i);

		files[i] = nemo_file_get_by_uri (name);
		g_signal_connect (files[i], "changed", G_CALLBACK (file_changed), GINT_TO_POINTER (i));
	}

	test_scrolled_to_bottom ();
	test_zoomed_in ();
	test_stored_waits_its_turn ();
	test_same_size_and_time (uri);

	for (i = 0; i < COUNT; i++) {
		g_signal_handlers_disconnect_by_func (files[i], file_changed, GINT_TO_POINTER (i));
		nemo_file_unref (files[i]);
	}
	test_directory_release (directory);

	if (failures == 0) {
		g_print ("nemo-thumbnail-order: all checks passed\n");
	}

	return failures == 0 ? 0 : 1;
}
