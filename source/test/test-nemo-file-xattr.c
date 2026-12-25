/* Checksums kept on the file itself. The check is that a checksum is refused
 * the moment the file stops
 * being what it was, whether that shows up as a different size, a different
 * time, or a write that only got half way.
 *
 * Plenty of file systems have nowhere to put these. The test finds out by
 * trying, and skips rather than failing.
 *
 * It passes under wine and that proves nothing. A colon is an ordinary
 * character in a Linux filename, so wine turns `f.txt:stream` into a file
 * called `f.txt:stream` sitting next to `f.txt`, and every read comes back.
 * Only a real NTFS volume says whether the Windows half works. */

#include <config.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-file-digest.h>
#include <libnemo-private/nemo-file-xattr.h>

#include "test-scratch.h"
#include "test-check.h"

static GFile *
write_file (const char *scratch, const char *name, const char *text)
{
	g_autofree char *path = g_build_filename (scratch, name, NULL);

	if (!g_file_set_contents (path, text, -1, NULL))
		return NULL;

	return g_file_new_for_path (path);
}

/* Straight to the file system, without the code under test and past the limit nemo_file_xattr_set has. */
static gboolean
put_by_hand (GFile *file, const char *name, const char *value)
{
#ifdef G_OS_WIN32
	g_autofree char *stream = g_strconcat (g_file_peek_path (file), ":", name, NULL);
	FILE *out = g_fopen (stream, "wb");
	gboolean ok;

	if (out == NULL)
		return FALSE;
	ok = fwrite (value, 1, strlen (value), out) == strlen (value);
	return fclose (out) == 0 && ok;
#else
	g_autofree char *attribute = g_strconcat ("xattr::", name, NULL);

	return g_file_set_attribute_string (file, attribute, value, G_FILE_QUERY_INFO_NONE, NULL, NULL);
#endif
}

/* Not asked through nemo_file_xattr_set, or the test would skip everywhere when that breaks. */
static gboolean
supported_here (const char *scratch)
{
	g_autoptr (GFile) file = write_file (scratch, "probe", "x");

	check (file != NULL);

	return file != NULL && put_by_hand (file, "blake3.probe", "1");
}

/* A value written comes back, a name nobody wrote doesn't, and a second write
 * replaces rather than appends. */
static void
check_round_trip (const char *scratch)
{
	g_autoptr (GFile) file = write_file (scratch, "trip", "contents");
	g_autofree char *back = NULL;
	g_autofree char *shorter = NULL;

	check (file != NULL);
	if (file == NULL)
		return;

	check (nemo_file_xattr_get (file, "blake3.b64u") == NULL);

	check (nemo_file_xattr_set (file, "blake3.b64u", "a-long-first-value"));
	back = nemo_file_xattr_get (file, "blake3.b64u");
	check (back != NULL && g_str_equal (back, "a-long-first-value"));

	check (nemo_file_xattr_set (file, "blake3.b64u", "short"));
	shorter = nemo_file_xattr_get (file, "blake3.b64u");
	check (shorter != NULL && g_str_equal (shorter, "short"));
}

/* The checksum on a file is only good while the file still is what it was. */
static void
check_stale_attribute_is_refused (const char *scratch)
{
	g_autoptr (GFile) file = write_file (scratch, "stale", "hello");
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	guint8 back[NEMO_CACHE_DIGEST_LEN];
	const gint64 bytes = 5;
	const gint64 mtime = 1700000000 * (gint64) G_USEC_PER_SEC;

	check (file != NULL);
	if (file == NULL)
		return;

	nemo_file_digest_bytes ("hello", 5, digest);
	check (nemo_file_digest_write_attr (file, bytes, mtime, digest));

	check (nemo_file_digest_read_attr (file, bytes, mtime, back));
	check (memcmp (back, digest, sizeof (digest)) == 0);

	/* Edited, so the timestamp moved. */
	check (!nemo_file_digest_read_attr (file, bytes, mtime + 1, back));

	/* Edited without the timestamp moving, which some editors manage, but
	 * the size gives it away. */
	check (!nemo_file_digest_read_attr (file, bytes + 1, mtime, back));
}

