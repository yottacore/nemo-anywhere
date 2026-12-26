/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-launch-env-win32.c - a program the user starts gets their
   environment, not the settings the app made for itself.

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

/* The app turns the session bus off for itself, and sets 2 more things only it
 * needs. test-env-dump, the argument, writes down what it was started with.
 * It is started each way the app starts a user's program, and once as a
 * helper, which keeps the app's settings. The routes through Explorer or the
 * management service hand it their own environment, so for those only the 2
 * settings nobody else makes are checked. That environment has none of the
 * build's libraries on PATH, which is why the dumper needs none. */

#include <config.h>

#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>
#include <windows.h>

#include <libnemo-private/nemo-associations-win32.h>
#include <libnemo-private/nemo-dnd-win32.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-launch-win32.h>

#include "test-scratch.h"
#include "test-wine.h"
#include "test-check.h"

#define WAIT_SECONDS 30
#define USERS_BUS "nemo-test:the-users-own"
#define PASSED_ON "NEMO_TEST_LAUNCH_PASSED_ON"

static char *scratch;
static char *dumper;

/* What the dumper wrote, as NAME=VALUE lines; NULL if it never did.
 * Returns: (transfer full): free with g_strfreev */
static char **
wait_for_dump (const char *path)
{
	gint64 until = test_deadline (WAIT_SECONDS);
	char *text = NULL;
	char **lines;

	/* The open row's file is there before the dumper writes over it. */
	while (!g_file_get_contents (path, &text, NULL, NULL) || !g_str_has_prefix (text, "parent=")) {
		g_clear_pointer (&text, g_free);
		if (g_get_monotonic_time () > until) {
			return NULL;
		}
		g_usleep (50 * 1000);
	}
	lines = g_strsplit (text, "\n", -1);
	g_free (text);
	return lines;
}

static const char *
seen (char **lines, const char *name)
{
	return g_environ_getenv (lines, name);
}

/* Started by the app itself or by a broker, never through GLib's spawn
 * helper, which no bundle has. A helper that already quit leaves no name, so
 * a start from here is checked by id. */
static void
check_no_helper (const char *how, char **lines, gboolean in_process)
{
	const char *parent = seen (lines, "parent_name");
	g_autofree char *us = g_strdup_printf ("%lu", (unsigned long) GetCurrentProcessId ());

	if (parent == NULL || g_ascii_strncasecmp (parent, "gspawn-", 7) == 0 ||
	    (in_process && g_strcmp0 (seen (lines, "parent"), us) != 0)) {
		g_printerr ("FAIL: %s: started by %s\n", how, parent != NULL ? parent : "(nothing known)");
		failures++;
	}
}

/* None of the app's own settings got to it. */
static void
check_not_ours (const char *how, char **lines, gboolean in_process)
{
	const char *bus;

	if (lines == NULL) {
		g_printerr ("FAIL: %s: the program never wrote what it saw\n", how);
		failures++;
		return;
	}
	check_no_helper (how, lines, in_process);

	bus = seen (lines, "DBUS_SESSION_BUS_ADDRESS");
	g_print ("%s: bus %s\n", how, bus != NULL ? bus : "(unset)");
	check (seen (lines, "FREETYPE_PROPERTIES") == NULL);
	check (seen (lines, "GDK_WIN32_USE_EXPERIMENTAL_OLE2_DND") == NULL);
	/* Explorer's own may say disabled: too, as the suite's does under wine. */
	if (in_process) {
		/* Started from here, so it has the rest of ours as it is. */
		check (g_strcmp0 (bus, USERS_BUS) == 0);
		check (g_strcmp0 (seen (lines, PASSED_ON), "yes") == 0);
	}
}

static void
check_ours_still (void)
{
	check (g_strcmp0 (g_getenv ("DBUS_SESSION_BUS_ADDRESS"), "disabled:") == 0);
	check (g_getenv ("FREETYPE_PROPERTIES") != NULL);
}

/* Wine reads a type from the machine's classes only, where Windows takes the user's too. */
static HKEY
classes_root (void)
{
	return test_under_wine () ? HKEY_CLASSES_ROOT : HKEY_CURRENT_USER;
}

/* After each start of the dumper: that it worked, what the program saw, and that our own settings are back. Takes error. */
static void
check_started (const char *how, gboolean ok, GError *error, const char *out, gboolean in_process)
{
	char **lines;

	if (!ok) {
		g_printerr ("FAIL: %s: did not start: %s\n", how, error != NULL ? error->message : "(no reason given)");
		failures++;
	}
	g_clear_error (&error);
	lines = wait_for_dump (out);
	check_not_ours (how, lines, in_process);
	g_strfreev (lines);
	check_ours_still ();
}

