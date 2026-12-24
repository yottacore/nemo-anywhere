/*
 * gnome-thumbnail.c: Utilities for handling thumbnails
 * Adapted for nemo-anywhere from cinnamon-desktop 6.4.1 (libcinnamon-desktop).
 *
 * Copyright (C) 2002 Red Hat, Inc.
 * Copyright (C) 2010 Carlos Garcia Campos <carlosgc@gnome.org>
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

#include <config.h>

#include "nemo-config.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <stdlib.h>
#include <dirent.h>
#include <time.h>
#include <math.h>
#include <string.h>
#include <glib.h>
#include <gio/gio.h>
#include <stdio.h>
#include <errno.h>

#define GDK_PIXBUF_ENABLE_BACKEND
#include <gdk-pixbuf/gdk-pixbuf.h>

#include "nemo-desktop-thumbnail.h"
#include <glib/gstdio.h>
#include <libnemo-private/nemo-posix-compat.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-office.h>
#include <libnemo-private/nemo-psd.h>
#include <libnemo-private/nemo-raw.h>
#include <libnemo-private/nemo-magick.h>
#include <libnemo-private/nemo-user-text.h>

#ifdef G_OS_WIN32
#include <libnemo-private/nemo-launch-win32.h>
#endif

/* Generous for a slow but working helper, bounded for one that has hung. */
#define THUMBNAILER_TIMEOUT_SECONDS 30

struct _NemoDesktopThumbnailFactoryPrivate {
  GMutex lock;

  GList *thumbnailers;
  GHashTable *mime_types_map;
  GList *monitors;

  /* Borrowed from the config store, which outlives us - don't unref. */
  NemoConfigGroup *settings;
  gulong disable_all_handler;
  gulong disable_handler;
  guint loaded : 1;
  gboolean disabled : 1;
  gchar **disabled_types;
};

/* When running elevated (pkexec/sudo), find the pwent of the invoking user so
 * files we touch stay owned by them rather than root. */
static struct passwd *
get_session_user_pwent (void)
{
    const char *uid_str;

    uid_str = g_getenv ("PKEXEC_UID");
    if (uid_str == NULL) {
        uid_str = g_getenv ("SUDO_UID");
    }

    if (uid_str != NULL) {
        uid_t uid = (uid_t) g_ascii_strtoll (uid_str, NULL, 10);
        struct passwd *pwent = getpwuid (uid);
        if (pwent != NULL) {
            return pwent;
        }
    }

    return getpwuid (getuid ());
}

static void nemo_desktop_thumbnail_factory_init          (NemoDesktopThumbnailFactory      *factory);
static void nemo_desktop_thumbnail_factory_class_init    (NemoDesktopThumbnailFactoryClass *class);

G_DEFINE_TYPE_WITH_PRIVATE (NemoDesktopThumbnailFactory, nemo_desktop_thumbnail_factory, G_TYPE_OBJECT)
#define parent_class nemo_desktop_thumbnail_factory_parent_class

typedef struct {
    gint width;
    gint height;
    gint input_width;
    gint input_height;
    gboolean preserve_aspect_ratio;
} SizePrepareContext;

#define LOAD_BUFFER_SIZE 4096

#define THUMBNAILER_ENTRY_GROUP "Thumbnailer Entry"
#define THUMBNAILER_EXTENSION   ".thumbnailer"

typedef struct {
    volatile gint ref_count;

    gchar *path;

    gchar  *try_exec;
    gchar  *command;
    gchar **mime_types;
} Thumbnailer;

static Thumbnailer *
thumbnailer_ref (Thumbnailer *thumb)
{
  g_return_val_if_fail (thumb != NULL, NULL);
  g_return_val_if_fail (thumb->ref_count > 0, NULL);

  g_atomic_int_inc (&thumb->ref_count);
  return thumb;
}

static void
thumbnailer_unref (Thumbnailer *thumb)
{
  g_return_if_fail (thumb != NULL);
  g_return_if_fail (thumb->ref_count > 0);

  if (g_atomic_int_dec_and_test (&thumb->ref_count))
    {
      g_free (thumb->path);
      g_free (thumb->try_exec);
      g_free (thumb->command);
      g_strfreev (thumb->mime_types);

      g_slice_free (Thumbnailer, thumb);
    }
}

static Thumbnailer *
thumbnailer_load (Thumbnailer *thumb)
{
  GKeyFile *key_file;
  GError *error = NULL;

  key_file = g_key_file_new ();
  if (!g_key_file_load_from_file (key_file, thumb->path, 0, &error))
    {
      g_warning ("Failed to load thumbnailer from \"%s\": %s\n", thumb->path, error->message);
      g_error_free (error);
      thumbnailer_unref (thumb);
      g_key_file_free (key_file);

      return NULL;
    }

  if (!g_key_file_has_group (key_file, THUMBNAILER_ENTRY_GROUP))
    {
      g_warning ("Invalid thumbnailer: missing group \"%s\"\n", THUMBNAILER_ENTRY_GROUP);
      thumbnailer_unref (thumb);
      g_key_file_free (key_file);

      return NULL;
    }

  thumb->command = nemo_user_text_get_string (key_file, THUMBNAILER_ENTRY_GROUP, "Exec", NULL);
  if (!thumb->command)
    {
      g_warning ("Invalid thumbnailer: missing Exec key\n");
      thumbnailer_unref (thumb);
      g_key_file_free (key_file);

      return NULL;
    }

  thumb->mime_types = nemo_user_text_get_string_list (key_file, THUMBNAILER_ENTRY_GROUP, "MimeType", NULL, NULL);
  if (!thumb->mime_types)
    {
      g_warning ("Invalid thumbnailer: missing MimeType key\n");
      thumbnailer_unref (thumb);
      g_key_file_free (key_file);

      return NULL;
    }

  thumb->try_exec = nemo_user_text_get_string (key_file, THUMBNAILER_ENTRY_GROUP, "TryExec", NULL);
  /* Off Windows a bad escape, such as a bare backslash, reads as NULL. */
  if (thumb->try_exec == NULL && g_key_file_has_key (key_file, THUMBNAILER_ENTRY_GROUP, "TryExec", NULL))
    {
      g_warning ("Invalid thumbnailer: TryExec couldn't be read\n");
      thumbnailer_unref (thumb);
      g_key_file_free (key_file);

      return NULL;
    }
  if (thumb->try_exec != NULL)
    {
      gchar *path_to_exec = nemo_find_program (thumb->try_exec);

      if (path_to_exec == NULL)
        {
          g_debug ("Ignoring thumbnailer with missing binary: '%s'", thumb->try_exec);
          thumbnailer_unref (thumb);
          g_key_file_free (key_file);
          return NULL;
        }

      g_free (path_to_exec);
    }

  g_key_file_free (key_file);

  return thumb;
}

