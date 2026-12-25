/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-fake-tool.c - stands in for rar, a search converter and a thumbnailer
   in test-nemo-tool-start-win32, and for action programs in
   test-nemo-action-start-win32.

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

/* Reads stdin to the end, unless it is a console, then writes <name>.report in
 * NEMO_FAKE_TOOL_DIR, or beside itself when that isn't set, named after the
 * program it was started as: whether it was given a console window, how many
 * bytes came in on its stdin, its folder, the program that started it, its
 * command line as it came, and its arguments.
 *
 * Then, as rar or unrar ("a" or "x" first): creates the archive it was asked for, says
 * " 40%" on stdout, and with NEMO_FAKE_TOOL_FAIL says why on both outputs and
 * exits 2. As a thumbnailer: writes a 3x2 PNG to its last argument. Anything
 * else prints NEMO_FAKE_TOOL_SAYS and exits NEMO_FAKE_TOOL_EXIT, or 0.
 * NEMO_FAKE_TOOL_SLEEP makes it hang after its first output. */

#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <tlhelp32.h>

#include "test-fake-png.h"

static void
write_file (const char *path, const void *data, size_t size)
{
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	FILE *out = fopen (path, "wb");

	if (out != NULL) {
		fwrite (data, 1, size, out);
		fclose (out);
	}
}

/* Whoever started it, by name. A broker outside the app's own process tree
 * shows up here as explorer.exe or WmiPrvSE.exe. */
static void
parent_name (char *name, size_t size)
{
	HANDLE snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
	PROCESSENTRY32 entry;
	DWORD self = GetCurrentProcessId (), parent = 0;

	snprintf (name, size, "%s", "?");
	if (snapshot == INVALID_HANDLE_VALUE) {
		return;
	}

	entry.dwSize = sizeof entry;
	for (BOOL more = Process32First (snapshot, &entry); more; more = Process32Next (snapshot, &entry)) {
		if (entry.th32ProcessID == self) {
			parent = entry.th32ParentProcessID;
		}
	}
	entry.dwSize = sizeof entry;
	for (BOOL more = Process32First (snapshot, &entry); more && parent != 0; more = Process32Next (snapshot, &entry)) {
		if (entry.th32ProcessID == parent) {
			snprintf (name, size, "%s", entry.szExeFile);
		}
	}
	CloseHandle (snapshot);
}

static void
hang_if_asked (void)
{
	if (getenv ("NEMO_FAKE_TOOL_SLEEP") != NULL) {
		Sleep (120000);
	}
}

/* How many bytes came in. A console has nothing to read, and would wait for the keyboard. */
static size_t
drain_stdin (void)
{
	char buffer[4096];
	size_t got, total = 0;

	while (GetFileType (GetStdHandle (STD_INPUT_HANDLE)) != FILE_TYPE_CHAR &&
	       (got = fread (buffer, 1, sizeof buffer, stdin)) > 0) {
		total += got;
	}
	return total;
}

/* argv[0] with no folder or .exe, since the single exe runs a program packed inside it from a copy with a made-up name. */
static void
own_name (const char *base, char *name, size_t size)
{
	const char *slash;
	char *dot;

	if ((slash = strrchr (base, '\\')) != NULL || (slash = strrchr (base, '/')) != NULL) {
		base = slash + 1;
	}
	snprintf (name, size, "%s", base);
	if ((dot = strrchr (name, '.')) != NULL) {
		*dot = '\0';
	}
}

static void
write_report (const char *name, size_t total, int argc, char **argv)
{
	const char *dir = getenv ("NEMO_FAKE_TOOL_DIR");
	char cwd[MAX_PATH], report_path[3 * MAX_PATH], own_dir[MAX_PATH], parent[MAX_PATH];
	char *slash;
	FILE *report;
	int i;

	GetCurrentDirectoryA (sizeof cwd, cwd);
	parent_name (parent, sizeof parent);

	/* Started by a broker, it has the desktop's environment, not the test's. */
	if (dir == NULL && GetModuleFileNameA (NULL, own_dir, sizeof own_dir) > 0 &&
	    (slash = strrchr (own_dir, '\\')) != NULL) {
		*slash = '\0';
		dir = own_dir;
	}
	if (dir == NULL) {
		return;
	}

	snprintf (report_path, sizeof report_path, "%s\\%s.report", dir, name);
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	if ((report = fopen (report_path, "wb")) != NULL) {
		fprintf (report, "window=%d\nbytes=%lu\ncwd=%s\nparent=%s\nline=%s\n", GetConsoleWindow () != NULL,
			 (unsigned long) total, cwd, parent, GetCommandLineA ());
		for (i = 1; i < argc; i++) {
			fprintf (report, "arg=%s\n", argv[i]);
		}
		fclose (report);
	}
}

static int
act_as_rar (int argc, char **argv)
{
	int i;

	for (i = 2; i < argc && strcmp (argv[1], "a") == 0; i++) {
		size_t length = strlen (argv[i]);

		if (argv[i][0] != '-' && length > 4 && _stricmp (argv[i] + length - 4, ".rar") == 0) {
			write_file (argv[i], "Rar!", 4);
			break;
		}
	}

	fputs (" 40%\n", stdout);
	fflush (stdout);
	hang_if_asked ();

	if (getenv ("NEMO_FAKE_TOOL_FAIL") != NULL) {
		fputs ("fake out said no\n", stdout);
		fputs ("fake err said no\n", stderr);
		return 2;
	}
	return 0;
}

static int
act_as_thumbnailer (const char *output)
{
	hang_if_asked ();
	write_file (output, fake_png, sizeof fake_png);
	return 0;
}

static int
act_as_told (void)
{
	const char *says = getenv ("NEMO_FAKE_TOOL_SAYS");
	const char *exit_code;

	if (says != NULL) {
		fputs (says, stdout);
	}
	fflush (stdout);
	hang_if_asked ();
	exit_code = getenv ("NEMO_FAKE_TOOL_EXIT");
	return exit_code != NULL ? atoi (exit_code) : 0;
}

int
main (int argc, char *argv[])
{
	char name[MAX_PATH];
	size_t total;

	_setmode (_fileno (stdin), _O_BINARY);
	_setmode (_fileno (stdout), _O_BINARY);

	total = drain_stdin ();
	own_name (argv[0], name, sizeof name);
	write_report (name, total, argc, argv);

	if ((_stricmp (name, "rar") == 0 || _stricmp (name, "unrar") == 0) && argc > 1 &&
	    (strcmp (argv[1], "a") == 0 || strcmp (argv[1], "x") == 0)) {
		return act_as_rar (argc, argv);
	}
	if (strstr (name, "thumb") != NULL && argc > 1) {
		return act_as_thumbnailer (argv[argc - 1]);
	}
	return act_as_told ();
}
