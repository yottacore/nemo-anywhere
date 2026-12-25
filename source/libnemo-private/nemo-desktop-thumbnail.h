/*
 * gnome-thumbnail.h: Utilities for handling thumbnails
 * Adapted for nemo-anywhere from cinnamon-desktop 6.4.1 (libcinnamon-desktop).
 *
 * Copyright (C) 2002 Red Hat, Inc.
 *
 * This file is part of the Gnome Library.
 *
 * The Gnome Library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 *
 * The Gnome Library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with the Gnome Library; see the file COPYING.LIB.  If not,
 * write to the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 * Author: Alexander Larsson <alexl@redhat.com>
 */

#ifndef NEMO_DESKTOP_THUMBNAIL_H
#define NEMO_DESKTOP_THUMBNAIL_H


#include <glib.h>
#include <glib-object.h>
#include <gio/gio.h>
#include <time.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

G_BEGIN_DECLS

#define NEMO_DESKTOP_TYPE_THUMBNAIL_FACTORY		(nemo_desktop_thumbnail_factory_get_type ())
#define NEMO_DESKTOP_THUMBNAIL_FACTORY(obj)	(G_TYPE_CHECK_INSTANCE_CAST ((obj), NEMO_DESKTOP_TYPE_THUMBNAIL_FACTORY, NemoDesktopThumbnailFactory))
#define NEMO_DESKTOP_THUMBNAIL_FACTORY_CLASS(klass)	(G_TYPE_CHECK_CLASS_CAST ((klass), NEMO_DESKTOP_TYPE_THUMBNAIL_FACTORY, NemoDesktopThumbnailFactoryClass))
#define NEMO_DESKTOP_IS_THUMBNAIL_FACTORY(obj)		(G_TYPE_INSTANCE_CHECK_TYPE ((obj), NEMO_DESKTOP_TYPE_THUMBNAIL_FACTORY))
#define NEMO_DESKTOP_IS_THUMBNAIL_FACTORY_CLASS(klass)	(G_TYPE_CLASS_CHECK_CLASS_TYPE ((klass), NEMO_DESKTOP_TYPE_THUMBNAIL_FACTORY))

typedef struct _NemoDesktopThumbnailFactory        NemoDesktopThumbnailFactory;
typedef struct _NemoDesktopThumbnailFactoryClass   NemoDesktopThumbnailFactoryClass;
typedef struct _NemoDesktopThumbnailFactoryPrivate NemoDesktopThumbnailFactoryPrivate;

struct _NemoDesktopThumbnailFactory {
	GObject parent;
	
	NemoDesktopThumbnailFactoryPrivate *priv;
};

struct _NemoDesktopThumbnailFactoryClass {
	GObjectClass parent;
};

GType                  nemo_desktop_thumbnail_factory_get_type (void);
NemoDesktopThumbnailFactory *nemo_desktop_thumbnail_factory_new      (void);

GdkPixbuf *            nemo_desktop_thumbnail_factory_generate_thumbnail_at_size (NemoDesktopThumbnailFactory *factory,
										   const char            *uri,
										   const char            *mime_type,
										   int                    size,
										   GCancellable          *cancellable);
gboolean               nemo_desktop_thumbnail_factory_can_make (NemoDesktopThumbnailFactory *factory,
								 const char            *uri,
								 const char            *mime_type);

/* Pixbuf utils */

GdkPixbuf *nemo_desktop_thumbnail_scale_down_pixbuf (GdkPixbuf          *pixbuf,
						      int                 dest_width,
						      int                 dest_height);

/* Thumbnail folder checking and fixing utils */
void       nemo_desktop_thumbnail_cache_fix_permissions (void);
gboolean   nemo_desktop_thumbnail_cache_check_permissions (gboolean quick);

G_END_DECLS

#endif /* NEMO_DESKTOP_THUMBNAIL_H */