static Thumbnailer *
thumbnailer_reload (Thumbnailer *thumb)
{
  g_return_val_if_fail (thumb != NULL, NULL);

  g_free (thumb->command);
  thumb->command = NULL;
  g_strfreev (thumb->mime_types);
  thumb->mime_types = NULL;
  g_free (thumb->try_exec);
  thumb->try_exec = NULL;

  return thumbnailer_load (thumb);
}

static Thumbnailer *
thumbnailer_new (const gchar *path)
{
  Thumbnailer *thumb;

  thumb = g_slice_new0 (Thumbnailer);
  thumb->ref_count = 1;
  thumb->path = g_strdup (path);

  return thumbnailer_load (thumb);
}

static gpointer
init_thumbnailers_dirs (G_GNUC_UNUSED gpointer data)
{
  const gchar * const *data_dirs;
  gchar **thumbs_dirs;
  guint i, length;

  data_dirs = nemo_get_system_data_dirs ();
  length = g_strv_length ((char **) data_dirs);

  // codeql[cpp/memory-never-freed] kept for the life of the process, through g_once
  thumbs_dirs = g_new (gchar *, length + 2);
  thumbs_dirs[0] = g_build_filename (g_get_user_data_dir (), "thumbnailers", NULL);
  for (i = 0; i < length; i++)
    thumbs_dirs[i + 1] = g_build_filename (data_dirs[i], "thumbnailers", NULL);
  thumbs_dirs[length + 1] = NULL;

  return thumbs_dirs;
}

static const gchar * const *
get_thumbnailers_dirs (void)
{
  static GOnce once_init = G_ONCE_INIT;
  return g_once (&once_init, init_thumbnailers_dirs, NULL);
}

static void
size_prepared_cb (GdkPixbufLoader *loader, 
		  int              width,
		  int              height,
		  gpointer         data)
{
  SizePrepareContext *info = data;
  
  g_return_if_fail (width > 0 && height > 0);
  
  info->input_width = width;
  info->input_height = height;
  
  if (width < info->width && height < info->height) return;
  
  if (info->preserve_aspect_ratio && 
      (info->width > 0 || info->height > 0)) {
    if (info->width < 0)
      {
	width = width * (double)info->height/(double)height;
	height = info->height;
      }
    else if (info->height < 0)
      {
	height = height * (double)info->width/(double)width;
	width = info->width;
      }
    else if ((double)height * (double)info->width >
	     (double)width * (double)info->height) {
      width = 0.5 + (double)width * (double)info->height / (double)height;
      height = info->height;
    } else {
      height = 0.5 + (double)height * (double)info->width / (double)width;
      width = info->width;
    }

    /* A long thin image rounds its short side down to nothing - a 5000x1 png
     * asks the loader for 128x0, which it can't make. Keep the pixel. */
    width = MAX (width, 1);
    height = MAX (height, 1);
  } else {
    if (info->width > 0)
      width = info->width;
    if (info->height > 0)
      height = info->height;
  }
  
  gdk_pixbuf_loader_set_size (loader, width, height);
}

static GdkPixbufLoader *
create_loader (GFile        *file,
               const guchar *data,
               gsize         size,
               gboolean      by_content)
{
  GdkPixbufLoader *loader;
  GError *error = NULL;
  char *mime_type;
  char *filename;

  char *content_type;

  /* With no type, the loader picks one from the first bytes. */
  if (by_content)
    return gdk_pixbuf_loader_new ();

  loader = NULL;

  /* need to specify the type here because the gdk_pixbuf_loader_write
     doesn't have access to the filename in order to correct detect
     the image type. */
  filename = g_file_get_basename (file);
  content_type = g_content_type_guess (filename, data, size, NULL);
  g_free (filename);

  /* the loader wants a real mime type; on win32 the content type is a bare
     extension, so convert (a no-op on unix) */
  mime_type = content_type != NULL ? g_content_type_get_mime_type (content_type) : NULL;
  g_free (content_type);

  if (mime_type != NULL) {
    loader = gdk_pixbuf_loader_new_with_mime_type (mime_type, &error);
  }

  if (loader == NULL) {
    if (error != NULL) {
      g_debug ("Unable to create loader for mime type %s: %s", mime_type, error->message);
      g_clear_error (&error);
    }
    loader = gdk_pixbuf_loader_new ();
  }
  g_free (mime_type);

  return loader;
}

/* Fed to the loader a chunk at a time, so a cancel is seen between chunks
 * even though no loader takes one. A loader that keeps everything for its
 * close, such as TIFF, still decodes there to the end. */