/* Writing the checksum must not touch the time it was taken at. NTFS counts a
 * write to any stream as a change to the whole file, so a careless write there
 * makes every checksum stale as soon as it is written, and the file reads as edited
 * to everything else too. */
static void
check_write_keeps_file_time (const char *scratch)
{
	g_autoptr (GFile) file = write_file (scratch, "kept", "hello");
	g_autofree char *path = NULL;
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	GStatBuf before, after;

	check (file != NULL);
	if (file == NULL)
		return;

	path = g_file_get_path (file);
	check (test_set_mtime (path, 1600000000));
	check (g_stat (path, &before) == 0);

	nemo_file_digest_bytes ("hello", 5, digest);
	check (nemo_file_digest_write_attr (file, 5, (gint64) before.st_mtime * G_USEC_PER_SEC, digest));

	check (g_stat (path, &after) == 0);
	check (after.st_mtime == before.st_mtime);
	check (after.st_mtime == 1600000000);

	/* A second write replaces what the first left, which on Windows is the case that once moved the time. */
	nemo_file_digest_bytes ("world", 5, digest);
	check (nemo_file_digest_write_attr (file, 5, (gint64) before.st_mtime * G_USEC_PER_SEC, digest));
	check (g_stat (path, &after) == 0);
	check (after.st_mtime == 1600000000);
}

/* Each of the 3 attributes is written on its own, so a process that dies
 * between 2 of them leaves a state a later reader has to throw away rather
 * than believe. Which order they go in is what decides whether that is always
 * possible, and no test can check that part, since a read can't tell the
 * unsafe state from a good one. `fCheckDigestAttrOrder` in lint-c.bash checks it
 * instead. What is checked here is the half a read can see. */
static void
check_torn_write_is_refused (const char *scratch)
{
	g_autoptr (GFile) file = write_file (scratch, "torn", "one");
	guint8 first[NEMO_CACHE_DIGEST_LEN];
	guint8 second[NEMO_CACHE_DIGEST_LEN];
	guint8 back[NEMO_CACHE_DIGEST_LEN];
	char   text[NEMO_FILE_DIGEST_TEXT_LEN];
	const gint64 mtime_one = 1700000000 * (gint64) G_USEC_PER_SEC;
	const gint64 mtime_two = 1700000009 * (gint64) G_USEC_PER_SEC;

	check (file != NULL);
	if (file == NULL)
		return;

	nemo_file_digest_bytes ("one", 3, first);
	nemo_file_digest_bytes ("two!", 4, second);

	check (nemo_file_digest_write_attr (file, 3, mtime_one, first));

	/* Now the file is edited and the write of the new checksum stops after
	 * the first of its 3 attributes. */
	nemo_file_digest_to_text (second, text);
	check (nemo_file_xattr_set (file, "blake3.b64u", text));

	/* A reader always asks about the file as it is now, and the file is now
	 * 4 bytes stamped later. The new checksum is sitting there next to a
	 * size and a time that predate it, so nothing comes back. */
	check (!nemo_file_digest_read_attr (file, 4, mtime_two, back));

	/* Finishing the write makes it good again. */
	check (nemo_file_digest_write_attr (file, 4, mtime_two, second));
	check (nemo_file_digest_read_attr (file, 4, mtime_two, back));
	check (memcmp (back, second, sizeof (second)) == 0);
}

