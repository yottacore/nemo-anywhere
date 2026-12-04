/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-program-win32.c - finding a program by name on Windows.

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

#include <glib.h>

#ifdef G_OS_WIN32

#include <string.h>
#include <windows.h>

#include "arc-writer.h"

static gboolean
is_program (const char *path)
{
	return g_file_test (path, G_FILE_TEST_IS_EXECUTABLE) && !g_file_test (path, G_FILE_TEST_IS_DIR);
}

/* name as given when it has a program's extension, then with each of PATHEXT's, as GLib tries them. */
static char *
program_in_folder (const char *folder, const char *name)
{
	const char *pathext = g_getenv ("PATHEXT");
	char **exts;
	char *path;
	int i;

	path = g_build_filename (folder, name, NULL);
	if (is_program (path)) {
		return path;
	}
	g_free (path);

	exts = g_strsplit (pathext != NULL && *pathext != '\0' ? pathext : ".COM;.EXE;.BAT;.CMD", ";", -1);
	for (i = 0; exts[i] != NULL; i++) {
		if (*exts[i] == '\0') {
			continue;
		}
		path = g_strconcat (folder, G_DIR_SEPARATOR_S, name, exts[i], NULL);
		if (is_program (path)) {
			g_strfreev (exts);
			return path;
		}
		g_free (path);
	}
	g_strfreev (exts);
	return NULL;
}

static char *
folder_from_wide (const wchar_t *wide, gboolean parent)
{
	char *path = g_utf16_to_utf8 ((const gunichar2 *) wide, -1, NULL, NULL, NULL);
	char *dir;

	if (path == NULL || !parent) {
		return path;
	}
	dir = g_path_get_dirname (path);
	g_free (path);
	return dir;
}

/* GLib's lookup checks the current folder right after the exe's own, and takes a .bat or .cmd there, and the current folder is often one being browsed, such as Downloads. This one takes the exe's own folder, the system folders, then PATH's absolute entries, and never the current folder. */
/* Returns: (transfer full): free with g_free */
char *
arc_find_program (const char *name)
{
	wchar_t wide[MAX_PATH + 1];
	UINT n_wide;
	GPtrArray *folders;
	const char *path_env;
	char *found = NULL;
	guint i;

	g_return_val_if_fail (name != NULL, NULL);

	if (g_path_is_absolute (name)) {
		return is_program (name) ? g_strdup (name) : NULL;
	}
	/* A relative path or a drive's current folder would be read against the current folder. */
	if (*name == '\0' || strpbrk (name, "\\/:") != NULL) {
		return NULL;
	}

	folders = g_ptr_array_new_with_free_func (g_free);

	{
		DWORD n;
		wchar_t *module = NULL;
		DWORD size = MAX_PATH;

		/* Past MAX_PATH the call cuts the name short and says so only by filling the buffer. */
		for (;;) {
			module = g_renew (wchar_t, module, size);
			n = GetModuleFileNameW (NULL, module, size);
			if (n == 0 || n < size) {
				break;
			}
			size *= 2;
		}
		if (n > 0) {
			g_ptr_array_add (folders, folder_from_wide (module, TRUE));
		}
		g_free (module);
	}
	/* Both return the size wanted, NUL included, when the buffer is short. */
	n_wide = GetSystemDirectoryW (wide, G_N_ELEMENTS (wide));
	if (n_wide > 0 && n_wide < G_N_ELEMENTS (wide)) {
		g_ptr_array_add (folders, folder_from_wide (wide, FALSE));
	}
	n_wide = GetWindowsDirectoryW (wide, G_N_ELEMENTS (wide));
	if (n_wide > 0 && n_wide < G_N_ELEMENTS (wide)) {
		g_ptr_array_add (folders, folder_from_wide (wide, FALSE));
	}

	path_env = g_getenv ("PATH");
	if (path_env != NULL) {
		char **parts = g_strsplit (path_env, G_SEARCHPATH_SEPARATOR_S, -1);

		for (i = 0; parts[i] != NULL; i++) {
			char *part = g_strstrip (parts[i]);
			gsize len = strlen (part);

			if (len >= 2 && part[0] == '"' && part[len - 1] == '"') {
				part[len - 1] = '\0';
				part++;
			}
			/* An empty entry or ".", or any relative one, is the current folder or under it. */
			if (g_path_is_absolute (part)) {
				g_ptr_array_add (folders, g_strdup (part));
			}
		}
		g_strfreev (parts);
	}

	for (i = 0; i < folders->len && found == NULL; i++) {
		const char *folder = g_ptr_array_index (folders, i);

		if (folder != NULL) {
			found = program_in_folder (folder, name);
		}
	}
	g_ptr_array_unref (folders);
	return found;
}

#endif