static GdkPixbuf *
_gdk_pixbuf_new_from_uri_at_scale (const char   *uri,
				   gint          width,
				   gint          height,
				   gboolean      preserve_aspect_ratio,
				   gboolean      by_content,
				   GCancellable *cancellable)
{
    gboolean result;
    guchar buffer[LOAD_BUFFER_SIZE];
    gssize bytes_read;
    GdkPixbufLoader *loader = NULL;
    GdkPixbuf *pixbuf;	
    GdkPixbufAnimation *animation;
    GdkPixbufAnimationIter *iter;
    gboolean has_frame;
    /* Read at the end even when no size was asked for and the loader never set it. */
    SizePrepareContext info = { 0 };
    GFile *file;
    GFileInfo *file_info;
    GInputStream *input_stream;
    GError *error = NULL;

    g_return_val_if_fail (uri != NULL, NULL);

    input_stream = NULL;

    file = g_file_new_for_uri (uri);

    /* First see if we can get an input stream via preview::icon  */
    file_info = g_file_query_info (file,
                                   G_FILE_ATTRIBUTE_PREVIEW_ICON,
                                   G_FILE_QUERY_INFO_NONE,
                                   cancellable,
                                   NULL); /* return location for GError */
    if (file_info != NULL) {
        GObject *object;

        object = g_file_info_get_attribute_object (file_info,
                                                   G_FILE_ATTRIBUTE_PREVIEW_ICON);
        if (object != NULL && G_IS_LOADABLE_ICON (object)) {
            input_stream = g_loadable_icon_load (G_LOADABLE_ICON (object),
                                                 0,     /* size */
                                                 NULL,  /* return location for type */
                                                 cancellable,
                                                 NULL); /* return location for GError */
        }
        g_object_unref (file_info);
    }

    if (input_stream == NULL) {
        input_stream = G_INPUT_STREAM (g_file_read (file, cancellable, &error));
        if (input_stream == NULL) {
            if (error != NULL) {
                g_debug ("Unable to create an input stream for %s: %s", uri, error->message);
                g_clear_error (&error);
            }
	    g_object_unref (file);
            return NULL;
        }
    }

    has_frame = FALSE;

    result = FALSE;
    while (!has_frame) {

	bytes_read = g_input_stream_read (input_stream,
					  buffer,
					  sizeof (buffer),
					  cancellable,
					  &error);
        if (error != NULL) {
            g_debug ("Error reading from %s: %s", uri, error->message);
            g_clear_error (&error);
        }
	if (bytes_read == -1) {
	    break;
	}
	result = TRUE;
	if (bytes_read == 0) {
	    break;
	}

        if (loader == NULL) {
            loader = create_loader (file, buffer, bytes_read, by_content);
            if (1 <= width || 1 <= height) {
              info.width = width;
              info.height = height;
              info.input_width = info.input_height = 0;
              info.preserve_aspect_ratio = preserve_aspect_ratio;
              g_signal_connect (loader, "size-prepared", G_CALLBACK (size_prepared_cb), &info);
            }
            g_assert (loader != NULL);
        }

	if (!gdk_pixbuf_loader_write (loader,
				      (unsigned char *)buffer,
				      bytes_read,
				      &error)) {
            g_debug ("Error creating thumbnail for %s: %s", uri, error->message);
            g_clear_error (&error);
	    result = FALSE;
	    break;
	}

	animation = gdk_pixbuf_loader_get_animation (loader);
	if (animation) {
		iter = gdk_pixbuf_animation_get_iter (animation, NULL);
		if (!gdk_pixbuf_animation_iter_on_currently_loading_frame (iter)) {
			has_frame = TRUE;
		}
		g_object_unref (iter);
	}
    }

    if (!GDK_IS_PIXBUF_LOADER (loader)) {
        g_input_stream_close (input_stream, NULL, NULL);
        g_object_unref (input_stream);
        g_object_unref (file);
        return NULL;
    }

    gdk_pixbuf_loader_close (loader, NULL);

    /* Stopped partway, so what the loader has is only the top of it. */
    if (g_cancellable_is_cancelled (cancellable)) {
        result = FALSE;
    }

    if (!result) {
	g_object_unref (G_OBJECT (loader));
	g_input_stream_close (input_stream, NULL, NULL);
	g_object_unref (input_stream);
	g_object_unref (file);
	return NULL;
    }

    g_input_stream_close (input_stream, NULL, NULL);
    g_object_unref (input_stream);
    g_object_unref (file);

    pixbuf = gdk_pixbuf_loader_get_pixbuf (loader);
    if (pixbuf != NULL) {
	g_object_ref (G_OBJECT (pixbuf));
	g_object_set_data (G_OBJECT (pixbuf), "gnome-original-width",
			   GINT_TO_POINTER (info.input_width));
	g_object_set_data (G_OBJECT (pixbuf), "gnome-original-height",
			   GINT_TO_POINTER (info.input_height));
    }
    g_object_unref (G_OBJECT (loader));

    return pixbuf;
}

static void
nemo_desktop_thumbnail_factory_finalize (GObject *object)
{
  NemoDesktopThumbnailFactory *factory;
  NemoDesktopThumbnailFactoryPrivate *priv;
  
  factory = NEMO_DESKTOP_THUMBNAIL_FACTORY (object);

  priv = factory->priv;

  if (priv->thumbnailers)
    {
      g_list_free_full (priv->thumbnailers, (GDestroyNotify)thumbnailer_unref);
      priv->thumbnailers = NULL;
    }

  g_clear_pointer (&priv->mime_types_map, g_hash_table_destroy);

  if (priv->monitors)
    {
      g_list_free_full (priv->monitors, (GDestroyNotify)g_object_unref);
      priv->monitors = NULL;
    }

  g_mutex_clear (&priv->lock);

  g_clear_pointer (&priv->disabled_types, g_strfreev);

  /* The group belongs to the config store, so only the handlers are ours to
   * clean up - dropping a ref here took one we never held, and leaving them
   * connected let a later settings change call back into a dead factory. */
  if (priv->settings != NULL)
    {
      g_clear_signal_handler (&priv->disable_all_handler, priv->settings);
      g_clear_signal_handler (&priv->disable_handler, priv->settings);
      priv->settings = NULL;
    }

  if (G_OBJECT_CLASS (parent_class)->finalize)
    (* G_OBJECT_CLASS (parent_class)->finalize) (object);
}

/* These should be called with the lock held */
static void
nemo_desktop_thumbnail_factory_register_mime_types (NemoDesktopThumbnailFactory *factory,
                                                     Thumbnailer                  *thumb)
{
  NemoDesktopThumbnailFactoryPrivate *priv = factory->priv;
  gint i;

  for (i = 0; thumb->mime_types[i]; i++)
    {
      if (!g_hash_table_lookup (priv->mime_types_map, thumb->mime_types[i]))
        g_hash_table_insert (priv->mime_types_map,
                             g_strdup (thumb->mime_types[i]),
                             thumbnailer_ref (thumb));
    }
}

static void
nemo_desktop_thumbnail_factory_add_thumbnailer (NemoDesktopThumbnailFactory *factory,
                                                 Thumbnailer                  *thumb)
{
  NemoDesktopThumbnailFactoryPrivate *priv = factory->priv;

  nemo_desktop_thumbnail_factory_register_mime_types (factory, thumb);
  priv->thumbnailers = g_list_prepend (priv->thumbnailers, thumb);
}

/* Reads priv->disabled / priv->disabled_types, both mutated under priv->lock. Caller MUST hold priv->lock, which is non-recursive, so it's not locked here. */
static gboolean
nemo_desktop_thumbnail_factory_is_disabled (NemoDesktopThumbnailFactory *factory,
                                             const gchar                  *mime_type)
{
  NemoDesktopThumbnailFactoryPrivate *priv = factory->priv;
  guint i;

  if (priv->disabled)
    return TRUE;

  if (!priv->disabled_types)
    return FALSE;

  for (i = 0; priv->disabled_types[i]; i++)
    {
      if (g_strcmp0 (priv->disabled_types[i], mime_type) == 0)
        return TRUE;
    }

#ifdef NEMO_CONTENT_TYPE_NOT_MIME
  {
    g_autofree gchar *real_mime = nemo_content_type_get_mime_type (mime_type);

    for (i = 0; priv->disabled_types[i]; i++)
      {
        if (g_strcmp0 (priv->disabled_types[i], real_mime) == 0)
          return TRUE;
      }
  }
#endif

  return FALSE;
}

