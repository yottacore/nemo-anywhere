/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/*
 * Nemo
 *
 * Copyright (C) 1999, 2000 Eazel, Inc.
 *
 * Nemo is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 *
 * Nemo is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Suite 500, MA 02110-1335, USA.
 *
 * Authors: John Sullivan <sullivan@eazel.com>
 */

/* nemo-bookmark-list.c - implementation of centralized list of bookmarks.
 */

#include <config.h>
#include "nemo-bookmark-list.h"

#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-icon-names.h>

#include <gio/gio.h>
#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>
#include <stdlib.h>
#ifdef G_OS_UNIX
#include <pwd.h>
#endif

#define MAX_BOOKMARK_LENGTH 80
#define LOAD_JOB 1
#define SAVE_JOB 2

#define KEY_ICON_URI    "IconUri"
#define KEY_ICON_NAME    "IconName"
#define KEY_ICON_EMBLEMS "IconEmblems"
#define LOCK_FILE_NAME "bookmarks.lock"

enum {
	CHANGED,
	LAST_SIGNAL
};

static guint signals[LAST_SIGNAL] = { 0 };
static char *window_geometry;
static NemoBookmarkList *singleton = NULL;
/* A damaged bookmark-metadata file that couldn't be moved aside. Set by the
   load thread and read by the save thread. */
static gint metadata_save_blocked = 0;
/* The bookmarks file is there but the last load couldn't read it, so the
   list in memory isn't what's on disk. Set and cleared by the load thread,
   read by the save thread. */
static gint bookmarks_save_blocked = 0;

/* forward declarations */

static void        nemo_bookmark_list_load_file     (NemoBookmarkList *bookmarks);
static void        nemo_bookmark_list_save_file     (NemoBookmarkList *bookmarks);

G_DEFINE_TYPE(NemoBookmarkList, nemo_bookmark_list, G_TYPE_OBJECT);

#ifdef G_OS_UNIX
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
#endif /* G_OS_UNIX */

static void
ensure_proper_file_permissions (GFile *file)
{
#ifdef G_OS_UNIX
    if (nemo_user_is_root () && !nemo_treating_root_as_normal ()) {
        struct passwd *pwent;
        pwent = get_session_user_pwent ();

        gchar *path = g_file_get_path (file);

        if (pwent == NULL) {
            g_free (path);
            return;
        }

        if (g_strcmp0 (pwent->pw_dir, g_get_home_dir ()) == 0) {
            G_GNUC_UNUSED int res;

            res = chown (path, pwent->pw_uid, pwent->pw_gid);
        }

        g_free (path);
    }
#else
    (void) file;
#endif /* G_OS_UNIX */
}

static NemoBookmark *
new_bookmark_from_uri (const char *uri, const char *label, NemoBookmarkMetadata *md)
{
	NemoBookmark *new_bookmark;
	GFile *location;

	location = NULL;
	if (uri) {
		location = g_file_new_for_uri (uri);
	}
	
	new_bookmark = NULL;

	if (location) {
		new_bookmark = nemo_bookmark_new (location, label, NULL, md);
		g_object_unref (location);
	}

	return new_bookmark;
}

static GFile *
nemo_bookmark_list_get_legacy_file (void)
{
	char *filename;
	GFile *file;

	filename = g_build_filename (g_get_home_dir (),
				     ".gtk-bookmarks",
				     NULL);
	file = g_file_new_for_path (filename);

	g_free (filename);

	return file;
}

/* The toolkit's own bookmark file, shared with every other GTK program. */
static GFile *
nemo_bookmark_list_get_toolkit_file (void)
{
    char *filename;
    GFile *file;

    filename = g_build_filename (g_get_user_config_dir (),
                                 "gtk-3.0",
                                 "bookmarks",
                                 NULL);
    file = g_file_new_for_path (filename);

    g_free (filename);

    return file;
}

static GFile *
nemo_bookmark_list_get_file (void)
{
#ifdef G_OS_WIN32
    /* Beside the settings, in the roaming profile. The toolkit's file is in
     * the local one and stays behind on a machine change, so it is copied
     * across the first time this one is found missing. */
    char *user_directory = nemo_get_user_directory ();
    char *filename = g_build_filename (user_directory, "bookmarks", NULL);
    GFile *file = g_file_new_for_path (filename);

    if (!g_file_query_exists (file, NULL)) {
        GFile *toolkit = nemo_bookmark_list_get_toolkit_file ();

        g_file_copy (toolkit, file, G_FILE_COPY_NONE, NULL, NULL, NULL, NULL);
        g_object_unref (toolkit);
    }

    g_free (filename);
    g_free (user_directory);

    return file;
#else
    return nemo_bookmark_list_get_toolkit_file ();
#endif
}

/* Initialization.  */

static void
bookmark_in_list_changed_callback (NemoBookmark     *bookmark,
				   NemoBookmarkList *bookmarks)
{
	g_assert (NEMO_IS_BOOKMARK (bookmark));
	g_assert (NEMO_IS_BOOKMARK_LIST (bookmarks));
	/* save changes to the list */
	nemo_bookmark_list_save_file (bookmarks);
}

static gboolean
idle_notify (NemoBookmarkList *bookmarks)
{
    g_signal_emit (bookmarks, signals[CHANGED], 0);

    bookmarks->idle_notify_id = 0;
    return FALSE;
}

static void
bookmark_in_list_notify (G_GNUC_UNUSED GObject *object,
			 G_GNUC_UNUSED GParamSpec *pspec,
			 NemoBookmarkList *bookmarks)
{
	/* emit the changed signal without saving, as only appearance properties changed */

    if (bookmarks->idle_notify_id > 0) {
        g_source_remove (bookmarks->idle_notify_id);
        bookmarks->idle_notify_id = 0;
    }

    bookmarks->idle_notify_id = g_idle_add ((GSourceFunc) idle_notify, bookmarks);
}

static gboolean
bookmark_location_mounted_callback (G_GNUC_UNUSED NemoBookmark *bookmark,
                                    GFile *location,
                                    NemoBookmarkList *bookmarks)
{
    gboolean ret = FALSE;

    GList *volumes = nemo_get_mounts (bookmarks->volume_monitor);
    GList *iter = volumes;

    while (iter != NULL) {
        GMount *mount = G_MOUNT (iter->data);
        GFile *mount_location = g_mount_get_root (mount);

        gchar *mount_root_uri = g_file_get_uri (mount_location);
        gchar *location_uri = g_file_get_uri (location);

        ret = g_str_has_prefix (location_uri, mount_root_uri);

        g_free (mount_root_uri);
        g_free (location_uri);

        g_object_unref (mount_location);

        if (ret == TRUE)
            break;

        iter = iter->next;
    }

    g_list_free_full (volumes, (GDestroyNotify) g_object_unref);

    return ret;
}

static void
stop_monitoring_bookmark (NemoBookmarkList *bookmarks,
			  NemoBookmark     *bookmark)
{
	g_signal_handlers_disconnect_by_func (bookmark,
					      bookmark_in_list_changed_callback,
					      bookmarks);
    g_signal_handlers_disconnect_by_func (bookmark,
                          bookmark_location_mounted_callback,
                          bookmarks);
}

