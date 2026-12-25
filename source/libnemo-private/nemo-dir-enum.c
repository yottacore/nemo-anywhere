/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-dir-enum.c - directory enumeration that survives a long path on Windows.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu).

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; version 2 of the
   License.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, see <http://www.gnu.org/licenses/>.
*/

#include <config.h>
#include "nemo-dir-enum.h"
#include "nemo-share.h"

#include <string.h>

#ifdef G_OS_WIN32
#include <windows.h>
#endif

/* Windows caps a directory at MAX_PATH-12 for the 8.3 name it reserves inside,
   and the walk appends "\*" on top of that, so treat anything at or past the
   cap as long rather than picking the exact byte where GLib gives up. */
#define LONG_PATH_FLOOR 248

gboolean
nemo_dir_enum_path_is_long (GFile *dir)
{
#ifdef G_OS_WIN32
	const char *path = g_file_peek_path (dir);

	return path != NULL && strlen (path) >= LONG_PATH_FLOOR;
#else
	(void) dir;
	return FALSE;
#endif
}

#ifdef G_OS_WIN32

/* "C:\a\b" -> "\\?\C:\a\b\*", "\\host\share\a" -> "\\?\UNC\host\share\a\*".
   The extended form wants backslashes and a fully qualified path; GFile gives
   us the second already, and paths typed with forward slashes the first. */
static wchar_t *
extended_search_pattern (const char *path)
{
	GString *native;
	wchar_t *wide;
	gsize i;

	if (path == NULL || path[0] == '\0') {
		return NULL;
	}

	native = g_string_new (path);
	for (i = 0; i < native->len; i++) {
		if (native->str[i] == '/') {
			native->str[i] = '\\';
		}
	}

	while (native->len > 1 && native->str[native->len - 1] == '\\') {
		g_string_truncate (native, native->len - 1);
	}

	if (g_str_has_prefix (native->str, "\\\\?\\")) {
		/* already extended */
	} else if (g_str_has_prefix (native->str, "\\\\")) {
		g_string_erase (native, 0, 2);
		g_string_prepend (native, "\\\\?\\UNC\\");
	} else {
		g_string_prepend (native, "\\\\?\\");
	}

	g_string_append (native, "\\*");

	wide = g_utf8_to_utf16 (native->str, -1, NULL, NULL, NULL);
	g_string_free (native, TRUE);

	return wide;
}

static void
set_win32_error (GError **error, DWORD code, const char *doing, const char *path)
{
	char *message = g_win32_error_message ((gint) code);

	g_set_error (error, G_IO_ERROR, g_io_error_from_win32_error ((gint) code), "Error %s directory \"%s\": %s", doing, path, message);
	g_free (message);
}

static gboolean
is_dot_entry (const wchar_t *name)
{
	return name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'));
}

#define NEMO_TYPE_LONG_ENUMERATOR (nemo_long_enumerator_get_type ())
G_DECLARE_FINAL_TYPE (NemoLongEnumerator, nemo_long_enumerator, NEMO, LONG_ENUMERATOR, GFileEnumerator)

struct _NemoLongEnumerator {
	GFileEnumerator parent_instance;

	GFile *dir;
	char *attributes;
	GFileQueryInfoFlags flags;

	HANDLE find;
	WIN32_FIND_DATAW data;
	gboolean have_pending;	/* data has an entry not yet handed out */
	gboolean exhausted;
};

G_DEFINE_TYPE (NemoLongEnumerator, nemo_long_enumerator, G_TYPE_FILE_ENUMERATOR)