static void
copy_program (const char *from, const char *to)
{
	g_autofree char *bytes = NULL;
	gsize size = 0;

	check (g_file_get_contents (from, &bytes, &size, NULL));
	check (bytes != NULL && g_file_set_contents (to, bytes, (gssize) size, NULL));
}

static gboolean
set_default (HKEY root, const wchar_t *key, const wchar_t *value)
{
	HKEY handle;
	gboolean ok = RegCreateKeyExW (root, key, 0, NULL, 0, KEY_WRITE, NULL, &handle, NULL) == ERROR_SUCCESS;

	if (ok) {
		ok = RegSetValueExW (handle, NULL, 0, REG_SZ, (const BYTE *) value,
				     (DWORD) ((wcslen (value) + 1) * sizeof (wchar_t))) == ERROR_SUCCESS;
		RegCloseKey (handle);
	}
	return ok;
}

/* A file type of the test's own that opens with the dumper, which writes over the file. Wine wants the verb on a class the extension names, not on the extension itself. */
static gboolean
register_type (HKEY root, const wchar_t *ext_key, const wchar_t *class_key, const wchar_t *class_name)
{
	wchar_t *wdumper = g_utf8_to_utf16 (dumper, -1, NULL, NULL, NULL);
	wchar_t command[2048];
	wchar_t sub[256];

	_snwprintf (command, G_N_ELEMENTS (command), L"\"%ls\" \"%%1\"", wdumper);
	command[G_N_ELEMENTS (command) - 1] = L'\0';
	g_free (wdumper);
	_snwprintf (sub, G_N_ELEMENTS (sub), L"%ls\\shell\\open\\command", class_key);
	sub[G_N_ELEMENTS (sub) - 1] = L'\0';

	return set_default (root, ext_key, class_name) && set_default (root, sub, command);
}

/* A program named without a folder, as an Open With command, the terminal or Explorer is, never comes from the current folder, ours or the one it's started in, through any of the 3 routes (2026120315261902). PATH names an empty folder, then "." and an empty entry. The same folder put on PATH by its absolute name runs, so the refusals aren't a start that can't work. */
static void
check_no_current_folder (void)
{
	g_autofree char *planted = g_build_filename (scratch, "planted", NULL);
	g_autofree char *empty = g_build_filename (scratch, "empty", NULL);
	g_autofree char *copy = g_build_filename (planted, "nemo-planted-open.exe", NULL);
	g_autofree char *out = g_build_filename (scratch, "planted.txt", NULL);
	g_autofree char *args = g_strdup_printf ("\"%s\"", out);
	g_autofree char *line = g_strdup_printf ("nemo-planted-open %s", args);
	g_autofree char *dotted = g_strdup_printf (".\\nemo-planted-open.exe %s", args);
	g_autofree char *saved_path = g_strdup (g_getenv ("PATH"));
	g_autofree char *cwd = g_get_current_dir ();
	const char * const paths[] = { empty, ".;;" };
	GList *files = g_list_prepend (NULL, g_file_new_for_path (out));
	GError *error = NULL;
	char **lines;

	check (g_mkdir_with_parents (planted, 0700) == 0);
	check (g_mkdir_with_parents (empty, 0700) == 0);
	copy_program (dumper, copy);
	check (g_chdir (planted) == 0);

	for (guint i = 0; i < G_N_ELEMENTS (paths); i++) {
		g_setenv ("PATH", paths[i], TRUE);
		check (!nemo_launch_win32_run_command (line, planted, &error));
		check (error != NULL);
		g_clear_error (&error);
		check (!nemo_launch_win32_run ("nemo-planted-open", args, planted, &error));
		g_clear_error (&error);
		check (!nemo_launch_win32_run ("nemo-planted-open.exe", args, planted, &error));
		g_clear_error (&error);
		check (!nemo_associations_win32_launch ("nemo-planted-open", files, &error));
		g_clear_error (&error);
		check (!nemo_launch_win32_run_command (dotted, planted, &error));
		g_clear_error (&error);
	}
	g_usleep (G_USEC_PER_SEC);
	check (!g_file_test (out, G_FILE_TEST_EXISTS));

	g_setenv ("PATH", planted, TRUE);
	check (nemo_launch_win32_run_command (line, planted, &error));
	g_clear_error (&error);
	lines = wait_for_dump (out);
	check (lines != NULL);
	g_strfreev (lines);

	check (g_chdir (cwd) == 0);
	g_setenv ("PATH", saved_path, TRUE);
	g_list_free_full (files, g_object_unref);
}