static void
stop_monitoring_one (gpointer data, gpointer user_data)
{
	g_assert (NEMO_IS_BOOKMARK (data));
	g_assert (NEMO_IS_BOOKMARK_LIST (user_data));

	stop_monitoring_bookmark (NEMO_BOOKMARK_LIST (user_data), 
				  NEMO_BOOKMARK (data));
}

static void
clear_bookmarks (NemoBookmarkList *bookmarks, GList *list)
{
	g_list_foreach (list, stop_monitoring_one, bookmarks);
	g_list_free_full (list, g_object_unref);
}

static void
do_finalize (GObject *object)
{
	NemoBookmarkList *self = NEMO_BOOKMARK_LIST (object);

	if (self->monitor != NULL)
	{
		g_file_monitor_cancel (self->monitor);
		g_clear_object (&self->monitor);
	}

	g_queue_free (self->pending_ops);

	clear_bookmarks (self, self->list);
	g_free (self->known_bookmarks_file);
	g_free (self->known_metadata_file);
	g_free (self->known_bookmarks);
	g_free (self->known_metadata);

        g_object_unref (self->volume_monitor);

	G_OBJECT_CLASS (nemo_bookmark_list_parent_class)->finalize (object);
}

static GObject *
do_constructor (GType type,
                guint n_construct_params,
                GObjectConstructParam *construct_params)
{
	GObject *retval;

	if (singleton != NULL) {
		return g_object_ref (G_OBJECT (singleton));
	}

	retval = G_OBJECT_CLASS (nemo_bookmark_list_parent_class)->constructor
		(type, n_construct_params, construct_params);

	singleton = NEMO_BOOKMARK_LIST (retval);
	g_object_add_weak_pointer (retval, (gpointer) &singleton);

	return retval;
}

static void
do_constructed (GObject *object)
{
    G_OBJECT_CLASS (nemo_bookmark_list_parent_class)->constructed (object);

    nemo_bookmark_list_load_file (NEMO_BOOKMARK_LIST (object));
}

static void
nemo_bookmark_list_class_init (NemoBookmarkListClass *class)
{
	GObjectClass *object_class = G_OBJECT_CLASS (class);

	object_class->finalize = do_finalize;
	object_class->constructor = do_constructor;
    object_class->constructed = do_constructed;

	signals[CHANGED] =
		g_signal_new ("changed",
		              G_TYPE_FROM_CLASS (object_class),
		              G_SIGNAL_RUN_LAST,
		              G_STRUCT_OFFSET (NemoBookmarkListClass, 
					       changed),
		              NULL, NULL,
		              g_cclosure_marshal_VOID__VOID,
		              G_TYPE_NONE, 0);
}

static void
bookmark_monitor_changed_cb (G_GNUC_UNUSED GFileMonitor      *monitor,
			     G_GNUC_UNUSED GFile             *child,
			     G_GNUC_UNUSED GFile             *other_file,
			     GFileMonitorEvent  eflags,
			     gpointer           user_data)
{
	NemoBookmarkList *self = NEMO_BOOKMARK_LIST (user_data);

	if (eflags == G_FILE_MONITOR_EVENT_CHANGED ||
	    eflags == G_FILE_MONITOR_EVENT_CREATED) {
		g_return_if_fail (NEMO_IS_BOOKMARK_LIST (self));
		nemo_bookmark_list_load_file (self);
	}
}

static void
volume_monitor_activity_cb (G_GNUC_UNUSED GVolumeMonitor *monitor, G_GNUC_UNUSED GMount *mount, gpointer user_data)
{
    NemoBookmarkList *bookmarks = NEMO_BOOKMARK_LIST (user_data);

    /* A mount can change how a bookmark shows, so this load rebuilds the list even when the files are as they were. */
    bookmarks->reload_for_mounts = TRUE;
    nemo_bookmark_list_load_file (bookmarks);
}

static void
nemo_bookmark_list_init (NemoBookmarkList *bookmarks)
{
	GFile *file;

    bookmarks->list = NULL;
    bookmarks->idle_notify_id = 0;

	bookmarks->pending_ops = g_queue_new ();

	file = nemo_bookmark_list_get_file ();
	bookmarks->monitor = g_file_monitor_file (file, 0, NULL, NULL);
	g_file_monitor_set_rate_limit (bookmarks->monitor, 1000);

	g_signal_connect (bookmarks->monitor, "changed",
                      G_CALLBACK (bookmark_monitor_changed_cb),
                      bookmarks);

	g_object_unref (file);

    bookmarks->volume_monitor = g_volume_monitor_get ();

    g_signal_connect (bookmarks->volume_monitor, "mount-added",
                      G_CALLBACK (volume_monitor_activity_cb), bookmarks);
    g_signal_connect (bookmarks->volume_monitor, "mount-removed",
                      G_CALLBACK (volume_monitor_activity_cb), bookmarks);
    g_signal_connect (bookmarks->volume_monitor, "mount-changed",
                      G_CALLBACK (volume_monitor_activity_cb), bookmarks);
}

static void
connect_bookmark_signals (NemoBookmark     *bookmark,
                          NemoBookmarkList *bookmarks)
{
    g_signal_connect_object (bookmark, "location-mounted",
                 G_CALLBACK (bookmark_location_mounted_callback), bookmarks, 0);
    g_signal_connect_object (bookmark, "contents-changed",
                 G_CALLBACK (bookmark_in_list_changed_callback), bookmarks, 0);
    g_signal_connect_object (bookmark, "notify::name",
                 G_CALLBACK (bookmark_in_list_notify), bookmarks, 0);

    nemo_bookmark_connect (bookmark);
}

static void
insert_bookmark_internal (NemoBookmarkList *bookmarks,
			  NemoBookmark     *bookmark,
			  int                   index)
{
	bookmarks->list = g_list_insert (bookmarks->list, bookmark, index);

    connect_bookmark_signals (bookmark, bookmarks);
}

/**
 * nemo_bookmark_list_append:
 *
 * Append a bookmark to a bookmark list.
 * @bookmarks: NemoBookmarkList to append to.
 * @bookmark: Bookmark to append a copy of.
 **/
void
nemo_bookmark_list_append (NemoBookmarkList *bookmarks, 
			       NemoBookmark     *bookmark)
{
	g_return_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks));
	g_return_if_fail (NEMO_IS_BOOKMARK (bookmark));

	insert_bookmark_internal (bookmarks, 
				  nemo_bookmark_copy (bookmark), 
				  -1);

	nemo_bookmark_list_save_file (bookmarks);
}

/**
 * nemo_bookmark_list_contains:
 *
 * Check whether a bookmark with matching name and url is already in the list.
 * @bookmarks: NemoBookmarkList to check contents of.
 * @bookmark: NemoBookmark to match against.
 * 
 * Return value: TRUE if matching bookmark is in list, FALSE otherwise
 **/
gboolean
nemo_bookmark_list_contains (NemoBookmarkList *bookmarks, 
				 NemoBookmark     *bookmark)
{
	g_return_val_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks), FALSE);
	g_return_val_if_fail (NEMO_IS_BOOKMARK (bookmark), FALSE);

	return g_list_find_custom (bookmarks->list,
				   (gpointer)bookmark, 
				   nemo_bookmark_compare_with) 
		!= NULL;
}