static GFileInfo *
long_enumerator_next_file (GFileEnumerator  *enumerator,
			   GCancellable     *cancellable,
			   GError          **error)
{
	NemoLongEnumerator *self = NEMO_LONG_ENUMERATOR (enumerator);

	while (!self->exhausted) {
		char *name;
		GFile *child;
		GFileInfo *info;

		if (g_cancellable_set_error_if_cancelled (cancellable, error)) {
			return NULL;
		}

		if (self->have_pending) {
			self->have_pending = FALSE;
		} else if (!FindNextFileW (self->find, &self->data)) {
			DWORD code = GetLastError ();

			/* A drive that went away partway isn't the end of the folder. */
			self->exhausted = TRUE;
			if (code != ERROR_NO_MORE_FILES) {
				set_win32_error (error, code, "reading", g_file_peek_path (self->dir));
			}
			break;
		}

		if (is_dot_entry (self->data.cFileName)) {
			continue;
		}

		name = g_utf16_to_utf8 (self->data.cFileName, -1, NULL, NULL, NULL);
		if (name == NULL) {
			continue;
		}

		child = g_file_get_child (self->dir, name);
		info = g_file_query_info (child, self->attributes, self->flags, cancellable, NULL);
		g_object_unref (child);

		if (info == NULL) {
			/* deleted between the walk and the question, or unreadable */
			g_free (name);
			continue;
		}

		if (!g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_STANDARD_NAME)) {
			g_file_info_set_name (info, name);
		}

		g_free (name);
		return info;
	}

	return NULL;
}

static gboolean
long_enumerator_close (GFileEnumerator  *enumerator,
		       G_GNUC_UNUSED GCancellable     *cancellable,
		       G_GNUC_UNUSED GError          **error)
{
	NemoLongEnumerator *self = NEMO_LONG_ENUMERATOR (enumerator);

	if (self->find != INVALID_HANDLE_VALUE) {
		FindClose (self->find);
		self->find = INVALID_HANDLE_VALUE;
	}

	return TRUE;
}

static void
long_enumerator_finalize (GObject *object)
{
	NemoLongEnumerator *self = NEMO_LONG_ENUMERATOR (object);

	if (self->find != INVALID_HANDLE_VALUE) {
		FindClose (self->find);
	}
	g_clear_object (&self->dir);
	g_free (self->attributes);

	G_OBJECT_CLASS (nemo_long_enumerator_parent_class)->finalize (object);
}

static void
nemo_long_enumerator_init (NemoLongEnumerator *self)
{
	self->find = INVALID_HANDLE_VALUE;
}

static void
nemo_long_enumerator_class_init (NemoLongEnumeratorClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = long_enumerator_finalize;
	G_FILE_ENUMERATOR_CLASS (klass)->next_file = long_enumerator_next_file;
	G_FILE_ENUMERATOR_CLASS (klass)->close_fn = long_enumerator_close;
}

static GFileEnumerator *
long_enumerator_open (GFile                *dir,
		      const char           *attributes,
		      GFileQueryInfoFlags   flags,
		      GCancellable         *cancellable,
		      GError              **error)
{
	NemoLongEnumerator *self;
	const char *path = g_file_peek_path (dir);
	wchar_t *pattern;
	HANDLE find;
	DWORD code;
	WIN32_FIND_DATAW data;

	if (g_cancellable_set_error_if_cancelled (cancellable, error)) {
		return NULL;
	}

	pattern = extended_search_pattern (path);
	if (pattern == NULL) {
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME,
			     "Can't build an extended-length pattern for \"%s\"",
			     path != NULL ? path : "");
		return NULL;
	}

	find = FindFirstFileW (pattern, &data);
	code = GetLastError ();
	g_free (pattern);

	if (find == INVALID_HANDLE_VALUE) {
		set_win32_error (error, code, "opening", path);
		return NULL;
	}

	self = g_object_new (NEMO_TYPE_LONG_ENUMERATOR, "container", dir, NULL);
	self->dir = g_object_ref (dir);
	self->attributes = g_strdup (attributes);
	self->flags = flags;
	self->find = find;
	self->data = data;
	self->have_pending = TRUE;

	return G_FILE_ENUMERATOR (self);
}

typedef struct {
	char *attributes;
	GFileQueryInfoFlags flags;
} OpenRequest;

static void
open_request_free (gpointer data)
{
	OpenRequest *request = data;

	g_free (request->attributes);
	g_free (request);
}

static void
open_in_thread (GTask        *task,
		gpointer      source,
		gpointer      task_data,
		GCancellable *cancellable)
{
	OpenRequest *request = task_data;
	GError *error = NULL;
	GFileEnumerator *enumerator;

	enumerator = long_enumerator_open (G_FILE (source), request->attributes,
					   request->flags, cancellable, &error);
	if (enumerator != NULL) {
		g_task_return_pointer (task, enumerator, g_object_unref);
	} else {
		g_task_return_error (task, error);
	}
}