/* A command from the registry often has no quotes around a path with a space in it. Windows tries "a.exe" before "a b\\tool.exe" for one, so the program it was split into has to be quoted before it is started. */
static void
check_unquoted_path (void)
{
	g_autofree char *spaced = g_build_filename (scratch, "a b", NULL);
	g_autofree char *tool = g_build_filename (spaced, "tool.exe", NULL);
	g_autofree char *other = g_build_filename (scratch, "a.exe", NULL);
	g_autofree char *batch_dir = g_build_filename (scratch, "c d", NULL);
	g_autofree char *batch = g_build_filename (batch_dir, "tool.bat", NULL);
	g_autofree char *plain_batch = g_build_filename (scratch, "plain.bat", NULL);
	g_autofree char *plain_out = g_build_filename (scratch, "plain batch.txt", NULL);
	g_autofree char *plain_line = g_strdup_printf ("%s \"%s\" \"x  y\"", plain_batch, plain_out);
	g_autofree char *out = g_build_filename (scratch, "un  quoted.txt", NULL);
	g_autofree char *batch_out = g_build_filename (scratch, "unquoted-batch.txt", NULL);
	g_autofree char *line = g_strdup_printf ("%s \"%s\"", tool, out);
	g_autofree char *batch_line = g_strdup_printf ("%s %s", batch, batch_out);
	g_autofree char *script = g_strdup_printf ("@\"%s\" %%1\r\n", dumper);
	GError *error = NULL;
	char **lines;

	check (g_mkdir_with_parents (spaced, 0700) == 0);
	check (g_mkdir_with_parents (batch_dir, 0700) == 0);
	copy_program (dumper, tool);
	copy_program (dumper, other);
	check (g_file_set_contents (batch, script, -1, NULL));

	check (nemo_launch_win32_run_command (line, scratch, &error));
	g_clear_error (&error);
	/* a.exe gets one argument too many, and writes nothing. */
	lines = wait_for_dump (out);
	check (lines != NULL);
	g_strfreev (lines);

	/* A batch file's line goes as it came. Quotes added around the file would be the ones cmd drops. */
	check (g_file_set_contents (plain_batch, script, -1, NULL));
	check (nemo_launch_win32_run_command (plain_line, scratch, &error));
	g_clear_error (&error);
	lines = wait_for_dump (plain_out);
	check (lines != NULL);
	g_strfreev (lines);

	/* Only an .exe is looked for past the first space. Anything else works as the whole line, or not at all. */
	check (nemo_launch_win32_run_command (batch_line, scratch, &error));
	g_clear_error (&error);
	lines = wait_for_dump (batch_out);
	check (lines != NULL);
	g_strfreev (lines);
}

static void
check_environ_given (void)
{
	char **env = nemo_get_user_environ ();

	check (g_strcmp0 (g_environ_getenv (env, "DBUS_SESSION_BUS_ADDRESS"), USERS_BUS) == 0);
	check (g_environ_getenv (env, "FREETYPE_PROPERTIES") == NULL);
	check (g_environ_getenv (env, "GDK_WIN32_USE_EXPERIMENTAL_OLE2_DND") == NULL);
	check (g_strcmp0 (g_environ_getenv (env, PASSED_ON), "yes") == 0);
	g_strfreev (env);
}

/* As a launch inside a launch would be. */
static void
check_nested (void)
{
	nemo_launch_win32_user_environ_enter ();
	nemo_launch_win32_user_environ_enter ();
	check (g_strcmp0 (g_getenv ("DBUS_SESSION_BUS_ADDRESS"), USERS_BUS) == 0);
	nemo_launch_win32_user_environ_leave ();
	check (g_strcmp0 (g_getenv ("DBUS_SESSION_BUS_ADDRESS"), USERS_BUS) == 0);
	nemo_launch_win32_user_environ_leave ();
	check_ours_still ();
}

/* A console program of the user's, as an action starts one. */
static void
check_spawn (void)
{
	g_autofree char *out = g_build_filename (scratch, "spawn.txt", NULL);
	const char *run[] = { dumper, out, NULL };
	GError *error = NULL;
	gboolean ok = nemo_launch_win32_spawn (run, FALSE, &error);

	check_started ("spawn", ok, error, out, TRUE);
}