/* On Windows a file's type is its extension and on macOS a UTI, while a
 * thumbnailer lists MIME types. Caller holds priv->lock.
 * Returns: (transfer none) */
static Thumbnailer *
lookup_thumbnailer (NemoDesktopThumbnailFactory *factory,
                    const gchar                  *mime_type)
{
  Thumbnailer *thumb = g_hash_table_lookup (factory->priv->mime_types_map, mime_type);

#ifdef NEMO_CONTENT_TYPE_NOT_MIME
  if (thumb == NULL)
    {
      g_autofree gchar *real_mime = nemo_content_type_get_mime_type (mime_type);

      thumb = g_hash_table_lookup (factory->priv->mime_types_map, real_mime);
    }
#endif

  return thumb;
}

static gboolean
remove_thumbnailer_from_mime_type_map (G_GNUC_UNUSED gchar       *key,
                                       Thumbnailer *value,
                                       gchar       *path)
{
  return (strcmp (value->path, path) == 0);
}


static void
update_or_create_thumbnailer (NemoDesktopThumbnailFactory *factory,
                              const gchar                  *path)
{
  NemoDesktopThumbnailFactoryPrivate *priv = factory->priv;
  GList *l;
  Thumbnailer *thumb;
  gboolean found = FALSE;

  g_mutex_lock (&priv->lock);

  for (l = priv->thumbnailers; l != NULL; l = g_list_next (l))
    {
      thumb = (Thumbnailer *)l->data;

      if (strcmp (thumb->path, path) != 0)
        continue;

      found = TRUE;

      /* First remove the mime_types associated to this thumbnailer */
      g_hash_table_foreach_remove (priv->mime_types_map,
                                   (GHRFunc)remove_thumbnailer_from_mime_type_map,
                                   (gpointer)path);
      if (!thumbnailer_reload (thumb))
          priv->thumbnailers = g_list_delete_link (priv->thumbnailers, l);
      else
          nemo_desktop_thumbnail_factory_register_mime_types (factory, thumb);

      /* Nothing may touch l past the delete above - the loop increment
       * included, which is what the old !found condition let it do. */
      break;
    }

  if (!found)
    {
      thumb = thumbnailer_new (path);
      if (thumb)
        nemo_desktop_thumbnail_factory_add_thumbnailer (factory, thumb);
    }

  g_mutex_unlock (&priv->lock);
}

static void
remove_thumbnailer (NemoDesktopThumbnailFactory *factory,
                    const gchar                  *path)
{
  NemoDesktopThumbnailFactoryPrivate *priv = factory->priv;
  GList *l;
  Thumbnailer *thumb;

  g_mutex_lock (&priv->lock);

  for (l = priv->thumbnailers; l; l = g_list_next (l))
    {
      thumb = (Thumbnailer *)l->data;

      if (strcmp (thumb->path, path) == 0)
        {
          priv->thumbnailers = g_list_delete_link (priv->thumbnailers, l);
          g_hash_table_foreach_remove (priv->mime_types_map,
                                       (GHRFunc)remove_thumbnailer_from_mime_type_map,
                                       (gpointer)path);
          thumbnailer_unref (thumb);

          break;
        }
    }

  g_mutex_unlock (&priv->lock);
}

static void
thumbnailers_directory_changed (G_GNUC_UNUSED GFileMonitor                 *monitor,
                                GFile                        *file,
                                G_GNUC_UNUSED GFile                        *other_file,
                                GFileMonitorEvent             event_type,
                                NemoDesktopThumbnailFactory *factory)
{
  gchar *path;

  switch (event_type)
    {
    case G_FILE_MONITOR_EVENT_CREATED:
    case G_FILE_MONITOR_EVENT_CHANGED:
    case G_FILE_MONITOR_EVENT_DELETED:
      path = g_file_get_path (file);
      if (!g_str_has_suffix (path, THUMBNAILER_EXTENSION))
        {
          g_free (path);
          return;
        }

      if (event_type == G_FILE_MONITOR_EVENT_DELETED)
        remove_thumbnailer (factory, path);
      else
        update_or_create_thumbnailer (factory, path);

      g_free (path);
      break;
    default:
      break;
    }
}

static void
nemo_desktop_thumbnail_factory_load_thumbnailers (NemoDesktopThumbnailFactory *factory)
{
  NemoDesktopThumbnailFactoryPrivate *priv = factory->priv;
  const gchar * const *dirs;
  guint i;

  if (priv->loaded)
    return;

  dirs = get_thumbnailers_dirs ();
  for (i = 0; dirs[i]; i++)
    {
      const gchar *path = dirs[i];
      GDir *dir;
      GFile *dir_file;
      GFileMonitor *monitor;
      const gchar *dirent;

      dir = g_dir_open (path, 0, NULL);
      if (!dir)
        continue;

      /* Monitor dir */
      dir_file = g_file_new_for_path (path);
      monitor = g_file_monitor_directory (dir_file,
                                          G_FILE_MONITOR_NONE,
                                          NULL, NULL);
      if (monitor)
        {
          g_signal_connect (monitor, "changed",
                            G_CALLBACK (thumbnailers_directory_changed),
                            factory);
          priv->monitors = g_list_prepend (priv->monitors, monitor);
        }
      g_object_unref (dir_file);

      while ((dirent = g_dir_read_name (dir)))
        {
          Thumbnailer *thumb;
          gchar       *filename;

          if (!g_str_has_suffix (dirent, THUMBNAILER_EXTENSION))
            continue;

          filename = g_build_filename (path, dirent, NULL);
          thumb = thumbnailer_new (filename);
          g_free (filename);

          if (thumb)
            nemo_desktop_thumbnail_factory_add_thumbnailer (factory, thumb);
        }

      g_dir_close (dir);
    }

  priv->loaded = TRUE;
}

static void
external_thumbnailers_disabled_all_changed_cb (G_GNUC_UNUSED NemoConfigGroup              *settings,
                                               G_GNUC_UNUSED const gchar                  *key,
                                               NemoDesktopThumbnailFactory *factory)
{
  NemoDesktopThumbnailFactoryPrivate *priv = factory->priv;

  g_mutex_lock (&priv->lock);

  priv->disabled = nemo_config_get_boolean (priv->settings, "disable-all");
  if (priv->disabled)
    {
      g_strfreev (priv->disabled_types);
      priv->disabled_types = NULL;
    }
  else
    {
      g_strfreev (priv->disabled_types);
      priv->disabled_types = nemo_config_get_strv (priv->settings, "disable");
      nemo_desktop_thumbnail_factory_load_thumbnailers (factory);
    }

  g_mutex_unlock (&priv->lock);
}

