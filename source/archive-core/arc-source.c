/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-source.c - an archive read through GIO, for extracting and for the check before a delete.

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

#include "arc-source.h"

#include <errno.h>
#include <stdio.h>

#include <glib/gi18n.h>

#include "arc-rar-copy.h"

static la_ssize_t
source_read (struct archive *a, void *client_data, const void **buff)
{
	ArcSource *src = client_data;
	gssize count;

	count = g_input_stream_read (src->stream, src->buffer, sizeof (src->buffer), src->cancellable, &src->error);
	if (count < 0) {
		archive_set_error (a, EIO, "%s", src->error != NULL ? src->error->message : "read failed");
		return -1;
	}

	arc_rar_apply_fixes (src->fixes, src->at, (guint8 *) src->buffer, (gsize) count);
	src->at += (guint64) count;
	*buff = src->buffer;

	return count;
}

static la_int64_t
source_seek (struct archive *a, void *client_data, la_int64_t offset, int whence)
{
	ArcSource *src = client_data;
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
source_close (struct archive *a, void *client_data)
{
	ArcSource *src = client_data;

	(void) a;

	g_input_stream_close (src->stream, NULL, NULL);

	return ARCHIVE_OK;
}

gboolean
arc_source_open (ArcSource *src, GFile *file, GArray **fixes, GCancellable *cancellable, GError **error)
{
	GFileInputStream *in = g_file_read (file, cancellable, error);

	src->stream = in != NULL ? G_INPUT_STREAM (in) : NULL;
	src->cancellable = cancellable;
	src->error = NULL;
	src->at = 0;
	if (in == NULL) {
		return FALSE;
	}

	/* From the stream itself, since a pipe can't be opened twice. */
	if (*fixes == NULL && g_seekable_can_seek (G_SEEKABLE (in))) {
		*fixes = arc_rar_header_fixes (src->stream, cancellable);
		g_seekable_seek (G_SEEKABLE (in), 0, G_SEEK_SET, NULL, NULL);
	} else if (*fixes == NULL) {
		*fixes = g_array_new (FALSE, FALSE, 1);
	}
	src->fixes = *fixes;
	return TRUE;
}

int
arc_source_start (ArcSource *src, struct archive *a)
{
	/* zip and 7z are laid out to be read backwards from a trailing index, and are far happier when they can seek than when they can't. */
	if (g_seekable_can_seek (G_SEEKABLE (src->stream))) {
		archive_read_set_seek_callback (a, source_seek);
	}
	return archive_read_open2 (a, src, NULL, source_read, NULL, source_close);
}

void
arc_source_clear (ArcSource *src)
{
	g_clear_error (&src->error);
	g_clear_object (&src->stream);
}

void
arc_block_read (struct archive *a, ArcBlock *block)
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
gboolean
arc_block_unreadable (const ArcBlock *block)
{
	return block->result != ARCHIVE_OK && block->result != ARCHIVE_EOF;
}

gboolean
arc_source_is_rar (struct archive *a)
{
	int format = archive_format (a) & ARCHIVE_FORMAT_BASE_MASK;

	return format == ARCHIVE_FORMAT_RAR || format == ARCHIVE_FORMAT_RAR_V5;
}