/* A named program, as Open With and the terminal do. */
static void
check_run (void)
{
	g_autofree char *out = g_build_filename (scratch, "run.txt", NULL);
	g_autofree char *args = g_strdup_printf ("\"%s\"", out);
	GError *error = NULL;
	gboolean ok = nemo_launch_win32_run (dumper, args, scratch, &error);

	check_started ("run", ok, error, out, FALSE);
}

/* Open With, from the program's command line in the registry. The file is where the dumper writes. */
static void
check_open_with (void)
{
	g_autofree char *out = g_build_filename (scratch, "open with.txt", NULL);
	g_autofree char *command = g_strdup_printf ("\"%s\" \"%%1\"", dumper);
	GList *files = g_list_prepend (NULL, g_file_new_for_path (out));
	GError *error = NULL;
	gboolean ok = nemo_associations_win32_launch (command, files, &error);

	check_started ("open with", ok, error, out, FALSE);
	g_list_free_full (files, g_object_unref);
}

/* A desktop file's field codes, typed in Open With's custom command box, each start that program with the file (2026120321044944). Nothing opens these files by type. */
static void
check_open_with_field_codes (void)
{
	const char * const places[] = { "%f", "%F", "%u", "%U", "\"%f\"", "%f %c", "%i %f" };

	for (guint i = 0; i < G_N_ELEMENTS (places); i++) {
		g_autofree char *name = g_strdup_printf ("field code %u.nemo-no-type", i);
		g_autofree char *out = g_build_filename (scratch, name, NULL);
		g_autofree char *command = g_strdup_printf ("\"%s\" %s", dumper, places[i]);
		GList *files = g_list_prepend (NULL, g_file_new_for_path (out));
		GError *error = NULL;
		gboolean ok = nemo_associations_win32_launch (command, files, &error);

		check_started (places[i], ok, error, out, FALSE);
		g_list_free_full (files, g_object_unref);
	}
}

static char *
wait_for_lines (const char *path, guint wanted)
{
	gint64 until = test_deadline (WAIT_SECONDS);
	char *text = NULL;
	guint n = 0;

	while (n < wanted && g_get_monotonic_time () < until) {
		g_usleep (50 * 1000);
		g_clear_pointer (&text, g_free);
		n = 0;
		if (g_file_get_contents (path, &text, NULL, NULL)) {
			for (const char *p = text; (p = strchr (p, '\n')) != NULL; p++) {
				n++;
			}
		}
	}
	return text;
}

/* %F and %U take every file in one start, %f one file each. The batch file adds a line per start. */
static void
check_open_with_list (void)
{
	g_autofree char *batch = g_build_filename (scratch, "list.bat", NULL);
	g_autofree char *list = g_build_filename (scratch, "list.txt", NULL);
	g_autofree char *each = g_build_filename (scratch, "each.txt", NULL);
	g_autofree char *one = g_build_filename (scratch, "one 1.nemo-no-type", NULL);
	g_autofree char *two = g_build_filename (scratch, "two.nemo-no-type", NULL);
	g_autofree char *command = g_strdup_printf ("\"%s\" list %%F", batch);
	g_autofree char *command_each = g_strdup_printf ("\"%s\" each %%f", batch);
	g_autofree char *got = NULL;
	g_autofree char *got_each = NULL;
	GList *files = g_list_append (g_list_append (NULL, g_file_new_for_path (one)), g_file_new_for_path (two));
	GError *error = NULL;

	check (g_file_set_contents (batch, "@>>\"%~dp0%1.txt\" echo [%~nx2][%~nx3]\r\n", -1, NULL));

	check (nemo_associations_win32_launch (command, files, &error));
	g_clear_error (&error);
	got = wait_for_lines (list, 1);
	/* The second list is only for time enough for a stray start of the first to show. */
	check (nemo_associations_win32_launch (command_each, files, &error));
	g_clear_error (&error);
	got_each = wait_for_lines (each, 2);
	g_clear_pointer (&got, g_free);
	got = wait_for_lines (list, 1);

	if (g_strcmp0 (got, "[one 1.nemo-no-type][two.nemo-no-type]\r\n") != 0) {
		g_printerr ("FAIL: %%F: got %s\n", got != NULL ? got : "(nothing)");
		failures++;
	}
	check (got_each != NULL && strstr (got_each, "[one 1.nemo-no-type][]") != NULL && strstr (got_each, "[two.nemo-no-type][]") != NULL);

	g_list_free_full (files, g_object_unref);
}

