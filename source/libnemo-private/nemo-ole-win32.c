/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-ole-win32.c - memory blocks for the Windows clipboard and drags.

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

#include "nemo-ole-win32.h"

#include <string.h>

#include <windows.h>
#include <shlobj.h>	/* DROPFILES */

/* Zeroed, so whatever the block is rounded up to reads as the end of a list - the toolkit takes the block's whole size as the data's length.
 * Returns: (transfer full): free with GlobalFree */
gpointer
nemo_ole_win32_block_from (gconstpointer data, gsize len)
{
	HGLOBAL block;
	gpointer copy;

	block = GlobalAlloc (GMEM_MOVEABLE | GMEM_ZEROINIT, len);
	if (block == NULL) {
		return NULL;
	}

	copy = GlobalLock (block);
	if (copy == NULL) {
		GlobalFree (block);
		return NULL;
	}
	memcpy (copy, data, len);
	GlobalUnlock (block);

	return block;
}

/* Returns: (transfer full): free with GlobalFree */
gpointer
nemo_ole_win32_block_copy (gpointer block)
{
	SIZE_T len;
	HGLOBAL copy;
	gconstpointer from;

	len = GlobalSize (block);
	from = GlobalLock (block);
	copy = from != NULL ? nemo_ole_win32_block_from (from, len) : NULL;
	GlobalUnlock (block);

	return copy;
}

/* A DROPFILES header, then the paths as wide strings one after another, each ended with a nul and one more nul closing the list.
 * Returns: (transfer full): free with GlobalFree */
gpointer
nemo_ole_win32_hdrop_block (gchar **paths)
{
	GByteArray *bytes;
	DROPFILES header;
	HGLOBAL block;
	const gunichar2 end = 0;
	guint i;

	memset (&header, 0, sizeof (header));
	header.pFiles = sizeof (header);
	header.fWide = TRUE;

	bytes = g_byte_array_new ();
	g_byte_array_append (bytes, (const guint8 *) &header, sizeof (header));

	for (i = 0; paths[i] != NULL; i++) {
		glong written = 0;
		gunichar2 *one = g_utf8_to_utf16 (paths[i], -1, NULL, &written, NULL);

		if (one == NULL) {
			g_byte_array_free (bytes, TRUE);
			return NULL;
		}

		g_byte_array_append (bytes, (const guint8 *) one, (guint) ((written + 1) * sizeof (gunichar2)));
		g_free (one);
	}

	g_byte_array_append (bytes, (const guint8 *) &end, sizeof (end));

	block = nemo_ole_win32_block_from (bytes->data, bytes->len);
	g_byte_array_free (bytes, TRUE);

	return block;
}
