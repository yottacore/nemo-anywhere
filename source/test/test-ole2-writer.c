/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-ole2-writer.c - a small compound file writer for the tests.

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

#include <string.h>

#include "test-bytes.h"
#include "test-ole2-writer.h"

typedef struct {
	gsize       ss;		/* the sector size */
	GByteArray *body;	/* the sectors, up to the FAT's own */
	GByteArray *mini;	/* the mini stream */
	GArray     *fat, *minifat;
	guint32     minifat_start, n_minifat;
	guint32     dir_start, dir_sectors;
	guint32     first_fat, n_fat, n_difat;
} Writer;

static guint32
put_chain (GByteArray *body, GArray *table, gsize unit, const guint8 *data, gsize len)
{
	guint32 n = (guint32) ((len + unit - 1) / unit), start = table->len, i;

	if (n == 0) {
		return ENDOFCHAIN;
	}

	for (i = 0; i < n; i++) {
		guint32 next = i + 1 < n ? start + i + 1 : ENDOFCHAIN;
		gsize take = MIN (unit, len - i * unit);

		g_byte_array_append (body, data + i * unit, (guint) take);
		test_put_zeros (body, unit - take);
		g_array_append_val (table, next);
	}

	return start;
}

static void
put_dir_entry (GByteArray *dir, const char *name, guint8 type, guint32 right, guint32 child,
	       guint32 start, guint64 size)
{
	gsize begin = dir->len;
	guint16 name_bytes = 0;

	if (name != NULL) {
		gsize units;

		test_put_utf16 (dir, name);
		units = (dir->len - begin) / 2;
		/* 31 units and the NUL fill the 64 byte name field */
		g_assert (units <= 31);
		test_put16 (dir, 0);
		name_bytes = (guint16) ((units + 1) * 2);
	}
	test_put_zeros (dir, 64 - (dir->len - begin));
	test_put16 (dir, name_bytes);
	g_byte_array_append (dir, &type, 1);
	g_byte_array_append (dir, (const guint8 *) "\001", 1);
	test_put32 (dir, FREESECT);
	test_put32 (dir, right);
	test_put32 (dir, child);
	test_put_zeros (dir, 16 + 4 + 16);
	test_put32 (dir, start);
	test_put32 (dir, (guint32) (size & 0xffffffffu));
	test_put32 (dir, (guint32) (size >> 32));
}

/* Small streams go in the mini stream. */
static void
put_streams (Writer *w, const OleEntry *entries, guint n_entries, guint32 *starts)
{
	guint i;

	for (i = 0; i < n_entries; i++) {
		gsize len = 0;
		const guint8 *data;

		if (entries[i].data == NULL) {
			starts[i] = ENDOFCHAIN;
			continue;
		}
		data = g_bytes_get_data (entries[i].data, &len);
		if (len < 4096) {
			starts[i] = put_chain (w->mini, w->minifat, 64, data, len);
		} else {
			starts[i] = put_chain (w->body, w->fat, w->ss, data, len);
		}
	}
}

/* The mini stream and its table, in sectors like any other. Returns where the mini stream starts. */
static guint32
put_mini_stream (Writer *w)
{
	g_autoptr (GByteArray) table = g_byte_array_new ();
	guint32 start = put_chain (w->body, w->fat, w->ss, w->mini->data, w->mini->len);
	guint i;

	for (i = 0; i < w->minifat->len; i++) {
		test_put32 (table, g_array_index (w->minifat, guint32, i));
	}
	w->n_minifat = (guint32) ((table->len + w->ss - 1) / w->ss);
	w->minifat_start = put_chain (w->body, w->fat, w->ss, table->data, table->len);

	return start;
}

/* Each storage's children as a chain through their right links. Index 0 is the top storage, entry i is i + 1. */
static void
link_children (const OleEntry *entries, guint n_entries, guint32 *first_child, guint32 *next_sibling)
{
	guint i;

	for (i = 0; i <= n_entries; i++) {
		first_child[i] = FREESECT;
		next_sibling[i] = FREESECT;
	}
	for (i = n_entries; i-- > 0;) {
		guint parent = entries[i].parent < 0 ? 0 : (guint) entries[i].parent + 1;

		next_sibling[i + 1] = first_child[parent];
		first_child[parent] = i + 1;
	}
}

static void
put_directory (Writer *w, const OleEntry *entries, guint n_entries, const guint32 *starts, guint32 mini_start)
{
	g_autoptr (GByteArray) dir = g_byte_array_new ();
	guint32 first_child[MAX_ENTRIES + 1], next_sibling[MAX_ENTRIES + 1];
	guint i;

	link_children (entries, n_entries, first_child, next_sibling);
	put_dir_entry (dir, "Root Entry", 5, FREESECT, first_child[0], mini_start, w->mini->len);
	for (i = 0; i < n_entries; i++) {
		gsize len = entries[i].data != NULL ? g_bytes_get_size (entries[i].data) : 0;

		put_dir_entry (dir, entries[i].name, entries[i].data != NULL ? 2 : 1, next_sibling[i + 1], first_child[i + 1], starts[i], len);
	}
	while (dir->len % w->ss != 0) {
		put_dir_entry (dir, NULL, 0, FREESECT, FREESECT, 0, 0);
	}
	w->dir_sectors = (guint32) (dir->len / w->ss);
	w->dir_start = put_chain (w->body, w->fat, w->ss, dir->data, dir->len);
}

