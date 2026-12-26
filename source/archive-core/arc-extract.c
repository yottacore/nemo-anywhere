/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-extract.c - unpacking archives, as a job.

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

#include "arc-extract.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#ifndef G_OS_WIN32
#include <sys/stat.h>
#include <sys/types.h>
#endif

#include <glib/gi18n.h>
#include <archive.h>
#include <archive_entry.h>

#include "arc-command.h"
#include "arc-entry.h"
#include "arc-extract-names.h"
#include "arc-rar-copy.h"
#include "arc-tool.h"
#include "arc-verify.h"
#include "arc-writer.h"

#define READ_BUFFER_SIZE (64 * 1024)

/* One of dir_map's folders. dir is NULL for a skipped one. checked is the job's removals count when dir was last seen to be a real folder in its place. made is set when this job made it, so its entry's mode and date are its to set. */
typedef struct {
	GFile   *dir;
	guint    checked;
	gboolean made;
} MadeDir;

/* A folder entry's mode and date, set once everything is in, since a file written into it moves the date and a read-only mode would stop the writes. */
typedef struct {
	GFile *dir;
	gint64 mtime;
	guint  mode;
} DirStamp;

/* Wrong passwords asked about again before giving up. */
#define PASSWORD_RETRIES 2

/* What an entry puts on disk, which decides what Replace has to clear first. */
typedef enum {
	ENTRY_DIR,
	ENTRY_FILE,	/* written whole under a name of its own, then moved over an old file */
	ENTRY_LINK,	/* made under a name of its own, the same way */
	ENTRY_OTHER	/* a link a program made, which needs the place empty */
} EntryKind;

typedef enum {
	EXTRACT_OK,
	EXTRACT_UNSUPPORTED,	/* the file wouldn't open; another backend may */
	EXTRACT_FAILED
} ExtractResult;

struct _ArcExtract {
	ArcHost             host;
	ArcSettings         settings;
	GCancellable       *cancellable;

	GList              *archives;		/* GFile * */
	GFile              *destination_dir;
	ArcExtractLayout    layout;

	/* Per-archive: where this one is being unpacked, and what its folders
	   turned into once names were resolved. Keyed on the path the archive
	   uses, so a renamed folder takes its children with it. */
	GFile              *current_base;
	GHashTable         *dir_map;		/* char * -> MadeDir * */
	/* Files that went in under another name than their own, by their path in the archive, for a hard link to find. */
	GHashTable         *file_map;		/* char * -> char *, the name it went in under */
	/* A cpio in newc form has a hard-linked file's data with its last name only. The names placed empty before that, by the path they're linked to, for the data to go to once it comes. */
	GHashTable         *hollow;		/* char * -> GPtrArray of char *, both paths in the archive */
	/* What Replace was the answer for and nothing can be moved over, such as a folder. It goes once what replaces it is whole, right before that's moved in (2026122613041722). */
	GFile              *to_clear;
	/* Counts every Replace that cleared a place, the only way a folder in dir_map can stop being one. dir_for_rel checks a folder again once this has moved on since it last did (2026112815520001). */
	guint               removals;
	GFile              *current_file;	/* the archive being read, one of archives */
	GArray             *header_fixes;	/* its, from arc_rar_header_fixes, once it's been opened */
	char               *current_name;
	/* Files whose data wasn't written, by their path in the archive, so a rar's copy of one isn't made from what's on disk under its name. */
	GHashTable         *passed_over;
	gboolean            reading_again;	/* for the data of one of those */

	/* An answer the user asked to have applied to every conflict. */
	gboolean            have_default;
	ArcConflictResponse default_response;

	/* One archive going wrong stops that archive, not the rest of them.
	   Canceling stops everything. */
	gboolean            archive_failed;

	/* Whether this archive has put anything on disk yet. Nothing yet means
	   handing it to a command instead is still free. */
	gboolean            wrote_anything;

	/* Whether libarchive gave up on this one over a password. A command
	   backend can often still open it, given one. */
	gboolean            maybe_encrypted;

	/* Where libarchive stopped, at a rar link or an entry's data it can't read, and what it had placed and passed by then. A command then unpacks the whole archive, and only what libarchive never got to is placed from it. */
	char               *stopped_at;
	gboolean            long_link;		/* it was a link, which has a message of its own */
	char               *library_error;	/* what it said about the data */
	gboolean            not_rar;		/* it read enough to know */
	guint               placed;
	GHashTable         *handled;		/* entry paths, cleaned */

	char               *password;
	gboolean            password_asked;
	gboolean            password_declined;
	gboolean            password_handed;	/* to this archive's reader */
	guint               password_misses;
	GPtrArray          *dir_stamps;		/* DirStamp *, this archive's */
	GList              *links_left_out;	/* char *, over every archive, last first until the run is done */

	guint64             total_bytes;	/* over every archive */
	guint64             done_bytes;		/* archives finished so far */
	guint               done_count;
	guint               failed_count;

	char               *error_message;
	char               *error_details;
	gboolean            success;
};

typedef ArcExtract ExtractJob;

/* The GInputStream libarchive reads through. Going in via GIO rather than a
   filename keeps one code path for local and remote sources, and sidesteps the
   byte-versus-wide filename split on Windows. */
typedef struct {
	GInputStream *stream;
	guint64       at;		/* where the next read starts */
	GArray       *fixes;		/* the job's header_fixes */
	GCancellable *cancellable;
	GError       *error;
	char          buffer[READ_BUFFER_SIZE];
} StreamSource;

/* Which commands are worth trying, best first: a rar file goes to a rar tool
   ahead of 7-Zip, anything else the other way round. Both are listed rather
   than one picked, because being installed is no promise of being able to read
   the file - an old build on the PATH can be years behind the format.
   rar is left out once the library knows it isn't one, or its "not RAR archive" is all that's said about a damaged zip. */
static guint
command_backends_for (const char *name,
		      gboolean    not_rar,
		      ArcBackend *order)
{
	gboolean is_rar = arc_extract_is_rar_name (name);
	ArcBackend first = is_rar ? ARC_BACKEND_RAR : ARC_BACKEND_7Z;
	ArcBackend second = is_rar ? ARC_BACKEND_7Z : ARC_BACKEND_RAR;
	guint count = 0;

	if (!(not_rar && first == ARC_BACKEND_RAR) && arc_extract_backend_present (first)) {
		order[count++] = first;
	}
	if (!(not_rar && second == ARC_BACKEND_RAR) && arc_extract_backend_present (second)) {
		order[count++] = second;
	}

	return count;
}

/* The job's own bookkeeping */

static gboolean
job_cancelled (ExtractJob *job)
{
	return g_cancellable_is_cancelled (job->cancellable);
}

static gboolean
job_aborted (ExtractJob *job)
{
	return job->archive_failed || job_cancelled (job);
}

static void
job_fail (ExtractJob *job,
	  const char *message,
	  const char *details)
{
	job->archive_failed = TRUE;

	/* The first thing that went wrong is the one worth reporting; what
	   follows it is usually a consequence. After a cancel, everything is:
	   the library gives a read the cancel stopped as an error of its own. */
	if (job->error_message != NULL || job_cancelled (job)) {
		return;
	}

	job->error_message = g_strdup (message);
	/* It can quote a file name, and those aren't all UTF-8. */
	job->error_details = details != NULL ? g_utf8_make_valid (details, -1) : NULL;
}

/* Takes the error. */
static void
job_fail_unpacking (ExtractJob *job,
		    GError     *error)
{
	job_fail (job, _("The archive couldn't be unpacked."), error != NULL ? error->message : NULL);
	g_clear_error (&error);
}

/*
 * Asking the user, from the job thread
 */

/* Whether a message is about a password. Nothing reports that in an exit code - libarchive and both commands only ever say so in words. */
static gboolean
looks_like_password_trouble (const char *text)
{
	char *folded;
	gboolean found;

	if (text == NULL) {
		return FALSE;
	}

	folded = g_ascii_strdown (text, -1);
	found = strstr (folded, "password") != NULL || strstr (folded, "encrypt") != NULL;
	g_free (folded);

	return found;
}

/* Asked once per job, and again only for a wrong one: an archive set usually shares one password, and asking again for every entry of a big one would be unusable. */
static void
ask_password (ExtractJob *job)
{
	char *password;

	if (job->password_asked) {
		return;
	}
	job->password_asked = TRUE;

	password = arc_ask_password (&job->host, job->current_name);

	if (password != NULL && password[0] != '\0') {
		job->password = password;
	} else {
		g_free (password);
		job->password_declined = TRUE;
	}
}

/* Drops a password that failed. One more is asked for while there are tries left. */
static void
password_was_wrong (ExtractJob *job)
{
	g_clear_pointer (&job->password, g_free);
	if (job->password_misses++ < PASSWORD_RETRIES && !job->password_declined) {
		job->password_asked = FALSE;
	}
}

/*
 * Placing things on disk
 */

/* Whether a typed name is one file in dir, rather than dir, its parent, or something under another folder. */
static gboolean
names_child (GFile      *dir,
	     const char *name)
{
	GFile *child;
	GFile *parent;
	gboolean ok;

	if (strcmp (name, ".") == 0 || strcmp (name, "..") == 0) {
		return FALSE;
	}
	child = g_file_get_child (dir, name);
	parent = g_file_get_parent (child);
	ok = parent != NULL && g_file_equal (parent, dir);
	g_clear_object (&parent);
	g_object_unref (child);
	return ok;
}

/* A folder that stays anyway makes what comes next fail. */
static void
clear_place (ExtractJob *job,
	     GFile      *target)
{
	arc_remove_tree (&job->host, target, job->cancellable);
	job->removals++;
}