/**
 * nemo_bookmark_list_delete_item_at:
 * 
 * Delete the bookmark at the specified position.
 * @bookmarks: the list of bookmarks.
 * @index: index, must be less than length of list.
 **/
void
nemo_bookmark_list_delete_item_at (NemoBookmarkList *bookmarks, 
				       guint                 index)
{
	GList *doomed;

	g_return_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks));
	g_return_if_fail (index < g_list_length (bookmarks->list));

	doomed = g_list_nth (bookmarks->list, index);
	g_return_if_fail (doomed != NULL);

	bookmarks->list = g_list_remove_link (bookmarks->list, doomed);

	g_assert (NEMO_IS_BOOKMARK (doomed->data));
	stop_monitoring_bookmark (bookmarks, NEMO_BOOKMARK (doomed->data));
	g_object_unref (doomed->data);

	g_list_free_1 (doomed);

	nemo_bookmark_list_save_file (bookmarks);
}

/**
 * nemo_bookmark_list_move_item:
 *
 * Move the item from the given position to the destination.
 * @index: the index of the first bookmark.
 * @destination: the index of the second bookmark.
 **/
void
nemo_bookmark_list_move_item (NemoBookmarkList *bookmarks,
				  guint index,
				  guint destination)
{
	GList *bookmark_item;

	if (index == destination) {
		return;
	}

	bookmark_item = g_list_nth (bookmarks->list, index);
	g_return_if_fail (bookmark_item != NULL);

	bookmarks->list = g_list_remove_link (bookmarks->list,
					      bookmark_item);

	if (index < destination) {
		bookmarks->list = g_list_insert (bookmarks->list,
						 bookmark_item->data,
						 destination - 1);
	} else {
		bookmarks->list = g_list_insert (bookmarks->list,
						 bookmark_item->data,
						 destination);
	}
	g_list_free_1 (bookmark_item);

	nemo_bookmark_list_save_file (bookmarks);
}

static gint
nemo_bookmark_list_compare_func (gconstpointer a, gconstpointer b)
{
    g_assert (NEMO_IS_BOOKMARK (a));
    g_assert (NEMO_IS_BOOKMARK (b));

    return g_utf8_collate (nemo_bookmark_get_name (NEMO_BOOKMARK (a)),
                           nemo_bookmark_get_name (NEMO_BOOKMARK (b)));
}

/**
 * nemo_bookmark_list_sort_ascending:
 *
 * Sort bookmarks in ascending order.
 * @bookmarks: the list of bookmarks.
 **/
void
nemo_bookmark_list_sort_ascending (NemoBookmarkList *bookmarks)
{
    g_assert (NEMO_IS_BOOKMARK_LIST (bookmarks));

    bookmarks->list = g_list_sort (
        bookmarks->list, (GCompareFunc)nemo_bookmark_list_compare_func);

    /* Save bookmarks to file. This will also inform widgets about the changes
     * we just made to the list.
     */
    nemo_bookmark_list_save_file (bookmarks);
}

/**
 * nemo_bookmark_list_delete_items_with_uri:
 * 
 * Delete all bookmarks with the given uri.
 * @bookmarks: the list of bookmarks.
 * @uri: The uri to match.
 **/
void
nemo_bookmark_list_delete_items_with_uri (NemoBookmarkList *bookmarks, 
				      	      const char           *uri)
{
	GList *node, *next;
	gboolean list_changed;
	char *bookmark_uri;

	g_return_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks));
	g_return_if_fail (uri != NULL);

	list_changed = FALSE;
	for (node = bookmarks->list; node != NULL;  node = next) {
		next = node->next;
		NemoBookmark *bookmark = NEMO_BOOKMARK (node->data);

		bookmark_uri = nemo_bookmark_get_uri (bookmark);
		if (g_strcmp0 (bookmark_uri, uri) == 0) {
			bookmarks->list = g_list_remove_link (bookmarks->list, node);
			stop_monitoring_bookmark (bookmarks, bookmark);
			g_object_unref (node->data);
			g_list_free_1 (node);
			list_changed = TRUE;
		}
		g_free (bookmark_uri);
	}

	if (list_changed) {
		nemo_bookmark_list_save_file (bookmarks);
	}
}

/**
 * nemo_bookmark_list_get_window_geometry:
 * 
 * Get a string representing the bookmark_list's window's geometry.
 * This is the value set earlier by nemo_bookmark_list_set_window_geometry.
 * @bookmarks: the list of bookmarks associated with the window.
 * Return value: (transfer none): string representation of window's geometry, suitable for
 * passing to gnome_parse_geometry(), or NULL if
 * no window geometry has yet been saved for this bookmark list.
 **/
const char *
nemo_bookmark_list_get_window_geometry (G_GNUC_UNUSED NemoBookmarkList *bookmarks)
{
	return window_geometry;
}

/**
 * nemo_bookmark_list_insert_item:
 * 
 * Insert a bookmark at a specified position.
 * @bookmarks: the list of bookmarks.
 * @index: the position to insert the bookmark at.
 * @new_bookmark: the bookmark to insert a copy of.
 **/
void
nemo_bookmark_list_insert_item (NemoBookmarkList *bookmarks,
				    NemoBookmark     *new_bookmark,
				    guint                 index)
{
	g_return_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks));
	g_return_if_fail (index <= g_list_length (bookmarks->list));

	insert_bookmark_internal (bookmarks,
				  nemo_bookmark_copy (new_bookmark), 
				  index);

	nemo_bookmark_list_save_file (bookmarks);
}

/* Returns: (transfer container): free with g_list_free; the bookmarks stay @bookmarks' */
GList *
nemo_bookmark_list_get_for_uri (NemoBookmarkList   *bookmarks,
                                      const char   *uri)
{
    g_return_val_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks), NULL);

    GList *iter;
    GList *results = NULL;
    NemoBookmark *bookmark;

    for (iter = bookmarks->list; iter != NULL; iter = iter->next) {
        bookmark = iter->data;
        gchar *bm_uri = nemo_bookmark_get_uri (bookmark);
        if (g_strcmp0 (uri, bm_uri) == 0) {
            results = g_list_append (results, bookmark);
        }
        g_free (bm_uri);
    }

    return results;
}

/**
 * nemo_bookmark_list_item_at:
 * 
 * Get the bookmark at the specified position.
 * @bookmarks: the list of bookmarks.
 * @index: index, must be less than length of list.
 * 
 * Return value: (transfer none): the bookmark at position @index in @bookmarks.
 **/
NemoBookmark *
nemo_bookmark_list_item_at (NemoBookmarkList *bookmarks, guint index)
{
	g_return_val_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks), NULL);
	g_return_val_if_fail (index < g_list_length (bookmarks->list), NULL);

	return NEMO_BOOKMARK (g_list_nth_data (bookmarks->list, index));
}

/**
 * nemo_bookmark_list_length:
 * 
 * Get the number of bookmarks in the list.
 * @bookmarks: the list of bookmarks.
 * 
 * Return value: the length of the bookmark list.
 **/