#endif /* G_OS_WIN32 */

/* The forwarded case still completes through a task of our own, so the finish
   below has one kind of result to read whichever branch was taken. */
static void
forwarded_ready (GObject      *source,
		 GAsyncResult *result,
		 gpointer      user_data)
{
	GTask *task = user_data;
	GError *error = NULL;
	GFileEnumerator *enumerator;

	enumerator = g_file_enumerate_children_finish (G_FILE (source), result, &error);
	if (enumerator != NULL) {
		g_task_return_pointer (task, enumerator, g_object_unref);
	} else {
		g_task_return_error (task, error);
	}
	g_object_unref (task);
}

/* Returns: (transfer full): unref with g_object_unref */
GFileEnumerator *
nemo_enumerate_children (GFile                *dir,
			 const char           *attributes,
			 GFileQueryInfoFlags   flags,
			 GCancellable         *cancellable,
			 GError              **error)
{
#ifdef G_OS_WIN32
	if (nemo_dir_enum_path_is_long (dir)) {
		return long_enumerator_open (dir, attributes, flags, cancellable, error);
	}
#endif
	return g_file_enumerate_children (dir, attributes, flags, cancellable, error);
}

void
nemo_enumerate_children_async (GFile                *dir,
			       const char           *attributes,
			       GFileQueryInfoFlags   flags,
			       int                   io_priority,
			       GCancellable         *cancellable,
			       GAsyncReadyCallback   callback,
			       gpointer              user_data)
{
	GTask *task = g_task_new (dir, cancellable, callback, user_data);

	g_task_set_priority (task, io_priority);
	g_task_set_source_tag (task, nemo_enumerate_children_async);

#ifdef G_OS_WIN32
	if (nemo_dir_enum_path_is_long (dir)) {
		OpenRequest *request = g_new0 (OpenRequest, 1);

		request->attributes = g_strdup (attributes);
		request->flags = flags;
		g_task_set_task_data (task, request, open_request_free);
		g_task_run_in_thread (task, open_in_thread);
		g_object_unref (task);
		return;
	}
#endif

	g_file_enumerate_children_async (dir, attributes, flags, io_priority,
					 cancellable, forwarded_ready, task);
}

/* Returns: (transfer full): unref with g_object_unref */
GFileEnumerator *
nemo_enumerate_children_finish (GFile         *dir,
				GAsyncResult  *result,
				GError       **error)
{
	g_return_val_if_fail (g_task_is_valid (result, dir), NULL);

	return g_task_propagate_pointer (G_TASK (result), error);
}

#ifndef G_OS_WIN32

/* A gvfs location has a path too while gvfsd-fuse runs, under
   /run/user/<uid>/gvfs. Its enumerator refuses the sync calls the wrapper
   below makes, and a link target there names the server's tree, not ours.
   So only a native file is walked here; gvfs follows links on the server. */
static const char *
native_path (GFile *file)
{
	return g_file_is_native (file) ? g_file_peek_path (file) : NULL;
}

static gboolean
is_link (GFileInfo *info)
{
	return g_file_info_get_attribute_boolean (info, G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK);
}

/* own describes the link itself. Hands back own, marked, when the link leads
   onto a share, and otherwise what it points at, as a following query would
   have. A link whose end is gone keeps its own info, as GLib does. */
static GFileInfo *
follow_unless_share (GFile        *link,
                     const char   *folder,
                     GFileInfo    *own,
                     const char   *attributes,
                     GCancellable *cancellable)
{
	const char *target;
	GFileInfo *followed;

	target = g_file_info_get_attribute_byte_string (own, G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET);
	if (nemo_share_link_leaves_for_a_share (folder, target)) {
		g_file_info_unset_attribute_mask (own);
		g_file_info_set_attribute_boolean (own, NEMO_FILE_ATTRIBUTE_LINK_UNFOLLOWED, TRUE);
		return own;
	}

	followed = g_file_query_info (link, attributes, G_FILE_QUERY_INFO_NONE, cancellable, NULL);
	if (followed == NULL) {
		return own;
	}
	g_object_unref (own);
	return followed;
}

