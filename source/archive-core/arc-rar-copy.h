/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-rar-copy.h - what a rar's links and duplicates point at, where the library doesn't say.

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

#ifndef ARC_RAR_COPY_H
#define ARC_RAR_COPY_H

#include <gio/gio.h>

G_BEGIN_DECLS

struct archive;
struct archive_entry;

/* Whether entry, as archive_read_next_header left it, is a file with no data of its own, since rar -oi found an earlier one the same. libarchive drops which one that was, and only the size it doesn't set gives it away. FALSE for one in a rar that keeps access times too: it has a size there, and no data. */
gboolean arc_rar_is_copy     (struct archive       *a,
			      struct archive_entry *entry);

/* The earlier file's path, read from file, the archive a is reading. size gets how long it is. NULL when it isn't a copy, or can't be read. Returns: (transfer full) */
char    *arc_rar_copied_from (struct archive       *a,
			      struct archive_entry *entry,
			      GFile                *file,
			      guint64              *size,
			      GCancellable         *cancellable);

/* Reads the target of a symlink or hard link from file and sets it on entry. The library doesn't have it when the rar keeps access or creation times that aren't whole seconds. A symlink then has no target, and a hard link looks like a file with a size and no data. FALSE when entry is neither, or its header can't be read. */
gboolean arc_rar_restore_link (struct archive       *a,
			       struct archive_entry *entry,
			       GFile                *file,
			       GCancellable         *cancellable);

/* Corrected copies of the headers in base that libarchive 3.7.4 reads wrong. base is read from its start. It reads 1 nanosecond field where a file with access or creation times has 2 or 3. For some times it then can't read the file's header, or worse, says the archive ends there, with no error (2026122613101982). Empty for anything but a rar. base can be at any position afterward. Returns: (transfer full): free with g_array_unref */
GArray  *arc_rar_header_fixes (GInputStream *base,
			       GCancellable *cancellable);

/* bytes is what was read from the archive, and at is its offset there. */
void     arc_rar_apply_fixes  (GArray       *fixes,
			       guint64       at,
			       guint8       *bytes,
			       gsize         length);

G_END_DECLS

#endif /* ARC_RAR_COPY_H */