guint
nemo_bookmark_list_length (NemoBookmarkList *bookmarks)
{
	g_return_val_if_fail (NEMO_IS_BOOKMARK_LIST(bookmarks), 0);

	return g_list_length (bookmarks->list);
}

gint
nemo_bookmark_list_get_breakpoint (NemoBookmarkList *bookmarks)
{
	gint breakpoint;

	g_return_val_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks), 0);

	/* -1 is the default, so a hand edit that drops the key brings it back.
	   Taken as an index it showed an empty Bookmarks heading in Places. */
	breakpoint = nemo_config_get_int (nemo_window_state, NEMO_PREFERENCES_SIDEBAR_BOOKMARK_BREAKPOINT);
	if (breakpoint < 0)
		breakpoint = (gint) nemo_bookmark_list_length (bookmarks);

	return breakpoint;
}

static gchar *
bookmark_metadata_path (void)
{
    return g_build_filename (nemo_get_user_config_root (),
                             NEMO_APP_SLUG,
                             "bookmark-metadata",
                             NULL);
}

static gchar *
bookmarks_lock_path (void)
{
    return g_build_filename (nemo_get_user_config_root (),
                             NEMO_APP_SLUG,
                             LOCK_FILE_NAME,
                             NULL);
}

static GList *
parse_bookmark_metadata (const gchar *text)
{
    GKeyFile *kfile = g_key_file_new ();
    GList *ret = NULL;

    if (text != NULL && g_key_file_load_from_data (kfile, text, (gsize) -1, G_KEY_FILE_NONE, NULL)) {
        gchar **items = g_key_file_get_groups (kfile, NULL);

        guint i;
        for (i = 0; i < g_strv_length (items); i++) {
            NemoBookmarkMetadata *meta = nemo_bookmark_metadata_new ();

            meta->bookmark_name = g_strdup (items[i]);

            meta->emblems = g_key_file_get_string_list (kfile,
                                                        items[i],
                                                        KEY_ICON_EMBLEMS,
                                                        NULL,
                                                        NULL);

            ret = g_list_append (ret, meta);
        }

        g_strfreev (items);
    }

    g_key_file_free (kfile);

    return ret;
}

/* text_out gets the file as read, NULL when it's missing or was set aside. */
static GList *
load_bookmark_metadata_file (G_GNUC_UNUSED NemoBookmarkList *list, gchar **text_out)
{   /* Part of load_files thread */
    GError *error = NULL;
    GKeyFile *kfile = g_key_file_new ();
    GList *ret = NULL;
    gchar *text = NULL;

    gchar *filename = bookmark_metadata_path ();

    if (g_file_get_contents (filename, &text, NULL, &error) &&
        g_key_file_load_from_data (kfile, text, (gsize) -1, G_KEY_FILE_NONE, &error)) {
        ret = parse_bookmark_metadata (text);
    } else {
        if (!g_error_matches (error, G_FILE_ERROR, G_FILE_ERROR_NOENT) &&
            !g_atomic_int_get (&metadata_save_blocked)) {
            gchar *aside = g_strconcat (filename, ".bad", NULL);

            /* The next save writes the file from scratch, so keep the
               damaged one rather than lose every bookmark's emblems. */
            if (g_rename (filename, aside) == 0) {
                g_warning ("Couldn't load bookmark metadata file: %s - keeping it as %s",
                           error->message, aside);
                g_clear_pointer (&text, g_free);
            } else {
                int rename_errno = errno;

                /* Still the only copy, so nothing gets saved over it this run. */
                g_atomic_int_set (&metadata_save_blocked, 1);
                g_warning ("Couldn't load bookmark metadata file: %s - can't move it to %s either (%s), so bookmark metadata won't be saved until restart",
                           error->message, aside, g_strerror (rename_errno));
            }
            g_free (aside);
        }
        g_error_free (error);
    }

    g_key_file_free (kfile);
    g_free (filename);

    *text_out = text;
    return ret;
}

static gint
find_meta_func (gconstpointer a,
                gconstpointer b)
{
    return g_strcmp0 (((NemoBookmarkMetadata *) a)->bookmark_name, (gchar *) b);
}

/* Takes @metadata. */
static GList *
parse_bookmarks (const gchar *contents, GList *metadata)
{
    GList *new_list = NULL;
    gchar **lines;
    gint i;

    lines = g_strsplit (contents != NULL ? contents : "", "\n", -1);
    for (i = 0; lines[i]; i++) {
        /* Ignore empty or invalid lines that cannot be parsed properly */
        if (lines[i][0] != '\0' && lines[i][0] != ' ') {
            /* gtk 2.7/2.8 might have labels appended to bookmarks which are separated by a space */
            /* we must seperate the bookmark uri and the potential label */
            gchar *space, *label;

            label = NULL;
            space = strchr (lines[i], ' ');
            if (space) {
                *space = '\0';
                label = g_strdup (space + 1);
            }

            GList *meta_ptr = g_list_find_custom (metadata, label, (GCompareFunc) find_meta_func);

            NemoBookmarkMetadata *md = NULL;

            if (meta_ptr) {
                metadata = g_list_remove_link (metadata, meta_ptr);
                md = (NemoBookmarkMetadata *) meta_ptr->data;
                g_list_free (meta_ptr);
            }

            new_list = g_list_insert (new_list,
                                      new_bookmark_from_uri (lines[i], label, md),
                                      -1);

            g_free (label);
        }
    }

    g_list_free_full (metadata, (GDestroyNotify) nemo_bookmark_metadata_free);
    g_strfreev (lines);

    return new_list;
}

/* What a load read. The files are NULL when missing, and a legacy file read in place of the bookmarks file counts as missing, since saves never write it. */
typedef struct {
    GList *list;
    gchar *bookmarks_file;
    gchar *metadata_file;
} LoadResult;

static void
load_result_free (LoadResult *result)
{
    g_list_free_full (result->list, g_object_unref);
    g_free (result->bookmarks_file);
    g_free (result->metadata_file);
    g_free (result);
}

/* What one save writes. It's built on the main thread, since the window can change the list and its bookmarks while the save thread runs (2026112815520065). The base is the files as last read or written, so the thread can tell another window saved since. The thread fills in the rest. */
typedef struct {
    gchar *bookmarks_text;
    gsize  bookmarks_length;
    gchar *metadata_text;
    gsize  metadata_length;
    gboolean base_set;
    gchar *base_bookmarks_file;
    gchar *base_metadata_file;
    gboolean written;
    gboolean metadata_written;
    gboolean conflict;
    gchar *disk_bookmarks_file;
    gchar *disk_metadata_file;
} SaveSnapshot;

static void
save_snapshot_free (SaveSnapshot *snapshot)
{
    g_free (snapshot->bookmarks_text);
    g_free (snapshot->metadata_text);
    g_free (snapshot->base_bookmarks_file);
    g_free (snapshot->base_metadata_file);
    g_free (snapshot->disk_bookmarks_file);
    g_free (snapshot->disk_metadata_file);
    g_free (snapshot);
}