/* Whether Replace left something at target for later. */
static gboolean
has_to_clear (ExtractJob *job,
	      GFile      *target)
{
	return job->to_clear != NULL && g_file_equal (job->to_clear, target);
}

/* Picks the file an entry should be written to, asking about anything already
   there. Returns NULL when the entry is to be skipped, or when the job was
   canceled - job_aborted tells the two apart. */
static GFile *
resolve_target (ExtractJob *job,
		GFile      *dir,
		const char *name,
		EntryKind   kind,
		guint64     entry_size,
		gint64      entry_mtime)
{
	char *candidate = g_strdup (name);
	guint attempt = 0;

	for (;;) {
		GFile *target;
		GFileInfo *info;
		GFileType existing;
		ArcConflictAnswer answer = { 0 };
		ArcConflictResponse response;

		if (job_aborted (job)) {
			g_free (candidate);
			return NULL;
		}

		target = g_file_get_child (dir, candidate);
		info = g_file_query_info (target, G_FILE_ATTRIBUTE_STANDARD_TYPE,
					  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, job->cancellable, NULL);

		if (info == NULL) {
			g_free (candidate);
			return target;
		}

		existing = g_file_info_get_file_type (info);
		g_object_unref (info);

		/* A folder arriving on a folder is a merge, which is what every archive with a shared top-level folder expects. */
		if (kind == ENTRY_DIR && existing == G_FILE_TYPE_DIRECTORY) {
			g_free (candidate);
			return target;
		}

		if (job->have_default) {
			response = job->default_response;
		} else {
			ArcConflict question = {
				.archive_name = job->current_name,
				.entry_name = candidate,
				.entry_is_dir = kind == ENTRY_DIR,
				.entry_size = entry_size,
				.entry_mtime = entry_mtime,
				.destination = target,
				.destination_dir = dir,
			};

			arc_ask_conflict (&job->host, &question, &answer);
			response = answer.response;

			if (answer.apply_to_all && response != ARC_CONFLICT_RENAME) {
				job->default_response = response;
				job->have_default = TRUE;
			}
		}

		if (response == ARC_CONFLICT_REPLACE) {
			/* A file or a link keeps the old one until the new one is whole, which finish_output sees to (2026112815520023). A folder has nothing to wait for, and neither has what a program already made. */
			if (kind == ENTRY_DIR || kind == ENTRY_OTHER) {
				clear_place (job, target);
			} else if (existing != G_FILE_TYPE_REGULAR) {
				g_set_object (&job->to_clear, target);
			}
			g_free (candidate);
			g_free (answer.new_name);
			return target;
		}

		g_object_unref (target);

		if (response == ARC_CONFLICT_SKIP) {
			g_free (candidate);
			g_free (answer.new_name);
			return NULL;
		}

		if (response == ARC_CONFLICT_RENAME && answer.new_name != NULL &&
		    answer.new_name[0] != '\0') {
			/* g_file_get_child resolves ".." and separators, and a Replace on the parent would remove it. The dialog grays Rename for those; one that gets past it is asked about again. */
			if (!names_child (dir, answer.new_name)) {
				g_free (answer.new_name);
				continue;
			}
			g_free (candidate);
			candidate = answer.new_name;
			answer.new_name = NULL;
			continue;
		}

		g_free (answer.new_name);

		if (response == ARC_CONFLICT_AUTO_RENAME) {
			attempt++;
			g_free (candidate);
			candidate = arc_extract_unique_name (name, attempt);
			continue;
		}

		/* Cancel, or the window closed - the whole job stops. */
		g_cancellable_cancel (job->cancellable);
		g_free (candidate);
		return NULL;
	}
}

static void
note_created (ExtractJob *job,
	      GFile      *file)
{
	GFile *parent = g_file_get_parent (file);

	job->wrote_anything = TRUE;

	/* Only what arrives directly in the folder being unpacked into is news to
	   a view; anything deeper is inside something already reported. */
	if (parent != NULL && job->current_base != NULL && g_file_equal (parent, job->current_base)) {
		arc_file_added (&job->host, file);
	}

	g_clear_object (&parent);
}

static GFile *dir_for_rel (ExtractJob *job, const char *rel_dir);

/* NULL with the archive still good is a skipped folder. One that can't be made fails it, since all that goes in it would be lost with no word said. */
static GFile *
make_child_dir (ExtractJob *job,
		GFile      *parent,
		const char *name,
		gboolean   *made)
{
	GFile *target;
	GError *error = NULL;

	*made = FALSE;
	target = resolve_target (job, parent, name, ENTRY_DIR, 0, 0);
	if (target == NULL) {
		return NULL;
	}

	if (!g_file_make_directory (target, job->cancellable, &error)) {
		if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
			job_fail_unpacking (job, error);
			g_object_unref (target);
			return NULL;
		}
		g_clear_error (&error);
	} else {
		*made = TRUE;
		note_created (job, target);
	}

	return target;
}

/* What a name is, read without going through it. GLib calls a junction a folder on Windows, and walking into one a tool left in staging moved what it points at (2026112815520032). */
static ArcEntry
entry_kind (GFile     *file,
	    GFileInfo *info)
{
#ifdef G_OS_WIN32
	char *target = NULL;
	ArcEntry entry = arc_entry_read (g_file_peek_path (file), &target);

	(void) info;
	g_free (target);
	return entry;
#else
	(void) file;
	return g_file_info_get_file_type (info) == G_FILE_TYPE_SYMBOLIC_LINK ? ARC_ENTRY_SYMLINK : ARC_ENTRY_PLAIN;
#endif
}

/* Whether a folder in dir_map is still a real folder in parent, rather than a link or anything else that took its place since. */
static gboolean
still_in_place (ExtractJob *job,
		GFile      *parent,
		GFile      *dir)
{
	GFile *dir_parent = g_file_get_parent (dir);
	GFileInfo *info;
	gboolean in_place;

	in_place = dir_parent != NULL && g_file_equal (dir_parent, parent);
	g_clear_object (&dir_parent);
	if (!in_place) {
		return FALSE;
	}

	info = g_file_query_info (dir, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, job->cancellable, NULL);
	in_place = info != NULL && g_file_info_get_file_type (info) == G_FILE_TYPE_DIRECTORY && entry_kind (dir, info) == ARC_ENTRY_PLAIN;
	g_clear_object (&info);

	return in_place;
}

/* The real folder an archive's folder path turned into, created on the way. The result is remembered, so a folder renamed once keeps every later entry underneath it without any path rewriting at the call sites. After a Replace cleared a place, a remembered folder is checked again, its parents first, since the archive may have put a link where it was. One that isn't a real folder in place any more is asked about like anything else in the way (2026112815520001). */
static GFile *
dir_for_rel (ExtractJob *job,
	     const char *rel_dir)
{
	MadeDir *made;
	const char *name;
	char *parent_rel;
	char *slash;
	GFile *parent_dir;
	GFile *dir;
	gboolean made_here = FALSE;

	if (rel_dir == NULL || rel_dir[0] == '\0') {
		return job->current_base;
	}

	made = g_hash_table_lookup (job->dir_map, rel_dir);
	if (made != NULL && (made->dir == NULL || made->checked == job->removals)) {
		return made->dir;
	}

	slash = strrchr (rel_dir, '/');
	if (slash != NULL) {
		parent_rel = g_strndup (rel_dir, slash - rel_dir);
		name = slash + 1;
	} else {
		parent_rel = g_strdup ("");
		name = rel_dir;
	}

	parent_dir = dir_for_rel (job, parent_rel);
	g_free (parent_rel);

	/* Looked up again, since checking the parents can change the table. */
	made = g_hash_table_lookup (job->dir_map, rel_dir);
	if (made != NULL && made->dir != NULL && parent_dir != NULL && still_in_place (job, parent_dir, made->dir)) {
		made->checked = job->removals;
		return made->dir;
	}

	dir = parent_dir != NULL ? make_child_dir (job, parent_dir, name, &made_here) : NULL;

	made = g_new0 (MadeDir, 1);
	made->dir = dir;
	made->checked = job->removals;
	made->made = made_here;
	g_hash_table_insert (job->dir_map, g_strdup (rel_dir), made);

	return dir;
}

/* Splits an entry path into the folder it's in and its own name, resolving the folder. Returns NULL when anything along the way was skipped. */
static GFile *
target_for_entry (ExtractJob  *job,
		  const char  *rel_path,
		  EntryKind    kind,
		  guint64      size,
		  gint64       mtime)
{
	char *slash;
	char *rel_dir;
	GFile *dir;
	GFile *target;

	if (kind == ENTRY_DIR) {
		dir = dir_for_rel (job, rel_path);

		return dir != NULL ? g_object_ref (dir) : NULL;
	}

	g_clear_object (&job->to_clear);
	slash = strrchr (rel_path, '/');
	rel_dir = slash != NULL ? g_strndup (rel_path, slash - rel_path) : g_strdup ("");

	dir = dir_for_rel (job, rel_dir);
	g_free (rel_dir);

	if (dir == NULL) {
		return NULL;
	}

	target = resolve_target (job, dir, slash != NULL ? slash + 1 : rel_path, kind, size, mtime);

	return target;
}

/* Only a renamed file is kept, so a big archive costs nothing here. A renamed folder is dir_map's. */
static void
note_placed (ExtractJob *job,
	     const char *rel_path,
	     GFile      *target)
{
	const char *slash = strrchr (rel_path, '/');
	char *name = g_file_get_basename (target);

	if (g_strcmp0 (name, slash != NULL ? slash + 1 : rel_path) != 0) {
		g_hash_table_insert (job->file_map, g_strdup (rel_path), name);
	} else {
		/* The same path again later in the archive, under its own name. */
		g_hash_table_remove (job->file_map, rel_path);
		g_free (name);
	}
}

