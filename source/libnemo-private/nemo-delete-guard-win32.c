/* nemo-delete-guard-win32.c - home by file id on Windows.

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

#include "nemo-delete-guard-win32.h"

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>

#include <windows.h>

static HANDLE
open_for_id (const char *path)
{
	gunichar2 *wide;
	HANDLE handle;

	wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);
	if (wide == NULL) {
		return INVALID_HANDLE_VALUE;
	}

	/* Backup semantics is what lets a folder be opened at all, and needs no
	   privilege for attributes alone. */
	handle = CreateFileW ((LPCWSTR) wide, FILE_READ_ATTRIBUTES,
			      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			      NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
	g_free (wide);

	return handle;
}

static guint64
index_of (const BY_HANDLE_FILE_INFORMATION *info)
{
	return ((guint64) info->nFileIndexHigh << 32) | info->nFileIndexLow;
}

/* ReFS can repeat a 64-bit index, which could only refuse a delete, never allow one. */
gboolean
nemo_delete_guard_win32_node (const char *path, guint64 *volume, guint64 *index)
{
	HANDLE handle;
	BY_HANDLE_FILE_INFORMATION info;
	gboolean found;

	handle = open_for_id (path);
	if (handle == INVALID_HANDLE_VALUE) {
		return FALSE;
	}

	found = GetFileInformationByHandle (handle, &info);
	if (found) {
		*volume = info.dwVolumeSerialNumber;
		*index = index_of (&info);
	}

	CloseHandle (handle);

	return found;
}

