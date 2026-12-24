/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-picture.c - what the readers of picture files here share.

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

#include <config.h>

#include "nemo-picture.h"
#include "nemo-file-utilities.h"

/* Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_picture_fit (GdkPixbuf *pixbuf, int size)
{
	int width = gdk_pixbuf_get_width (pixbuf);
	int height = gdk_pixbuf_get_height (pixbuf);
	double scale = (double) size / MAX (width, height);
	GdkPixbuf *scaled;

	if (width <= size && height <= size) {
		return pixbuf;
	}

	scaled = gdk_pixbuf_scale_simple (pixbuf,
					  CLAMP ((int) (width * scale + 0.5), 1, size),
					  CLAMP ((int) (height * scale + 0.5), 1, size),
					  GDK_INTERP_BILINEAR);
	g_object_unref (pixbuf);

	return scaled;
}

static gboolean
in_list (const char *type, const char * const *list)
{
	for (; *list != NULL; list++) {
		if (g_ascii_strcasecmp (type, *list) == 0) {
			return TRUE;
		}
	}

	return FALSE;
}

gboolean
nemo_picture_type_in (const char *type, const char * const *extensions, const char * const *mime_types)
{
#ifdef __APPLE__
	g_autofree char *mime = NULL;

	/* A UTI there, and never an extension. */
	if (type != NULL && type[0] != '.') {
		mime = nemo_content_type_get_mime_type (type);
		type = mime;
	}
#endif

	return type != NULL && (in_list (type, extensions) || in_list (type, mime_types));
}
