/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-shortcut-run-payload.c - the program a shortcut in
   test-nemo-shortcut-run leads to.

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

/* Leaves a file at $NEMO_SHORTRUN_MARK to say it ran, with a line for each argument after "ran". */

#include <stdio.h>
#include <stdlib.h>

int
main (int argc, char *argv[])
{
	const char *mark = getenv ("NEMO_SHORTRUN_MARK");
	FILE *f;
	int i;

	if (mark == NULL) {
		return 1;
	}
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	f = fopen (mark, "w");
	if (f == NULL) {
		return 1;
	}
	fputs ("ran\n", f);
	for (i = 1; i < argc; i++) {
		fprintf (f, "%s\n", argv[i]);
	}
	fclose (f);
	return 0;
}