/* Returns: (transfer full): free with g_free */
char *
nemo_delete_guard_win32_resolve (const char *path)
{
	HANDLE handle;
	WCHAR *wide = NULL;
	DWORD len;
	char *real = NULL;

	handle = open_for_id (path);
	if (handle == INVALID_HANDLE_VALUE) {
		return NULL;
	}

	len = GetFinalPathNameByHandleW (handle, NULL, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	if (len > 0) {
		wide = g_new0 (WCHAR, len + 1);
		if (GetFinalPathNameByHandleW (handle, wide, len + 1, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) <= len) {
			real = g_utf16_to_utf8 ((gunichar2 *) wide, -1, NULL, NULL, NULL);
		}
		g_free (wide);
	}

	CloseHandle (handle);

	if (real != NULL && g_str_has_prefix (real, "\\\\?\\UNC\\")) {
		char *unc = g_strconcat ("\\\\", real + 8, NULL);

		g_free (real);
		real = unc;
	} else if (real != NULL && g_str_has_prefix (real, "\\\\?\\")) {
		memmove (real, real + 4, strlen (real + 4) + 1);
	}

	return real;
}

static gboolean
set_attributes (HANDLE handle, DWORD attributes)
{
	/* A time of 0 is left as it is. */
	FILE_BASIC_INFO basic = { 0 };

	/* and so are attributes of 0 */
	basic.FileAttributes = attributes != 0 ? attributes : FILE_ATTRIBUTE_NORMAL;

	return SetFileInformationByHandle (handle, FileBasicInfo, &basic, sizeof basic);
}

/* The link itself, never what it points at. */
static HANDLE
open_for_attributes (const char *path)
{
	gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);
	HANDLE handle;

	if (wide == NULL) {
		return INVALID_HANDLE_VALUE;
	}

	handle = CreateFileW ((LPCWSTR) wide, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
			      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			      NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
	g_free (wide);

	return handle;
}

/* g_remove, but a file that can't be deleted keeps its own error. g_remove gives the one from its rmdir, so a file in use was an "Invalid argument". */
static int
remove_once (const char *path, gboolean folder_only)
{
	int saved;

	if (folder_only) {
		return g_rmdir (path);
	}
	if (g_unlink (path) == 0) {
		return 0;
	}
	saved = errno;
	if (g_rmdir (path) == 0) {
		return 0;
	}
	if (errno == EINVAL || errno == ENOTDIR) {
		errno = saved;
	}

	return -1;
}

int
nemo_delete_guard_win32_remove (const char *path, gboolean folder_only)
{
	BY_HANDLE_FILE_INFORMATION info;
	HANDLE handle;
	int saved, result = -1;

	if (remove_once (path, folder_only) == 0) {
		return 0;
	}
	saved = errno;

	handle = open_for_attributes (path);
	if (handle == INVALID_HANDLE_VALUE) {
		errno = saved;
		return -1;
	}

	if (GetFileInformationByHandle (handle, &info) &&
	    (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0 &&
	    set_attributes (handle, info.dwFileAttributes & ~(DWORD) FILE_ATTRIBUTE_READONLY)) {
		result = remove_once (path, folder_only);
		saved = errno;
		/* The mark belongs to the file, so its other hard links just lost it too. The handle still works with this name gone. */
		if (result != 0 || info.nNumberOfLinks > 1) {
			set_attributes (handle, info.dwFileAttributes);
		}
	}

	CloseHandle (handle);
	errno = saved;

	return result;
}

void
nemo_delete_guard_win32_lift_read_only (const char *path, NemoReadOnlyMark *mark)
{
	BY_HANDLE_FILE_INFORMATION info;
	HANDLE handle;

	mark->attributes = 0;

	handle = open_for_attributes (path);
	if (handle == INVALID_HANDLE_VALUE) {
		return;
	}

	if (GetFileInformationByHandle (handle, &info) &&
	    (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0 &&
	    (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
	    set_attributes (handle, info.dwFileAttributes & ~(DWORD) FILE_ATTRIBUTE_READONLY)) {
		mark->attributes = info.dwFileAttributes;
		mark->volume = info.dwVolumeSerialNumber;
		mark->index = index_of (&info);
		mark->linked = info.nNumberOfLinks > 1;
	}

	/* Not kept open for the restore, since an open handle can stop the rename that replaces the file. */
	CloseHandle (handle);
}

void
nemo_delete_guard_win32_restore_read_only (const char *path, const NemoReadOnlyMark *mark, gboolean replaced)
{
	BY_HANDLE_FILE_INFORMATION info;
	FILE_ID_DESCRIPTOR id = { 0 };
	HANDLE handle, other;
	gboolean same;

	if (mark->attributes == 0) {
		return;
	}

	handle = open_for_attributes (path);
	if (handle == INVALID_HANDLE_VALUE) {
		return;
	}

	/* Not enough by itself: FAT can give the new file the old one's index, and a share can give 0 for all of them. */
	same = GetFileInformationByHandle (handle, &info) &&
	       info.dwVolumeSerialNumber == mark->volume && index_of (&info) == mark->index;
	if (same && !replaced) {
		set_attributes (handle, mark->attributes);
	} else if (!same && mark->linked) {
		id.dwSize = sizeof id;
		id.Type = FileIdType;
		id.FileId.QuadPart = (LONGLONG) mark->index;
		other = OpenFileById (handle, &id, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
				      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				      NULL, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT);
		if (other != INVALID_HANDLE_VALUE) {
			set_attributes (other, mark->attributes);
			CloseHandle (other);
		}
	}

	CloseHandle (handle);
}

gboolean
nemo_delete_guard_win32_path_is_home (const char *path, gboolean or_above)
{
	char *canon, *mine, *home;
	gsize len;
	gboolean found;

	canon = g_canonicalize_filename (path, NULL);
	mine = g_utf8_casefold (canon, -1);
	g_free (canon);

	canon = g_canonicalize_filename (g_get_home_dir (), NULL);
	home = g_utf8_casefold (canon, -1);
	g_free (canon);

	/* A drive root keeps its trailing separator through the canonicalize. */
	len = strlen (mine);
	found = strcmp (mine, home) == 0 ||
		(or_above && len > 0 && strncmp (home, mine, len) == 0 &&
		 (G_IS_DIR_SEPARATOR (home[len]) || G_IS_DIR_SEPARATOR (mine[len - 1])));

	g_free (mine);
	g_free (home);

	return found;
}

static gboolean
thread_is_ours (DWORD thread)
{
	HANDLE handle;
	DWORD process;

	if (thread == 0) {
		return FALSE;
	}

	handle = OpenThread (THREAD_QUERY_LIMITED_INFORMATION, FALSE, thread);
	if (handle == NULL) {
		return FALSE;
	}

	process = GetProcessIdOfThread (handle);
	CloseHandle (handle);

	return process == GetCurrentProcessId ();
}

/* Main thread only, from the window procedure. */
static DWORD handed_to;

gboolean
nemo_delete_guard_win32_back_from_own_thread (const void *native)
{
	const MSG *msg = native;
	DWORD thread;

	if (msg == NULL || msg->message != WM_ACTIVATEAPP) {
		return FALSE;
	}

	thread = (DWORD) msg->lParam;

	if (!msg->wParam) {
		handed_to = thread_is_ours (thread) ? thread : 0;
		return FALSE;
	}

	/* No thread means the window that had the focus is gone, as a closed
	   sheet is. And a sheet's thread can end before its close reaches us. */
	if (thread == 0) {
		return handed_to != 0;
	}

	return thread == handed_to || thread_is_ours (thread);
}

#endif /* G_OS_WIN32 */