/* A file that has the checksum already isn't written again. The time is stored with a 0 in front, which reads the same, and a write would take it off. */
static void
check_update_leaves_same (const char *scratch)
{
	g_autoptr (GFile) file = write_file (scratch, "update", "hello");
	g_autofree char *kept = NULL;
	g_autofree char *written = NULL;
	const gint64 mtime = G_GINT64_CONSTANT (1700000000000000);
	guint8 digest[NEMO_CACHE_DIGEST_LEN], back[NEMO_CACHE_DIGEST_LEN];

	check (file != NULL);
	if (file == NULL)
		return;

	nemo_file_digest_bytes ("hello", 5, digest);
	check (nemo_file_digest_update_attr (file, 5, mtime, digest));
	check (nemo_file_digest_read_attr (file, 5, mtime, back) && memcmp (back, digest, sizeof (digest)) == 0);

	check (nemo_file_xattr_set (file, "blake3.mtime", "01700000000000000"));
	check (nemo_file_digest_update_attr (file, 5, mtime, digest));
	kept = nemo_file_xattr_get (file, "blake3.mtime");
	check (g_strcmp0 (kept, "01700000000000000") == 0);

	nemo_file_digest_bytes ("world", 5, digest);
	check (nemo_file_digest_update_attr (file, 5, mtime, digest));
	written = nemo_file_xattr_get (file, "blake3.mtime");
	check (g_strcmp0 (written, "1700000000000000") == 0);
	check (nemo_file_digest_read_attr (file, 5, mtime, back) && memcmp (back, digest, sizeof (digest)) == 0);
}

/* A checksum half written by something else, or an attribute that isn't one at
 * all, isn't a checksum. */
static void
check_junk_is_refused (const char *scratch)
{
	g_autoptr (GFile) file = write_file (scratch, "junk", "xx");
	guint8 back[NEMO_CACHE_DIGEST_LEN];
	const gint64 mtime = 1700000000 * (gint64) G_USEC_PER_SEC;

	check (file != NULL);
	if (file == NULL)
		return;

	/* The checksum alone, with nothing to say what it describes. */
	check (nemo_file_xattr_set (file, "blake3.b64u", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"));
	check (!nemo_file_digest_read_attr (file, 2, mtime, back));

	/* All 3, but the checksum is somebody else's idea of a value. */
	check (nemo_file_xattr_set (file, "blake3.b64u", "not a checksum"));
	check (nemo_file_xattr_set (file, "blake3.bytes", "2"));
	check (nemo_file_xattr_set (file, "blake3.mtime", "1700000000000000"));
	check (!nemo_file_digest_read_attr (file, 2, mtime, back));
}

/* A file deleted before its checksum was written came back empty on Windows, made by the write. */
static void
check_missing_file_stays_missing (const char *scratch)
{
	g_autofree char *path = g_build_filename (scratch, "gone", NULL);
	g_autoptr (GFile) file = g_file_new_for_path (path);

	check (!nemo_file_xattr_set (file, "blake3.b64u", "1"));
	check (!g_file_query_exists (file, NULL));
}

/* One too long to be ours is no value, rather than the start of one. */
static void
check_long_value_is_refused (const char *scratch)
{
	g_autoptr (GFile) file = write_file (scratch, "long", "x");
	g_autofree char *longest = g_strnfill (NEMO_FILE_XATTR_MAX - 1, 'a');
	g_autofree char *over = g_strnfill (300, 'a');
	g_autofree char *back = NULL;

	check (file != NULL);
	if (file == NULL)
		return;

	check (nemo_file_xattr_set (file, "blake3.b64u", longest));
	back = nemo_file_xattr_get (file, "blake3.b64u");
	check (g_strcmp0 (back, longest) == 0);

	check (put_by_hand (file, "blake3.b64u", over));
	check (nemo_file_xattr_get (file, "blake3.b64u") == NULL);
}

int
main (int argc, char *argv[])
{
	g_autofree char *scratch = NULL;

	(void) argc;
	(void) argv;

	scratch = test_scratch_dir ("nemo-xattr-XXXXXX", NULL);
	if (scratch == NULL) {
		g_printerr ("could not make a scratch dir\n");
		return 1;
	}

	if (!supported_here (scratch)) {
		if (failures > 0) {
			return 1;
		}
		g_print ("no extended attributes on %s, skipping\n", scratch);
		return 77;
	}

	check_round_trip (scratch);
	check_stale_attribute_is_refused (scratch);
	check_write_keeps_file_time (scratch);
	check_torn_write_is_refused (scratch);
	check_update_leaves_same (scratch);
	check_junk_is_refused (scratch);
	check_missing_file_stays_missing (scratch);
	check_long_value_is_refused (scratch);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return 1;
	}

	g_print ("OK\n");
	return 0;
}