/* A name of a hard-linked file that went in with no data. Only a cpio says how many names there are, so nothing else gets here. */
static void
note_hollow (ExtractJob *job,
	     const char *linked_rel,
	     const char *rel)
{
	GPtrArray *names = g_hash_table_lookup (job->hollow, linked_rel);

	if (names == NULL) {
		names = g_ptr_array_new_with_free_func (g_free);
		g_hash_table_insert (job->hollow, g_strdup (linked_rel), names);
	}
	g_ptr_array_add (names, g_strdup (rel));
}

/* Where an entry already unpacked went. Not through resolve_target, which would ask about it as if it were in the way. One that wasn't written, such as a skipped one, is looked for under its own name. It goes by the name it went in under, in the folder dir_for_rel gives now, so a folder replaced since is checked again (2026112815520001). */
static GFile *
placed_file (ExtractJob *job,
	     const char *rel_path)
{
	const char *placed = g_hash_table_lookup (job->file_map, rel_path);
	const char *slash;
	char *rel_dir;
	GFile *dir;

	slash = strrchr (rel_path, '/');
	rel_dir = slash != NULL ? g_strndup (rel_path, (gsize) (slash - rel_path)) : g_strdup ("");
	dir = dir_for_rel (job, rel_dir);

	g_free (rel_dir);
	if (dir == NULL) {
		return NULL;
	}
	return g_file_get_child (dir, placed != NULL ? placed : slash != NULL ? slash + 1 : rel_path);
}

/* A link that isn't on disk though nobody skipped it. The rest of the archive is still worth having, so it's only said at the end (2026122417192689). */
static void
note_link_left_out (ExtractJob *job,
		    const char *rel)
{
	if (!job_aborted (job)) {
		job->links_left_out = g_list_prepend (job->links_left_out, g_utf8_make_valid (rel, -1));
	}
}

#ifndef G_OS_WIN32

#define MODE_KNOWN 01000

/* The permissions an archive may give: what the umask leaves, and never setuid, setgid or sticky (2026122418312860). The umask can only be read by setting it, which other threads see, so that's done once. */
static guint
allowed_mode (void)
{
	static gsize allowed = 0;

	if (g_once_init_enter (&allowed)) {
		mode_t mask = umask (077);

		umask (mask);
		g_once_init_leave (&allowed, (0777 & ~(gsize) mask) | MODE_KNOWN);
	}
	return (guint) allowed & 0777;
}

#endif

static void
apply_entry_metadata (ExtractJob *job,
		      GFile      *target,
		      gint64      mtime,
		      guint       mode)
{
	if (mtime > 0) {
		g_file_set_attribute_uint64 (target, G_FILE_ATTRIBUTE_TIME_MODIFIED,
					     (guint64) mtime, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
					     job->cancellable, NULL);
	}

#ifndef G_OS_WIN32
	/* Worth copying across for the executable bit alone; win32 has no
	   mode to set and fabricates one on the way back out. */
	if ((mode & 0777) != 0) {
		g_file_set_attribute_uint32 (target, G_FILE_ATTRIBUTE_UNIX_MODE, mode & allowed_mode (),
					     G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
					     job->cancellable, NULL);
	}
#else
	(void) mode;
#endif
}

static void
dir_stamp_free (gpointer data)
{
	DirStamp *stamp = data;

	g_object_unref (stamp->dir);
	g_free (stamp);
}

/* Only a folder this job made: one that was there already keeps its own mode and date (2026112815520075). */
static void
note_dir_stamp (ExtractJob *job,
		const char *rel,
		gint64      mtime,
		guint       mode)
{
	MadeDir *made = g_hash_table_lookup (job->dir_map, rel);
	DirStamp *stamp;

	if (made == NULL || made->dir == NULL || !made->made || (mtime <= 0 && mode == 0)) {
		return;
	}
	stamp = g_new0 (DirStamp, 1);
	stamp->dir = g_object_ref (made->dir);
	stamp->mtime = mtime;
	stamp->mode = mode;
	g_ptr_array_add (job->dir_stamps, stamp);
}

/* Last noted first, so a folder is set after the ones inside it. */
static void
apply_dir_stamps (ExtractJob *job)
{
	guint i;

	for (i = job->dir_stamps->len; i > 0; i--) {
		DirStamp *stamp = g_ptr_array_index (job->dir_stamps, i - 1);

		apply_entry_metadata (job, stamp->dir, stamp->mtime, stamp->mode);
	}
	g_ptr_array_set_size (job->dir_stamps, 0);
}

/*
 * Reading with libarchive
 */

static la_ssize_t
source_read (struct archive *a,
	     void           *client_data,
	     const void    **buff)
{
	StreamSource *src = client_data;
	gssize count;

	count = g_input_stream_read (src->stream, src->buffer, sizeof (src->buffer),
				     src->cancellable, &src->error);
	if (count < 0) {
		archive_set_error (a, EIO, "%s",
				   src->error != NULL ? src->error->message : "read failed");
		return -1;
	}

	arc_rar_apply_fixes (src->fixes, src->at, (guint8 *) src->buffer, (gsize) count);
	src->at += (guint64) count;
	*buff = src->buffer;

	return count;
}

static la_int64_t
source_seek (struct archive *a,
	     void           *client_data,
	     la_int64_t      offset,
	     int             whence)
{
	StreamSource *src = client_data;
	GSeekType type;

	(void) a;

	switch (whence) {
	case SEEK_SET:	type = G_SEEK_SET; break;
	case SEEK_CUR:	type = G_SEEK_CUR; break;
	case SEEK_END:	type = G_SEEK_END; break;
	default:	return ARCHIVE_FATAL;
	}

	if (!g_seekable_seek (G_SEEKABLE (src->stream), offset, type, src->cancellable, NULL)) {
		return ARCHIVE_FATAL;
	}

	src->at = (guint64) g_seekable_tell (G_SEEKABLE (src->stream));
	return (la_int64_t) src->at;
}

static int
source_close (struct archive *a,
	      void           *client_data)
{
	StreamSource *src = client_data;

	(void) a;

	g_input_stream_close (src->stream, NULL, NULL);

	return ARCHIVE_OK;
}

static const char *
passphrase_cb (struct archive *a,
	       void           *client_data)
{
	ExtractJob *job = client_data;

	(void) a;

	/* libarchive asks again only once every password it holds has failed, so a second call for the one handed over means it was wrong. Handing the same one back has it try 10,000 times (2026112815520077). */
	if (job->password_handed) {
		job->password_handed = FALSE;
		password_was_wrong (job);
	}
	if (job->password == NULL && !job->password_declined) {
		ask_password (job);
	}
	job->password_handed = job->password != NULL;

	return job->password;
}

/* Makes something beside target, under a name nothing has, so it is this job's own to remove. A symlink to link_to, or a file to write, which out gets, when that's NULL. NULL with error set when it can't be made. Returns: (transfer full) */
static GFile *
create_part (ExtractJob         *job,
	     GFile              *target,
	     const char         *link_to,
	     GFileOutputStream **out,
	     GError            **error)
{
	GFile *dir = g_file_get_parent (target);
	guint attempt;

	for (attempt = 0; dir != NULL && attempt < 100; attempt++) {
		char *name = g_strdup_printf (".nemo-extract-part-%08x", g_random_int ());
		GFile *part = g_file_get_child (dir, name);
		GError *local = NULL;
		gboolean made;

		g_free (name);
		if (link_to != NULL) {
			made = g_file_make_symbolic_link (part, link_to, job->cancellable, &local);
		} else {
			*out = g_file_create (part, G_FILE_CREATE_NONE, job->cancellable, &local);
			made = *out != NULL;
		}
		if (made) {
			g_object_unref (dir);
			return part;
		}
		g_object_unref (part);
		if (!g_error_matches (local, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
			g_propagate_error (error, local);
			g_object_unref (dir);
			return NULL;
		}
		g_error_free (local);
	}

	g_clear_object (&dir);
	g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, _("A temporary file couldn't be created."));
	return NULL;
}

/* Opens where an entry's data goes, and sets *written to the file opened. With nothing at target, that's target itself, made here. With an old file there that Replace kept, it's a part file beside it, which finish_output moves over the old one once it's whole (2026112815520023). Either way *written is this job's own, so a failure can remove it. NULL means the file system can't make a file exclusively, so the file is written over in place as before. */
static GFileOutputStream *
open_output (ExtractJob *job,
	     GFile      *target,
	     GFile     **written,
	     GError    **error)
{
	GError *local = NULL;
	GFileOutputStream *out = NULL;
	gboolean clear = has_to_clear (job, target);

	*written = NULL;
	/* Windows says something else than that it exists for a folder, so that isn't tried. */
	if (!clear) {
		out = g_file_create (target, G_FILE_CREATE_NONE, job->cancellable, &local);
	}
	if (out != NULL) {
		*written = g_object_ref (target);
		return out;
	}
	if (clear || g_error_matches (local, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
		g_clear_error (&local);
		*written = create_part (job, target, NULL, &out, &local);
		if (out != NULL) {
			return out;
		}
	}
	if (g_error_matches (local, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED)) {
		g_error_free (local);
		if (clear) {
			clear_place (job, target);
		}
		return g_file_replace (target, NULL, FALSE, G_FILE_CREATE_REPLACE_DESTINATION, job->cancellable, error);
	}

	g_propagate_error (error, local);
	return NULL;
}

/* Puts what open_output opened in place when ok, or removes it on a failure or a cancel, so neither leaves a part file nor a half-written one under the entry's name. */
static gboolean
finish_output (ExtractJob *job,
	       GFile      *written,
	       GFile      *target,
	       gboolean    ok,
	       GError    **error)
{
	if (written == NULL) {
		return ok;
	}

	if (ok && !g_file_equal (written, target)) {
		/* A cancel would stop it partway, with the old one half gone. */
		if (has_to_clear (job, target) && !job_cancelled (job)) {
			clear_place (job, target);
		}
		ok = arc_move_over (&job->host, written, target, job->cancellable, error);
	}
	if (!ok) {
		arc_remove_own (&job->host, written);
	}

	return ok;
}

#ifndef G_OS_WIN32

/* A symlink, kept to the same rule as written data. */
static gboolean
link_into_place (ExtractJob *job,
		 GFile      *target,
		 const char *link_to)
{
	GError *error = NULL;
	GFile *part;
	gboolean ok = g_file_make_symbolic_link (target, link_to, job->cancellable, &error);

	if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
		part = create_part (job, target, link_to, NULL, NULL);
		ok = part != NULL && finish_output (job, part, target, TRUE, NULL);
		g_clear_object (&part);
	}
	g_clear_error (&error);
	return ok;
}

