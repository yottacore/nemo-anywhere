/* nemo-delete-guard-win32.h - home by file id on Windows.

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

#ifndef NEMO_DELETE_GUARD_WIN32_H
#define NEMO_DELETE_GUARD_WIN32_H

#include <glib.h>

G_BEGIN_DECLS

/* The folder's volume and file index, which are the same under every spelling of it, the way device and inode are on POSIX. FALSE if it can't be opened. */
gboolean nemo_delete_guard_win32_node (const char *path, guint64 *volume, guint64 *index);

/* Where path is once every junction and link on the way is followed, or NULL. */
char *nemo_delete_guard_win32_resolve (const char *path);

/* TRUE when path names the home folder, or with or_above a folder above it, by a compare of the text. Case and slashes don't matter, but a short name or a junction does. It's the floor for a folder that can't be opened. */
gboolean nemo_delete_guard_win32_path_is_home (const char *path, gboolean or_above);

/* Deletes a file, a link or an empty folder, read-only or not. With folder_only a file stays. 0, or -1 with errno set and any read-only mark still on. */
int nemo_delete_guard_win32_remove (const char *path, gboolean folder_only);

/* A read-only mark that was taken off a file, and which file that was. */
typedef struct {
	guint32 attributes;	/* 0 when there was no mark to take off */
	guint32 volume;
	guint64 index;
	gboolean linked;
} NemoReadOnlyMark;

/* Takes the mark off the file or link at path, so it can be replaced. A folder keeps its own. */
void nemo_delete_guard_win32_lift_read_only (const char *path, NemoReadOnlyMark *mark);

/* Puts it back on that same file: at path when it wasn't replaced, or under its other hard links when it was. Whatever replaced it is left alone. */
void nemo_delete_guard_win32_restore_read_only (const char *path, const NemoReadOnlyMark *mark, gboolean replaced);

/* Takes a MSG. TRUE for a WM_ACTIVATEAPP that brings the focus back from
   another thread of this process, such as the one the shell runs its property
   sheet on, which isn't a GTK window. */
gboolean nemo_delete_guard_win32_back_from_own_thread (const void *native);

G_END_DECLS

#endif /* NEMO_DELETE_GUARD_WIN32_H */
