/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-rar-copy.c - what's in a rar's headers that the library doesn't say, or reads wrong.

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

/* The layout is from RARLAB's technote for RAR 5.0. */

#include "arc-rar-copy.h"

#include <string.h>

#include <archive.h>
#include <archive_entry.h>

#define BLOCK_FILE 2
#define BLOCK_LOCKED 4	/* all after it is encrypted */
#define BLOCK_END 5
#define BLOCK_HAS_EXTRA 0x01
#define BLOCK_HAS_DATA 0x02
#define FILE_HAS_MTIME 0x02
#define FILE_HAS_CRC 0x04
#define EXTRA_TIMES 3
#define EXTRA_REDIRECT 5
#define EXTRA_UNKNOWN 0x7f
#define TIMES_UNIX 0x01
#define TIMES_NANOSECONDS 0x10
#define REDIRECT_UNIX_SYMLINK 1
#define REDIRECT_WINDOWS_SYMLINK 2
#define REDIRECT_HARD_LINK 4
#define REDIRECT_COPY 5

/* What rar itself allows. */
#define MAX_HEADER_SIZE (2 * 1024 * 1024)
#define MAX_NUMBER_BYTES 10
/* What libarchive reads of one. */
#define MAX_PADDED_BYTES 8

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

/* The next header, checksum and size included. header gets what's past those. Whether the checksum is right is left to the library. Returns: (transfer full): free with g_free */
static guint8 *
read_header (GInputStream *in,
	     Bytes        *header,
	     GCancellable *cancellable)
{
	guint8 start[4 + 3];	/* the size is 3 bytes at most */
	gsize got = 4;
	gsize before;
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

	before = got;
	bytes = g_malloc (before + (gsize) size);
	memcpy (bytes, start, before);
	if (!g_input_stream_read_all (in, bytes + before, (gsize) size, &got, cancellable, NULL) || got < size) {
		g_free (bytes);
		return NULL;
	}
	header->at = bytes + before;
	header->left = (gsize) size;
	return bytes;
}

/* The fields every block starts with. */
typedef struct {
	guint64 type;
	guint64 extra_size;
	guint64 data_size;
} BlockStart;

