/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-delete-guard.c - what a trash or delete may never take.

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

#include "nemo-delete-guard.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>

#include "nemo-delete-guard-win32.h"
#include "nemo-delete-testguard.h"
#include "nemo-link-copy.h"
#include "nemo-dir-enum.h"
#include "nemo-link-win32.h"

/* Fewer than this taken from home is never a sweep, whatever the share. */
#define SWEEP_MIN_ITEMS 5

#define SETTLE_USEC G_USEC_PER_SEC
#define FOCUSED_AT_KEY "nemo-delete-guard-focused-at"

/* GLib calls a junction or a folder symlink a folder on Windows even when told
   not to follow links, so there the directory entry is asked too. */
gboolean
nemo_delete_guard_is_real_folder (GFile        *file,
				  GFileInfo    *info,
				  GCancellable *cancellable)
{
	GFileType type;
	gboolean real;

	if (info != NULL && g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_STANDARD_TYPE)) {
		type = g_file_info_get_file_type (info);
	} else {
		type = g_file_query_file_type (file, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable);
	}
	real = type == G_FILE_TYPE_DIRECTORY;

#ifdef G_OS_WIN32
	if (real) {
		const char *path = g_file_peek_path (file);

		real = path == NULL || nemo_win32_link_kind (path) == NEMO_LINK_NONE;
	}
#endif

	return real;
}

/* What tells 2 folders apart under every spelling: device and inode, or the volume and file index on Windows. */
typedef struct {
	guint64 volume;
	guint64 index;
} Node;

/* Home and the folders above it, so a path that reaches one through a link is caught as surely as the plain spelling. Jobs run on worker threads, hence the lock. */
G_LOCK_DEFINE_STATIC (home_nodes);
static char *nodes_for;
static gboolean have_home;
static Node home_node;
static GArray *above_home;

static gboolean
node_of (const char *path, Node *node)
{
#ifdef G_OS_WIN32
	return nemo_delete_guard_win32_node (path, &node->volume, &node->index);
#else
	GStatBuf st;

	if (g_stat (path, &st) != 0) {
		return FALSE;
	}
	node->volume = (guint64) st.st_dev;
	node->index = (guint64) st.st_ino;

	return TRUE;
#endif
}

/* Where a path is once every link on the way is followed, or NULL. Free with g_free. */
static char *
resolve (const char *path)
{
#ifdef G_OS_WIN32
	return nemo_delete_guard_win32_resolve (path);
#else
	char *real = realpath (path, NULL);
	char *copy = g_strdup (real);

	free (real);

	return copy;
#endif
}

static gboolean
same_node (const Node *a, const Node *b)
{
	return a->volume == b->volume && a->index == b->index;
}

static void
add_parents (const char *start)
{
	char *dir = g_path_get_dirname (start);

	for (;;) {
		Node node;
		char *parent;

		if (node_of (dir, &node)) {
			g_array_append_val (above_home, node);
		}

		parent = g_path_get_dirname (dir);
		if (strcmp (parent, dir) == 0) {
			g_free (parent);
			break;
		}
		g_free (dir);
		dir = parent;
	}

	g_free (dir);
}

static void
refresh_home_nodes (void)
{
	const char *home = g_get_home_dir ();
	char *real;

	if (above_home != NULL && g_strcmp0 (nodes_for, home) == 0) {
		return;
	}

	g_clear_pointer (&above_home, g_array_unref);
	g_free (nodes_for);
	nodes_for = g_strdup (home);
	above_home = g_array_new (FALSE, FALSE, sizeof (Node));

	have_home = node_of (home, &home_node);

	add_parents (home);
	real = resolve (home);
	if (real != NULL) {
		add_parents (real);
		g_free (real);
	}
}

static gboolean
node_is_home (const Node *node, gboolean or_above)
{
	gboolean found;
	guint i;

	G_LOCK (home_nodes);
	refresh_home_nodes ();

	found = have_home && same_node (&home_node, node);
	for (i = 0; or_above && !found && i < above_home->len; i++) {
		found = same_node (&g_array_index (above_home, Node, i), node);
	}

	G_UNLOCK (home_nodes);

	return found;
}

static gboolean
path_is_home (const char *path, gboolean or_above)
{
	Node node;

#ifdef G_OS_WIN32
	if (nemo_delete_guard_win32_path_is_home (path, or_above)) {
		return TRUE;
	}
#endif

	return node_of (path, &node) && node_is_home (&node, or_above);
}

static gboolean
dir_is_home (GFile *dir)
{
	char *path;
	gboolean home;

	path = g_file_get_path (dir);
	home = path != NULL && path_is_home (path, FALSE);
	g_free (path);

	return home;
}