static void
external_thumbnailers_disabled_changed_cb (G_GNUC_UNUSED NemoConfigGroup              *settings,
                                           G_GNUC_UNUSED const gchar                  *key,
                                           NemoDesktopThumbnailFactory *factory)
{
  NemoDesktopThumbnailFactoryPrivate *priv = factory->priv;

  g_mutex_lock (&priv->lock);

  if (!priv->disabled)
    {
      g_strfreev (priv->disabled_types);
      priv->disabled_types = nemo_config_get_strv (priv->settings, "disable");
    }

  g_mutex_unlock (&priv->lock);
}

static void
nemo_desktop_thumbnail_factory_init (NemoDesktopThumbnailFactory *factory)
{
  NemoDesktopThumbnailFactoryPrivate *priv;
  
  factory->priv = nemo_desktop_thumbnail_factory_get_instance_private (factory);

  priv = factory->priv;
  priv->mime_types_map = g_hash_table_new_full (g_str_hash,
                                                g_str_equal,
                                                (GDestroyNotify)g_free,
                                                (GDestroyNotify)thumbnailer_unref);

  g_mutex_init (&priv->lock);

  priv->settings = nemo_config_get_group ("thumbnailers");
  priv->disabled = nemo_config_get_boolean (priv->settings, "disable-all");
  if (!priv->disabled)
    priv->disabled_types = nemo_config_get_strv (priv->settings, "disable");
  priv->disable_all_handler = g_signal_connect (priv->settings, "changed::disable-all",
                                                G_CALLBACK (external_thumbnailers_disabled_all_changed_cb),
                                                factory);
  priv->disable_handler = g_signal_connect (priv->settings, "changed::disable",
                                            G_CALLBACK (external_thumbnailers_disabled_changed_cb),
                                            factory);

  if (!priv->disabled)
    nemo_desktop_thumbnail_factory_load_thumbnailers (factory);
}

static void
nemo_desktop_thumbnail_factory_class_init (NemoDesktopThumbnailFactoryClass *class)
{
  GObjectClass *gobject_class;

  gobject_class = G_OBJECT_CLASS (class);
	
  gobject_class->finalize = nemo_desktop_thumbnail_factory_finalize;
}

/**
 * nemo_desktop_thumbnail_factory_new:
 * Creates a new #NemoDesktopThumbnailFactory.
 *
 * This function must be called on the main thread.
 * 
 * Return value: (transfer full): a new #NemoDesktopThumbnailFactory. Unref with g_object_unref.
 *
 * Since: 2.2
 **/
NemoDesktopThumbnailFactory *
nemo_desktop_thumbnail_factory_new (void)
{
  return g_object_new (NEMO_DESKTOP_TYPE_THUMBNAIL_FACTORY, NULL);
}

static gboolean
mimetype_supported_by_gdk_pixbuf (const char *mime_type)
{
    guint i;
    static gsize formats_hash = 0;
    gchar *key;
    gboolean result;

    if (g_once_init_enter (&formats_hash)) {
        GSList *formats, *list;
        GHashTable *hash;

        hash = g_hash_table_new_full (g_str_hash,
                                      g_str_equal,
                                      g_free, NULL);

        formats = gdk_pixbuf_get_formats ();
        list = formats;

        while (list) {
            GdkPixbufFormat *format = list->data;
            gchar **mime_types;

            mime_types = gdk_pixbuf_format_get_mime_types (format);

            for (i = 0; mime_types[i] != NULL; i++)
              {
                    g_hash_table_insert (hash,
                                         g_strdup (mime_types[i]),
                                         GUINT_TO_POINTER (1));

#ifndef G_OS_WIN32
                    key = g_content_type_from_mime_type (mime_types[i]);
                    if (key != NULL)
                        g_hash_table_insert (hash, key, GUINT_TO_POINTER (1));
#endif
              }

            g_strfreev (mime_types);
            list = list->next;
        }

        g_slist_free (formats);

        g_once_init_leave (&formats_hash, (gsize) hash);
    }

    result = g_hash_table_lookup ((void*)formats_hash, mime_type) != NULL;
    if (!result) {
#ifdef G_OS_WIN32
        /* The type there is the extension as written, ".JPG" as much as
           ".jpg", while image/jpeg maps back to ".jpg" alone. Only the mime
           behind them is the same string. */
        key = nemo_content_type_get_mime_type (mime_type);
#else
        key = g_content_type_from_mime_type (mime_type);
#endif
        if (key != NULL)
            result = g_hash_table_lookup ((void*)formats_hash, key) != NULL;
        g_free (key);
    }

    return result;
}

/* Whether anything here knows how to draw this type at all. It asks nothing of the shared cache, since thumbnails are no longer written there. */
gboolean
nemo_desktop_thumbnail_factory_can_make (NemoDesktopThumbnailFactory *factory,
					  const char            *uri,
					  const char            *mime_type)
{
  Thumbnailer *thumb;

  if (mime_type == NULL)
    return FALSE;

  /* Don't thumbnail thumbnails */
  if (uri &&
      strncmp (uri, "file:/", 6) == 0 &&
      strstr (uri, "/thumbnails/") != NULL)
    return FALSE;

  g_mutex_lock (&factory->priv->lock);

  if (nemo_desktop_thumbnail_factory_is_disabled (factory, mime_type))
    {
      g_mutex_unlock (&factory->priv->lock);
      return FALSE;
    }

  thumb = lookup_thumbnailer (factory, mime_type);

  g_mutex_unlock (&factory->priv->lock);

  return thumb != NULL || mimetype_supported_by_gdk_pixbuf (mime_type) ||
         nemo_office_type_ok (mime_type) ||
         nemo_psd_type_ok (mime_type) || nemo_raw_type_ok (mime_type) ||
         nemo_magick_type_ok (uri);
}