static void
put_marks (GArray *table, guint32 mark, gsize n)
{
	gsize i;

	for (i = 0; i < n; i++) {
		g_array_append_val (table, mark);
	}
}

/* The FAT's own entries, and how many sectors it takes. */
static void
put_fat (Writer *w)
{
	gsize per = w->ss / 4;

	/* Enough FAT sectors to list every sector, themselves and the DIFAT's included. */
	w->n_fat = 1;
	for (;;) {
		w->n_difat = w->n_fat > 109 ? (guint32) ((w->n_fat - 109 + per - 2) / (per - 1)) : 0;
		if (w->fat->len + w->n_fat + w->n_difat <= w->n_fat * per) {
			break;
		}
		w->n_fat++;
	}

	w->first_fat = w->fat->len;
	put_marks (w->fat, FATSECT, w->n_fat);
	put_marks (w->fat, DIFSECT, w->n_difat);
	put_marks (w->fat, FREESECT, w->n_fat * per - w->fat->len);
}

static void
put_header (GByteArray *out, const Writer *w, guint shift)
{
	guint32 i;

	g_byte_array_append (out, (const guint8 *) "\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8);
	test_put_zeros (out, 16);
	test_put16 (out, 0x3e);
	test_put16 (out, shift == 12 ? 4 : 3);
	test_put16 (out, 0xfffe);
	test_put16 (out, shift);
	test_put16 (out, 6);
	test_put_zeros (out, 6);
	test_put32 (out, shift == 12 ? w->dir_sectors : 0);
	test_put32 (out, w->n_fat);
	test_put32 (out, w->dir_start);
	test_put32 (out, 0);
	test_put32 (out, 4096);
	test_put32 (out, w->minifat->len > 0 ? w->minifat_start : ENDOFCHAIN);
	test_put32 (out, w->n_minifat);
	test_put32 (out, w->n_difat > 0 ? w->first_fat + w->n_fat : ENDOFCHAIN);
	test_put32 (out, w->n_difat);
	for (i = 0; i < 109; i++) {
		test_put32 (out, i < w->n_fat ? w->first_fat + i : FREESECT);
	}
	test_put_zeros (out, w->ss - out->len);
}

/* The FAT, then the DIFAT, which lists the FAT sectors the header has no room for. */
static void
put_tables (GByteArray *out, const Writer *w)
{
	guint32 per = (guint32) (w->ss / 4), i, j;

	for (i = 0; i < w->fat->len; i++) {
		test_put32 (out, g_array_index (w->fat, guint32, i));
	}
	for (i = 0; i < w->n_difat; i++) {
		for (j = 0; j + 1 < per; j++) {
			guint32 k = 109 + i * (per - 1) + j;

			test_put32 (out, k < w->n_fat ? w->first_fat + k : FREESECT);
		}
		test_put32 (out, i + 1 < w->n_difat ? w->first_fat + w->n_fat + i + 1 : ENDOFCHAIN);
	}
}

/* Returns: (transfer full): unref with g_bytes_unref */
GBytes *
test_ole2_write (const OleEntry *entries, guint n_entries, OleLayout *lay)
{
	g_autoptr (GByteArray) body = g_byte_array_new ();
	g_autoptr (GByteArray) mini = g_byte_array_new ();
	g_autoptr (GByteArray) out = g_byte_array_new ();
	g_autoptr (GArray) fat = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr (GArray) minifat = g_array_new (FALSE, FALSE, sizeof (guint32));
	Writer w = { .ss = (gsize) 1 << lay->shift, .body = body, .mini = mini, .fat = fat, .minifat = minifat };
	guint i;

	g_assert (n_entries <= MAX_ENTRIES);

	put_streams (&w, entries, n_entries, lay->start);
	put_directory (&w, entries, n_entries, lay->start, put_mini_stream (&w));
	put_fat (&w);

	g_assert (w.n_fat <= G_N_ELEMENTS (lay->fat_sector));
	for (i = 0; i < w.n_fat; i++) {
		lay->fat_sector[i] = w.first_fat + i;
	}
	lay->n_fat = w.n_fat;
	lay->dir_start = w.dir_start;

	put_header (out, &w, lay->shift);
	g_byte_array_append (out, body->data, body->len);
	put_tables (out, &w);

	return g_byte_array_free_to_bytes (g_steal_pointer (&out));
}