static gboolean
take_block_start (Bytes      *header,
		  BlockStart *start)
{
	guint64 flags;

	start->extra_size = 0;
	start->data_size = 0;
	return take_number (header, &start->type) && take_number (header, &flags) &&
	       ((flags & BLOCK_HAS_EXTRA) == 0 || take_number (header, &start->extra_size)) &&
	       ((flags & BLOCK_HAS_DATA) == 0 || take_number (header, &start->data_size));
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
		BlockStart start;
		guint8 *bytes = read_header (in, &header, cancellable);

		more = bytes != NULL && take_block_start (&header, &start);
		if (more && start.type == BLOCK_FILE) {
			from = read_file_header (header, start.extra_size, name, kind, size);
			more = FALSE;
		}
		more = more && skip_data (in, start.data_size, cancellable);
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

/* A header as the library should have read it, the same length as the one in the file. */
typedef struct {
	guint64  at;
	gsize    length;
	guint8  *bytes;
} HeaderFix;

static void
header_fix_clear (gpointer data)
{
	HeaderFix *fix = data;

	g_free (fix->bytes);
}

/* The one zip has too. */
static guint32
checksum (const guint8 *bytes,
	  gsize         length)
{
	guint32 sum = 0xffffffff;
	gsize i;
	guint bit;

	for (i = 0; i < length; i++) {
		sum ^= bytes[i];
		for (bit = 0; bit < 8; bit++) {
			sum = (sum >> 1) ^ ((sum & 1) != 0 ? 0xedb88320 : 0);
		}
	}
	return ~sum;
}

/* width bytes, whatever the number needs. */
static guint8 *
put_number (guint8 *at,
	    guint64 number,
	    gsize   width)
{
	gsize i;

	for (i = 0; i < width; i++) {
		at[i] = (guint8) (((number >> (7 * i)) & 0x7f) | (i + 1 < width ? 0x80 : 0));
	}
	return at + width;
}

/* Cuts a record with 2 or 3 times down to its first, the date modified where there is one. The numbers ahead of it are padded, so the length stays. at is the whole record, and record what's past its type. */
static gboolean
keep_first_time (guint8 *at,
		 Bytes   record)
{
	gsize whole = (gsize) (record.at - at) + record.left;
	guint8 kept[8];
	guint64 flags;
	guint64 first;
	guint times;
	gsize widths[3];
	gsize spare;

	if (!take_number (&record, &flags) || (flags & TIMES_UNIX) == 0 || (flags & TIMES_NANOSECONDS) == 0) {
		return FALSE;
	}
	times = ((flags >> 1) & 1) + ((flags >> 2) & 1) + ((flags >> 3) & 1);
	spare = whole - sizeof kept;
	if (times < 2 || record.left != times * sizeof kept || spare > G_N_ELEMENTS (widths) * MAX_PADDED_BYTES) {
		return FALSE;
	}
	first = (flags & 0x02) != 0 ? 0x02 : 0x04;
	memcpy (kept, record.at, 4);
	memcpy (kept + 4, record.at + (gsize) times * 4, 4);

	widths[0] = spare / 3;
	widths[1] = (spare - widths[0]) / 2;
	widths[2] = spare - widths[0] - widths[1];
	at = put_number (at, whole - widths[0], widths[0]);
	at = put_number (at, EXTRA_TIMES, widths[1]);
	at = put_number (at, TIMES_UNIX | TIMES_NANOSECONDS | first, widths[2]);
	memcpy (at, kept, sizeof kept);
	return TRUE;
}

/* extra is the end of block. FALSE when nothing in it needed a change. */
static gboolean
fix_extra (guint8 *block,
	   Bytes   extra)
{
	guint8 *redirect = NULL;
	gboolean fixed = FALSE;
	guint64 size;
	guint64 type;
	Bytes record;

	for (;;) {
		guint8 *at = block + (extra.at - block);
		guint8 *type_at;

		if (!take_number (&extra, &size) || !take (&extra, size, &record)) {
			break;
		}
		type_at = block + (record.at - block);
		if (!take_number (&record, &type)) {
			break;
		}
		if (type == EXTRA_TIMES) {
			fixed = keep_first_time (at, record) || fixed;
		} else if (*type_at == EXTRA_REDIRECT) {
			redirect = type_at;
		}
	}

	/* The library can't read a long link, and gives up on the rest of the rar over it. arc_rar_restore_link can read any length, so the record is hidden from the library here, and read there. */
	if (fixed && redirect != NULL) {
		*redirect = EXTRA_UNKNOWN;
	}
	return fixed;
}

/* Returns: (transfer full) */
GArray *
arc_rar_header_fixes (GInputStream *base,
		      GCancellable *cancellable)
{
	static const guint8 signature[] = { 'R', 'a', 'r', '!', 0x1a, 0x07, 0x01, 0x00 };
	GArray *fixes = g_array_new (FALSE, FALSE, sizeof (HeaderFix));
	GInputStream *in = g_buffered_input_stream_new (base);
	guint8 begins[sizeof signature];
	guint64 at = sizeof signature;
	gsize got = 0;
	gboolean more;

	g_filter_input_stream_set_close_base_stream (G_FILTER_INPUT_STREAM (in), FALSE);
	g_array_set_clear_func (fixes, header_fix_clear);
	more = g_input_stream_read_all (in, begins, sizeof begins, &got, cancellable, NULL) &&
	       got == sizeof begins && memcmp (begins, signature, sizeof begins) == 0;

	while (more) {
		HeaderFix fix = { at, 0, NULL };
		Bytes header;
		BlockStart start;

		fix.bytes = read_header (in, &header, cancellable);
		if (fix.bytes == NULL) {
			break;
		}
		fix.length = (gsize) (header.at - fix.bytes) + header.left;

		more = take_block_start (&header, &start) && start.type != BLOCK_LOCKED && start.type != BLOCK_END;
		if (more && start.type == BLOCK_FILE && start.extra_size <= header.left) {
			Bytes extra = { header.at + (header.left - start.extra_size), (gsize) start.extra_size };
			/* A damaged one stays that way. */
			guint32 sum = GUINT32_TO_LE (checksum (fix.bytes + 4, fix.length - 4));

			if (memcmp (fix.bytes, &sum, sizeof sum) == 0 && fix_extra (fix.bytes, extra)) {
				sum = GUINT32_TO_LE (checksum (fix.bytes + 4, fix.length - 4));
				memcpy (fix.bytes, &sum, sizeof sum);
				g_array_append_val (fixes, fix);
				fix.bytes = NULL;
			}
		}
		g_free (fix.bytes);

		more = more && skip_data (in, start.data_size, cancellable);
		at += fix.length + start.data_size;
	}

	g_object_unref (in);
	return fixes;
}

void
arc_rar_apply_fixes (GArray  *fixes,
		     guint64  at,
		     guint8  *bytes,
		     gsize    length)
{
	guint low = 0;
	guint high = fixes->len;

	/* The first one that ends past at. */
	while (low < high) {
		guint middle = low + (high - low) / 2;
		const HeaderFix *fix = &g_array_index (fixes, HeaderFix, middle);

		if (fix->at + fix->length <= at) {
			low = middle + 1;
		} else {
			high = middle;
		}
	}

	for (; low < fixes->len; low++) {
		const HeaderFix *fix = &g_array_index (fixes, HeaderFix, low);
		guint64 from = MAX (at, fix->at);
		guint64 to = MIN (at + length, fix->at + fix->length);

		if (from >= to) {
			break;
		}
		memcpy (bytes + (from - at), fix->bytes + (from - fix->at), (gsize) (to - from));
	}
}