static gchar *
build_bookmark_metadata_text (GList *list, gsize *length)
{
    GKeyFile *kfile = g_key_file_new ();
    GList *ptr;
    gchar *text;

    for (ptr = list; ptr != NULL; ptr = ptr->next) {
        NemoBookmark *bookmark = NEMO_BOOKMARK (ptr->data);

        NemoBookmarkMetadata *data = nemo_bookmark_get_updated_metadata (bookmark);

        if (data == NULL)
            continue;

        if (data->emblems) {
            g_key_file_set_string_list (kfile,
                                        nemo_bookmark_get_name (bookmark),
                                        KEY_ICON_EMBLEMS,
                                        (const gchar * const *) data->emblems,
                                        g_strv_length (data->emblems));
        }

        nemo_bookmark_metadata_free (data);
    }

    text = g_key_file_to_data (kfile, length, NULL);
    g_key_file_free (kfile);

    return text;
}

static SaveSnapshot *
snapshot_of_list (GList *list)
{
    SaveSnapshot *snapshot = g_new0 (SaveSnapshot, 1);
    GString *bookmark_string = g_string_new (NULL);
    GList *l;

    for (l = list; l; l = l->next) {
        NemoBookmark *bookmark = NEMO_BOOKMARK (l->data);
        char *uri = nemo_bookmark_get_uri (bookmark);

        g_string_append_printf (bookmark_string, "%s %s\n", uri, nemo_bookmark_get_name (bookmark));
        g_free (uri);
    }

    snapshot->bookmarks_length = bookmark_string->len;
    snapshot->bookmarks_text = g_string_free (bookmark_string, FALSE);
    snapshot->metadata_text = build_bookmark_metadata_text (list, &snapshot->metadata_length);

    return snapshot;
}

static SaveSnapshot *
save_snapshot_new (NemoBookmarkList *bookmarks)
{
    SaveSnapshot *snapshot = snapshot_of_list (bookmarks->list);

    snapshot->base_set = bookmarks->known_set;
    snapshot->base_bookmarks_file = g_strdup (bookmarks->known_bookmarks_file);
    snapshot->base_metadata_file = g_strdup (bookmarks->known_metadata_file);

    return snapshot;
}

static guint
count_line (GPtrArray *lines, const char *line)
{
    guint i, n = 0;

    for (i = 0; i < lines->len; i++) {
        n += strcmp (g_ptr_array_index (lines, i), line) == 0;
    }
    return n;
}

static GPtrArray *
split_lines (const char *text)
{
    GPtrArray *lines = g_ptr_array_new_with_free_func (g_free);
    gchar **parts = g_strsplit (text != NULL ? text : "", "\n", -1);
    gint i;

    for (i = 0; parts[i] != NULL; i++) {
        if (parts[i][0] != '\0') {
            g_ptr_array_add (lines, g_strdup (parts[i]));
        }
    }
    g_strfreev (parts);
    return lines;
}

/* Returns the disk's lines with this window's removals and additions since @base put on top. An added line goes after the line before it here, or first. A move here isn't kept when the disk changed too.
   Returns: (transfer full) */
static gchar *
merge_lines (const char *base_text, const char *local_text, const char *disk_text)
{
    GPtrArray *base = split_lines (base_text), *local = split_lines (local_text), *result = split_lines (disk_text);
    GString *out = g_string_new (NULL);
    guint i, j;

    /* Taken out here. */
    for (i = 0; i < base->len; i++) {
        const char *line = g_ptr_array_index (base, i);

        if (count_line (base, line) > count_line (local, line)) {
            guint seen = 0;

            /* Once per extra copy in base: count the earlier ones in base. */
            for (j = 0; j < i; j++) {
                seen += strcmp (g_ptr_array_index (base, j), line) == 0;
            }
            if (seen < count_line (base, line) - count_line (local, line)) {
                for (j = 0; j < result->len; j++) {
                    if (strcmp (g_ptr_array_index (result, j), line) == 0) {
                        g_ptr_array_remove_index (result, j);
                        break;
                    }
                }
            }
        }
    }

    /* Added here. */
    for (i = 0; i < local->len; i++) {
        const char *line = g_ptr_array_index (local, i);
        guint before = 0, at = 0;
        gint k;

        for (j = 0; j < i; j++) {
            before += strcmp (g_ptr_array_index (local, j), line) == 0;
        }
        /* Not new here, or the other window added it too. */
        if (before < count_line (base, line) || count_line (result, line) >= count_line (local, line)) {
            continue;
        }
        for (k = (gint) i - 1; k >= 0; k--) {
            const char *prev = g_ptr_array_index (local, k);
            gboolean found = FALSE;

            for (j = result->len; j > 0; j--) {
                if (strcmp (g_ptr_array_index (result, j - 1), prev) == 0) {
                    at = j;
                    found = TRUE;
                    break;
                }
            }
            if (found) {
                break;
            }
        }
        g_ptr_array_insert (result, (gint) at, g_strdup (line));
    }

    for (i = 0; i < result->len; i++) {
        g_string_append_printf (out, "%s\n", (const char *) g_ptr_array_index (result, i));
    }
    g_ptr_array_unref (base);
    g_ptr_array_unref (local);
    g_ptr_array_unref (result);

    return g_string_free (out, FALSE);
}

static GKeyFile *
key_file_from (const char *text)
{
    GKeyFile *kfile = g_key_file_new ();

    if (text != NULL) {
        g_key_file_load_from_data (kfile, text, (gsize) -1, G_KEY_FILE_NONE, NULL);
    }
    return kfile;
}

/* Returns each bookmark's emblems as changed here since @base, or else as they are on disk.
   Returns: (transfer full) */
static gchar *
merge_metadata (const char *base_text, const char *local_text, const char *disk_text)
{
    GKeyFile *base = key_file_from (base_text), *local = key_file_from (local_text), *disk = key_file_from (disk_text);
    GKeyFile *merged = g_key_file_new ();
    GKeyFile *sources[2] = { disk, local };
    gchar *text;
    guint s, i;

    for (s = 0; s < G_N_ELEMENTS (sources); s++) {
        gchar **names = g_key_file_get_groups (sources[s], NULL);

        for (i = 0; names[i] != NULL; i++) {
            gchar *was = g_key_file_get_value (base, names[i], KEY_ICON_EMBLEMS, NULL);
            gchar *here = g_key_file_get_value (local, names[i], KEY_ICON_EMBLEMS, NULL);
            gchar *there = g_key_file_get_value (disk, names[i], KEY_ICON_EMBLEMS, NULL);
            const gchar *pick = g_strcmp0 (here, was) != 0 ? here : there;

            if (pick != NULL) {
                g_key_file_set_value (merged, names[i], KEY_ICON_EMBLEMS, pick);
            }
            g_free (was);
            g_free (here);
            g_free (there);
        }
        g_strfreev (names);
    }

    text = g_key_file_to_data (merged, NULL, NULL);
    g_key_file_free (merged);
    g_key_file_free (base);
    g_key_file_free (local);
    g_key_file_free (disk);

    return text;
}