static char *
expand_thumbnailing_script (const char *script,
			    const int   size, 
			    const char *inuri,
			    const char *outfile)
{
  GString *str;
  const char *p, *last;
  char *localfile, *quoted;
  gboolean got_in;

  str = g_string_new (NULL);
  
  got_in = FALSE;
  last = script;
  while ((p = strchr (last, '%')) != NULL)
    {
      g_string_append_len (str, last, p - last);
      p++;

      switch (*p) {
      case 'u':
	quoted = nemo_user_text_quote (inuri);
	g_string_append (str, quoted);
	g_free (quoted);
	got_in = TRUE;
	p++;
	break;
      case 'i':
	localfile = g_filename_from_uri (inuri, NULL, NULL);
	if (localfile)
	  {
	    quoted = nemo_user_text_quote (localfile);
	    g_string_append (str, quoted);
	    got_in = TRUE;
	    g_free (quoted);
	    g_free (localfile);
	  }
	p++;
	break;
      case 'o':
	quoted = nemo_user_text_quote (outfile);
	g_string_append (str, quoted);
	g_free (quoted);
	p++;
	break;
      case 's':
	g_string_append_printf (str, "%d", size);
	p++;
	break;
      case '%':
	g_string_append_c (str, '%');
	p++;
	break;
      case 0:
      default:
	break;
      }
      last = p;
    }
  g_string_append (str, last);

  if (got_in)
    return g_string_free (str, FALSE);

  g_string_free (str, TRUE);
  return NULL;
}

#ifdef G_OS_WIN32
/* GLib starts a program through a helper of its own, which gave a console
 * thumbnailer a console window each time, and which never started it at all
 * from inside the single exe. */
static gboolean
run_thumbnailer_script (const char *command_line, GCancellable *cancellable)
{
  gchar **argv = NULL;
  gboolean late = FALSE;
  gboolean ok;

  if (!nemo_user_text_split_command (command_line, NULL, &argv, NULL))
    return FALSE;

  ok = nemo_launch_win32_pipe ((const gchar * const *) argv, NULL, THUMBNAILER_TIMEOUT_SECONDS,
                               cancellable, NULL, &late);
  g_strfreev (argv);

  if (late)
    g_warning ("Thumbnailer took longer than %d seconds, gave up on it: %s",
               THUMBNAILER_TIMEOUT_SECONDS, command_line);

  return ok;
}
#else
typedef struct {
  GSubprocess *proc;
  GMainLoop   *loop;
  gboolean     timed_out;
  gboolean     stopped;
  gboolean     ok;
} ScriptRun;

static gboolean
script_timed_out (gpointer data)
{
  ScriptRun *run = data;

  run->timed_out = TRUE;
  g_subprocess_force_exit (run->proc);

  return G_SOURCE_REMOVE;
}

/* Nothing wants the picture any more, so the helper is ended like a timeout.
 * Runs on the thread that canceled. g_subprocess_force_exit is safe from any
 * thread, and the disconnect after the loop waits for this to finish. A
 * cancellable source on the private context instead let a cancel from another
 * thread write into the context after it was freed, and quitting hung. */
static void
script_cancelled (G_GNUC_UNUSED GCancellable *cancellable, gpointer data)
{
  ScriptRun *run = data;

  run->stopped = TRUE;
  g_subprocess_force_exit (run->proc);
}

static void
script_finished (GObject *source, GAsyncResult *result, gpointer data)
{
  ScriptRun *run = data;

  run->ok = g_subprocess_wait_check_finish (G_SUBPROCESS (source), result, NULL);
  g_main_loop_quit (run->loop);
}

/* Runs a thumbnailer command line, giving up on it after THUMBNAILER_TIMEOUT_SECONDS.
 * There is no timeout on a plain spawn, and these are worker threads out of a pool
 * of 1 to 4 - a single helper that never exits used to cost that slot for the
 * rest of the session, and 4 of them stopped thumbnailing altogether. */
static gboolean
run_thumbnailer_script (const char *command_line, GCancellable *cancellable)
{
  GMainContext *context;
  GSource *timeout;
  gulong stop = 0;
  GSubprocess *proc;
  ScriptRun run = { 0 };
  gchar **argv = NULL;
  gboolean ok;

  if (!nemo_user_text_split_command (command_line, NULL, &argv, NULL))
    return FALSE;

  /* Private context so the wait and the timeout run here rather than on
   * whatever context this worker thread happens to be running under. */
  context = g_main_context_new ();
  g_main_context_push_thread_default (context);

  proc = g_subprocess_newv ((const gchar * const *) argv,
                            G_SUBPROCESS_FLAGS_NONE, NULL);
  g_strfreev (argv);

  if (proc == NULL)
    {
      g_main_context_pop_thread_default (context);
      g_main_context_unref (context);
      return FALSE;
    }

  run.proc = proc;
  run.loop = g_main_loop_new (context, FALSE);

  g_subprocess_wait_check_async (proc, NULL, script_finished, &run);

  timeout = g_timeout_source_new_seconds (THUMBNAILER_TIMEOUT_SECONDS);
  g_source_set_callback (timeout, script_timed_out, &run, NULL);
  g_source_attach (timeout, context);

  if (cancellable != NULL)
    stop = g_cancellable_connect (cancellable, G_CALLBACK (script_cancelled), &run, NULL);

  /* Killing the child completes the wait, so the loop still ends by itself
   * and the process is reaped rather than left behind. */
  g_main_loop_run (run.loop);
  g_cancellable_disconnect (cancellable, stop);

  if (run.timed_out)
    g_warning ("Thumbnailer took longer than %d seconds, gave up on it: %s",
               THUMBNAILER_TIMEOUT_SECONDS, command_line);

  ok = run.ok && !run.stopped;

  g_source_destroy (timeout);
  g_source_unref (timeout);
  g_main_loop_unref (run.loop);
  g_object_unref (proc);
  g_main_context_pop_thread_default (context);
  g_main_context_unref (context);

  return ok;
}
#endif

/* The type from the file's first bytes alone, or NULL for an empty file or one nothing here knows. gdk-pixbuf's own check goes first, since GLib looks only at the name on Windows and macOS. */
static char *
sniff_mime_type (const char *uri, GCancellable *cancellable)
{
  g_autoptr (GFile) file = g_file_new_for_uri (uri);
  g_autoptr (GFileInputStream) stream = NULL;
  g_autoptr (GdkPixbufLoader) loader = NULL;
  GdkPixbufFormat *format;
  guchar head[LOAD_BUFFER_SIZE];
  gsize got = 0;
  char *mime = NULL;

  stream = g_file_read (file, cancellable, NULL);
  if (stream == NULL ||
      !g_input_stream_read_all (G_INPUT_STREAM (stream), head, sizeof (head), &got, cancellable, NULL) ||
      got == 0)
    return NULL;

  /* The loader picks its module once it has a full header or is closed, so the format is read after the close. A failed write closes it already. */
  loader = gdk_pixbuf_loader_new ();
  if (gdk_pixbuf_loader_write (loader, head, got, NULL))
    gdk_pixbuf_loader_close (loader, NULL);

  format = gdk_pixbuf_loader_get_format (loader);
  if (format != NULL)
    {
      g_auto (GStrv) types = gdk_pixbuf_format_get_mime_types (format);

      if (types != NULL && types[0] != NULL)
        mime = g_strdup (types[0]);
    }

#if !defined (G_OS_WIN32) && !defined (__APPLE__)
  if (mime == NULL)
    {
      gboolean uncertain = FALSE;
      g_autofree char *type = g_content_type_guess (NULL, head, got, &uncertain);

      if (!uncertain && type != NULL && !g_content_type_is_unknown (type))
        mime = g_content_type_get_mime_type (type);
    }
#endif

  return mime;
}