#endif

/* A hard link's copy, kept to the same rule as written data. */
static gboolean
copy_into_place (ExtractJob *job,
		 GFile      *source,
		 GFile      *target,
		 GError    **error)
{
	GFile *written = NULL;
	GFileOutputStream *out = open_output (job, target, &written, error);
	gboolean ok;

	if (out == NULL) {
		return FALSE;
	}
	g_output_stream_close (G_OUTPUT_STREAM (out), NULL, NULL);
	g_object_unref (out);

	/* A link stays a link, as tar makes it, and never reads what it points at (2026112815520074). */
	ok = g_file_copy (source, written != NULL ? written : target, G_FILE_COPY_OVERWRITE | G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA, job->cancellable, NULL, NULL, error);
	ok = finish_output (job, written, target, ok, ok ? error : NULL);

	g_clear_object (&written);
	return ok;
}

/* The data came with the last name, so it goes to the ones before it too. Each is found again by its path, since the archive may have put a link where its folder was. */
static gboolean
fill_hollow (ExtractJob *job,
	     const char *linked_rel,
	     GFile      *whole,
	     GError    **error)
{
	GPtrArray *names = g_hash_table_lookup (job->hollow, linked_rel);
	guint i;

	for (i = 0; names != NULL && i < names->len; i++) {
		GFile *hollow = placed_file (job, g_ptr_array_index (names, i));
		gboolean ok = hollow == NULL || copy_into_place (job, whole, hollow, error);

		g_clear_object (&hollow);
		if (!ok) {
			return FALSE;
		}
	}
	g_hash_table_remove (job->hollow, linked_rel);
	return TRUE;
}

/* A block of an entry's data, as the library gave it. */
typedef struct {
	int         result;
	const void *bytes;
	size_t      size;
	la_int64_t  offset;
	guint64     still;	/* bytes a rar says are to come, 0 for anything else */
} DataBlock;

static void
read_block (struct archive *a,
	    DataBlock      *block)
{
	block->bytes = NULL;
	block->size = 0;
	block->offset = 0;
	block->result = archive_read_data_block (a, &block->bytes, &block->size, &block->offset);

	/* The library ends a file that goes on in the next rar volume with no word of it. */
	if (block->result == ARCHIVE_EOF && block->still > 0) {
		archive_set_error (a, EIO, "%s", _("The file's data ends too early. Part of the archive may be in another volume."));
		block->result = ARCHIVE_FAILED;
	}
	block->still -= MIN (block->still, block->size);
}

/* A warning too: 7z and lha report a bad CRC as one, with the damaged last block (2026112815520024). */
static gboolean
block_unreadable (const DataBlock *block)
{
	return block->result != ARCHIVE_OK && block->result != ARCHIVE_EOF;
}

/* A hole, for a stream that can't skip one. */
static gboolean
fill_gap (GOutputStream *out,
	  guint64        from,
	  guint64        to,
	  GCancellable  *cancellable,
	  GError       **error)
{
	static const char zeros[4096] = { 0 };

	while (from < to) {
		gsize chunk = (gsize) MIN (to - from, sizeof (zeros));

		if (!g_output_stream_write_all (out, zeros, chunk, NULL, cancellable, error)) {
			return FALSE;
		}
		from += chunk;
	}
	return TRUE;
}

/* block has the entry's first one, already read, and size is what the entry says, 0 when it doesn't. On a failure block is left as it was, so the caller can tell a bad read from a bad write. */
static gboolean
write_entry_data (ExtractJob     *job,
		  struct archive *a,
		  DataBlock      *block,
		  guint64         size,
		  GFile          *target,
		  GError        **error)
{
	GFileOutputStream *out;
	GFile *output_file = NULL;
	guint64 written = 0;
	gboolean ok = TRUE;

	out = open_output (job, target, &output_file, error);
	if (out == NULL) {
		return FALSE;
	}

	for (; block->result != ARCHIVE_EOF; read_block (a, block)) {
		if (block_unreadable (block)) {
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
					     archive_error_string (a));
			ok = FALSE;
			break;
		}

		/* A sparse file arrives as blocks with gaps between them. Skip
		   the gap where the stream can, and pad it where it can't. */
		if ((guint64) block->offset > written) {
			if (g_seekable_can_seek (G_SEEKABLE (out))) {
				if (!g_seekable_seek (G_SEEKABLE (out), block->offset, G_SEEK_SET,
						      job->cancellable, error)) {
					ok = FALSE;
					break;
				}
			} else if (!fill_gap (G_OUTPUT_STREAM (out), written, (guint64) block->offset, job->cancellable, error)) {
				ok = FALSE;
				break;
			}
			written = (guint64) block->offset;
		}

		if (!g_output_stream_write_all (G_OUTPUT_STREAM (out), block->bytes, block->size, NULL,
						job->cancellable, error)) {
			ok = FALSE;
			break;
		}

		written += block->size;
	}

	/* A hole at the very end has no block after it, only the offset that comes with the end. Past the entry's size it's no hole: a xar gives the total of every file so far, and a warc counts its separator. */
	if (ok && (guint64) block->offset > written && (guint64) block->offset <= size) {
		ok = g_seekable_can_truncate (G_SEEKABLE (out))
			? g_seekable_truncate (G_SEEKABLE (out), block->offset, job->cancellable, error)
			: fill_gap (G_OUTPUT_STREAM (out), written, (guint64) block->offset, job->cancellable, error);
	}

	if (!g_output_stream_close (G_OUTPUT_STREAM (out), NULL, ok ? error : NULL)) {
		ok = FALSE;
	}

	g_object_unref (out);

	ok = finish_output (job, output_file, target, ok, ok ? error : NULL);
	g_clear_object (&output_file);

	return ok;
}

/* An entry's path, cleaned. NULL when nothing usable is left. Returns: (transfer full) */
static char *
entry_rel (struct archive_entry *entry)
{
	const char *path = archive_entry_pathname_utf8 (entry);

	if (path == NULL) {
		path = archive_entry_pathname (entry);
	}
	return path != NULL ? arc_extract_sanitize_path (path) : NULL;
}

/* Nothing after the link can be read, so a command takes the archive over,
   whatever is on disk already. */
static ExtractResult
stopped_at_long_link (ExtractJob           *job,
		      struct archive_entry *entry)
{
	job->stopped_at = entry_rel (entry);
	if (job->stopped_at == NULL) {
		job->stopped_at = g_strdup ("");
	}
	job->long_link = TRUE;

	return EXTRACT_UNSUPPORTED;
}

static gboolean
is_rar_format (struct archive *a)
{
	int format = archive_format (a) & ARCHIVE_FORMAT_BASE_MASK;

	return format == ARCHIVE_FORMAT_RAR || format == ARCHIVE_FORMAT_RAR_V5;
}

/* Whether a program may get data the library couldn't. One does no better with a tar or a bare compressor, nor when it's the archive's own file that can't be read. */
static gboolean
program_may_read (ExtractJob           *job,
		  struct archive       *a,
		  struct archive_entry *entry,
		  const StreamSource   *src)
{
	int format = archive_format (a) & ARCHIVE_FORMAT_BASE_MASK;

	if (job_cancelled (job) || src->error != NULL ||
	    (job->password_declined && archive_entry_is_data_encrypted (entry))) {
		return FALSE;
	}

	return format == ARCHIVE_FORMAT_7ZIP || format == ARCHIVE_FORMAT_ZIP || is_rar_format (a);
}

/* The same as at a long link, for data that's locked, goes on in another volume, or is packed in a way the library doesn't know. The entry wasn't placed, so the program's copy is. */
static ExtractResult
stopped_at_data (ExtractJob           *job,
		 struct archive       *a,
		 struct archive_entry *entry,
		 const char           *rel)
{
	job->stopped_at = g_strdup (rel);
	job->library_error = g_strdup (archive_error_string (a));
	job->not_rar = !is_rar_format (a);
	job->maybe_encrypted = archive_entry_is_data_encrypted (entry) != 0;
	g_hash_table_remove (job->handled, rel);

	return EXTRACT_UNSUPPORTED;
}

/* Says where the reader stopped and what had been unpacked by then, so a part of the archive doesn't pass for all of it. Returns: (transfer full) */
static char *
long_link_text (ExtractJob *job,
		gboolean    installed)
{
	GString *text = g_string_new (NULL);

	g_string_append_printf (text, _("\"%s\" has a link whose target is too long for the built-in reader."),
				job->current_name);
	if (job->placed > 0) {
		g_string_append_c (text, ' ');
		g_string_append_printf (text, ngettext ("Unpacking stopped at \"%s\", after %'u file.",
							"Unpacking stopped at \"%s\", after %'u files.",
							job->placed),
					job->stopped_at, job->placed);
	}
	if (!installed) {
		g_string_append_c (text, ' ');
		g_string_append (text, _("Install 7-Zip or RAR to unpack all of it."));
	}

	return g_string_free (text, FALSE);
}

