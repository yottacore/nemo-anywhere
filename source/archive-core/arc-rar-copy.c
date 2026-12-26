/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-rar-copy.c - what a rar's links and duplicates point at, where the library doesn't say.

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

/* The layout is from RARLAB's technote for RAR 5.0. Only the headers from the entry on are read, up to its own. */

#include "arc-rar-copy.h"

#include <string.h>

#include <archive.h>
#include <archive_entry.h>

#define BLOCK_FILE 2
#define BLOCK_HAS_EXTRA 0x01
#define BLOCK_HAS_DATA 0x02
#define FILE_HAS_MTIME 0x02
#define FILE_HAS_CRC 0x04
#define EXTRA_REDIRECT 5
#define REDIRECT_UNIX_SYMLINK 1
#define REDIRECT_WINDOWS_SYMLINK 2
#define REDIRECT_HARD_LINK 4
#define REDIRECT_COPY 5

/* What rar itself allows. */
#define MAX_HEADER_SIZE (2 * 1024 * 1024)
#define MAX_NUMBER_BYTES 10

/* What's left of a header. */
typedef struct {
	const guint8 *at;
	gsize         left;
} Bytes;

static gboolean
take (Bytes   *from,
      guint64  length,
      Bytes   *taken)
{
	if (length > from->left) {
		return FALSE;
	}
	if (taken != NULL) {
		taken->at = from->at;
		taken->left = (gsize) length;
	}
	from->at += length;
	from->left -= (gsize) length;
	return TRUE;
}

/* 7 bits a byte, low ones first, with the top bit set on all but the last. */
static gboolean
take_number (Bytes   *from,
	     guint64 *number)
{
	guint i;

	*number = 0;
	for (i = 0; i < MAX_NUMBER_BYTES && i < from->left; i++) {
		*number |= (guint64) (from->at[i] & 0x7f) << (7 * i);
		if ((from->at[i] & 0x80) == 0) {
			return take (from, i + 1, NULL);
		}
	}
	return FALSE;
}

/* The next header, past its checksum and size. The library has checked it already. Returns: (transfer full): free with g_free */
static guint8 *
read_header (GInputStream *in,
	     Bytes        *header,
	     GCancellable *cancellable)
{
	guint8 start[4 + 3];	/* the size is 3 bytes at most */
	gsize got = 4;
	guint64 size;
	guint8 *bytes;
	Bytes number;

	if (!g_input_stream_read_all (in, start, got, &got, cancellable, NULL) || got < 4) {
		return NULL;
	}
	do {
		gsize one = 0;

		if (got == sizeof start || !g_input_stream_read_all (in, start + got, 1, &one, cancellable, NULL) || one == 0) {
			return NULL;
		}
		got++;
	} while ((start[got - 1] & 0x80) != 0);

	number.at = start + 4;
	number.left = got - 4;
	if (!take_number (&number, &size) || size == 0 || size > MAX_HEADER_SIZE) {
		return NULL;
	}

	bytes = g_malloc ((gsize) size);
	if (!g_input_stream_read_all (in, bytes, (gsize) size, &got, cancellable, NULL) || got < size) {
		g_free (bytes);
		return NULL;
	}
	header->at = bytes;
	header->left = (gsize) size;
	return bytes;
}

static gboolean
skip_data (GInputStream *in,
	   guint64       length,
	   GCancellable *cancellable)
{
	while (length > 0) {
		gssize skipped = g_input_stream_skip (in, (gsize) MIN (length, G_MAXINT32), cancellable, NULL);

		if (skipped <= 0) {
			return FALSE;
		}
		length -= (guint64) skipped;
	}
	return TRUE;
}

/* The name in a link's or copy's extra record, and which kind it is. NULL when there's none. Returns: (transfer full) */
static char *
redirect_name (Bytes    extra,
	       guint64 *kind)
{
	guint64 size;
	guint64 type;
	guint64 flags;
	guint64 length;
	Bytes record;
	Bytes name;

	while (take_number (&extra, &size) && take (&extra, size, &record)) {
		if (!take_number (&record, &type) || type != EXTRA_REDIRECT) {
			continue;
		}
		if (!take_number (&record, kind) || !take_number (&record, &flags) ||
		    !take_number (&record, &length) || !take (&record, length, &name) ||
		    !g_utf8_validate_len ((const char *) name.at, name.left, NULL)) {
			return NULL;
		}
		return g_strndup ((const char *) name.at, name.left);
	}
	return NULL;
}