/* Every reader that takes `mime_type`, best first. by_content is the second pass on a file its name lied about: the pixbuf loader goes by the bytes, and ImageMagick, which goes by the name, was already asked. */
static GdkPixbuf *
render_as_type (NemoDesktopThumbnailFactory *factory,
                const char                  *uri,
                const char                  *mime_type,
                int                          size,
                gboolean                     by_content,
                GCancellable                *cancellable,
                int                         *original_width,
                int                         *original_height)
{
  GdkPixbuf *pixbuf = NULL;
  char *script, *expanded_script;
  char *tmpname;
  gboolean disabled = FALSE;

  script = NULL;
  g_mutex_lock (&factory->priv->lock);

  disabled = nemo_desktop_thumbnail_factory_is_disabled (factory, mime_type);

  if (!disabled)
    {
      Thumbnailer *thumb;

      thumb = lookup_thumbnailer (factory, mime_type);
      if (thumb)
        script = g_strdup (thumb->command);
    }
  g_mutex_unlock (&factory->priv->lock);

  /* Ahead of any installed thumbnailer, so no program is started for these. */
  if (!disabled && nemo_office_type_ok (mime_type))
    pixbuf = nemo_office_thumbnail_uri (uri, size, cancellable);

  if (script && pixbuf == NULL && !g_cancellable_is_cancelled (cancellable))
    {
      int fd;

      /* cppcheck-suppress invalidFunctionArgStr - arg 2 is an out param, not a string */
      fd = g_file_open_tmp (".nemo_desktop_thumbnail.XXXXXX", &tmpname, NULL);

      if (fd != -1)
	{
	  close (fd);

	  expanded_script = expand_thumbnailing_script (script, size, uri, tmpname);
	  if (expanded_script != NULL && run_thumbnailer_script (expanded_script, cancellable))
	    {
	      pixbuf = gdk_pixbuf_new_from_file (tmpname, NULL);
	    }

	  g_free (expanded_script);
	  g_unlink (tmpname);
	  g_free (tmpname);
	}
    }
  g_free (script);

  /* Fall back to gdk-pixbuf */
  if (!disabled && pixbuf == NULL && mimetype_supported_by_gdk_pixbuf (mime_type))
    {
      pixbuf = _gdk_pixbuf_new_from_uri_at_scale (uri, size, size, TRUE, by_content, cancellable);

      if (pixbuf != NULL)
        {
          *original_width = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (pixbuf),
                                                                "gnome-original-width"));
          *original_height = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (pixbuf),
                                                                 "gnome-original-height"));
        }
    }
      
  if (!disabled && pixbuf == NULL && nemo_psd_type_ok (mime_type))
    pixbuf = nemo_psd_load_uri (uri, size, cancellable);

  if (!disabled && pixbuf == NULL && nemo_raw_type_ok (mime_type))
    pixbuf = nemo_raw_load_uri (uri, size, cancellable);

  if (!disabled && !by_content && pixbuf == NULL && nemo_magick_type_ok (uri))
    pixbuf = nemo_magick_load_uri (uri, size, cancellable);

  return pixbuf;
}

/* The same, at any size rather than the 2 the shared cache has folders for.
 * An external thumbnailer is free to hand back something smaller than asked.
 * Once @cancellable is canceled every reader stops and the answer is NULL,
 * which the caller tells apart from a failure by the cancellable.
 * Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_desktop_thumbnail_factory_generate_thumbnail_at_size (NemoDesktopThumbnailFactory *factory,
							    const char            *uri,
							    const char            *mime_type,
							    int                    size,
							    GCancellable          *cancellable)
{
  GdkPixbuf *pixbuf, *scaled, *tmp_pixbuf;
  int width, height;
  int original_width = 0;
  int original_height = 0;
  char dimension[12];
  double scale;

  g_return_val_if_fail (uri != NULL, NULL);
  g_return_val_if_fail (mime_type != NULL, NULL);
  g_return_val_if_fail (size > 0, NULL);

  pixbuf = render_as_type (factory, uri, mime_type, size, FALSE, cancellable, &original_width, &original_height);

  /* A name can lie about what is inside, such as a WebP saved as .jpg, so a file nothing could read goes again under the type its bytes say. */
  if (pixbuf == NULL && !g_cancellable_is_cancelled (cancellable))
    {
      g_autofree char *real_type = sniff_mime_type (uri, cancellable);

      if (real_type != NULL && !nemo_content_type_equals (mime_type, real_type))
        pixbuf = render_as_type (factory, uri, real_type, size, TRUE, cancellable, &original_width, &original_height);
    }

  if (g_cancellable_is_cancelled (cancellable))
    g_clear_object (&pixbuf);

  if (pixbuf == NULL)
    return NULL;

  /* The pixbuf loader may attach an "orientation" option to the pixbuf,
     if the tiff or exif jpeg file had an orientation tag. Rotate/flip
     the pixbuf as specified by this tag, if present. */
  tmp_pixbuf = gdk_pixbuf_apply_embedded_orientation (pixbuf);
  g_object_unref (pixbuf);
  pixbuf = tmp_pixbuf;

  width = gdk_pixbuf_get_width (pixbuf);
  height = gdk_pixbuf_get_height (pixbuf);
  
  if (width > size || height > size)
    {
      const gchar *orig_width, *orig_height;
      scale = (double)size / MAX (width, height);

      /* Same rounding trap as the loader above, and scale_down_pixbuf returns
       * a zero side with NULL, which used to go straight on being used. */
      scaled = nemo_desktop_thumbnail_scale_down_pixbuf (pixbuf,
						  MAX ((int) floor (width * scale + 0.5), 1),
						  MAX ((int) floor (height * scale + 0.5), 1));

      if (scaled == NULL)
        {
          g_object_unref (pixbuf);
          return NULL;
        }

      orig_width = gdk_pixbuf_get_option (pixbuf, "tEXt::Thumb::Image::Width");
      orig_height = gdk_pixbuf_get_option (pixbuf, "tEXt::Thumb::Image::Height");

      if (orig_width != NULL) {
	      gdk_pixbuf_set_option (scaled, "tEXt::Thumb::Image::Width", orig_width);
      }
      if (orig_height != NULL) {
	      gdk_pixbuf_set_option (scaled, "tEXt::Thumb::Image::Height", orig_height);
      }
      
      g_object_unref (pixbuf);
      pixbuf = scaled;
    }
  
  if (original_width > 0) {
	  g_snprintf (dimension, sizeof (dimension), "%i", original_width);
	  gdk_pixbuf_set_option (pixbuf, "tEXt::Thumb::Image::Width", dimension);
  }
  if (original_height > 0) {
	  g_snprintf (dimension, sizeof (dimension), "%i", original_height);
	  gdk_pixbuf_set_option (pixbuf, "tEXt::Thumb::Image::Height", dimension);
  }

  return pixbuf;
}