#ifndef G_OS_WIN32

gboolean
nemo_delete_guard_is_protected (GFile *file)
{
	GStatBuf st, parent_st;
	Node node;
	char *path, *parent;
	gboolean protected;

	path = g_file_get_path (file);
	if (path == NULL) {
		return FALSE;
	}

	/* Only a real folder can be any of these. A link to one is only a link. */
	if (g_lstat (path, &st) != 0 || !S_ISDIR (st.st_mode)) {
		g_free (path);
		return FALSE;
	}

	node.volume = (guint64) st.st_dev;
	node.index = (guint64) st.st_ino;
	protected = node_is_home (&node, TRUE);

	if (!protected) {
		/* A mount is on another device from the folder holding it, and the
		   root is its own parent. The parent is followed, because it may be
		   a link to another file system with this folder really inside it. */
		parent = g_path_get_dirname (path);
		protected = strcmp (parent, path) == 0 ||
			    g_stat (parent, &parent_st) != 0 ||
			    parent_st.st_dev != st.st_dev;
		g_free (parent);
	}

	g_free (path);

	return protected;
}

#else /* G_OS_WIN32 */

/* A volume mounted inside a folder isn't caught. */
gboolean
nemo_delete_guard_is_protected (GFile *file)
{
	char *path, *canon;
	const char *rest;
	gboolean protected;

	if (!nemo_delete_guard_is_real_folder (file, NULL, NULL)) {
		return FALSE;
	}

	path = g_file_get_path (file);
	if (path == NULL) {
		return FALSE;
	}

	canon = g_canonicalize_filename (path, NULL);
	rest = g_path_skip_root (canon);
	protected = rest == NULL || *rest == '\0' || path_is_home (canon, TRUE);

	g_free (canon);
	g_free (path);

	return protected;
}

#endif /* G_OS_WIN32 */

gboolean
nemo_delete_guard_check (GFile *file, GError **error)
{
	char *name;

	if (!nemo_delete_guard_is_protected (file)) {
		return TRUE;
	}

	name = g_file_get_parse_name (file);
	nemo_delete_guard_log ("refused to remove %s", name);
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
		     _("\"%s\" is the home folder, a folder above it, or where a drive is mounted. It is never removed."),
		     name);
	g_free (name);

	return FALSE;
}

/* 0, or -1 with errno set. */
static int
remove_path (const char *path, gboolean folder_only)
{
#ifdef G_OS_WIN32
	return nemo_delete_guard_win32_remove (path, folder_only);
#else
	return folder_only ? g_rmdir (path) : g_remove (path);
#endif
}

/* adapted from gio/glocalfile.c */
gboolean
nemo_delete_guard_delete_local (GFile *file, gboolean folder_only, GError **error)
{
	char *path = g_file_get_path (file);
	int saved;

	if (remove_path (path, folder_only) != 0) {
		saved = errno;
		/* Posix allows EEXIST too, but callers look for NOT_EMPTY. */
		if (saved == EEXIST) {
			saved = ENOTEMPTY;
		}
		g_set_error (error, G_IO_ERROR, g_io_error_from_errno (saved),
			     _("Error removing file: %s"), g_strerror (saved));
		g_free (path);
		return FALSE;
	}

	g_free (path);
	return TRUE;
}

#ifdef G_OS_WIN32

/* By scheme, since a favorite calls itself native and its path is the real file's. */
static gboolean
is_plain_file (GFile *file)
{
	return g_file_has_uri_scheme (file, "file") && g_file_is_native (file);
}

/* Returns: (transfer full): dest's path when it's about to be replaced, for restore_read_only, or NULL */
static char *
lift_for_replace (GFile *dest, GFileCopyFlags flags, NemoReadOnlyMark *mark)
{
	char *path = NULL;

	if ((flags & G_FILE_COPY_OVERWRITE) && is_plain_file (dest)) {
		path = g_file_get_path (dest);
	}
	if (path != NULL) {
		nemo_delete_guard_win32_lift_read_only (path, mark);
	}

	return path;
}

static void
restore_after_replace (char *path, const NemoReadOnlyMark *mark, gboolean replaced)
{
	if (path != NULL) {
		nemo_delete_guard_win32_restore_read_only (path, mark, replaced);
		g_free (path);
	}
}