/* header is a file's, past the fields every block has. Returns: (transfer full) */
static char *
read_file_header (Bytes       header,
		  guint64     extra_size,
		  const char *expected_name,
		  guint64    *kind,
		  guint64    *size)
{
	guint64 flags;
	guint64 ignored;
	guint64 length;
	Bytes name;
	Bytes extra;

	if (!take_number (&header, &flags) || !take_number (&header, size) || !take_number (&header, &ignored) ||
	    !take (&header, ((flags & FILE_HAS_MTIME) != 0 ? 4 : 0) + ((flags & FILE_HAS_CRC) != 0 ? 4 : 0), NULL) ||
	    !take_number (&header, &ignored) || !take_number (&header, &ignored) ||
	    !take_number (&header, &length) || !take (&header, length, &name) ||
	    extra_size > header.left || !take (&header, header.left - extra_size, NULL) ||
	    !take (&header, extra_size, &extra)) {
		return NULL;
	}
	if (name.left != strlen (expected_name) || memcmp (name.at, expected_name, name.left) != 0) {
		return NULL;
	}
	return redirect_name (extra, kind);
}

gboolean
arc_rar_is_copy (struct archive       *a,
		 struct archive_entry *entry)
{
	return (archive_format (a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_RAR_V5 &&
	       archive_entry_filetype (entry) == AE_IFREG && !archive_entry_size_is_set (entry) &&
	       archive_entry_hardlink_utf8 (entry) == NULL;
}

/* What entry's own header in file points at. NULL when that's nothing, or can't be read. Returns: (transfer full) */
static char *
read_redirect (struct archive       *a,
	       struct archive_entry *entry,
	       GFile                *file,
	       guint64              *kind,
	       guint64              *size,
	       GCancellable         *cancellable)
{
	const char *name = archive_entry_pathname_utf8 (entry);
	gboolean readable = name != NULL && (archive_format (a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_RAR_V5;
	GFileInputStream *base = readable ? g_file_read (file, cancellable, NULL) : NULL;
	GInputStream *in;
	char *from = NULL;
	gboolean more;

	if (base == NULL) {
		return NULL;
	}

	/* Where the reader began to look for this entry, so other blocks can come first. */
	more = g_seekable_seek (G_SEEKABLE (base), archive_read_header_position (a), G_SEEK_SET, cancellable, NULL);
	in = g_buffered_input_stream_new (G_INPUT_STREAM (base));

	while (more) {
		Bytes header;
		guint8 *bytes = read_header (in, &header, cancellable);
		guint64 type;
		guint64 flags;
		guint64 extra_size = 0;
		guint64 data_size = 0;

		more = bytes != NULL && take_number (&header, &type) && take_number (&header, &flags) &&
		       ((flags & BLOCK_HAS_EXTRA) == 0 || take_number (&header, &extra_size)) &&
		       ((flags & BLOCK_HAS_DATA) == 0 || take_number (&header, &data_size));
		if (more && type == BLOCK_FILE) {
			from = read_file_header (header, extra_size, name, kind, size);
			more = FALSE;
		}
		more = more && skip_data (in, data_size, cancellable);
		g_free (bytes);
	}

	g_object_unref (in);
	g_object_unref (base);
	return from;
}

/* Returns: (transfer full) */
char *
arc_rar_copied_from (struct archive       *a,
		     struct archive_entry *entry,
		     GFile                *file,
		     guint64              *size,
		     GCancellable         *cancellable)
{
	guint64 kind = 0;
	char *from = read_redirect (a, entry, file, &kind, size, cancellable);

	if (kind != REDIRECT_COPY) {
		g_clear_pointer (&from, g_free);
	}
	return from;
}

gboolean
arc_rar_restore_link (struct archive       *a,
		      struct archive_entry *entry,
		      GFile                *file,
		      GCancellable         *cancellable)
{
	gboolean is_symlink = archive_entry_filetype (entry) == AE_IFLNK;
	guint64 kind = 0;
	guint64 size = 0;
	char *target = read_redirect (a, entry, file, &kind, &size, cancellable);
	gboolean found = target != NULL && (is_symlink ? kind == REDIRECT_UNIX_SYMLINK || kind == REDIRECT_WINDOWS_SYMLINK : kind == REDIRECT_HARD_LINK);

	if (found && is_symlink) {
		archive_entry_set_symlink_utf8 (entry, target);
	} else if (found) {
		archive_entry_set_hardlink_utf8 (entry, target);
	}
	g_free (target);
	return found;
}
