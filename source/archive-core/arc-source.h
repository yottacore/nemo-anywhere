/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-source.h - an archive read through GIO, for extracting and for the check before a delete.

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

#ifndef ARC_SOURCE_H
#define ARC_SOURCE_H

#include <stdint.h>

#include <archive.h>
#include <gio/gio.h>

G_BEGIN_DECLS

#define ARC_SOURCE_BUFFER (64 * 1024)

/* The GInputStream libarchive reads through. Going in via GIO rather than a filename keeps one code path for local and remote sources, and sidesteps the byte-versus-wide filename split on Windows. */
typedef struct {
	GInputStream *stream;
	guint64       at;		/* where the next read starts */
	GArray       *fixes;		/* from arc_rar_header_fixes, the caller's */
	GCancellable *cancellable;
	GError       *error;
	char          buffer[ARC_SOURCE_BUFFER];
} ArcSource;

/* Opens file and works out its header fixes. fixes is the caller's to keep for the next time it opens the same one, and is only worked out when it's NULL. FALSE with error set when the file can't be opened. */
gboolean arc_source_open  (ArcSource *src, GFile *file, GArray **fixes, GCancellable *cancellable, GError **error);

/* Has a read from src. Set up a's formats and password first. Returns what archive_read_open2 does. */
int      arc_source_start (ArcSource *src, struct archive *a);

/* After archive_read_free, which still closes the stream. */
void     arc_source_clear (ArcSource *src);

/* A block of an entry's data, as the library gave it. */
typedef struct {
	int         result;
	const void *bytes;
	size_t      size;
	la_int64_t  offset;
	guint64     still;	/* bytes a rar says are to come, 0 for anything else */
} ArcBlock;

void     arc_block_read       (struct archive *a, ArcBlock *block);
gboolean arc_block_unreadable (const ArcBlock *block);

gboolean arc_source_is_rar    (struct archive *a);

G_END_DECLS

#endif /* ARC_SOURCE_H */