/* The reader, set up and opened. NULL when it won't open, and then result says whether a command may still have a go. The caller frees it, and src's stream and error either way. */
static struct archive *
open_archive (ExtractJob    *job,
	      GFile         *archive,
	      StreamSource  *src,
	      ExtractResult *result)
{
	struct archive *a;
	GError *error = NULL;
	GFileInputStream *in = g_file_read (archive, job->cancellable, &error);

	src->stream = in != NULL ? G_INPUT_STREAM (in) : NULL;
	src->cancellable = job->cancellable;
	src->error = NULL;
	if (in == NULL) {
		job_fail (job, _("The archive couldn't be opened."),
			  error != NULL ? error->message : NULL);
		g_clear_error (&error);
		*result = EXTRACT_FAILED;
		return NULL;
	}

	/* From the stream itself, since a pipe can't be opened twice. */
	if (job->header_fixes == NULL && g_seekable_can_seek (G_SEEKABLE (in))) {
		job->header_fixes = arc_rar_header_fixes (src->stream, job->cancellable);
		g_seekable_seek (G_SEEKABLE (in), 0, G_SEEK_SET, NULL, NULL);
	} else if (job->header_fixes == NULL) {
		job->header_fixes = g_array_new (FALSE, FALSE, 1);
	}
	src->at = 0;
	src->fixes = job->header_fixes;

	job->password_handed = FALSE;
	job->password_misses = 0;

	a = archive_read_new ();
	archive_read_support_filter_all (a);
	archive_read_support_format_all (a);
	archive_read_set_passphrase_callback (a, job, passphrase_cb);

	/* zip and 7z are laid out to be read backwards from a trailing index,
	   and are far happier when they can seek than when they can't. */
	if (g_seekable_can_seek (G_SEEKABLE (in))) {
		archive_read_set_seek_callback (a, source_seek);
	}

	if (archive_read_open2 (a, src, NULL, source_read, NULL, source_close) != ARCHIVE_OK) {
		job->maybe_encrypted = looks_like_password_trouble (archive_error_string (a));
		archive_read_free (a);
		*result = EXTRACT_UNSUPPORTED;
		return NULL;
	}

	return a;
}

/* What a header the library can't read means for the archive. */
static ExtractResult
header_failed (ExtractJob     *job,
	       struct archive *a)
{
	/* A refused password is the user's answer, not a fault. */
	if (job->password_declined) {
		g_cancellable_cancel (job->cancellable);
		return EXTRACT_FAILED;
	}

	if (!job->wrote_anything) {
		job->maybe_encrypted = looks_like_password_trouble (archive_error_string (a));
		/* Nothing is written yet, so a command backend
		   can still have a go - which is what covers
		   rar, and anything else with a header
		   libarchive can see but not read. */
		return EXTRACT_UNSUPPORTED;
	}

	job_fail (job, _("The archive couldn't be read."), archive_error_string (a));
	return EXTRACT_FAILED;
}

static gint64
entry_mtime (struct archive_entry *entry)
{
	return archive_entry_mtime_is_set (entry) ? (gint64) archive_entry_mtime (entry) : 0;
}

static guint64
entry_size (struct archive_entry *entry)
{
	return archive_entry_size_is_set (entry) ? (guint64) archive_entry_size (entry) : 0;
}

/* The path a hard link names, NULL for anything else. */
static const char *
hard_link_path (struct archive_entry *entry)
{
	const char *linked = archive_entry_hardlink_utf8 (entry);

	return linked != NULL ? linked : archive_entry_hardlink (entry);
}

/* The same, cleaned. NULL too when nothing usable is left. Returns: (transfer full) */
static char *
hard_link_rel (struct archive_entry *entry)
{
	const char *linked = hard_link_path (entry);

	return linked != NULL ? arc_extract_sanitize_path (linked) : NULL;
}

static void
count_placed (ExtractJob *job,
	      const char *rel,
	      GFile      *target)
{
	note_created (job, target);
	note_placed (job, rel, target);
	job->placed++;
}

static ExtractResult
place_folder (ExtractJob           *job,
	      struct archive_entry *entry,
	      const char           *rel)
{
	GFile *target = target_for_entry (job, rel, ENTRY_DIR, 0, entry_mtime (entry));

	if (target != NULL) {
		note_dir_stamp (job, rel, entry_mtime (entry), archive_entry_perm (entry));
		g_object_unref (target);
	}
	return EXTRACT_OK;
}

#ifndef G_OS_WIN32

static const char *
symlink_target (struct archive_entry *entry)
{
	const char *target = archive_entry_symlink_utf8 (entry);

	return target != NULL ? target : archive_entry_symlink (entry);
}

#endif

static ExtractResult
place_link (ExtractJob           *job,
	    struct archive       *a,
	    struct archive_entry *entry,
	    const char           *rel)
{
#ifdef G_OS_WIN32
	/* No links on this platform. */
	(void) a;
	(void) entry;
	note_link_left_out (job, rel);
#else
	GFile *target;

	if (symlink_target (entry) == NULL && !arc_rar_restore_link (a, entry, job->current_file, job->cancellable)) {
		note_link_left_out (job, rel);
		return EXTRACT_OK;
	}

	target = target_for_entry (job, rel, ENTRY_LINK, 0, entry_mtime (entry));
	if (target != NULL) {
		if (link_into_place (job, target, symlink_target (entry))) {
			count_placed (job, rel, target);
		} else {
			note_link_left_out (job, rel);
		}
		g_object_unref (target);
	}
#endif
	return EXTRACT_OK;
}

/* A hard link no data came with. It names something else in the same archive, which is copied instead. */
static ExtractResult
place_hard_link (ExtractJob           *job,
		 struct archive_entry *entry,
		 const char           *rel)
{
	GFile *target = target_for_entry (job, rel, ENTRY_FILE, entry_size (entry), entry_mtime (entry));
	char *linked_rel;
	GFile *source;
	GError *error = NULL;

	if (target == NULL) {
		return EXTRACT_OK;
	}

	linked_rel = hard_link_rel (entry);
	source = linked_rel != NULL ? placed_file (job, linked_rel) : NULL;
	if (source == NULL) {
		note_link_left_out (job, rel);
	} else {
		if (copy_into_place (job, source, target, &error)) {
			count_placed (job, rel, target);
			if (archive_entry_nlink (entry) > 1) {
				note_hollow (job, linked_rel, rel);
			}
		} else if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
			/* It names something the archive doesn't have. */
			note_link_left_out (job, rel);
			g_clear_error (&error);
		} else {
			job_fail_unpacking (job, error);
		}
		g_object_unref (source);
	}

	g_free (linked_rel);
	g_object_unref (target);
	return EXTRACT_OK;
}

/* The data's in, so what's left is what goes with it. */
static void
finish_data (ExtractJob           *job,
	     struct archive_entry *entry,
	     const char           *rel,
	     GFile                *target)
{
	char *linked_rel = hard_link_rel (entry);
	GError *error = NULL;

	apply_entry_metadata (job, target, entry_mtime (entry), archive_entry_perm (entry));
	count_placed (job, rel, target);

	if (linked_rel != NULL) {
		if (!fill_hollow (job, linked_rel, target, &error)) {
			job_fail_unpacking (job, error);
		}
	} else if (entry_size (entry) == 0 && archive_entry_nlink (entry) > 1) {
		note_hollow (job, rel, rel);
	}
	g_free (linked_rel);
}

/* The file entry is a copy of, if it's one rar kept that way and what it copies was already read. size gets its length. NULL while reading for an earlier copy, since rar never copies a copy, and a made-up chain of them could go on for as long as the archive. Returns: (transfer full) */
static char *
rar_copied_rel (ExtractJob           *job,
		struct archive       *a,
		struct archive_entry *entry,
		const char           *rel,
		guint64              *size)
{
	char *copied = job->reading_again ? NULL : arc_rar_copied_from (a, entry, job->current_file, size, job->cancellable);
	char *copied_rel = copied != NULL ? arc_extract_sanitize_path (copied) : NULL;

	g_free (copied);
	if (copied_rel != NULL && (strcmp (copied_rel, rel) == 0 || !g_hash_table_contains (job->handled, copied_rel))) {
		g_clear_pointer (&copied_rel, g_free);
	}
	return copied_rel;
}

static ExtractResult place_rar_copy (ExtractJob *job, struct archive_entry *entry, const char *rel, const char *copied_rel, guint64 size);

static ExtractResult
place_data (ExtractJob           *job,
	    struct archive       *a,
	    const StreamSource   *src,
	    struct archive_entry *entry,
	    const char           *rel)
{
	gboolean hard_link = hard_link_path (entry) != NULL;
	ExtractResult result = EXTRACT_OK;
	DataBlock block = { 0 };
	GFile *target;
	GError *error = NULL;

	/* Before anything is asked about the name, since a program that takes over would ask again. */
	block.still = !hard_link && is_rar_format (a) ? entry_size (entry) : 0;
	read_block (a, &block);
	/* With access times in the rar too, the library doesn't know it's a hard link or a copy, and gives it a size. */
	if (block_unreadable (&block) && is_rar_format (a) && !job->reading_again) {
		guint64 size = 0;
		char *copied_rel;

		if (arc_rar_restore_link (a, entry, job->current_file, job->cancellable)) {
			return place_hard_link (job, entry, rel);
		}
		copied_rel = rar_copied_rel (job, a, entry, rel, &size);
		if (copied_rel != NULL) {
			result = place_rar_copy (job, entry, rel, copied_rel, size);
			g_free (copied_rel);
			return result;
		}
	}
	if (block_unreadable (&block) && program_may_read (job, a, entry, src)) {
		return stopped_at_data (job, a, entry, rel);
	}
	/* A size alone isn't data that came with it. */
	if (hard_link && block.result == ARCHIVE_EOF) {
		return place_hard_link (job, entry, rel);
	}

	target = target_for_entry (job, rel, ENTRY_FILE, entry_size (entry), entry_mtime (entry));
	if (target == NULL) {
		/* cppcheck-suppress leakNoVarFunctionCall ; passed_over owns its keys and frees them */
		g_hash_table_add (job->passed_over, g_strdup (rel));
		return EXTRACT_OK;
	}

	if (write_entry_data (job, a, &block, entry_size (entry), target, &error)) {
		finish_data (job, entry, rel, target);
	} else if (block_unreadable (&block) && program_may_read (job, a, entry, src)) {
		result = stopped_at_data (job, a, entry, rel);
	} else if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
		job_fail_unpacking (job, g_steal_pointer (&error));
		result = EXTRACT_FAILED;
	}

	g_clear_error (&error);
	g_object_unref (target);
	return result;
}

