/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-xattr-win32.c - alternate data streams, the Windows answer to xattrs.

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

#include <glib.h>

#ifdef G_OS_WIN32

#include "nemo-xattr-win32.h"
#include "nemo-file-xattr.h"

#include <eel/eel-analyzer.h>

#include <windows.h>
#include <string.h>

/* Names the stream, or the file alone for a NULL name, with the prefix that lifts the 260-character limit. A relative path can't take the prefix, so it goes without and takes the limit. */
static wchar_t *
stream_path (const char *path, const char *name)
{
	g_autofree char *spec = NULL;
	const char *colon = name != NULL ? ":" : NULL;	/* NULL ends g_strconcat's list */

	if (g_path_is_absolute (path) && !g_str_has_prefix (path, "\\\\?\\")) {
		g_autofree char *win = g_strdup (path);
		char *p;

		EEL_ANALYZER_SKIP ("null-dereference") // a copy of path, which g_path_is_absolute just read; gcc takes g_strdup's NULL branch
		for (p = win; *p != '\0'; p++) {
			if (*p == '/')
				*p = '\\';
		}
		EEL_ANALYZER_END

		spec = g_str_has_prefix (win, "\\\\")
			? g_strconcat ("\\\\?\\UNC", win + 1, colon, name, NULL)
			: g_strconcat ("\\\\?\\", win, colon, name, NULL);
	} else {
		spec = g_strconcat (path, colon, name, NULL);
	}

	return (wchar_t *) g_utf8_to_utf16 (spec, -1, NULL, NULL, NULL);
}

/* Shares everything, delete too, so another program can still rename or delete the file. */
static HANDLE
open_stream (const char *path, const char *name, DWORD access, DWORD disposition)
{
	g_autofree wchar_t *wide = stream_path (path, name);

	if (wide == NULL)
		return INVALID_HANDLE_VALUE;

	return CreateFileW (wide, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			    NULL, disposition, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* Returns: (transfer full): free with g_free */
char *
nemo_xattr_win32_get (const char *path, const char *name)
{
	char   buffer[NEMO_FILE_XATTR_MAX];
	HANDLE handle;
	DWORD  got = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (name != NULL, NULL);

	handle = open_stream (path, name, GENERIC_READ, OPEN_EXISTING);
	if (handle == INVALID_HANDLE_VALUE)
		return NULL;

	if (!ReadFile (handle, buffer, sizeof (buffer), &got, NULL))
		got = 0;

	CloseHandle (handle);

	/* A full buffer is a longer value than any of ours, cut short. */
	if (got == 0 || got == sizeof (buffer))
		return NULL;

	buffer[got] = '\0';

	/* Anything with a NUL in it wasn't written by us. */
	if (strlen (buffer) != got)
		return NULL;

	return g_strdup (buffer);
}

gboolean
nemo_xattr_win32_set (const char *path, const char *name, const char *value)
{
	const FILETIME keep = { 0xFFFFFFFF, 0xFFFFFFFF };
	HANDLE file, handle;
	DWORD  len;
	DWORD  written = 0;
	BOOL   ok;

	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (name != NULL, FALSE);
	g_return_val_if_fail (value != NULL, FALSE);

	/* Opening a stream makes the file it's on, so a file deleted meanwhile would come back empty. Held open until the stream is. */
	file = open_stream (path, NULL, 0, OPEN_EXISTING);
	if (file == INVALID_HANDLE_VALUE)
		return FALSE;

	/* Opened without truncating: a truncate at open comes before the times can be frozen, so a second write moved the file's modified time. The old tail goes with SetEndOfFile once the times are held. */
	handle = open_stream (path, name, GENERIC_WRITE, OPEN_ALWAYS);
	CloseHandle (file);
	if (handle == INVALID_HANDLE_VALUE)
		return FALSE;

	/* NTFS counts a write to any stream as a change to the file, so without this the checksum would move the very time it was taken at, and the file would read as edited. All ones tells the handle to leave a time alone. */
	SetFileTime (handle, NULL, &keep, &keep);

	len = (DWORD) strlen (value);
	ok = WriteFile (handle, value, len, &written, NULL) && SetEndOfFile (handle);

	CloseHandle (handle);

	return ok && written == len;
}

#endif /* G_OS_WIN32 */