/* A file opened with whatever its type opens with. Not a .bat: a user can have those open in an editor, or in a program that is gone. */
static void
check_open_by_type (void)
{
	HKEY root = classes_root ();
	const wchar_t *under = root == HKEY_CURRENT_USER ? L"Software\\Classes\\" : L"";
	unsigned long pid = (unsigned long) GetCurrentProcessId ();
	g_autofree char *name = g_strdup_printf ("open.nemo-env-%lu", pid);
	g_autofree char *doc = g_build_filename (scratch, name, NULL);
	wchar_t ext_key[96], class_key[96], class_name[64];

	_snwprintf (ext_key, G_N_ELEMENTS (ext_key), L"%ls.nemo-env-%lu", under, pid);
	_snwprintf (class_name, G_N_ELEMENTS (class_name), L"NemoAnywhere.EnvTest.%lu", pid);
	_snwprintf (class_key, G_N_ELEMENTS (class_key), L"%ls%ls", under, class_name);
	ext_key[G_N_ELEMENTS (ext_key) - 1] = L'\0';
	class_name[G_N_ELEMENTS (class_name) - 1] = L'\0';
	class_key[G_N_ELEMENTS (class_key) - 1] = L'\0';
	check (g_file_set_contents (doc, "not opened yet\n", -1, NULL));

	if (register_type (root, ext_key, class_key, class_name)) {
		GError *error = NULL;
		gboolean ok = nemo_launch_win32_open_path (doc, scratch, &error);

		check_started ("open", ok, error, doc, FALSE);
	} else {
		g_printerr ("FAIL: could not set up a file type for the user\n");
		failures++;
	}
	RegDeleteTreeW (root, ext_key);
	RegDeleteTreeW (root, class_key);
}

/* A new copy of ours, the way nemo-new-process.c starts one. */
static void
check_new_copy (void)
{
	g_autofree char *out = g_build_filename (scratch, "copy.txt", NULL);
	const char *run[] = { dumper, out, NULL };
	GError *error = NULL;
	gboolean ok = nemo_launch_win32_new_copy (run, &error);

	check_started ("copy", ok, error, out, TRUE);
}

/* A helper keeps the app's settings. */
static void
check_helper (void)
{
	g_autofree char *out = g_build_filename (scratch, "helper.txt", NULL);
	const char *run[] = { dumper, out, NULL };
	char **lines;

	check (nemo_launch_win32_pipe (run, NULL, WAIT_SECONDS, NULL, NULL, NULL));
	lines = wait_for_dump (out);
	check (lines != NULL);
	if (lines != NULL) {
		check (g_strcmp0 (seen (lines, "DBUS_SESSION_BUS_ADDRESS"), "disabled:") == 0);
		check (g_strcmp0 (seen (lines, "GDK_WIN32_USE_EXPERIMENTAL_OLE2_DND"), "1") == 0);
		check_no_helper ("helper", lines, TRUE);
	}
	g_strfreev (lines);
}

int
main (int argc, char *argv[])
{
	if (argc != 2) {
		g_printerr ("usage: %s <test-env-dump.exe>\n", argv[0]);
		return 1;
	}

	scratch = test_scratch_dir ("nemo-launch-env-XXXXXX", NULL);
	if (scratch == NULL) {
		g_printerr ("FAIL: no scratch folder\n");
		return 1;
	}
	dumper = g_canonicalize_filename (argv[1], NULL);

	/* As the user had it before the app started. */
	g_setenv ("DBUS_SESSION_BUS_ADDRESS", USERS_BUS, TRUE);
	g_unsetenv ("FREETYPE_PROPERTIES");
	g_unsetenv ("GDK_WIN32_USE_EXPERIMENTAL_OLE2_DND");
	g_unsetenv ("NEMO_NO_SHELL_DRAG");

	/* As nemo-main.c does at startup. */
	nemo_setup_runtime_environment ();
	nemo_setenv_own ("FREETYPE_PROPERTIES", "truetype:interpreter-version=35", FALSE);
	nemo_dnd_win32_prepare ();
	check_ours_still ();
	check (g_strcmp0 (g_getenv ("GDK_WIN32_USE_EXPERIMENTAL_OLE2_DND"), "1") == 0);
	g_setenv (PASSED_ON, "yes", TRUE);

	check_environ_given ();
	check_nested ();
	check_spawn ();
	check_run ();
	check_open_with ();
	check_open_with_field_codes ();
	check_open_with_list ();
	check_open_by_type ();
	check_new_copy ();
	check_no_current_folder ();
	check_ours_still ();
	check_unquoted_path ();
	check_ours_still ();
	check_helper ();

	g_free (dumper);
	g_free (scratch);

	if (failures == 0) {
		g_print ("launch environment: all checks passed\n");
	}
	return failures == 0 ? 0 : 1;
}