/* Runs on the main thread from an op's finish, so a save it queues runs next. It takes in the files as just read. A change here that isn't saved yet is kept, and put on top of what another window saved since this one last read or wrote the files. It takes the result's list when it uses it. */
static void
take_files (NemoBookmarkList *bookmarks, LoadResult *result)
{
    SaveSnapshot *disk = snapshot_of_list (result->list);
    SaveSnapshot *local = snapshot_of_list (bookmarks->list);
    gboolean mounts = bookmarks->reload_for_mounts;
    gboolean disk_changed, local_changed, save_after = FALSE;
    GList *new_list, *old_list;

    bookmarks->reload_for_mounts = FALSE;
    disk_changed = !bookmarks->known_set ||
                   g_strcmp0 (result->bookmarks_file, bookmarks->known_bookmarks_file) != 0 ||
                   g_strcmp0 (result->metadata_file, bookmarks->known_metadata_file) != 0;
    local_changed = bookmarks->known_set &&
                    (g_strcmp0 (local->bookmarks_text, bookmarks->known_bookmarks) != 0 ||
                     g_strcmp0 (local->metadata_text, bookmarks->known_metadata) != 0);

    /* Either this window's own save came back, or a change here has its save queued. */
    if (!disk_changed && (local_changed || !mounts)) {
        save_snapshot_free (disk);
        save_snapshot_free (local);
        return;
    }

    if (local_changed) {
        gchar *lines = merge_lines (bookmarks->known_bookmarks, local->bookmarks_text, disk->bookmarks_text);
        gchar *emblems = merge_metadata (bookmarks->known_metadata, local->metadata_text, disk->metadata_text);

        new_list = parse_bookmarks (lines, parse_bookmark_metadata (emblems));
        save_after = g_strcmp0 (lines, disk->bookmarks_text) != 0 || g_strcmp0 (emblems, disk->metadata_text) != 0;
        g_free (lines);
        g_free (emblems);
    } else {
        new_list = result->list;
        result->list = NULL;
    }

    bookmarks->known_set = TRUE;
    g_free (bookmarks->known_bookmarks_file);
    bookmarks->known_bookmarks_file = g_strdup (result->bookmarks_file);
    g_free (bookmarks->known_metadata_file);
    bookmarks->known_metadata_file = g_strdup (result->metadata_file);
    g_free (bookmarks->known_bookmarks);
    bookmarks->known_bookmarks = g_steal_pointer (&disk->bookmarks_text);
    g_free (bookmarks->known_metadata);
    bookmarks->known_metadata = g_steal_pointer (&disk->metadata_text);
    save_snapshot_free (disk);
    save_snapshot_free (local);

    old_list = bookmarks->list;
    bookmarks->list = new_list;

    clear_bookmarks (bookmarks, old_list);

    g_list_foreach (bookmarks->list, (GFunc) connect_bookmark_signals, bookmarks);
    g_signal_emit (bookmarks, signals[CHANGED], 0);

    /* op_processed_cb starts it, so it isn't started here too. */
    if (save_after && g_queue_find (bookmarks->pending_ops, GINT_TO_POINTER (SAVE_JOB)) == NULL) {
        g_queue_push_head (bookmarks->pending_ops, GINT_TO_POINTER (SAVE_JOB));
    }
}

static void
load_files_finish (NemoBookmarkList *bookmarks,
                   G_GNUC_UNUSED GObject          *source,
                   GAsyncResult     *res)
{
    GError *error = NULL;

    LoadResult *result = g_task_propagate_pointer (G_TASK (res), &error);

    if (error != NULL && !g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
        if (g_atomic_int_get (&bookmarks_save_blocked)) {
            g_warning ("Couldn't load bookmarks: %s - bookmarks won't be saved until the file can be read",
                       error->message);
        } else {
            g_warning ("Couldn't load bookmarks: %s", error->message);
        }
        g_error_free (error);
        return;
    }
    g_clear_error (&error);

    /* No file at all reads as an empty one. */
    if (result == NULL) {
        result = g_new0 (LoadResult, 1);
    }
    take_files (bookmarks, result);
    load_result_free (result);
}

static void
load_files_thread (GTask        *task,
                   gpointer      source_object,
                   G_GNUC_UNUSED gpointer      task_data,
                   GCancellable *cancellable)
{
    NemoBookmarkList *list = NEMO_BOOKMARK_LIST (source_object);

    GError *error = NULL;
    GFile *file;

    file = nemo_bookmark_list_get_file ();

    if (!g_file_query_exists (file, NULL)) {
        g_object_unref (file);
        file = nemo_bookmark_list_get_legacy_file ();
    }

    gchar *contents = NULL;

    if (g_file_load_contents (file,
                              cancellable,
                              &contents,
                              NULL,
                              NULL,
                              &error)) {
        g_atomic_int_set (&bookmarks_save_blocked, 0);

        LoadResult *result = g_new0 (LoadResult, 1);
        GFile *target = nemo_bookmark_list_get_file ();
        GList *metadata = load_bookmark_metadata_file (list, &result->metadata_file);

        result->list = parse_bookmarks (contents, metadata);
        if (g_file_equal (file, target)) {
            result->bookmarks_file = g_steal_pointer (&contents);
        }
        g_free (contents);
        g_object_unref (target);

        g_task_return_pointer (task, result, (GDestroyNotify) load_result_free);
    } else {
        /* The save writes the whole file from the list, which is empty or
           stale now. A legacy file isn't saved to, so it needs no guard. */
        if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
            GFile *target = nemo_bookmark_list_get_file ();

            if (g_file_equal (file, target)) {
                g_atomic_int_set (&bookmarks_save_blocked, 1);
            }
            g_object_unref (target);
        }
        g_task_return_error (task, error);
    }

    g_object_unref (file);
}

static void
load_files_async (NemoBookmarkList    *self,
                  GAsyncReadyCallback  callback)
{
    GTask *task;

    g_object_ref (self);

    task = g_task_new (self, NULL, callback, self);
    g_task_run_in_thread (task, load_files_thread);

    g_object_unref (task);
}

static gboolean
save_bookmark_metadata_file (const SaveSnapshot *snapshot)
{   /* Part of save_files thread */
    GError *error = NULL;
    gboolean written = FALSE;

    if (g_atomic_int_get (&metadata_save_blocked)) {
        return FALSE;
    }

    gchar *filename = bookmark_metadata_path ();

    GFile *file = g_file_new_for_path (filename);
    GFile *parent = g_file_get_parent (file);

    gchar *path = g_file_get_path (parent);
    g_mkdir_with_parents (path, 0700);

    g_free (path);
    g_object_unref (parent);

    /* What g_key_file_save_to_file does, from text made on the main thread. */
    if (g_file_set_contents (filename,
                             snapshot->metadata_text,
                             (gssize) snapshot->metadata_length,
                             &error)) {
        ensure_proper_file_permissions (file);
        written = TRUE;
    } else {
        g_warning ("Couldn't save bookmark metadata file: %s\n", error->message);
        g_error_free (error);
    }

    g_free (filename);
    g_object_unref (file);

    return written;
}