static void
fix_owner (const gchar *path, uid_t uid, gid_t gid)
{
    G_GNUC_UNUSED int res;

    /* lchown, not chown - this runs as root over a cache dir the real user
     * owns, so a symlink planted there would otherwise hand away any file
     * it points at. */
    res = lchown (path, uid, gid);
}

static gboolean
access_ok (const gchar *path, uid_t uid, gid_t gid)
{
    /* user mode will always trip on this */
    if (g_access (path, R_OK|W_OK) != 0) {
        if (errno != ENOENT && errno != EFAULT)
            return FALSE;
        else
            return TRUE;
    }

    /* root will need to check against the real user */

    GStatBuf buf;

    gint ret = g_stat (path, &buf);

    if (ret == 0) {
        if (buf.st_uid != uid || buf.st_gid != gid || (buf.st_mode & (S_IRUSR|S_IWUSR)) == 0)
            return FALSE;
    }

    return TRUE;
}

static void
recursively_fix_file (const gchar *path, uid_t uid, gid_t gid)
{
    /* Never follow a link out of the cache: take the link itself and stop.
     * g_file_test/g_access/g_stat all resolve the target. */
    if (g_file_test (path, G_FILE_TEST_IS_SYMLINK)) {
        fix_owner (path, uid, gid);
        return;
    }

    if (!access_ok (path, uid, gid))
        fix_owner (path, uid, gid);

    if (g_file_test (path, G_FILE_TEST_IS_DIR)) {
        GDir *dir = g_dir_open (path, 0, NULL);

        if (dir) {
            const char *name;

            while ((name = g_dir_read_name (dir))) {
                gchar *filename;

                filename = g_build_filename (path, name, NULL);
                recursively_fix_file (filename, uid, gid);
                g_free (filename);
            }

            g_dir_close (dir);
        }
    }
}

static gboolean
recursively_check_file (const gchar *path, uid_t uid, gid_t gid)
{
    /* Matches recursively_fix_file: don't walk out of the cache, and don't
     * spin on a symlink cycle. */
    if (g_file_test (path, G_FILE_TEST_IS_SYMLINK))
        return TRUE;

    if (!access_ok (path, uid, gid))
        return FALSE;

    gboolean ret = TRUE;

    if (g_file_test (path, G_FILE_TEST_IS_DIR)) {
        GDir *dir = g_dir_open (path, 0, NULL);

        if (dir) {
            const char *name;

            while ((name = g_dir_read_name (dir))) {
                gchar *filename;
                filename = g_build_filename (path, name, NULL);

                if (!recursively_check_file (filename, uid, gid)) {
                    ret = FALSE;
                }

                g_free (filename);

                if (!ret)
                    break;
            }

            g_dir_close (dir);
        }
    }

    return ret;
}

static gboolean
check_subfolder_permissions_only (const gchar *path, uid_t uid, gid_t gid)
{
    gboolean ret = TRUE;

    GDir *dir = g_dir_open (path, 0, NULL);

    if (dir) {
        const char *name;

        while ((name = g_dir_read_name (dir))) {
            gchar *filename;
            filename = g_build_filename (path, name, NULL);

            if (!access_ok (filename, uid, gid)) {
                ret = FALSE;
            }

            g_free (filename);

            if (!ret)
                break;
        }

        g_dir_close (dir);
    }

    return ret;
}

/**
 * nemo_desktop_thumbnail_cache_fix_permissions:
 *
 * Fixes any file or folder ownership issues for the *currently
 * logged-in* user.  Note - this may not be the same as the uid
 * of the user running this operation.
 *
 **/

void
nemo_desktop_thumbnail_cache_fix_permissions (void)
{
    struct passwd *pwent;

    pwent = get_session_user_pwent ();

    if (pwent == NULL) {
        return;
    }

    gchar *cache_dir = g_build_filename (g_get_user_cache_dir (), "thumbnails", NULL);

    if (!access_ok (cache_dir, pwent->pw_uid, pwent->pw_gid))
        fix_owner (cache_dir, pwent->pw_uid, pwent->pw_gid);

    recursively_fix_file (cache_dir, pwent->pw_uid, pwent->pw_gid);

    g_free (cache_dir);
}

/**
 * nemo_desktop_thumbnail_cache_check_permissions:
 * @quick: if TRUE, only do a quick check of directory ownership
 * This is more serious than thumbnail ownership issues, and is faster.
 *
 * Returns whether there are any ownership issues with the thumbnail
 * folders and existing thumbnails for the *currently logged-in* user.
 * Note - this may not be the same as the uid of the user running this
 * check.
 *
 * Return value: TRUE if everything checks out in these folders for the
 * logged in user.
 *
 **/

gboolean
nemo_desktop_thumbnail_cache_check_permissions (gboolean quick)
{
    gboolean checks_out = TRUE;

    struct passwd *pwent;
    pwent = get_session_user_pwent ();

    if (pwent == NULL) {
        return TRUE;
    }

    gchar *cache_dir = g_build_filename (g_get_user_cache_dir(), "thumbnails", NULL);

    if (!access_ok (cache_dir, pwent->pw_uid, pwent->pw_gid)) {
        checks_out = FALSE;
        goto out;
    }

    if (quick) {
        checks_out = check_subfolder_permissions_only (cache_dir, pwent->pw_uid, pwent->pw_gid);
    } else {
        checks_out = recursively_check_file (cache_dir, pwent->pw_uid, pwent->pw_gid);
    }

out:
    g_free (cache_dir);

    return checks_out;
}