/* The link's own target is needed to place it, whatever the caller asked. */
static char *
with_link_attributes (const char *attributes)
{
	return g_strconcat (attributes, ",", G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK, ",",
			    G_FILE_ATTRIBUTE_STANDARD_SYMLINK_TARGET, NULL);
}

#define NEMO_TYPE_LISTING_ENUMERATOR (nemo_listing_enumerator_get_type ())
G_DECLARE_FINAL_TYPE (NemoListingEnumerator, nemo_listing_enumerator, NEMO, LISTING_ENUMERATOR, GFileEnumerator)

struct _NemoListingEnumerator {
	GFileEnumerator parent_instance;

	GFileEnumerator *inner;
	char *attributes;
	char *folder;
};

G_DEFINE_TYPE (NemoListingEnumerator, nemo_listing_enumerator, G_TYPE_FILE_ENUMERATOR)

/* Runs on GIO's worker thread, like the walk it wraps. */
static GFileInfo *
listing_next_file (GFileEnumerator  *enumerator,
		   GCancellable     *cancellable,
		   GError          **error)
{
	NemoListingEnumerator *self = NEMO_LISTING_ENUMERATOR (enumerator);
	GFileInfo *info;
	GFile *link;

	info = g_file_enumerator_next_file (self->inner, cancellable, error);
	if (info == NULL || !is_link (info)) {
		return info;
	}

	link = g_file_enumerator_get_child (self->inner, info);
	info = follow_unless_share (link, self->folder, info, self->attributes, cancellable);
	g_object_unref (link);

	return info;
}

static gboolean
listing_close (GFileEnumerator  *enumerator,
	       GCancellable     *cancellable,
	       GError          **error)
{
	NemoListingEnumerator *self = NEMO_LISTING_ENUMERATOR (enumerator);

	/* GFileEnumerator's finalize closes an enumerator nobody closed, and by then ours has dropped inner, which closed itself on the way out. */
	if (self->inner == NULL) {
		return TRUE;
	}
	return g_file_enumerator_close (self->inner, cancellable, error);
}

static void
listing_finalize (GObject *object)
{
	NemoListingEnumerator *self = NEMO_LISTING_ENUMERATOR (object);

	g_clear_object (&self->inner);
	g_free (self->attributes);
	g_free (self->folder);

	G_OBJECT_CLASS (nemo_listing_enumerator_parent_class)->finalize (object);
}

static void
nemo_listing_enumerator_init (G_GNUC_UNUSED NemoListingEnumerator *self)
{
}

static void
nemo_listing_enumerator_class_init (NemoListingEnumeratorClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = listing_finalize;
	G_FILE_ENUMERATOR_CLASS (klass)->next_file = listing_next_file;
	G_FILE_ENUMERATOR_CLASS (klass)->close_fn = listing_close;
}

static void
listing_opened (GObject      *source,
		GAsyncResult *result,
		gpointer      user_data)
{
	GTask *task = user_data;
	GError *error = NULL;
	GFileEnumerator *inner;
	NemoListingEnumerator *self;

	inner = nemo_enumerate_children_finish (G_FILE (source), result, &error);
	if (inner == NULL) {
		g_task_return_error (task, error);
		g_object_unref (task);
		return;
	}

	self = g_object_new (NEMO_TYPE_LISTING_ENUMERATOR, "container", source, NULL);
	self->inner = inner;
	/* GLib's own listing always names each entry, and a query of the link's target names it only when asked. */
	self->attributes = g_strconcat (g_task_get_task_data (task), ",", G_FILE_ATTRIBUTE_STANDARD_NAME, NULL);
	self->folder = g_strdup (native_path (G_FILE (source)));

	g_task_return_pointer (task, self, g_object_unref);
	g_object_unref (task);
}

typedef struct {
	char *attributes;
	gboolean follow;
} QueryRequest;

static void
query_request_free (gpointer data)
{
	QueryRequest *request = data;

	g_free (request->attributes);
	g_free (request);
}

static void
query_in_thread (GTask        *task,
		 gpointer      source,
		 gpointer      task_data,
		 GCancellable *cancellable)
{
	QueryRequest *request = task_data;
	GError *error = NULL;
	GFileInfo *info;

	info = nemo_query_listing_info (G_FILE (source), request->attributes, request->follow,
					cancellable, &error);
	if (info != NULL) {
		g_task_return_pointer (task, info, g_object_unref);
	} else {
		g_task_return_error (task, error);
	}
}

