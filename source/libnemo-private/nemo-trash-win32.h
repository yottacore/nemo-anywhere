/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-trash-win32.h - trash:/// backed by the Windows Recycle Bin.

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

/* In-process trash:/// scheme for Windows, same trick as favorites:///.
 * Items come from the shell Recycle Bin folder (works on real Windows
 * and under wine, which maps it onto the XDG trash); browse, restore,
 * per-item delete and empty-trash all flow through the normal GIO
 * paths nemo already uses. No-op on other platforms.
 */

#ifndef NEMO_TRASH_WIN32_H
#define NEMO_TRASH_WIN32_H

#include <gio/gio.h>

void nemo_trash_win32_register (void);

#ifdef G_OS_WIN32
/* Move one file to the Recycle Bin with the shell's own prompts off. A No to the warning for a drive with no bin is G_IO_ERROR_CANCELLED. */
gboolean nemo_trash_win32_recycle (GFile *file, GError **error);

/* For the tests. How many times this process has read the whole bin. */
guint nemo_trash_win32_scans (void);
#endif

#endif /* NEMO_TRASH_WIN32_H */
