/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-picture.h - what the readers of picture files here share.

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

#ifndef NEMO_PICTURE_H
#define NEMO_PICTURE_H

#include <gdk-pixbuf/gdk-pixbuf.h>

/* Takes pixbuf, and gives it back, or a smaller one with no side over size. The smaller one has none of its options. NULL when there's no memory.
 * Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *nemo_picture_fit     (GdkPixbuf *pixbuf,
				 int        size);

/* Whether type is in either list, both ending in NULL. On Windows a content type is an extension. */
gboolean   nemo_picture_type_in (const char         *type,
				 const char * const *extensions,
				 const char * const *mime_types);

#endif /* NEMO_PICTURE_H */