#endif /* !G_OS_WIN32 */

/* Following a link on Windows means opening whatever it points at, and a link
   to a share that isn't answering costs 20 seconds per entry with the
   whole listing stuck behind it. Windows puts the directory bit on the link
   itself, so the type still comes out right without the trip. */
void
nemo_enumerate_listing_async (GFile               *dir,
			      const char          *attributes,
			      int                  io_priority,
			      GCancellable        *cancellable,
			      GAsyncReadyCallback  callback,
			      gpointer             user_data)
{
#ifdef G_OS_WIN32
	nemo_enumerate_children_async (dir, attributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
				       io_priority, cancellable, callback, user_data);
#else
	GTask *task;

	if (native_path (dir) == NULL) {
		nemo_enumerate_children_async (dir, attributes, G_FILE_QUERY_INFO_NONE,
					       io_priority, cancellable, callback, user_data);
		return;
	}

	task = g_task_new (dir, cancellable, callback, user_data);
	g_task_set_priority (task, io_priority);
	g_task_set_source_tag (task, nemo_enumerate_listing_async);
	g_task_set_task_data (task, g_strdup (attributes), g_free);

	{
		g_autofree char *wanted = with_link_attributes (attributes);

		nemo_enumerate_children_async (dir, wanted, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
					       io_priority, cancellable, listing_opened, task);
	}
#endif
}

/* Returns: (transfer full): unref with g_object_unref */
GFileInfo *
nemo_query_listing_info (GFile         *file,
			 const char    *attributes,
			 gboolean       follow,
			 GCancellable  *cancellable,
			 GError       **error)
{
#ifdef G_OS_WIN32
	(void) follow;
	return g_file_query_info (file, attributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
				  cancellable, error);
#else
	g_autofree char *wanted = NULL;
	g_autoptr (GFile) parent = NULL;
	GFileInfo *own;

	if (follow || native_path (file) == NULL) {
		return g_file_query_info (file, attributes, G_FILE_QUERY_INFO_NONE, cancellable, error);
	}

	wanted = with_link_attributes (attributes);
	own = g_file_query_info (file, wanted, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, error);
	if (own == NULL || !is_link (own)) {
		return own;
	}

	parent = g_file_get_parent (file);
	if (parent == NULL || native_path (parent) == NULL) {
		return own;
	}

	return follow_unless_share (file, native_path (parent), own, attributes, cancellable);
#endif
}

void
nemo_query_listing_info_async (GFile               *file,
			       const char          *attributes,
			       gboolean             follow,
			       int                  io_priority,
			       GCancellable        *cancellable,
			       GAsyncReadyCallback  callback,
			       gpointer             user_data)
{
#ifdef G_OS_WIN32
	(void) follow;
	g_file_query_info_async (file, attributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
				 io_priority, cancellable, callback, user_data);
#else
	GTask *task = g_task_new (file, cancellable, callback, user_data);
	QueryRequest *request = g_new0 (QueryRequest, 1);

	request->attributes = g_strdup (attributes);
	request->follow = follow;
	g_task_set_priority (task, io_priority);
	g_task_set_source_tag (task, nemo_query_listing_info_async);
	g_task_set_task_data (task, request, query_request_free);
	g_task_run_in_thread (task, query_in_thread);
	g_object_unref (task);
#endif
}

/* Returns: (transfer full): unref with g_object_unref */
GFileInfo *
nemo_query_listing_info_finish (GFile         *file,
				GAsyncResult  *result,
				GError       **error)
{
#ifdef G_OS_WIN32
	return g_file_query_info_finish (file, result, error);
#else
	g_return_val_if_fail (g_task_is_valid (result, file), NULL);

	return g_task_propagate_pointer (G_TASK (result), error);
#endif
}

GFileType
nemo_dir_enum_file_type (GFileInfo *info)
{
	if (info == NULL ||
	    !g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_STANDARD_TYPE)) {
		return G_FILE_TYPE_UNKNOWN;
	}

	return g_file_info_get_file_type (info);
}