gboolean
nemo_delete_guard_copy_file (GFile *src, GFile *dest, GFileCopyFlags flags, GCancellable *cancellable, GFileProgressCallback progress, gpointer progress_data, GError **error)
{
	NemoReadOnlyMark mark = { 0 };
	char *old = lift_for_replace (dest, flags, &mark);
	gboolean ok = g_file_copy (src, dest, flags, cancellable, progress, progress_data, error);

	restore_after_replace (old, &mark, ok);

	return ok;
}

gboolean
nemo_delete_guard_move_file (GFile *src, GFile *dest, GFileCopyFlags flags, GCancellable *cancellable, GFileProgressCallback progress, gpointer progress_data, GError **error)
{
	NemoReadOnlyMark mark = { 0 };
	GError *local = NULL;
	char *old;
	gboolean by_hand, ok, replaced;

	/* GLib's fallback is a copy and a delete, and its delete can't take a read-only file. */
	by_hand = !(flags & G_FILE_COPY_NO_FALLBACK_FOR_MOVE) && is_plain_file (src) && is_plain_file (dest);

	old = lift_for_replace (dest, flags, &mark);
	ok = g_file_move (src, dest, by_hand ? flags | G_FILE_COPY_NO_FALLBACK_FOR_MOVE : flags,
			  cancellable, progress, progress_data, &local);
	replaced = ok;
	if (!ok && by_hand && g_error_matches (local, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED)) {
		g_clear_error (&local);
		replaced = g_file_copy (src, dest, flags | G_FILE_COPY_ALL_METADATA | G_FILE_COPY_NOFOLLOW_SYMLINKS,
					cancellable, progress, progress_data, &local);
		ok = replaced && nemo_delete_guard_delete_local (src, FALSE, &local);
	}
	restore_after_replace (old, &mark, replaced);

	if (local != NULL) {
		g_propagate_error (error, local);
	}

	return ok;
}

#else

gboolean
nemo_delete_guard_copy_file (GFile *src, GFile *dest, GFileCopyFlags flags, GCancellable *cancellable, GFileProgressCallback progress, gpointer progress_data, GError **error)
{
	return g_file_copy (src, dest, flags, cancellable, progress, progress_data, error);
}

gboolean
nemo_delete_guard_move_file (GFile *src, GFile *dest, GFileCopyFlags flags, GCancellable *cancellable, GFileProgressCallback progress, gpointer progress_data, GError **error)
{
	return g_file_move (src, dest, flags, cancellable, progress, progress_data, error);
}

#endif

gboolean
nemo_delete_guard_remove_link (GFile *file, GError **error)
{
	NemoLinkKind kind;
	char *path, *name;
	int result, saved;

	if (!nemo_delete_guard_check (file, error)) {
		return FALSE;
	}

	kind = nemo_link_kind (file, NULL);
	path = g_file_get_path (file);
	name = g_file_get_parse_name (file);
	if (kind == NEMO_LINK_NONE || path == NULL || nemo_delete_guard_is_real_folder (file, NULL, NULL)) {
		nemo_delete_guard_log ("refused to remove %s as a link, since it isn't one", name);
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
			     _("\"%s\" isn't a link, so it was left alone."), name);
		g_free (path);
		g_free (name);
		return FALSE;
	}

#ifdef G_OS_WIN32
	/* A folder link is a folder to Windows. Removing it takes the link and
	   nothing under it. */
	result = remove_path (path, kind != NEMO_LINK_FILE_SYMLINK);
#else
	result = g_unlink (path);
#endif
	saved = errno;
	if (result != 0) {
		g_set_error (error, G_IO_ERROR, g_io_error_from_errno (saved),
			     _("Couldn't remove the link \"%s\": %s"), name, g_strerror (saved));
	} else {
		nemo_delete_guard_log ("removed the link %s", name);
	}
	g_free (path);
	g_free (name);

	return result == 0;
}

gboolean
nemo_delete_guard_remove_tree (GFile *file, GCancellable *cancellable)
{
	GFileEnumerator *children;
	GFileInfo *info;

	if (!nemo_delete_guard_check (file, NULL)) {
		return FALSE;
	}

	/* Asked once for the whole tree: the recursion below sees the mark and
	   stays quiet. */
	if (!nemo_delete_testguard_ask_one ("Delete tree", file)) {
		return FALSE;
	}
	nemo_delete_testguard_begin ();

	/* NOFOLLOW on the enumerate covers the children only. Opening a link to a
	   folder still lists what it points at, so only a real folder is walked. */
	if (nemo_delete_guard_is_real_folder (file, NULL, cancellable)) {
		children = nemo_enumerate_children (file, G_FILE_ATTRIBUTE_STANDARD_NAME,
						    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
						    cancellable, NULL);
		while (children != NULL &&
		       (info = g_file_enumerator_next_file (children, cancellable, NULL)) != NULL) {
			GFile *child = g_file_get_child (file, g_file_info_get_name (info));

			nemo_delete_guard_remove_tree (child, cancellable);
			g_object_unref (child);
			g_object_unref (info);
		}

		if (children != NULL) {
			g_file_enumerator_close (children, cancellable, NULL);
			g_object_unref (children);
		}
	}

	nemo_delete_testguard_end ();

	if (g_cancellable_is_cancelled (cancellable)) {
		return FALSE;
	}

	return g_file_is_native (file) ? nemo_delete_guard_delete_local (file, FALSE, NULL) : g_file_delete (file, cancellable, NULL);
}