static void
save_files_finish (NemoBookmarkList *bookmarks,
                   G_GNUC_UNUSED GObject          *source,
                   GAsyncResult     *res)
{
    SaveSnapshot *snapshot = g_task_get_task_data (G_TASK (res));
    GError *error = NULL;

    g_task_propagate_boolean (G_TASK (res), &error);

    if (error != NULL) {
        g_warning ("Unable to replace contents of the bookmarks file: %s",
        error->message);
        g_error_free (error);
        return;
    }

    if (snapshot->conflict) {
        /* Another window saved since this one last read the files. Put this window's changes on top of that and save again. */
        LoadResult *result = g_new0 (LoadResult, 1);

        result->bookmarks_file = g_steal_pointer (&snapshot->disk_bookmarks_file);
        result->metadata_file = g_steal_pointer (&snapshot->disk_metadata_file);
        result->list = parse_bookmarks (result->bookmarks_file, parse_bookmark_metadata (result->metadata_file));
        take_files (bookmarks, result);
        load_result_free (result);
        return;
    }

    if (snapshot->written) {
        bookmarks->known_set = TRUE;
        g_free (bookmarks->known_bookmarks_file);
        bookmarks->known_bookmarks_file = g_strdup (snapshot->bookmarks_text);
        g_free (bookmarks->known_bookmarks);
        bookmarks->known_bookmarks = g_strdup (snapshot->bookmarks_text);
        if (snapshot->metadata_written) {
            g_free (bookmarks->known_metadata_file);
            bookmarks->known_metadata_file = g_strdup (snapshot->metadata_text);
            g_free (bookmarks->known_metadata);
            bookmarks->known_metadata = g_strdup (snapshot->metadata_text);
        }
    }
}

/* NULL when it's missing. FALSE when it's there and won't read. */
static gboolean
read_whole (GFile *file, gchar **text)
{
    GError *error = NULL;

    *text = NULL;
    if (g_file_load_contents (file, NULL, text, NULL, NULL, &error)) {
        return TRUE;
    }
    if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
        g_error_free (error);
        return TRUE;
    }
    g_error_free (error);
    return FALSE;
}

static void
save_files_thread (GTask        *task,
                   G_GNUC_UNUSED gpointer      source_object,
                   gpointer      task_data,
                   G_GNUC_UNUSED GCancellable *cancellable)
{
    /* Only the snapshot is read here, never the list or its bookmarks. */
    SaveSnapshot *snapshot = task_data;

    GFile *file;
    GFile *parent;
    NemoFileLock *lock;
    char *path;

    /* Bookmark metadata is skipped too, since it's written from the same
       list. */
    if (g_atomic_int_get (&bookmarks_save_blocked)) {
        g_task_return_boolean (task, TRUE);
        return;
    }

    file = nemo_bookmark_list_get_file ();

    parent = g_file_get_parent (file);
    path = g_file_get_path (parent);
    g_mkdir_with_parents (path, 0700);
    g_free (path);
    g_object_unref (parent);

    /* Our own windows wait here for each other, so 2 saves never both start from the same copy. */
    path = bookmarks_lock_path ();
    {
        char *dir = g_path_get_dirname (path);

        g_mkdir_with_parents (dir, 0700);
        g_free (dir);
    }
    lock = nemo_file_lock_take (path);
    g_free (path);

    if (snapshot->base_set) {
        gchar *metadata_name = bookmark_metadata_path ();
        GFile *metadata_file = g_file_new_for_path (metadata_name);
        gboolean read_ok;

        read_ok = read_whole (file, &snapshot->disk_bookmarks_file);
        if (!read_whole (metadata_file, &snapshot->disk_metadata_file)) {
            /* A load sets a damaged one aside, or blocks its saves. */
            snapshot->disk_metadata_file = g_strdup ("");
        }
        g_object_unref (metadata_file);
        g_free (metadata_name);

        if (!read_ok) {
            nemo_file_lock_drop (lock);
            g_object_unref (file);
            g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED, "the file couldn't be read first");
            return;
        }
        if (g_strcmp0 (snapshot->disk_bookmarks_file, snapshot->base_bookmarks_file) != 0 ||
            g_strcmp0 (snapshot->disk_metadata_file, snapshot->base_metadata_file) != 0) {
            snapshot->conflict = TRUE;
            nemo_file_lock_drop (lock);
            g_object_unref (file);
            g_task_return_boolean (task, TRUE);
            return;
        }
    }

    GError *error = NULL;
    gboolean saved = g_file_replace_contents (file,
                                              snapshot->bookmarks_text,
                                              snapshot->bookmarks_length,
                                              NULL,
                                              FALSE,
                                              0,
                                              NULL,
                                              NULL,
                                              &error);

    if (saved) {
        ensure_proper_file_permissions (file);
    }

    g_object_unref (file);

    /* Before the return, so the next queued op can't start while this one still writes. */
    snapshot->metadata_written = save_bookmark_metadata_file (snapshot);
    snapshot->written = saved;
    nemo_file_lock_drop (lock);

    if (saved) {
        g_task_return_boolean (task, TRUE);
    } else {
        g_task_return_error (task, error);
    }
}

static void
save_files_async (NemoBookmarkList    *self,
                  GAsyncReadyCallback  callback)
{
    GTask *task;

    /* The file watch stays on: another window's save can come while this one runs. Our own comes back as a load that finds the files as written, which changes nothing. */
    g_object_ref (self);
    task = g_task_new (self, NULL, callback, self);
    g_task_set_task_data (task, save_snapshot_new (self), (GDestroyNotify) save_snapshot_free);
    g_task_run_in_thread (task, save_files_thread);

    g_object_unref (task);
}

static void
process_next_op (NemoBookmarkList *bookmarks);

static void
op_processed_cb (GObject      *source,
                 GAsyncResult *res,
                 gpointer      user_data)
{
	NemoBookmarkList *self = user_data;
	int op;

	op = GPOINTER_TO_INT (g_queue_pop_tail (self->pending_ops));

	if (op == LOAD_JOB) {
		load_files_finish (self, source, res);
	} else {
		save_files_finish (self, source, res);
	}

	if (!g_queue_is_empty (self->pending_ops)) {
		process_next_op (self);
	}

	/* release the reference acquired during the _async method */
	g_object_unref (self);
}

static void
process_next_op (NemoBookmarkList *bookmarks)
{
	gint op;

	op = GPOINTER_TO_INT (g_queue_peek_tail (bookmarks->pending_ops));

	if (op == LOAD_JOB) {
		load_files_async (bookmarks, op_processed_cb);
	} else {
		save_files_async (bookmarks, op_processed_cb);
	}
}

/**
 * nemo_bookmark_list_load_file:
 * 
 * Reads bookmarks from file, clobbering contents in memory.
 * @bookmarks: the list of bookmarks to fill with file contents.
 **/
static void
nemo_bookmark_list_load_file (NemoBookmarkList *bookmarks)
{
	g_queue_push_head (bookmarks->pending_ops, GINT_TO_POINTER (LOAD_JOB));

	if (g_queue_get_length (bookmarks->pending_ops) == 1) {
		process_next_op (bookmarks);
	}
}

/**
 * nemo_bookmark_list_save_file:
 * 
 * Save bookmarks to disk.
 * @bookmarks: the list of bookmarks to save.
 **/