/* A program may still find it. With none, this is what's said, since an empty file would pass for the real one. */
static ExtractResult
stopped_at_rar_copy (ExtractJob *job,
		     const char *rel)
{
	job->stopped_at = g_strdup (rel);
	job->library_error = g_strdup_printf (_("\"%s\" is stored as a copy of another file in the archive, and that one couldn't be found."), rel);
	g_hash_table_remove (job->handled, rel);

	return EXTRACT_UNSUPPORTED;
}

/* The copied file isn't on disk, so its data is read out of the archive again, from the start. entry is the copy's, for its date and mode. */
static ExtractResult
read_copied_again (ExtractJob           *job,
		   const char           *copied_rel,
		   struct archive_entry *entry,
		   const char           *rel)
{
	StreamSource src;
	ExtractResult result = EXTRACT_OK;
	struct archive *a = open_archive (job, job->current_file, &src, &result);
	struct archive_entry *copied = NULL;
	gboolean found = FALSE;

	while (a != NULL && !found && !job_aborted (job)) {
		int next = archive_read_next_header (a, &copied);
		char *found_rel;

		if (next == ARCHIVE_EOF || next < ARCHIVE_WARN) {
			break;
		}
		found_rel = entry_rel (copied);
		found = g_strcmp0 (found_rel, copied_rel) == 0 && archive_entry_filetype (copied) == AE_IFREG && !arc_rar_is_copy (a, copied);
		g_free (found_rel);
	}

	if (found) {
		archive_entry_set_mtime (copied, (time_t) entry_mtime (entry), 0);
		archive_entry_set_perm (copied, archive_entry_perm (entry));
		job->reading_again = TRUE;
		result = place_data (job, a, &src, copied, rel);
		job->reading_again = FALSE;
	} else if (result != EXTRACT_FAILED) {
		result = stopped_at_rar_copy (job, rel);
	}

	if (a != NULL) {
		archive_read_free (a);
	}
	g_clear_error (&src.error);
	g_clear_object (&src.stream);
	return result;
}

/* A file rar kept as the name of an earlier one that's the same (2026122418312995). */
static ExtractResult
place_rar_copy (ExtractJob           *job,
		struct archive_entry *entry,
		const char           *rel,
		const char           *copied_rel,
		guint64               size)
{
	ExtractResult result = EXTRACT_OK;
	GFile *source = NULL;
	GFile *target = NULL;
	GError *error = NULL;

	if (!g_hash_table_contains (job->passed_over, copied_rel)) {
		source = placed_file (job, copied_rel);
	}
	if (source == NULL) {
		result = read_copied_again (job, copied_rel, entry, rel);
	} else {
		target = target_for_entry (job, rel, ENTRY_FILE, size, entry_mtime (entry));
	}

	if (target != NULL) {
		if (copy_into_place (job, source, target, &error)) {
			apply_entry_metadata (job, target, entry_mtime (entry), archive_entry_perm (entry));
			count_placed (job, rel, target);
		} else {
			job_fail_unpacking (job, error);
			result = EXTRACT_FAILED;
		}
	}

	g_clear_object (&target);
	g_clear_object (&source);
	return result;
}

static ExtractResult
place_entry (ExtractJob           *job,
	     struct archive       *a,
	     const StreamSource   *src,
	     struct archive_entry *entry)
{
	unsigned int filetype = archive_entry_filetype (entry);
	ExtractResult result = EXTRACT_OK;
	char *rel = entry_rel (entry);

	if (rel == NULL) {
		return EXTRACT_OK;
	}

	if (filetype != AE_IFDIR) {
		/* cppcheck-suppress leakNoVarFunctionCall ; handled owns its keys and frees them */
		g_hash_table_add (job->handled, g_strdup (rel));
	}

	arc_details (&job->host, rel);
	if (job->total_bytes > 0) {
		arc_fraction (&job->host,
			      (double) (job->done_bytes + (guint64) archive_filter_bytes (a, -1)),
			      (double) job->total_bytes);
	} else {
		arc_pulse (&job->host);
	}

	/* A tar's hard link comes back with no type at all. Devices, sockets
	   and fifos have no place in a folder a person is unpacking into. */
	if (filetype == AE_IFDIR) {
		result = place_folder (job, entry, rel);
	} else if (filetype == AE_IFLNK) {
		result = place_link (job, a, entry, rel);
	} else if (arc_rar_is_copy (a, entry)) {
		guint64 size = 0;
		char *copied_rel = rar_copied_rel (job, a, entry, rel, &size);

		result = copied_rel != NULL ? place_rar_copy (job, entry, rel, copied_rel, size) : stopped_at_rar_copy (job, rel);
		g_free (copied_rel);
	} else if (hard_link_path (entry) != NULL && entry_size (entry) == 0) {
		result = place_hard_link (job, entry, rel);
	} else if (filetype == AE_IFREG || hard_link_path (entry) != NULL) {
		result = place_data (job, a, src, entry, rel);
	}

	g_free (rel);
	return result;
}

static ExtractResult
extract_with_libarchive (ExtractJob *job,
			 GFile      *archive)
{
	struct archive *a;
	struct archive_entry *entry;
	StreamSource src;
	ExtractResult result = EXTRACT_OK;

	a = open_archive (job, archive, &src, &result);

	while (a != NULL && result == EXTRACT_OK && !job_aborted (job)) {
		int next = archive_read_next_header (a, &entry);

		/* Also when the link comes back whole: the next header is
		   then read from the wrong place (2026102307150011). */
		if (!job->password_declined && arc_rar_stopped_at_long_target (a, entry)) {
			result = stopped_at_long_link (job, entry);
		} else if (next == ARCHIVE_EOF) {
			break;
		} else if (next < ARCHIVE_WARN) {
			result = header_failed (job, a);
		} else {
			result = place_entry (job, a, &src, entry);
		}
	}

	if (result == EXTRACT_OK && src.error != NULL) {
		job_fail (job, _("The archive couldn't be read."), src.error->message);
		result = EXTRACT_FAILED;
	}

	/* A command that takes over places the folders again, with its own. */
	if (result == EXTRACT_UNSUPPORTED) {
		g_ptr_array_set_size (job->dir_stamps, 0);
	} else {
		apply_dir_stamps (job);
	}

	g_clear_error (&src.error);
	if (a != NULL) {
		archive_read_free (a);
	}
	g_clear_object (&src.stream);

	return result;
}

/*
 * Reading with a command
 */

/* Placed, or asked about, before libarchive stopped at something it can't read. */
static gboolean
handled_before_stop (ExtractJob *job,
		     const char *rel)
{
	return job->stopped_at != NULL && g_hash_table_contains (job->handled, rel);
}

/* Lets the job into a folder a program made. One the archive has as read-only is that in staging too, and nothing can be moved out of it, or removed from it (2026122418395504). */
static void
unlock_staged (GFile     *dir,
	       GFileInfo *info)
{
#ifndef G_OS_WIN32
	guint32 mode = g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_UNIX_MODE);

	if ((mode & 0700) != 0700) {
		g_file_set_attribute_uint32 (dir, G_FILE_ATTRIBUTE_UNIX_MODE, (mode & 07777) | 0700, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	}
#else
	/* Read-only on a folder doesn't stop either there. */
	(void) dir;
	(void) info;
#endif
}

/* rar gives a file the archive's exact mode, setuid included. */
static void
trim_staged_mode (GFile     *file,
		  GFileInfo *info)
{
#ifndef G_OS_WIN32
	guint32 mode = g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_UNIX_MODE) & 07777;

	if ((mode & ~allowed_mode ()) != 0) {
		g_file_set_attribute_uint32 (file, G_FILE_ATTRIBUTE_UNIX_MODE, mode & allowed_mode (), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	}
#else
	(void) file;
	(void) info;
#endif
}