/* Most of home in one job is refused rather than asked about: nobody clears a
   home folder from a file manager on purpose, and a question is one Enter away
   from yes. Hidden entries are counted apart as well, so the share comes out
   the same whether or not the window was showing them. */
gboolean
nemo_delete_guard_sweeps_home (GList *files)
{
	GHashTable *taken;
	GFile *last_parent = NULL, *home;
	GFileEnumerator *children;
	GFileInfo *info;
	gboolean last_was_home = FALSE, sweeps;
	guint all_present = 0, all_taken = 0, shown_present = 0, shown_taken = 0;
	GList *l;

	taken = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

	for (l = files; l != NULL; l = l->next) {
		GFile *parent = g_file_get_parent (l->data);

		if (parent == NULL) {
			continue;
		}

		if (last_parent == NULL || !g_file_equal (parent, last_parent)) {
			last_was_home = dir_is_home (parent);
			g_clear_object (&last_parent);
			last_parent = g_object_ref (parent);
		}

		if (last_was_home) {
			g_hash_table_add (taken, g_file_get_basename (l->data));
		}

		g_object_unref (parent);
	}

	g_clear_object (&last_parent);

	if (g_hash_table_size (taken) < SWEEP_MIN_ITEMS) {
		g_hash_table_unref (taken);
		return FALSE;
	}

	home = g_file_new_for_path (g_get_home_dir ());
	children = nemo_enumerate_children (home,
					    G_FILE_ATTRIBUTE_STANDARD_NAME ","
					    G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN,
					    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
					    NULL, NULL);

	while (children != NULL &&
	       (info = g_file_enumerator_next_file (children, NULL, NULL)) != NULL) {
		gboolean shown = !g_file_info_get_is_hidden (info);
		gboolean is_taken = g_hash_table_contains (taken, g_file_info_get_name (info));

		all_present++;
		all_taken += is_taken;
		shown_present += shown;
		shown_taken += shown && is_taken;

		g_object_unref (info);
	}

	if (children != NULL) {
		g_file_enumerator_close (children, NULL, NULL);
		g_object_unref (children);
	}

	sweeps = (all_taken >= SWEEP_MIN_ITEMS && all_taken * 2 >= all_present) ||
		 (shown_taken >= SWEEP_MIN_ITEMS && shown_taken * 2 >= shown_present);

	g_object_unref (home);
	g_hash_table_unref (taken);

	return sweeps;
}

/* The two confirmation preferences are the person's to turn off. This isn't:
   a job no trash or delete command asked for, or one big enough that a slip
   takes a whole folder, asks regardless. */
gboolean
nemo_delete_guard_must_ask (gboolean by_user, guint count, gint many)
{
	return !by_user || (many > 0 && count >= (guint) many);
}

gboolean
nemo_delete_guard_in_grace (gint64 focused_at, gint64 now)
{
	return focused_at > 0 && now >= focused_at && now - focused_at < SETTLE_USEC;
}

gboolean
nemo_delete_guard_handed_back (gint64 left_at, gconstpointer left_from, gconstpointer window, gint64 now)
{
	return left_from != NULL && left_from != window && nemo_delete_guard_in_grace (left_at, now);
}

/* When the focus last left one of the program's own windows, and which. Only
   compared, never followed, so a window gone since is fine. */
static gint64 own_focus_left_at;
static gconstpointer own_focus_left_from;
static guint unmap_signal;

/* A window closed while it has the focus gets no focus-out, so a toplevel
   unmapped with the focus counts too. */
static gboolean
note_focus_left (GSignalInvocationHint *hint, G_GNUC_UNUSED guint n_values,
		 const GValue *values, G_GNUC_UNUSED gpointer user_data)
{
	GObject *object = g_value_get_object (&values[0]);

	if (GTK_IS_WINDOW (object) && gtk_widget_is_toplevel (GTK_WIDGET (object)) &&
	    (hint->signal_id != unmap_signal || gtk_window_has_toplevel_focus (GTK_WINDOW (object)))) {
		own_focus_left_at = g_get_monotonic_time ();
		own_focus_left_from = object;
	}

	return TRUE;
}

