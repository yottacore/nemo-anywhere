/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-real-type.c - thumbnails of files whose name lies about their type.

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

/* A WebP saved as .jpg got no thumbnail, since the JPEG reader was the only one asked (2026120709310200). A file nothing reads under its named type goes again under the type its bytes say. A PNG stands in for the WebP, since every gdk-pixbuf reads PNG. */

#include <config.h>

#include <stdlib.h>
#include <string.h>

#include <glib.h>
#include <gio/gio.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

#include <libnemo-private/nemo-config.h>
#include <libnemo-private/nemo-desktop-thumbnail.h>

#include "test-scratch.h"
#include "test-check.h"

static gboolean
write_png (const char *path, guint32 rgba)
{
	g_autoptr (GdkPixbuf) pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 200, 100);

	gdk_pixbuf_fill (pixbuf, rgba);
	return gdk_pixbuf_save (pixbuf, path, "png", NULL, NULL);
}

static gboolean
center_is (GdkPixbuf *pixbuf, int r, int g, int b)
{
	const guchar *p;

	if (pixbuf == NULL)
		return FALSE;

	p = gdk_pixbuf_read_pixels (pixbuf) + (gdk_pixbuf_get_height (pixbuf) / 2) * gdk_pixbuf_get_rowstride (pixbuf) + (gdk_pixbuf_get_width (pixbuf) / 2) * gdk_pixbuf_get_n_channels (pixbuf);
	return ABS (p[0] - r) <= 2 && ABS (p[1] - g) <= 2 && ABS (p[2] - b) <= 2;
}

/* Leaves out every installed thumbnailer, since gdk-pixbuf's own reads by the bytes and would hide the fault, but keeps a copy of the MIME database gdk-pixbuf picks a format with on Linux. */
static void
hide_thumbnailers (const char *home)
{
	g_autofree char *data = g_build_filename (home, "data", NULL);
	g_autofree char *mime = g_build_filename (data, "mime", NULL);
	const char *dirs = g_getenv ("XDG_DATA_DIRS");
	g_auto (GStrv) list = g_strsplit (dirs != NULL && *dirs != '\0' ? dirs : "/usr/local/share:/usr/share", G_SEARCHPATH_SEPARATOR_S, -1);
	guint i;

	check (g_mkdir_with_parents (mime, 0700) == 0);
	for (i = 0; list[i] != NULL; i++) {
		g_autofree char *from = g_build_filename (list[i], "mime", "mime.cache", NULL);
		g_autofree char *to = g_build_filename (mime, "mime.cache", NULL);
		g_autoptr (GFile) src = g_file_new_for_path (from);
		g_autoptr (GFile) dst = g_file_new_for_path (to);

		if (g_file_copy (src, dst, G_FILE_COPY_NONE, NULL, NULL, NULL, NULL))
			break;
	}
	g_setenv ("XDG_DATA_DIRS", data, TRUE);
}

static GdkPixbuf *
render (NemoDesktopThumbnailFactory *factory, const char *dir, const char *name, const char *type)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);

	return nemo_desktop_thumbnail_factory_generate_thumbnail_at_size (factory, uri, type, 128, NULL);
}

int
main (void)
{
	g_autofree char *home = test_scratch_config_home ("nemo-real-type-XXXXXX");
	g_autofree char *named_jpg = g_build_filename (home, "photo.jpg", NULL);
	g_autofree char *named_png = g_build_filename (home, "photo.png", NULL);
	g_autofree char *empty = g_build_filename (home, "empty.jpg", NULL);
	g_autofree char *junk = g_build_filename (home, "junk.jpg", NULL);
	NemoDesktopThumbnailFactory *factory;
	GdkPixbuf *pixbuf;

	hide_thumbnailers (home);

	nemo_config_init ();
	factory = nemo_desktop_thumbnail_factory_new (NEMO_DESKTOP_THUMBNAIL_SIZE_LARGE);

	check (write_png (named_jpg, 0x1e28c8ff));
	check (write_png (named_png, 0x1e28c8ff));
	check (g_file_set_contents (empty, "", 0, NULL));
	check (g_file_set_contents (junk, "not a picture at all, just some words\n", -1, NULL));

	/* Windows hands the factory the extension, and every other system a MIME type. */
#ifdef G_OS_WIN32
#define JPEG_TYPE ".jpg"
#define PNG_TYPE  ".png"
#else
#define JPEG_TYPE "image/jpeg"
#define PNG_TYPE  "image/png"
#endif

	/* The control: named for what it is. */
	pixbuf = render (factory, home, "photo.png", PNG_TYPE);
	check (center_is (pixbuf, 0x1e, 0x28, 0xc8));
	g_clear_object (&pixbuf);

	pixbuf = render (factory, home, "photo.jpg", JPEG_TYPE);
	if (pixbuf == NULL)
		g_printerr ("a PNG named .jpg got no thumbnail\n");
	check (center_is (pixbuf, 0x1e, 0x28, 0xc8));
	check (pixbuf == NULL || (gdk_pixbuf_get_width (pixbuf) == 128 && gdk_pixbuf_get_height (pixbuf) == 64));
	check (pixbuf == NULL || g_strcmp0 (gdk_pixbuf_get_option (pixbuf, "tEXt::Thumb::Image::Width"), "200") == 0);
	g_clear_object (&pixbuf);

	/* Nothing to look inside, and nothing worth reading inside. */
	pixbuf = render (factory, home, "empty.jpg", JPEG_TYPE);
	check (pixbuf == NULL);
	g_clear_object (&pixbuf);

	pixbuf = render (factory, home, "junk.jpg", JPEG_TYPE);
	check (pixbuf == NULL);
	g_clear_object (&pixbuf);

	g_object_unref (factory);

	if (failures == 0)
		g_print ("nemo-real-type: all checks passed\n");

	return failures == 0 ? 0 : 1;
}