static void
unlock_staged_tree (ExtractJob *job,
		    GFile      *dir)
{
	GFileEnumerator *children = arc_walk_children (&job->host, dir,
						       G_FILE_ATTRIBUTE_STANDARD_NAME ","
						       G_FILE_ATTRIBUTE_STANDARD_TYPE ","
						       G_FILE_ATTRIBUTE_UNIX_MODE,
						       G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	GFileInfo *info;

	while (children != NULL && (info = g_file_enumerator_next_file (children, NULL, NULL)) != NULL) {
		GFile *child = g_file_get_child (dir, g_file_info_get_name (info));

		if (g_file_info_get_file_type (info) == G_FILE_TYPE_DIRECTORY && entry_kind (child, info) == ARC_ENTRY_PLAIN) {
			unlock_staged (child, info);
			unlock_staged_tree (job, child);
		}
		g_object_unref (child);
		g_object_unref (info);
	}
	g_clear_object (&children);
}

/* Moves everything a command left in the staging folder into place, asking the same questions the entry-by-entry path asks. A link is moved as itself and never walked into. */
static void
place_staged_tree (ExtractJob *job,
		   GFile      *staging_dir,
		   const char *rel_prefix)
{
	GFileEnumerator *children;
	GError *error = NULL;

	children = arc_walk_children (&job->host, staging_dir,
				      G_FILE_ATTRIBUTE_STANDARD_NAME ","
				      G_FILE_ATTRIBUTE_STANDARD_TYPE ","
				      G_FILE_ATTRIBUTE_STANDARD_SIZE ","
				      G_FILE_ATTRIBUTE_TIME_MODIFIED ","
				      G_FILE_ATTRIBUTE_UNIX_MODE,
				      G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
				      job->cancellable, &error);
	if (children == NULL) {
		job_fail_unpacking (job, error);
		return;
	}

	for (;;) {
		GFileInfo *info;
		GFile *child;
		char *rel;
		const char *name;
		ArcEntry entry;

		if (job_aborted (job)) {
			break;
		}

		info = g_file_enumerator_next_file (children, job->cancellable, &error);
		if (info == NULL) {
			if (error != NULL) {
				job_fail_unpacking (job, g_steal_pointer (&error));
			}
			break;
		}

		name = g_file_info_get_name (info);
		child = g_file_get_child (staging_dir, name);
		/* The names are the program's, so they get the same cleaning an
		   entry read here gets. */
		{
			char *joined = rel_prefix[0] != '\0' ? g_strconcat (rel_prefix, "/", name, NULL)
							     : g_strdup (name);

			rel = arc_extract_sanitize_path (joined);
			g_free (joined);
		}

		if (rel == NULL) {
			g_object_unref (child);
			g_object_unref (info);
			continue;
		}

		arc_details (&job->host, rel);
		entry = entry_kind (child, info);

		if (entry == ARC_ENTRY_PLAIN && g_file_info_get_file_type (info) == G_FILE_TYPE_DIRECTORY) {
			/* Noted ahead of what's in it, so it's set after them. The info is from before the moves out of it. */
			if (dir_for_rel (job, rel) != NULL) {
				note_dir_stamp (job, rel, (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED),
						g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_UNIX_MODE) & 07777);
				unlock_staged (child, info);
				place_staged_tree (job, child, rel);
			}
		} else if (entry == ARC_ENTRY_MISSING) {
			if (!handled_before_stop (job, rel)) {
				note_link_left_out (job, rel);
			}
		} else if (!handled_before_stop (job, rel)) {
			/* A move over a kept old file is a rename on the one file system, so the old one goes only as the new one arrives. A link that can't be read stays in staging, which is removed without going through links. */
			gboolean file = entry == ARC_ENTRY_PLAIN && g_file_info_get_file_type (info) == G_FILE_TYPE_REGULAR;
			GFile *target = target_for_entry (job, rel, file ? ENTRY_FILE : ENTRY_OTHER,
							  (guint64) g_file_info_get_size (info),
							  (gint64) g_file_info_get_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED));

			if (target != NULL) {
				if (file) {
					trim_staged_mode (child, info);
				}
				if (arc_move_over (&job->host, child, target, job->cancellable, &error)) {
					note_created (job, target);
				} else {
					job_fail_unpacking (job, g_steal_pointer (&error));
				}
				g_object_unref (target);
			}
		}

		g_free (rel);
		g_object_unref (child);
		g_object_unref (info);
	}

	g_file_enumerator_close (children, job->cancellable, NULL);
	g_object_unref (children);
}

/* Runs one attempt. said gets what the tool said on its way out, both
   for the error message and to work out why it stopped. */
static gboolean
run_unpack_command (ExtractJob         *job,
		    char              **argv,
		    const char         *base_path,
		    ArcBackend          backend,
		    char              **said)
{
	ArcToolOutput output = { NULL, FALSE };
	ArcRun *process;
	GError *error = NULL;
	char *status = g_strdup_printf (_("Unpacking with %s"),
					backend == ARC_BACKEND_RAR ? "rar" : "7z");
	gboolean ran;

	arc_status (&job->host, status);
	g_free (status);

	/* The stdin pipe comes already ended, since nothing is going to answer
	   a prompt. */
	process = arc_tool_run (&job->host, argv, base_path, G_SUBPROCESS_FLAGS_STDIN_PIPE, FALSE, job->cancellable, &output, &error);
	ran = process != NULL && arc_run_wait_check (&job->host, process, &error);
	if (process != NULL) {
		arc_run_free (&job->host, process);
	}

	*said = arc_tool_tail (&output);
	if (!ran && (*said)[0] == '\0' && error != NULL) {
		g_free (*said);
		*said = g_strdup (error->message);
	}

	g_clear_error (&error);
	arc_tool_output_clear (&output);

	return ran;
}

/* A command has no per-entry hook to hang the collision questions off,
   so it unpacks somewhere of its own and what it produced is placed
   afterwards - which is also what keeps a failed run from scattering.
   Returns: (transfer full): NULL when it can't be made */
static GFile *
make_staging (ExtractJob *job)
{
	guint counter;

	for (counter = 0; counter < 100; counter++) {
		char *name = g_strdup_printf (".nemo-extract-%u", g_random_int ());
		GFile *staging = g_file_get_child (job->current_base, name);

		g_free (name);
		if (g_file_make_directory (staging, job->cancellable, NULL)) {
			return staging;
		}
		g_object_unref (staging);
	}
	return NULL;
}

static void
remove_staging (ExtractJob *job,
		GFile      *staging)
{
	if (staging != NULL) {
		unlock_staged_tree (job, staging);
		arc_remove_tree (&job->host, staging, NULL);
		g_object_unref (staging);
	}
}

/* One command's attempt. Failing isn't the archive's verdict - another command
   may still manage it - so what went wrong comes back in out_details for the
   caller to report once everything has been tried. */
static ExtractResult
extract_with_command (ExtractJob         *job,
		      GFile              *archive,
		      ArcBackend          backend,
		      char              **out_details)
{
	const char *program = arc_extract_program (backend);
	char *archive_path = g_file_get_path (archive);
	char *base_path = g_file_get_path (job->current_base);
	char *staging_path = NULL;
	GFile *staging = NULL;
	char **argv = NULL;
	char *said = NULL;
	ExtractResult result = EXTRACT_FAILED;

	if (program == NULL || archive_path == NULL || base_path == NULL) {
		*out_details = g_strdup (_("This archive needs a program that isn't installed, "
					   "or a folder on this computer."));
		goto out;
	}

	/* rar reads * and ? anywhere in the path as a wildcard and would unpack
	   the archives beside this one too. 7z, the other command, reads rar and
	   is told to take names as they are. */
	if (backend == ARC_BACKEND_RAR && strpbrk (archive_path, "*?") != NULL) {
		*out_details = g_strdup_printf (_("The path to \"%s\" has * or ? in it, which rar reads as a wildcard."),
						job->current_name);
		result = EXTRACT_UNSUPPORTED;
		goto out;
	}

	for (;;) {
		GError *unfit = NULL;
		gboolean locked;

		/* A new one for each try, since a wrong password can leave folders the next one can't write in. */
		remove_staging (job, staging);
		staging = make_staging (job);
		if (staging == NULL) {
			*out_details = g_strdup (_("A temporary folder couldn't be created."));
			break;
		}
		g_free (staging_path);
		staging_path = g_file_get_path (staging);

		if (job->password != NULL && !arc_password_fits_command (job->password, &unfit)) {
			*out_details = g_strdup (unfit->message);
			g_error_free (unfit);
			break;
		}

		g_strfreev (argv);
		argv = arc_build_extract_command (&job->settings, &job->host, backend, program,
						  archive_path, staging_path, job->password, &unfit);
		if (argv == NULL) {
			/* Kept beside what another program says, since it wasn't tried. */
			*out_details = g_strdup (unfit->message);
			g_error_free (unfit);
			result = EXTRACT_UNSUPPORTED;
			break;
		}
		g_clear_pointer (&said, g_free);

		if (run_unpack_command (job, argv, base_path, backend, &said)) {
			result = EXTRACT_OK;
			break;
		}

		if (job_aborted (job)) {
			break;
		}

		/* A locked archive is a question rather than a failure - but it
		   is only worth asking when the tool says that is what stopped
		   it. A wrong password is asked about again, as often as the
		   library's side does, and then ask_password is done asking. */
		/* The tools don't always get a word in - launched from a window
		   with no console, unrar's complaint reaches nobody - so what
		   libarchive made of the archive counts too. */
		locked = looks_like_password_trouble (said) || (job->password == NULL && job->maybe_encrypted);
		if (locked && !job->password_declined) {
			if (job->password != NULL) {
				password_was_wrong (job);
			}
			ask_password (job);

			if (job->password != NULL) {
				continue;
			}
		}

		/* Both tools write to a console, and launched from a window there
		   is none - so a bare exit code is often all there is to go on. */
		*out_details = said[0] != '\0' ? g_steal_pointer (&said) : NULL;
		break;
	}

	if (result == EXTRACT_OK && !job_aborted (job)) {
		arc_status (&job->host, _("Moving the unpacked files into place"));
		place_staged_tree (job, staging, "");
		apply_dir_stamps (job);
	}
	g_ptr_array_set_size (job->dir_stamps, 0);
	remove_staging (job, staging);

 out:
	g_free (said);
	g_strfreev (argv);
	g_free (staging_path);
	g_free (archive_path);
	g_free (base_path);

	return result;
}

/*
 * The job
 */