static void
nemo_bookmark_list_save_file (NemoBookmarkList *bookmarks)
{
	g_signal_emit (bookmarks, signals[CHANGED], 0);

	g_queue_push_head (bookmarks->pending_ops, GINT_TO_POINTER (SAVE_JOB));

	if (g_queue_get_length (bookmarks->pending_ops) == 1) {
		process_next_op (bookmarks);
	}
}

static NemoBookmarkList *list = NULL;

/**
 * nemo_bookmark_list_get_default:
 * 
 * Retrieves the bookmark list singleton, with contents read from disk.
 * 
 * Return value: (transfer none): A pointer to the object
 **/
NemoBookmarkList *
nemo_bookmark_list_get_default (void)
{
    if (list == NULL) {
        list = NEMO_BOOKMARK_LIST (g_object_new (NEMO_TYPE_BOOKMARK_LIST, NULL));
    }

    return list;
}

/**
 * nemo_bookmark_list_set_window_geometry:
 * 
 * Set a bookmarks window's geometry (position & size), in string form. This is
 * stored to disk by this class, and can be retrieved later in
 * the same session or in a future session.
 * @bookmarks: the list of bookmarks associated with the window.
 * @geometry: the new window geometry string.
 **/
void
nemo_bookmark_list_set_window_geometry (NemoBookmarkList *bookmarks,
					    const char           *geometry)
{
	g_return_if_fail (NEMO_IS_BOOKMARK_LIST (bookmarks));
	g_return_if_fail (geometry != NULL);

	g_free (window_geometry);
	window_geometry = g_strdup (geometry);

	nemo_bookmark_list_save_file (bookmarks);
}

#ifdef G_OS_WIN32

/* A local file URI with no drive letter after file:/// came from a POSIX box -
 * it would read here as a path on whatever drive happens to be current. */
static gboolean
bookmark_line_is_foreign (const char *line)
{
    const char *path;

    if (!g_str_has_prefix (line, "file:///")) {
        return FALSE;
    }

    /* file:///C:/... or the percent-encoded file:///C%3A/... */
    path = line + strlen ("file:///");
    return !(g_ascii_isalpha (path[0]) && (path[1] == ':' || path[1] == '%'));
}

static void
add_default (GString *out, const char *path)
{
    GFile *file;
    char  *uri;

    if (path == NULL || !g_file_test (path, G_FILE_TEST_IS_DIR)) {
        return;
    }

    file = g_file_new_for_path (path);
    uri = g_file_get_uri (file);
    g_string_append_printf (out, "%s\n", uri);

    g_free (uri);
    g_object_unref (file);
}

/* No labels: each of these has a display name Windows already localizes, and
 * the drive root gets its volume label from the naming code. */
static char *
windows_default_bookmarks (void)
{
    GString *out = g_string_new (NULL);
    const char *appdata = g_getenv ("APPDATA");
    const char *drive = g_getenv ("SystemDrive");
    char *root;

    root = g_strdup_printf ("%s\\", drive != NULL ? drive : "C:");
    add_default (out, root);
    g_free (root);

    add_default (out, g_get_user_special_dir (G_USER_DIRECTORY_DESKTOP));
    add_default (out, g_get_user_special_dir (G_USER_DIRECTORY_DOCUMENTS));
    add_default (out, g_get_user_special_dir (G_USER_DIRECTORY_DOWNLOAD));
    add_default (out, g_get_user_special_dir (G_USER_DIRECTORY_PICTURES));
    add_default (out, g_get_user_special_dir (G_USER_DIRECTORY_VIDEOS));

    if (appdata != NULL) {
        /* The Roaming folder itself is rarely what anyone means by AppData. */
        char *parent = g_path_get_dirname (appdata);

        add_default (out, parent);
        g_free (parent);
    }

    return g_string_free (out, FALSE);
}

/* Drop anything that can't be a path here, and seed the defaults if that
 * leaves nothing. Keeping a set someone already curated matters more than the
 * defaults, so an upgrade from a build without the marker isn't wiped. */
static gboolean
first_run_setup_win32 (void)
{
    GFile *file = nemo_bookmark_list_get_file ();
    char  *contents = NULL;
    char  *kept = NULL;
    gboolean written = TRUE;

    if (g_file_load_contents (file, NULL, &contents, NULL, NULL, NULL)) {
        GString *keep = g_string_new (NULL);
        char **lines = g_strsplit (contents, "\n", -1);
        int i;

        for (i = 0; lines[i] != NULL; i++) {
            if (lines[i][0] != '\0' && !bookmark_line_is_foreign (lines[i])) {
                g_string_append_printf (keep, "%s\n", lines[i]);
            }
        }

        g_strfreev (lines);
        g_free (contents);
        kept = g_string_free (keep, FALSE);
    }

    if (kept == NULL || *kept == '\0') {
        g_free (kept);
        kept = windows_default_bookmarks ();
    }

    if (*kept != '\0') {
        GFile *parent = g_file_get_parent (file);
        char  *dir = g_file_get_path (parent);
        GError *error = NULL;

        g_mkdir_with_parents (dir, 0700);
        if (!g_file_replace_contents (file, kept, strlen (kept), NULL, FALSE, 0,
                                      NULL, NULL, &error)) {
            g_warning ("Couldn't write the bookmarks file: %s", error->message);
            g_error_free (error);
            written = FALSE;
        }

        g_free (dir);
        g_object_unref (parent);
    }

    g_free (kept);
    g_object_unref (file);

    return written;
}

#endif /* G_OS_WIN32 */

void
nemo_bookmark_list_first_run_setup (void)
{
    NemoConfigGroup *state = nemo_config_get_group (NEMO_STATE_GROUP);

    if (nemo_config_get_boolean (state, NEMO_STATE_FIRST_RUN_DONE)) {
        return;
    }

#ifdef G_OS_WIN32
    gboolean seeded = first_run_setup_win32 ();

    nemo_config_drop_foreign_paths ();

    /* Left unmarked, so the next start tries again. */
    if (!seeded) {
        return;
    }
#endif

    nemo_config_set_boolean (state, NEMO_STATE_FIRST_RUN_DONE, TRUE);
}

static gboolean
delete_unless_missing (GFile *file)
{
    GError *error = NULL;
    char *name;

    if (g_file_delete (file, NULL, &error)) {
        return TRUE;
    }

    if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
        g_error_free (error);
        return TRUE;
    }

    name = g_file_get_parse_name (file);
    g_warning ("Couldn't remove %s: %s", name, error->message);
    g_free (name);
    g_error_free (error);

    return FALSE;
}

gboolean
nemo_bookmark_list_reset_files (void)
{
    GFile *file = nemo_bookmark_list_get_file ();
    char  *metadata_path = bookmark_metadata_path ();
    GFile *metadata = g_file_new_for_path (metadata_path);
    gboolean cleared;

    g_free (metadata_path);

    cleared = delete_unless_missing (file);
    cleared = delete_unless_missing (metadata) && cleared;

#ifdef G_OS_WIN32
    {
        /* or the next start would copy the old list straight back in */
        GFile *toolkit = nemo_bookmark_list_get_toolkit_file ();

        cleared = delete_unless_missing (toolkit) && cleared;
        g_object_unref (toolkit);
    }
#endif

    g_object_unref (metadata);
    g_object_unref (file);

    return cleared;
}