#ifdef G_OS_WIN32
/* The shell's property sheet runs on a thread of ours but isn't a GTK window,
   so its closing gets neither hook above. Windows says which thread the focus
   came back from. */
static GdkFilterReturn
note_focus_from_thread (GdkXEvent *native, G_GNUC_UNUSED GdkEvent *event,
			G_GNUC_UNUSED gpointer user_data)
{
	if (nemo_delete_guard_win32_back_from_own_thread (native)) {
		own_focus_left_at = g_get_monotonic_time ();
		own_focus_left_from = &own_focus_left_from;
	}

	return GDK_FILTER_CONTINUE;
}
#endif

static gboolean
note_focus (GtkWidget *widget, GdkEvent *event, G_GNUC_UNUSED gpointer user_data)
{
	gint64 *focused_at = g_object_get_data (G_OBJECT (widget), FOCUSED_AT_KEY);
	gint64 now = g_get_monotonic_time ();

	if (focused_at == NULL) {
		return GDK_EVENT_PROPAGATE;
	}

	/* Keys typed into our own dialog were meant for us, so focus coming back
	   from one starts no grace. Same window doesn't count: that is focus
	   going out to another program and back. */
	if (gdk_event_get_event_type (event) == GDK_FOCUS_CHANGE &&
	    nemo_delete_guard_handed_back (own_focus_left_at, own_focus_left_from, widget, now)) {
		return GDK_EVENT_PROPAGATE;
	}

	*focused_at = now;

	return GDK_EVENT_PROPAGATE;
}

void
nemo_delete_guard_watch_window (GtkWindow *window)
{
	if (unmap_signal == 0) {
		unmap_signal = g_signal_lookup ("unmap", GTK_TYPE_WIDGET);
		g_signal_add_emission_hook (unmap_signal, 0, note_focus_left, NULL, NULL);
		g_signal_add_emission_hook (g_signal_lookup ("focus-out-event", GTK_TYPE_WIDGET), 0,
					    note_focus_left, NULL, NULL);
#ifdef G_OS_WIN32
		gdk_window_add_filter (NULL, note_focus_from_thread, NULL);
#endif
	}

	g_object_set_data_full (G_OBJECT (window), FOCUSED_AT_KEY, g_new0 (gint64, 1), g_free);
	g_signal_connect (window, "map-event", G_CALLBACK (note_focus), NULL);
	g_signal_connect (window, "focus-in-event", G_CALLBACK (note_focus), NULL);
}

gboolean
nemo_delete_guard_key_too_soon (GtkWidget *widget)
{
	GtkWidget *toplevel;
	GdkEvent *event;
	gint64 *focused_at;
	gboolean keyed;

	event = gtk_get_current_event ();
	keyed = event != NULL &&
		(gdk_event_get_event_type (event) == GDK_KEY_PRESS ||
		 gdk_event_get_event_type (event) == GDK_KEY_RELEASE);
	if (event != NULL) {
		gdk_event_free (event);
	}

	if (!keyed) {
		return FALSE;
	}

	toplevel = gtk_widget_get_toplevel (widget);
	focused_at = toplevel != NULL ? g_object_get_data (G_OBJECT (toplevel), FOCUSED_AT_KEY) : NULL;

	if (focused_at == NULL || !nemo_delete_guard_in_grace (*focused_at, g_get_monotonic_time ())) {
		return FALSE;
	}

	nemo_delete_guard_log ("ignored a delete key right after the window took focus");

	return TRUE;
}

void
nemo_delete_guard_log (const char *format, ...)
{
	va_list args;
	char *message;

	va_start (args, format);
	message = g_strdup_vprintf (format, args);
	va_end (args);

	g_message ("%s", message);

	/* stderr is usually a log under home, which goes with home. The journal
	   doesn't. Skipped when stderr already is the journal. */
	if (!g_log_writer_is_journald (fileno (stderr))) {
		const GLogField fields[] = {
			{ "MESSAGE", message, -1 },
			{ "PRIORITY", "5", -1 },
			{ "SYSLOG_IDENTIFIER", g_get_prgname () != NULL ? g_get_prgname () : "nemo-anywhere", -1 },
		};

		g_log_writer_journald (G_LOG_LEVEL_MESSAGE, fields, G_N_ELEMENTS (fields), NULL);
	}

	g_free (message);
}
