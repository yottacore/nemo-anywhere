/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-data-dirs-win32.c - the data and config folders the app reads are the install's own, never one every user of the PC can write to.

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

/* GLib's defaults put C:\ProgramData and Public Documents on the data list and C:\ProgramData on the config list. Actions, thumbnailers, search helpers, themes and GTK's settings.ini are read from them, so another user could plant a program that ran here. */
/* Each list is checked the way the app and GTK read it, after the startup call, and a list the user set is checked to be kept. GLib caches each list on first read, so the kept case runs first and reads only the environment. */

#include <config.h>

#include <string.h>

#include <glib.h>
#include <windows.h>
#include <shlobj.h>

#include <libnemo-private/nemo-file-utilities.h>

#include "test-check.h"

#define USERS_DATA "C:\\mine\\share"
#define USERS_CONFIG "C:\\mine\\etc"

static char *
folded (const char *dir)
{
	char *canon = g_canonicalize_filename (dir, NULL);
	char *out = g_utf8_casefold (canon, -1);

	g_free (canon);
	return out;
}

static char *
known_folder (REFKNOWNFOLDERID id)
{
	wchar_t *wide = NULL;
	char *path = NULL;

	if (SUCCEEDED (SHGetKnownFolderPath (id, 0, NULL, &wide))) {
		path = g_utf16_to_utf8 (wide, -1, NULL, NULL, NULL);
	}
	CoTaskMemFree (wide);
	return path;
}

/* No entry is a folder every user can write to. The install itself may sit under one, as the native lane's run folder does, so only the folder itself counts. */
static void
check_none_shared (const char *what, const char * const *dirs, char **shared)
{
	guint i, j;

	check (dirs != NULL && dirs[0] != NULL);
	for (i = 0; dirs != NULL && dirs[i] != NULL; i++) {
		char *key = folded (dirs[i]);

		g_print ("%s %u: %s\n", what, i, dirs[i]);
		for (j = 0; shared[j] != NULL; j++) {
			if (strcmp (key, shared[j]) == 0) {
				g_printerr ("FAIL %s has %s, which any user can write to\n", what, dirs[i]);
				failures++;
			}
		}
		g_free (key);
	}
}

static gboolean
has_dir (const char * const *dirs, const char *want)
{
	char *key = folded (want);
	gboolean found = FALSE;
	guint i;

	for (i = 0; dirs != NULL && dirs[i] != NULL && !found; i++) {
		char *got = folded (dirs[i]);

		found = strcmp (got, key) == 0;
		g_free (got);
	}
	g_free (key);
	return found;
}

int
main (void)
{
	REFKNOWNFOLDERID ids[] = { &FOLDERID_ProgramData, &FOLDERID_PublicDocuments, &FOLDERID_Public };
	char *shared[G_N_ELEMENTS (ids) + 1] = { NULL };
	char *root = g_win32_get_package_installation_directory_of_module (NULL);
	char *own_share = g_build_filename (root, "share", NULL);
	char *own_etc = g_build_filename (root, "etc", "xdg", NULL);
	char **env;
	guint i, n = 0;

	for (i = 0; i < G_N_ELEMENTS (ids); i++) {
		char *path = known_folder (ids[i]);

		if (path != NULL) {
			shared[n++] = folded (path);
			g_free (path);
		}
	}
	/* Without these there is nothing to compare against, and every check below would pass. */
	check (n >= 2);

	/* Set by the user: kept as is. */
	g_setenv ("XDG_DATA_DIRS", USERS_DATA, TRUE);
	g_setenv ("XDG_CONFIG_DIRS", USERS_CONFIG, TRUE);
	nemo_setup_runtime_environment ();
	check (g_strcmp0 (g_getenv ("XDG_DATA_DIRS"), USERS_DATA) == 0);
	check (g_strcmp0 (g_getenv ("XDG_CONFIG_DIRS"), USERS_CONFIG) == 0);

	/* Not set, as on a user's PC. */
	g_unsetenv ("XDG_DATA_DIRS");
	g_unsetenv ("XDG_CONFIG_DIRS");
	nemo_setup_runtime_environment ();

	check_none_shared ("nemo data", nemo_get_system_data_dirs (), shared);
	check_none_shared ("glib data", g_get_system_data_dirs (), shared);
	check_none_shared ("config", g_get_system_config_dirs (), shared);
	/* The exe's own share folder is still there, and first, so the bundle's icons, themes and actions are found and win over GLib's install. */
	check (has_dir (nemo_get_system_data_dirs (), own_share));
	{
		const char * const *first[] = { nemo_get_system_data_dirs (), g_get_system_data_dirs () };
		const char * const one[] = { own_share, NULL };

		for (i = 0; i < G_N_ELEMENTS (first); i++) {
			check (first[i] != NULL && first[i][0] != NULL && has_dir (one, first[i][0]));
		}
	}
	check (has_dir (g_get_system_config_dirs (), own_etc));

	/* A program of the user's gets the lists as they were. */
	env = nemo_get_user_environ ();
	check (g_environ_getenv (env, "XDG_DATA_DIRS") == NULL);
	check (g_environ_getenv (env, "XDG_CONFIG_DIRS") == NULL);
	g_strfreev (env);

	for (i = 0; i < n; i++) {
		g_free (shared[i]);
	}
	g_free (own_etc);
	g_free (own_share);
	g_free (root);

	if (failures == 0) {
		g_print ("data-dirs-win32: all checks passed\n");
	}
	return failures == 0 ? 0 : 1;
}