static void
made_dir_free (gpointer value)
{
	MadeDir *made = value;

	g_clear_object (&made->dir);
	g_free (made);
}

static gboolean
extract_one (ExtractJob *job,
	     GFile      *archive)
{
	GFile *base;
	GList *left_out_before;
	ExtractResult result;

	g_hash_table_remove_all (job->dir_map);
	g_hash_table_remove_all (job->file_map);
	g_hash_table_remove_all (job->hollow);
	job->archive_failed = FALSE;
	job->wrote_anything = FALSE;
	job->maybe_encrypted = FALSE;
	job->long_link = FALSE;
	job->not_rar = FALSE;
	g_clear_pointer (&job->stopped_at, g_free);
	g_clear_pointer (&job->library_error, g_free);
	job->placed = 0;
	g_hash_table_remove_all (job->handled);
	g_hash_table_remove_all (job->passed_over);

	job->current_file = archive;
	g_clear_pointer (&job->header_fixes, g_array_unref);
	g_free (job->current_name);
	job->current_name = g_file_get_basename (archive);

	{
		char *status = g_strdup_printf (_("Unpacking %s"), job->current_name);

		arc_status (&job->host, status);
		g_free (status);
	}

	if (job->layout == ARC_EXTRACT_TO_SUBFOLDER) {
		char *folder = arc_extract_any_folder_name (job->current_name);
		GFile *made;

		job->current_base = job->destination_dir;
		made = dir_for_rel (job, folder);
		g_free (folder);

		if (made == NULL) {
			job->current_base = NULL;
			return !job_aborted (job);	/* a skipped folder isn't a failure */
		}

		base = g_object_ref (made);
		g_hash_table_remove_all (job->dir_map);

		/* The folder is ours, not the archive's, so a command backend
		   may still take over when libarchive can't read it. */
		job->wrote_anything = FALSE;
	} else {
		base = g_object_ref (job->destination_dir);
	}

	job->current_base = base;

	left_out_before = job->links_left_out;
	result = extract_with_libarchive (job, archive);

	/* A program starts over, and may well make them. */
	while (result == EXTRACT_UNSUPPORTED && job->stopped_at == NULL && job->links_left_out != left_out_before) {
		g_free (job->links_left_out->data);
		job->links_left_out = g_list_delete_link (job->links_left_out, job->links_left_out);
	}

	if (result == EXTRACT_UNSUPPORTED) {
		ArcBackend order[2];
		guint count = command_backends_for (job->current_name, job->not_rar, order);
		char *details = NULL;
		char *passed = NULL;	/* why a command wasn't even tried */
		guint i;

		result = EXTRACT_FAILED;

		for (i = 0; i < count && !job_cancelled (job); i++) {
			char *said = NULL;

			result = extract_with_command (job, archive, order[i], &said);

			if (result == EXTRACT_OK) {
				g_free (said);
				break;
			}
			if (result == EXTRACT_UNSUPPORTED && passed == NULL) {
				passed = said;
			} else {
				g_free (details);
				details = said;
			}
		}

		if (result != EXTRACT_OK && !job_cancelled (job)) {
			char *text = passed != NULL && details != NULL
				? g_strconcat (passed, "\n\n", details, NULL)
				: g_strdup (passed != NULL ? passed : details != NULL ? details : job->library_error);

			if (job->long_link) {
				char *note = long_link_text (job, count > 0);
				char *both = text != NULL ? g_strconcat (note, "\n\n", text, NULL)
							  : g_strdup (note);

				g_free (note);
				g_free (text);
				text = both;
			}

			job_fail (job, _("The archive couldn't be unpacked."),
				  text != NULL ? text :
				  _("Nothing installed here can read this archive."));
			g_free (text);
		}

		g_free (passed);
		g_free (details);
	}

	job->current_base = NULL;
	g_object_unref (base);

	return result == EXTRACT_OK && !job->archive_failed;
}

/* Returns: (transfer full): free with arc_extract_free */
ArcExtract *
arc_extract_new (const ArcHost     *host,
		 const ArcSettings *settings,
		 GList             *archives,
		 GFile             *destination_dir,
		 ArcExtractLayout   layout,
		 GCancellable      *cancellable)
{
	ExtractJob *job;
	GList *l;

	g_return_val_if_fail (host != NULL, NULL);
	g_return_val_if_fail (settings != NULL, NULL);
	g_return_val_if_fail (archives != NULL, NULL);
	g_return_val_if_fail (G_IS_FILE (destination_dir), NULL);

	job = g_new0 (ExtractJob, 1);
	job->host = *host;
	arc_settings_copy (&job->settings, settings);
	job->cancellable = cancellable != NULL ? g_object_ref (cancellable) : g_cancellable_new ();

	{
		/* Selecting every part of a split archive is the natural thing to
		   do, and unpacking has to start from the first volume whichever
		   one was clicked, so they all come back to the same job. */
		GHashTable *seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

		for (l = archives; l != NULL; l = l->next) {
			GFile *archive = arc_extract_first_volume (G_FILE (l->data));
			char *uri = g_file_get_uri (archive);

			if (g_hash_table_contains (seen, uri)) {
				g_free (uri);
				g_object_unref (archive);
				continue;
			}

			g_hash_table_add (seen, uri);
			job->archives = g_list_prepend (job->archives, archive);
		}

		g_hash_table_destroy (seen);
	}
	job->archives = g_list_reverse (job->archives);

#ifndef G_OS_WIN32
	/* The first time sets the umask for an instant, which is better done here than while other threads are busy with this job. */
	allowed_mode ();
#endif

	job->destination_dir = g_object_ref (destination_dir);
	job->layout = layout;
	job->dir_map = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, made_dir_free);
	job->file_map = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
	job->hollow = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, (GDestroyNotify) g_ptr_array_unref);
	job->handled = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	job->passed_over = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	job->dir_stamps = g_ptr_array_new_with_free_func (dir_stamp_free);

	return job;
}

void
arc_extract_free (ArcExtract *job)
{
	if (job == NULL) {
		return;
	}

	g_list_free_full (job->archives, g_object_unref);
	g_clear_object (&job->destination_dir);
	g_clear_object (&job->cancellable);
	g_clear_object (&job->to_clear);
	g_clear_pointer (&job->header_fixes, g_array_unref);
	g_clear_pointer (&job->dir_map, g_hash_table_destroy);
	g_clear_pointer (&job->file_map, g_hash_table_destroy);
	g_clear_pointer (&job->hollow, g_hash_table_destroy);
	g_clear_pointer (&job->handled, g_hash_table_destroy);
	g_clear_pointer (&job->passed_over, g_hash_table_destroy);
	g_clear_pointer (&job->dir_stamps, g_ptr_array_unref);
	g_list_free_full (job->links_left_out, g_free);
	g_free (job->stopped_at);
	g_free (job->library_error);
	g_free (job->current_name);
	g_free (job->password);
	g_free (job->error_message);
	g_free (job->error_details);
	arc_settings_clear (&job->settings);
	g_free (job);
}

void
arc_extract_run (ArcExtract *job)
{
	GArray *sizes;
	GList *l;
	guint index;

	g_return_if_fail (job != NULL);

	/* One pass for the sizes first: the compressed bytes read out of each
	   archive are what the progress bar is measured against, and they are
	   the only total available without unpacking everything twice. */
	sizes = g_array_new (FALSE, FALSE, sizeof (guint64));

	for (l = job->archives; l != NULL; l = l->next) {
		GFileInfo *info;
		guint64 size = 0;

		info = g_file_query_info (G_FILE (l->data), G_FILE_ATTRIBUTE_STANDARD_SIZE,
					  G_FILE_QUERY_INFO_NONE, job->cancellable, NULL);
		if (info != NULL) {
			size = (guint64) g_file_info_get_size (info);
			g_object_unref (info);
		}

		g_array_append_val (sizes, size);
		job->total_bytes += size;
	}

	for (l = job->archives, index = 0; l != NULL && !job_cancelled (job); l = l->next, index++) {
		if (extract_one (job, G_FILE (l->data))) {
			job->done_count++;
		} else {
			job->failed_count++;
		}

		job->done_bytes += g_array_index (sizes, guint64, index);
	}

	g_array_free (sizes, TRUE);

	job->links_left_out = g_list_reverse (job->links_left_out);
	job->success = job->failed_count == 0 && !job_cancelled (job);
}

/* NULL when none was left out. Returns: (transfer full) */
static char *
links_note (ExtractJob *job)
{
	GString *note;

	if (job->links_left_out == NULL) {
		return NULL;
	}
	note = g_string_new (ngettext ("This link couldn't be made:", "These links couldn't be made:", g_list_length (job->links_left_out)));
	arc_append_names (note, job->links_left_out);
	return g_string_free (note, FALSE);
}

void
arc_extract_finish (ArcExtract *job)
{
	char *note;

	g_return_if_fail (job != NULL);

	note = links_note (job);

	/* One dialog, not two. */
	if (job->error_message != NULL) {
		char *details = note != NULL && job->error_details != NULL
			? g_strconcat (job->error_details, "\n\n", note, NULL)
			: g_strdup (note != NULL ? note : job->error_details);

		arc_show_error (&job->host, job->error_message, details);
		g_free (details);
	} else if (job->success && note != NULL) {
		arc_show_warning (&job->host, ngettext ("A link wasn't unpacked.", "Some links weren't unpacked.", g_list_length (job->links_left_out)), note);
	}
	g_free (note);
}

gboolean
arc_extract_succeeded (ArcExtract *job)
{
	g_return_val_if_fail (job != NULL, FALSE);

	return job->success;
}

/* Returns: (transfer none) */
GFile *
arc_extract_destination (ArcExtract *job)
{
	g_return_val_if_fail (job != NULL, NULL);

	return job->destination_dir;
}
