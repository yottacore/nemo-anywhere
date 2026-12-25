/* Made-up files and thumbnails for the file cache's tests, and a way to damage its file. */

#ifndef TEST_CACHE_DB_H
#define TEST_CACHE_DB_H

#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-cache-db.h>

#include "test-check.h"

/* Returns: (transfer full): free with g_bytes_unref */
static inline GBytes *
test_cache_image (char fill, gsize len)
{
	char *buf = g_malloc (len);

	memset (buf, fill, len);

	return g_bytes_new_take (buf, len);
}

/* A file of that size and time, with no checksum taken. */
static inline NemoFileId
test_cache_id (gint64 bytes, gint64 mtime)
{
	NemoFileId id = { 0 };

	id.bytes = bytes;
	id.mtime = mtime;

	return id;
}

/* The same, with fill standing in for the checksum. */
static inline NemoFileId
test_cache_id_digest (gint64 bytes, gint64 mtime, guint8 fill)
{
	NemoFileId id = test_cache_id (bytes, mtime);

	memset (id.digest, fill, sizeof (id.digest));
	id.has_digest = TRUE;

	return id;
}

/* Writes junk over parts of the back half of a closed store. That half is thumbnails, well away from the pages the tables start on, which is what lets it open at all. FALSE, and a failure, when it can't. */
static inline gboolean
test_cache_damage (const char *path)
{
	GStatBuf info;
	char junk[4096];
	gboolean written = TRUE;
	FILE *fp = NULL;
	long at;

	memset (junk, 0x5a, sizeof (junk));
	if (g_stat (path, &info) == 0) {
		fp = g_fopen (path, "r+b");
	}
	if (fp == NULL) {
		g_printerr ("FAIL: couldn't open %s to damage it\n", path);
		failures++;
		return FALSE;
	}
	for (at = (long) info.st_size / 2; at + (long) sizeof (junk) < (long) info.st_size; at += 3 * (long) sizeof (junk)) {
		written = written && fseek (fp, at, SEEK_SET) == 0 && fwrite (junk, 1, sizeof (junk), fp) == sizeof (junk);
	}
	written = fclose (fp) == 0 && written;
	if (!written) {
		g_printerr ("FAIL: couldn't damage %s\n", path);
		failures++;
	}

	return written;
}

#endif /* TEST_CACHE_DB_H */
