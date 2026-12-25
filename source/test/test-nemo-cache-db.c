/* The file cache store. The checks are on the rules layered on top of
 * sqlite: a file that changed stops
 * matching, a file that moved keeps what was known about it, storing twice
 * leaves one image behind, a checksum folds 2 records into one, and a file
 * nothing can draw is still a record, until the readers get better. Also that the window's thread never
 * waits on another copy holding the file. */

#include <config.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include <sqlite3.h>

#include <libnemo-private/nemo-cache-db.h>

#include "test-scratch.h"
#include "test-check.h"

#define SOURCE_BYTES 4096
#define SOURCE_MTIME ((gint64) 1700000000 * G_USEC_PER_SEC)

static GBytes *
fake_image (char fill, gsize len)
{
	char *buf = g_malloc (len);

	memset (buf, fill, len);

	return g_bytes_new_take (buf, len);
}

static NemoFileId
id_for (gint64 bytes, gint64 mtime, const guint8 *digest)
{
	NemoFileId id = { 0 };

	id.bytes = bytes;
	id.mtime = mtime;

	if (digest != NULL) {
		memcpy (id.digest, digest, sizeof (id.digest));
		id.has_digest = TRUE;
	}

	return id;
}

static NemoThumbnailRecord
record_for (int size)
{
	NemoThumbnailRecord rec = { 0 };

	rec.size   = size;
	rec.width  = size;
	rec.height = size;
	rec.format = NEMO_THUMBNAIL_FORMAT_JPEG;
	rec.stored = 1700000001;

	return rec;
}

/* Store one, read it back, and get the same bytes and the same numbers. */
static void
check_round_trip (NemoCacheDb *db)
{
	NemoFileId id = id_for (SOURCE_BYTES, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('a', 512);
	GBytes *back = NULL;

	check (nemo_cache_db_thumbnail_store (db, "file:///one.png", &id, &in, image));

	check (nemo_cache_db_thumbnail_lookup (db, "file:///one.png", &id, &out, &back));
	check (back != NULL && g_bytes_equal (back, image));
	check (out.size == 256);
	check (out.width == 256 && out.height == 256);
	check (out.format == NEMO_THUMBNAIL_FORMAT_JPEG);
	check (out.stored == 1700000001);

	g_bytes_unref (back);

	/* Asking without wanting the image is how the draw path finds out what
	 * size is stored before it decides to render a bigger one. */
	memset (&out, 0, sizeof (out));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///one.png", &id, &out, NULL));
	check (out.size == 256);
}

/* A file edited under the same name has to miss, or the old picture sticks. */
static void
check_stale_misses (NemoCacheDb *db)
{
	NemoFileId id = id_for (SOURCE_BYTES, SOURCE_MTIME, NULL);
	NemoFileId later = id_for (SOURCE_BYTES, SOURCE_MTIME + G_USEC_PER_SEC, NULL);
	NemoFileId bigger = id_for (SOURCE_BYTES + 1, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('b', 64);

	check (nemo_cache_db_thumbnail_store (db, "file:///edited.png", &id, &in, image));

	/* Same size, later mtime. */
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///edited.png", &later, &out, NULL));

	/* Same mtime, different size. Some editors keep the timestamp. */
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///edited.png", &bigger, &out, NULL));
}

/* A path nobody stored still hits when another path has a thumbnail of the
 * same contents. This is the whole point of splitting paths from contents. */
static void
check_moved_file_keeps_thumbnail (NemoCacheDb *db)
{
	NemoFileId id = id_for (11111, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (128);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('c', 128);
	GBytes *back = NULL;

	check (nemo_cache_db_thumbnail_store (db, "file:///before/pic.jpg", &id, &in, image));

	check (nemo_cache_db_thumbnail_lookup (db, "file:///after/pic.jpg", &id, &out, &back));
	check (back != NULL && g_bytes_equal (back, image));
	g_bytes_unref (back);

	/* The new path is linked now, so it hits on its own without the
	 * contents having to be searched for again. */
	check (nemo_cache_db_thumbnail_lookup (db, "file:///after/pic.jpg", &id, &out, NULL));

	/* And the old path still works - a copy has 2 live names. */
	check (nemo_cache_db_thumbnail_lookup (db, "file:///before/pic.jpg", &id, &out, NULL));
}

/* With a checksum, a file that moved AND was restamped is still recognized.
 * Size and mtime alone can't do that. */
static void
check_digest_finds_restamped_file (NemoCacheDb *db)
{
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	guint8 other[NEMO_CACHE_DIGEST_LEN];
	NemoFileId id, moved, wrong;
	NemoThumbnailRecord in = record_for (128);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('d', 96);

	memset (digest, 0x7e, sizeof (digest));
	memset (other, 0x01, sizeof (other));

	id    = id_for (22222, SOURCE_MTIME, digest);
	moved = id_for (22222, SOURCE_MTIME + 99 * G_USEC_PER_SEC, digest);
	wrong = id_for (22222, SOURCE_MTIME + 99 * G_USEC_PER_SEC, other);

	check (nemo_cache_db_thumbnail_store (db, "file:///stamped/a.jpg", &id, &in, image));

	/* Different mtime entirely, same contents. */
	check (nemo_cache_db_thumbnail_lookup (db, "file:///stamped/b.jpg", &moved, &out, NULL));

	/* A different checksum at the same size must not match. */
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///stamped/c.jpg", &wrong, &out, NULL));
}

/* Re-storing at a bigger size replaces the image rather than adding one, and
 * every path that pointed at the old one follows it across. */
static void
check_restore_replaces_and_keeps_paths (NemoCacheDb *db)
{
	NemoFileId id = id_for (33333, SOURCE_MTIME, NULL);
	NemoThumbnailRecord small = record_for (128);
	NemoThumbnailRecord big   = record_for (640);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) small_image = fake_image ('e', 64);
	g_autoptr (GBytes) big_image = fake_image ('f', 256);
	GBytes *back = NULL;
	gint64 before = 0, after = 0;

	check (nemo_cache_db_thumbnail_store (db, "file:///grow/one.jpg", &id, &small, small_image));

	/* A second name for the same contents, linked by the content lookup. */
	check (nemo_cache_db_thumbnail_lookup (db, "file:///grow/two.jpg", &id, &out, NULL));

	nemo_cache_db_usage (db, &before, NULL);

	check (nemo_cache_db_thumbnail_store (db, "file:///grow/one.jpg", &id, &big, big_image));

	nemo_cache_db_usage (db, &after, NULL);
	check (after == before);	/* replaced, not added */

	check (nemo_cache_db_thumbnail_lookup (db, "file:///grow/one.jpg", &id, &out, &back));
	check (out.size == 640);
	check (back != NULL && g_bytes_equal (back, big_image));
	g_bytes_unref (back);
	back = NULL;

	/* The other name didn't lose its row to the replacement. */
	memset (&out, 0, sizeof (out));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///grow/two.jpg", &id, &out, &back));
	check (out.size == 640);
	check (back != NULL && g_bytes_equal (back, big_image));
	g_bytes_unref (back);
}

/* What the replacement above has to protect is the draw history. A
 * lookup on its own recovers from a lost row, because the content search finds
 * the image again - so it looks fine until you ask how often the file has been
 * drawn and the count has gone back to zero. The pruning rules read exactly
 * that. */
static void
check_restore_keeps_draw_counts (NemoCacheDb *db)
{
	NemoFileId id = id_for (88888, SOURCE_MTIME, NULL);
	NemoThumbnailRecord small = record_for (128);
	NemoThumbnailRecord big   = record_for (640);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) small_image = fake_image ('k', 64);
	g_autoptr (GBytes) big_image = fake_image ('l', 128);
	gint64 renders = 0;
	int i;

	check (nemo_cache_db_thumbnail_store (db, "file:///hist/one.jpg", &id, &small, small_image));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///hist/two.jpg", &id, &out, NULL));

	for (i = 0; i < 3; i++)
		nemo_cache_db_note_render (db, "file:///hist/two.jpg");

	nemo_cache_db_flush (db);

	check (nemo_cache_db_thumbnail_stats (db, "file:///hist/two.jpg", &renders, NULL));
	check (renders == 3);

	/* Re-render the first name bigger. The history has to live. */
	check (nemo_cache_db_thumbnail_store (db, "file:///hist/one.jpg", &id, &big, big_image));

	renders = 0;
	check (nemo_cache_db_thumbnail_stats (db, "file:///hist/two.jpg", &renders, NULL));
	check (renders == 3);
}

/* A file nothing can draw is still a record, which is what a duplicate finder
 * would work from. Its checksum is written once and read back without the file
 * being touched again. */
static void
check_plain_file_is_recorded (NemoCacheDb *db)
{
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	guint8 back[NEMO_CACHE_DIGEST_LEN];
	NemoFileId id = id_for (99001, SOURCE_MTIME, NULL);
	NemoFileId with_digest;
	NemoThumbnailRecord out = { 0 };

	memset (digest, 0x33, sizeof (digest));
	with_digest = id_for (99001, SOURCE_MTIME, digest);

	check (nemo_cache_db_note_file (db, "file:///notes/plain.txt", &id));

	/* Recording a file stores no image. */
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///notes/plain.txt", &id, &out, NULL));
	check (!nemo_cache_db_thumbnail_stats (db, "file:///notes/plain.txt", NULL, NULL));

	/* No checksum yet, then one. */
	check (!nemo_cache_db_lookup_digest (db, "file:///notes/plain.txt",
					     99001, SOURCE_MTIME, back));

	check (nemo_cache_db_set_digest (db, "file:///notes/plain.txt", &with_digest));

	memset (back, 0, sizeof (back));
	check (nemo_cache_db_lookup_digest (db, "file:///notes/plain.txt",
					    99001, SOURCE_MTIME, back));
	check (memcmp (back, digest, sizeof (digest)) == 0);

	/* A file that changed under the name has no checksum any more. */
	check (!nemo_cache_db_lookup_digest (db, "file:///notes/plain.txt",
					     99001, SOURCE_MTIME + G_USEC_PER_SEC, back));

	/* A path nobody has recorded can still be given one. */
	check (nemo_cache_db_set_digest (db, "file:///notes/fresh.txt", &with_digest));
	check (nemo_cache_db_lookup_digest (db, "file:///notes/fresh.txt",
					    99001, SOURCE_MTIME, back));
}

/* Two copies of one file that nothing has checksummed look like 2 unrelated
 * files. Once both are checksummed they are one record, and everything hanging
 * off the record that goes has to come across to the one that stays. That's
 * its image, and every other name for it. */
static void
check_digest_folds_records (NemoCacheDb *db)
{
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	NemoFileId plain = id_for (99002, SOURCE_MTIME, NULL);
	NemoFileId drawn = id_for (99002, SOURCE_MTIME + 5 * G_USEC_PER_SEC, NULL);
	NemoFileId plain_d, drawn_d;
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('m', 200);
	gint64 before = 0, after = 0;

	memset (digest, 0x44, sizeof (digest));
	plain_d = id_for (99002, SOURCE_MTIME, digest);
	drawn_d = id_for (99002, SOURCE_MTIME + 5 * G_USEC_PER_SEC, digest);

	/* One copy with nothing but a record, one with an image and 2 names. */
	check (nemo_cache_db_note_file (db, "file:///dup/a.jpg", &plain));
	check (nemo_cache_db_thumbnail_store (db, "file:///dup/b.jpg", &drawn, &in, image));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///dup/c.jpg", &drawn, &out, NULL));

	/* Same size, different timestamps, so nothing connects them yet. */
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///dup/a.jpg", &plain, &out, NULL));

	nemo_cache_db_usage (db, &before, NULL);

	check (nemo_cache_db_set_digest (db, "file:///dup/a.jpg", &plain_d));
	check (nemo_cache_db_set_digest (db, "file:///dup/b.jpg", &drawn_d));

	/* c.jpg was never named in either call, so its row only survives if the fold moved it across. Its draw stats are the way to ask, since a thumbnail lookup would put a missing row back and hide it. c.jpg was linked by size and time alone, so it has no checksum to read back (2026112815520014). */
	{
		guint8 back[NEMO_CACHE_DIGEST_LEN];

		check (nemo_cache_db_thumbnail_stats (db, "file:///dup/c.jpg", NULL, NULL));
		check (!nemo_cache_db_lookup_digest (db, "file:///dup/c.jpg", 99002,
						     SOURCE_MTIME + 5 * G_USEC_PER_SEC, back));
	}

	/* The record that stays is a.jpg's, the one that had no image. Both of
	 * these go through the checksum, so they only hit if the image
	 * moved onto it. */
	memset (&out, 0, sizeof (out));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///dup/a.jpg", &plain_d, &out, NULL));
	check (out.size == 256);
	check (nemo_cache_db_thumbnail_lookup (db, "file:///dup/c.jpg", &drawn_d, &out, NULL));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///dup/b.jpg", &drawn_d, &out, NULL));

	/* Moved, not copied. */
	nemo_cache_db_usage (db, &after, NULL);
	check (after == before);
}

/* A checksum paired with the size from before an edit. The contents are the
 * same whatever size the record says, so the next store of them, under this
 * name or any other, has to find that record and put the size right. It used
 * to be refused, since only the checksum is unique and the lookup wanted
 * both. */
static void
check_late_checksum (NemoCacheDb *db)
{
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	guint8 back[NEMO_CACHE_DIGEST_LEN];
	NemoFileId stale, fresh, copy, fresh_plain;
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('p', 96);
	gint64 before = 0, after = 0;

	memset (digest, 0x3c, sizeof (digest));
	stale = id_for (1000, SOURCE_MTIME, digest);
	fresh = id_for (1200, SOURCE_MTIME + 7 * G_USEC_PER_SEC, digest);
	copy = id_for (1200, SOURCE_MTIME + 9 * G_USEC_PER_SEC, digest);
	fresh_plain = id_for (1200, SOURCE_MTIME + 7 * G_USEC_PER_SEC, NULL);

	check (nemo_cache_db_thumbnail_store (db, "file:///late/photo.jpg", &stale, &in, image));
	nemo_cache_db_usage (db, &before, NULL);

	check (nemo_cache_db_thumbnail_store (db, "file:///late/photo.jpg", &fresh, &in, image));
	check (nemo_cache_db_thumbnail_store (db, "file:///late/copy.jpg", &copy, &in, image));

	/* Read without a lookup, which would link a missing row back in. */
	check (nemo_cache_db_lookup_digest (db, "file:///late/photo.jpg", 1200,
					    SOURCE_MTIME + 7 * G_USEC_PER_SEC, back));
	check (memcmp (back, digest, sizeof (digest)) == 0);
	check (nemo_cache_db_lookup_digest (db, "file:///late/copy.jpg", 1200,
					    SOURCE_MTIME + 9 * G_USEC_PER_SEC, back));
	check (!nemo_cache_db_lookup_digest (db, "file:///late/photo.jpg", 1000, SOURCE_MTIME, back));
	check (nemo_cache_db_thumbnail_stats (db, "file:///late/copy.jpg", NULL, NULL));

	/* One record and one image for the one set of contents. */
	nemo_cache_db_usage (db, &after, NULL);
	check (after == before);

	/* A draw that has no checksum goes by size and time, so the size on the
	 * record has to be the new one. */
	check (nemo_cache_db_thumbnail_lookup (db, "file:///late/photo.jpg", &fresh_plain, &out, NULL));
	check (out.size == 256);
}

/* The main file and its journal together, which is what the disk is paying. */
static gint64
on_disk (void)
{
	g_autofree char *path = nemo_cache_db_path ();
	g_autofree char *wal = g_strconcat (path, "-wal", NULL);
	GStatBuf info;
	gint64 total = 0;

	if (g_stat (path, &info) == 0)
		total += info.st_size;
	if (g_stat (wal, &info) == 0)
		total += info.st_size;

	return total;
}

/* Emptying empties all of it, the disk space included, and the store still works
 * afterwards. The space is the part somebody pressing the button can see: in
 * WAL mode a VACUUM writes the whole new file into the journal, so without a
 * checkpoint after it the total on disk went up. */
static void
check_empty (NemoCacheDb *db)
{
	g_autoptr (GBytes) big = fake_image ('h', 512 * 1024);
	NemoFileId big_id = id_for (44445, SOURCE_MTIME, NULL);
	NemoThumbnailRecord big_in = record_for (256);
	NemoFileId id = id_for (44444, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('g', 1024);
	gint64 rows = 0, bytes = 0;

	check (nemo_cache_db_thumbnail_store (db, "file:///gone.png", &id, &in, image));

	nemo_cache_db_usage (db, &rows, &bytes);
	check (rows > 0);
	check (bytes >= 1024);

	check (nemo_cache_db_thumbnail_store (db, "file:///big.png", &big_id, &big_in, big));
	check (on_disk () > 512 * 1024);

	check (nemo_cache_db_empty (db));

	nemo_cache_db_usage (db, &rows, &bytes);
	check (rows == 0);
	check (bytes == 0);
	check (on_disk () < 256 * 1024);

	check (!nemo_cache_db_thumbnail_lookup (db, "file:///gone.png", &id, &out, NULL));

	check (nemo_cache_db_thumbnail_store (db, "file:///gone.png", &id, &in, image));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///gone.png", &id, &out, NULL));
	check (nemo_cache_db_empty (db));
}

/* Counting a draw must not lose the thumbnail, whether the count is still in
 * memory or has been written out. */
static void
check_note_render (NemoCacheDb *db)
{
	NemoFileId id = id_for (55555, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('h', 32);
	gint64 renders = 0, rendered = 0;
	int i;

	check (nemo_cache_db_thumbnail_store (db, "file:///drawn.png", &id, &in, image));

	for (i = 0; i < 5; i++)
		nemo_cache_db_note_render (db, "file:///drawn.png");

	check (nemo_cache_db_thumbnail_lookup (db, "file:///drawn.png", &id, &out, NULL));

	/* Counts are batched, so nothing is written until the flush. */
	check (nemo_cache_db_thumbnail_stats (db, "file:///drawn.png", &renders, &rendered));
	check (renders == 0);

	nemo_cache_db_flush (db);

	check (nemo_cache_db_thumbnail_stats (db, "file:///drawn.png", &renders, &rendered));
	check (renders == 5);
	check (rendered > 0);

	/* A uri with no row of its own is counted and thrown away at the flush,
	 * rather than being an error at the call. */
	nemo_cache_db_note_render (db, "file:///never-stored.png");
	nemo_cache_db_flush (db);
	check (!nemo_cache_db_thumbnail_stats (db, "file:///never-stored.png", NULL, NULL));
}

/* Another copy holding the file, as a prune does, for this long. */
#define HOLD_MS 1500

/* The most one call on the window's thread may take meanwhile. Waiting on the
 * other copy would take most of HOLD_MS. */
#define WINDOW_WAIT_MS 300

typedef struct {
	NemoCacheDb *db;
	const char  *uri;
	NemoFileId   id;
	gboolean     stored;
} Storer;

static gpointer
store_in_thread (gpointer data)
{
	Storer *storer = data;
	NemoThumbnailRecord in = record_for (256);
	g_autoptr (GBytes) image = fake_image ('w', 64);

	storer->stored = nemo_cache_db_thumbnail_store (storer->db, storer->uri, &storer->id,
							&in, image);

	return NULL;
}

/* A thumbnail thread waits on the other copy holding the store's lock, while
 * the window counts a full batch of draws and asks for a refresh. None of
 * that may wait. Once the other copy lets go, all of it is written. */
static void
check_window_never_waits (NemoCacheDb *db)
{
	NemoFileId drawn_id = id_for (77001, SOURCE_MTIME, NULL);
	NemoFileId gone_id = id_for (77002, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('v', 64);
	Storer storer = { db, "file:///wait/new.png", id_for (77003, SOURCE_MTIME, NULL), FALSE };
	struct sqlite3 *other;
	GThread *thread;
	gint64 held, t0, worst = 0, renders = 0;
	int i;

	check (nemo_cache_db_thumbnail_store (db, "file:///wait/drawn.png", &drawn_id, &in, image));
	check (nemo_cache_db_thumbnail_store (db, "file:///wait/gone.png", &gone_id, &in, image));

	other = nemo_cache_db_open_another ();
	check (other != NULL);
	if (other == NULL)
		return;
	check (sqlite3_exec (other, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK);
	held = g_get_monotonic_time ();

	thread = g_thread_new ("store", store_in_thread, &storer);
	g_usleep (100 * 1000);

	for (i = 0; i < 300; i++) {
		g_autofree char *uri = g_strdup_printf ("file:///wait/%d.png", i);

		t0 = g_get_monotonic_time ();
		nemo_cache_db_note_render (db, i == 0 ? "file:///wait/drawn.png" : uri);
		worst = MAX (worst, g_get_monotonic_time () - t0);
	}

	t0 = g_get_monotonic_time ();
	nemo_cache_db_thumbnail_forget_later ("file:///wait/gone.png");
	worst = MAX (worst, g_get_monotonic_time () - t0);

	if (worst >= WINDOW_WAIT_MS * 1000)
		g_printerr ("the window waited %.0f ms on the file cache\n", worst / 1000.0);
	/* a sanitizer build on a busy box can stall one call that long with nothing waiting */
	check (!TEST_TIME_BARS_HOLD || worst < WINDOW_WAIT_MS * 1000);

	while (g_get_monotonic_time () - held < HOLD_MS * 1000)
		g_usleep (10 * 1000);
	sqlite3_exec (other, "ROLLBACK", NULL, NULL, NULL);
	sqlite3_close (other);

	g_thread_join (thread);
	check (storer.stored);

	nemo_cache_db_flush (db);
	check (nemo_cache_db_thumbnail_stats (db, "file:///wait/drawn.png", &renders, NULL));
	check (renders == 1);
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///wait/gone.png", &gone_id, &out, NULL));
}

/* Draw counts go out on their own after the wait, with nothing running the
 * window's main loop. A slow box can let the wait run out between the notes,
 * which writes them in 2 goes, so this waits for the total. */
static void
check_draws_written_off_window (NemoCacheDb *db)
{
	NemoFileId id = id_for (77101, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	g_autoptr (GBytes) image = fake_image ('u', 64);
	gint64 renders = 0, give_up;
	int i;

	nemo_cache_db_set_draw_wait (200);

	check (nemo_cache_db_thumbnail_store (db, "file:///timed/one.png", &id, &in, image));
	for (i = 0; i < 3; i++)
		nemo_cache_db_note_render (db, "file:///timed/one.png");

	give_up = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;
	do {
		g_usleep (50 * 1000);
		nemo_cache_db_thumbnail_stats (db, "file:///timed/one.png", &renders, NULL);
	} while (renders < 3 && g_get_monotonic_time () < give_up);

	check (renders == 3);

	nemo_cache_db_set_draw_wait (30 * 1000);
}

/* A refresh queued by the window is never read back past, even when the
 * writer hasn't got to it yet. */
static void
check_forget_later_in_order (NemoCacheDb *db)
{
	NemoThumbnailRecord in = record_for (128);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('t', 32);
	int i, seen = 0;

	for (i = 0; i < 200; i++) {
		g_autofree char *uri = g_strdup_printf ("file:///order/%d.png", i);
		NemoFileId id = id_for (78000 + i, SOURCE_MTIME, NULL);

		check (nemo_cache_db_thumbnail_store (db, uri, &id, &in, image));
		nemo_cache_db_thumbnail_forget_later (uri);
		if (nemo_cache_db_thumbnail_lookup (db, uri, &id, &out, NULL))
			seen++;
	}

	if (seen > 0)
		g_printerr ("%d of 200 refreshed thumbnails read back\n", seen);
	check (seen == 0);
}

/* A damaged file is rebuilt at open rather than taking the cache down. */
static void
check_corrupt_file_is_rebuilt (void)
{
	g_autofree char *path = NULL;
	NemoCacheDb *db;
	NemoFileId id = id_for (66666, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('i', 48);

	path = nemo_cache_db_path ();
	check (path != NULL);

	nemo_cache_db_close ();

	/* Not a database at all. sqlite notices at the first read. */
	check (g_file_set_contents (path, "this is not a database", -1, NULL));

	db = nemo_cache_db_get ();
	check (db != NULL);
	check (nemo_cache_db_thumbnail_store (db, "file:///after-wipe.png", &id, &in, image));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///after-wipe.png", &id, &out, NULL));
}

/* A damaged page deep in the file doesn't stop it opening. The read that runs into one leaves the marker, so the next launch starts over. */
static void
check_damage_seen_by_read (void)
{
	g_autofree char *path = nemo_cache_db_path ();
	g_autofree char *marker = g_strconcat (path, ".damaged", NULL);
	g_autoptr (GBytes) image = fake_image ('q', 32 * 1024);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	NemoCacheDb *db = nemo_cache_db_get ();
	GStatBuf info;
	FILE *fp;
	char junk[4096];
	long at;
	int i;

	for (i = 0; i < 20; i++) {
		g_autofree char *uri = g_strdup_printf ("file:///damage/%02d.jpg", i);
		NemoFileId id = id_for (4000 + i, SOURCE_MTIME, NULL);

		check (nemo_cache_db_thumbnail_store (db, uri, &id, &in, image));
	}
	nemo_cache_db_close ();

	/* The back half is thumbnails, away from the pages the tables start on. */
	check (g_stat (path, &info) == 0);
	memset (junk, 0x5a, sizeof (junk));
	fp = g_fopen (path, "r+b");
	check (fp != NULL);
	if (fp == NULL)
		return;
	for (at = (long) info.st_size / 2; at + (long) sizeof (junk) < (long) info.st_size; at += 3 * (long) sizeof (junk)) {
		check (fseek (fp, at, SEEK_SET) == 0);
		check (fwrite (junk, 1, sizeof (junk), fp) == sizeof (junk));
	}
	fclose (fp);

	db = nemo_cache_db_get ();
	check (db != NULL);
	check (!g_file_test (marker, G_FILE_TEST_EXISTS));
	for (i = 0; i < 20; i++) {
		g_autofree char *uri = g_strdup_printf ("file:///damage/%02d.jpg", i);
		NemoFileId id = id_for (4000 + i, SOURCE_MTIME, NULL);

		nemo_cache_db_thumbnail_lookup (db, uri, &id, &out, NULL);
	}
	check (g_file_test (marker, G_FILE_TEST_EXISTS));
	nemo_cache_db_close ();

	db = nemo_cache_db_get ();
	check (db != NULL);
	check (!g_file_test (marker, G_FILE_TEST_EXISTS));
}

/* A file some other version of the schema wrote is thrown away the same way,
 * since nothing in here can't be worked out again. */
static void
check_wrong_version_is_rebuilt (void)
{
	g_autofree char *path = nemo_cache_db_path ();
	g_autofree char *before = NULL;
	NemoCacheDb *db;
	NemoFileId id = id_for (67777, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('n', 48);
	gsize len = 0;
	FILE *fp;
	/* The schema version is at offset 60 of the file header, 4 bytes
	 * big endian. SQLite's format has said so since 3.0. */
	const unsigned char bogus[4] = { 0, 0, 0, 99 };

	check (path != NULL);

	db = nemo_cache_db_get ();
	check (db != NULL);
	check (nemo_cache_db_thumbnail_store (db, "file:///old-schema.png", &id, &in, image));
	nemo_cache_db_close ();

	check (g_file_get_contents (path, &before, &len, NULL));
	check (len > 64);

	fp = g_fopen (path, "r+b");
	check (fp != NULL);
	if (fp == NULL)
		return;
	check (fseek (fp, 60, SEEK_SET) == 0);
	check (fwrite (bogus, 1, sizeof (bogus), fp) == sizeof (bogus));
	fclose (fp);

	db = nemo_cache_db_get ();
	check (db != NULL);

	/* Started over, so what was in it is gone and it still works. */
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///old-schema.png", &id, &out, NULL));
	check (nemo_cache_db_thumbnail_store (db, "file:///old-schema.png", &id, &in, image));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///old-schema.png", &id, &out, NULL));
}

/* Two connections at once, which is what several windows are. The
 * second one has to see what the first wrote and be able to write itself. */
static void
check_second_process_sees_writes (void)
{
	NemoCacheDb *db = nemo_cache_db_get ();
	NemoFileId id = id_for (77777, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('j', 80);
	g_autofree char *path = nemo_cache_db_path ();
	g_autofree char *quoted = NULL;
	g_autofree char *out_text = NULL;
	int status = 0;

	check (db != NULL);
	check (nemo_cache_db_thumbnail_store (db, "file:///shared.png", &id, &in, image));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///shared.png", &id, &out, NULL));

	{
		g_autofree char *tool = g_find_program_in_path ("sqlite3");

		if (tool == NULL) {
			g_print ("no sqlite3 command, skipping the second-reader check\n");
			return;
		}
	}

	/* A separate process, reading through its own connection while ours is
	 * still open in WAL mode. */
	quoted = g_shell_quote (path);
	{
		g_autofree char *cmd = g_strdup_printf (
			"sqlite3 %s \"SELECT COUNT(*) FROM paths WHERE uri = 'file:///shared.png'\"",
			quoted);

		if (!g_spawn_command_line_sync (cmd, &out_text, NULL, &status, NULL)) {
			g_print ("could not run sqlite3, skipping the second-reader check\n");
			return;
		}
	}

	check (status == 0);
	check (out_text != NULL && g_ascii_strtoll (out_text, NULL, 10) == 1);
}

/* sqlite's own file layer with one change: while armed, a read of the schema
 * version fails as busy. sqlite hands every PRAGMA to the file layer first,
 * and a failure there is what the read comes back with. */
static sqlite3_vfs                busy_vfs;
static sqlite3_vfs               *real_vfs;
static sqlite3_io_methods         busy_methods;
static const sqlite3_io_methods  *real_methods;
static gint                       version_busy;

static int
busy_file_control (sqlite3_file *file, int op, void *arg)
{
	char **words = arg;

	if (op == SQLITE_FCNTL_PRAGMA && g_atomic_int_get (&version_busy)
	    && g_ascii_strcasecmp (words[1], "user_version") == 0 && words[2] == NULL)
		return SQLITE_BUSY;

	return real_methods->xFileControl (file, op, arg);
}

static int
busy_open (sqlite3_vfs *vfs, const char *name, sqlite3_file *file, int flags, int *out_flags)
{
	int rc = real_vfs->xOpen (real_vfs, name, file, flags, out_flags);

	(void) vfs;

	if (rc != SQLITE_OK || !(flags & SQLITE_OPEN_MAIN_DB) || file->pMethods == NULL)
		return rc;

	if (real_methods == NULL) {
		real_methods = file->pMethods;
		busy_methods = *real_methods;
		busy_methods.xFileControl = busy_file_control;
	}
	if (file->pMethods == real_methods)
		file->pMethods = &busy_methods;

	return rc;
}

/* A version that couldn't be read isn't a version from somewhere else. The
 * file has to stay as it is, since other copies may have it open, and this
 * copy runs with no cache. */
static void
check_unread_version_keeps_file (void)
{
	NemoCacheDb *db;
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	guint8 back[NEMO_CACHE_DIGEST_LEN];
	NemoFileId id;

	memset (digest, 0x5c, sizeof (digest));
	id = id_for (68888, SOURCE_MTIME, digest);

	db = nemo_cache_db_get ();
	check (db != NULL);
	check (nemo_cache_db_set_digest (db, "file:///busy/kept.txt", &id));
	nemo_cache_db_close ();

	real_vfs = sqlite3_vfs_find (NULL);
	check (real_vfs != NULL);
	if (real_vfs == NULL)
		return;
	busy_vfs = *real_vfs;
	busy_vfs.zName = "busy-version";
	busy_vfs.xOpen = busy_open;
	check (sqlite3_vfs_register (&busy_vfs, 1) == SQLITE_OK);

	g_atomic_int_set (&version_busy, TRUE);
	db = nemo_cache_db_get ();
	check (db == NULL);
	g_atomic_int_set (&version_busy, FALSE);
	nemo_cache_db_close ();

	/* Not a lookup, which would put the row back. */
	memset (back, 0, sizeof (back));
	db = nemo_cache_db_get ();
	check (db != NULL);
	check (nemo_cache_db_lookup_digest (db, "file:///busy/kept.txt", 68888, SOURCE_MTIME, back));
	check (memcmp (back, digest, sizeof (digest)) == 0);

	sqlite3_vfs_unregister (&busy_vfs);
	nemo_cache_db_close ();
}

/* A render that failed is stored with no image, so the next run knows not to
 * try again, and a later good one replaces it. */
static void
check_failure_record (NemoCacheDb *db)
{
	NemoFileId id = id_for (777, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('f', 32);
	GBytes *back = NULL;

	check (nemo_cache_db_thumbnail_store (db, "file:///broken.png", &id, &in, NULL));

	check (nemo_cache_db_thumbnail_lookup (db, "file:///broken.png", &id, &out, &back));
	check (out.width == 0 && out.height == NEMO_THUMBNAIL_FAIL_GEN);
	check (back == NULL);

	check (nemo_cache_db_thumbnail_store (db, "file:///broken.png", &id, &in, image));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///broken.png", &id, &out, &back));
	check (out.width == 256);
	check (back != NULL && g_bytes_equal (back, image));

	g_clear_pointer (&back, g_bytes_unref);
}

/* A failure stored before the readers last got better misses, so the file is tried once more, and the new failure sticks. */
static void
check_old_failure_retried (NemoCacheDb *db)
{
	NemoFileId id = id_for (778, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autofree char *sql = g_strdup_printf ("UPDATE thumbnails SET height = %d WHERE file_id = (SELECT file_id FROM paths WHERE uri = 'file:///webp-named-jpg.jpg')", NEMO_THUMBNAIL_FAIL_GEN - 1);
	struct sqlite3 *other;

	check (nemo_cache_db_thumbnail_store (db, "file:///webp-named-jpg.jpg", &id, &in, NULL));
	nemo_cache_db_flush (db);

	other = nemo_cache_db_open_another ();
	check (other != NULL);
	if (other == NULL)
		return;
	check (sqlite3_exec (other, sql, NULL, NULL, NULL) == SQLITE_OK);
	check (sqlite3_changes (other) == 1);
	sqlite3_close (other);

	check (!nemo_cache_db_thumbnail_lookup (db, "file:///webp-named-jpg.jpg", &id, &out, NULL));

	check (nemo_cache_db_thumbnail_store (db, "file:///webp-named-jpg.jpg", &id, &in, NULL));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///webp-named-jpg.jpg", &id, &out, NULL));
	check (out.width == 0 && out.height == NEMO_THUMBNAIL_FAIL_GEN);
}

/* A refresh drops the picture and keeps the record of the file. */
static void
check_forget (NemoCacheDb *db)
{
	NemoFileId id = id_for (888, SOURCE_MTIME, NULL);
	NemoThumbnailRecord in = record_for (128);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('g', 32);
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	NemoFileId with_digest;

	memset (digest, 0x5a, sizeof (digest));
	with_digest = id_for (888, SOURCE_MTIME, digest);

	check (nemo_cache_db_thumbnail_store (db, "file:///refresh.png", &with_digest, &in, image));
	check (nemo_cache_db_thumbnail_forget (db, "file:///refresh.png"));

	check (!nemo_cache_db_thumbnail_lookup (db, "file:///refresh.png", &id, &out, NULL));
	check (nemo_cache_db_lookup_digest (db, "file:///refresh.png", 888, SOURCE_MTIME, digest));
}

/* Same size and time is only a guess that 2 names are one file. A draw with no checksum may show the other's picture, but nothing after it may take the guess as fact: not the checksum read back for that name, not a store under it, and not a refresh of it (2026112815520014). */
static void
check_guess_stays_a_guess (NemoCacheDb *db)
{
	guint8 da[NEMO_CACHE_DIGEST_LEN], db_[NEMO_CACHE_DIGEST_LEN], dd[NEMO_CACHE_DIGEST_LEN];
	guint8 back[NEMO_CACHE_DIGEST_LEN];
	NemoFileId plain = id_for (5150, SOURCE_MTIME, NULL);
	NemoFileId a_d, b_d, d_plain, e_d, f_plain;
	NemoThumbnailRecord in = record_for (128);
	NemoThumbnailRecord big = record_for (512);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image_a = fake_image ('A', 40);
	g_autoptr (GBytes) image_b = fake_image ('B', 40);
	g_autoptr (GBytes) image_b_big = fake_image ('b', 80);
	g_autoptr (GBytes) image_d = fake_image ('D', 40);
	g_autoptr (GBytes) image_f = fake_image ('F', 40);
	g_autoptr (GBytes) image_g = fake_image ('G', 40);
	GBytes *got = NULL;

	memset (da, 0xa1, sizeof (da));
	memset (db_, 0xb2, sizeof (db_));
	memset (dd, 0xd4, sizeof (dd));
	a_d = id_for (5150, SOURCE_MTIME, da);
	b_d = id_for (5150, SOURCE_MTIME, db_);

	check (nemo_cache_db_thumbnail_store (db, "file:///guess/a.bmp", &a_d, &in, image_a));

	/* The draw path's guess, as decided. */
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/b.bmp", &plain, &out, &got));
	check (got != NULL && g_bytes_equal (got, image_a));
	g_clear_pointer (&got, g_bytes_unref);

	/* b's checksum was never taken, so there is none to read back. */
	check (!nemo_cache_db_lookup_digest (db, "file:///guess/b.bmp", 5150, SOURCE_MTIME, back));

	/* With its own checksum in hand, b isn't a's. */
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///guess/b.bmp", &b_d, &out, NULL));

	/* b drawn from its own pixels, then zoomed, leaves a's picture alone. */
	check (nemo_cache_db_thumbnail_store (db, "file:///guess/b.bmp", &b_d, &in, image_b));
	check (nemo_cache_db_thumbnail_store (db, "file:///guess/b.bmp", &b_d, &big, image_b_big));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/a.bmp", &a_d, &out, &got));
	check (got != NULL && g_bytes_equal (got, image_a));
	g_clear_pointer (&got, g_bytes_unref);
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/a.bmp", &plain, &out, &got));
	check (got != NULL && g_bytes_equal (got, image_a));
	g_clear_pointer (&got, g_bytes_unref);
	check (nemo_cache_db_lookup_digest (db, "file:///guess/a.bmp", 5150, SOURCE_MTIME, back));
	check (memcmp (back, da, sizeof (da)) == 0);

	/* And b now has its own, with or without the checksum. */
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/b.bmp", &plain, &out, &got));
	check (got != NULL && g_bytes_equal (got, image_b_big));
	g_clear_pointer (&got, g_bytes_unref);
	check (nemo_cache_db_lookup_digest (db, "file:///guess/b.bmp", 5150, SOURCE_MTIME, back));
	check (memcmp (back, db_, sizeof (db_)) == 0);

	/* A refresh of a guessed name drops the guess, not the picture it borrowed. */
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/c.bmp", &plain, &out, NULL));
	check (nemo_cache_db_thumbnail_forget (db, "file:///guess/c.bmp"));
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///guess/c.bmp", &plain, &out, NULL));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/a.bmp", &a_d, &out, NULL));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/b.bmp", &b_d, &out, NULL));

	/* A record with no checksum isn't adopted by one that has its own. */
	d_plain = id_for (5151, SOURCE_MTIME, NULL);
	e_d = id_for (5151, SOURCE_MTIME, dd);
	check (nemo_cache_db_thumbnail_store (db, "file:///guess/d.bmp", &d_plain, &in, image_d));
	check (!nemo_cache_db_thumbnail_lookup (db, "file:///guess/e.bmp", &e_d, &out, NULL));
	check (nemo_cache_db_thumbnail_store (db, "file:///guess/e.bmp", &e_d, &in, image_b));
	check (!nemo_cache_db_lookup_digest (db, "file:///guess/d.bmp", 5151, SOURCE_MTIME, back));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/d.bmp", &d_plain, &out, &got));
	check (got != NULL && g_bytes_equal (got, image_d));
	g_clear_pointer (&got, g_bytes_unref);

	/* Nor is one stored with no checksum on either side. */
	f_plain = id_for (5152, SOURCE_MTIME, NULL);
	check (nemo_cache_db_thumbnail_store (db, "file:///guess/f.bmp", &f_plain, &in, image_f));
	check (nemo_cache_db_thumbnail_store (db, "file:///guess/g.bmp", &f_plain, &in, image_g));
	check (nemo_cache_db_thumbnail_lookup (db, "file:///guess/f.bmp", &f_plain, &out, &got));
	check (got != NULL && g_bytes_equal (got, image_f));
	g_clear_pointer (&got, g_bytes_unref);
}

/* Changes another connection has committed, as sqlite counts them for this one. */
static gint64
data_version (sqlite3 *handle)
{
	sqlite3_stmt *stmt = NULL;
	gint64        version = -1;

	if (sqlite3_prepare_v2 (handle, "PRAGMA data_version", -1, &stmt, NULL) == SQLITE_OK && sqlite3_step (stmt) == SQLITE_ROW)
		version = sqlite3_column_int64 (stmt, 0);
	sqlite3_finalize (stmt);

	return version;
}

/* A lookup by checksum under the name it was stored under is a read. Under a
 * new name it points the name at the record, once. */
static void
check_digest_lookup_reads (NemoCacheDb *db)
{
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	NemoFileId id;
	NemoThumbnailRecord in = record_for (128);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('h', 48);
	sqlite3 *other;
	gint64 before;
	int i;

	memset (digest, 0x3c, sizeof (digest));
	id = id_for (4321, SOURCE_MTIME, digest);

	check (nemo_cache_db_thumbnail_store (db, "file:///reads/a.jpg", &id, &in, image));

	other = nemo_cache_db_open_another ();
	check (other != NULL);
	if (other == NULL)
		return;

	before = data_version (other);
	for (i = 0; i < 20; i++)
		check (nemo_cache_db_thumbnail_lookup (db, "file:///reads/a.jpg", &id, &out, NULL));
	check (data_version (other) == before);

	check (nemo_cache_db_thumbnail_lookup (db, "file:///reads/b.jpg", &id, &out, NULL));
	check (data_version (other) != before);
	before = data_version (other);
	check (nemo_cache_db_thumbnail_lookup (db, "file:///reads/b.jpg", &id, &out, NULL));
	check (data_version (other) == before);

	sqlite3_close (other);
}

/* A read left open by any of the calls before it would stop the VACUUM in the first, and the journal's fold in the second, and neither says so. Last, since no writer starts after the quit. */
static void
check_nothing_left_open (void)
{
	guint8 digest[NEMO_CACHE_DIGEST_LEN];
	guint8 back[NEMO_CACHE_DIGEST_LEN];
	NemoCacheDb *db = nemo_cache_db_get ();
	NemoFileId plain = id_for (6161, SOURCE_MTIME, NULL);
	NemoFileId with_digest;
	NemoThumbnailRecord in = record_for (256);
	NemoThumbnailRecord out = { 0 };
	g_autoptr (GBytes) image = fake_image ('z', 512 * 1024);
	g_autofree char *path = nemo_cache_db_path ();
	g_autofree char *wal = g_strconcat (path, "-wal", NULL);
	const char *uri = "file:///open/a.jpg";
	const char *borrower = "file:///open/b.jpg";
	GStatBuf info;
	int round;

	memset (digest, 0x61, sizeof (digest));
	with_digest = id_for (6161, SOURCE_MTIME, digest);
	check (db != NULL);

	for (round = 0; round < 2; round++) {
		check (nemo_cache_db_thumbnail_store (db, uri, &plain, &in, image));
		check (nemo_cache_db_thumbnail_lookup (db, uri, &plain, &out, NULL));
		check (nemo_cache_db_thumbnail_lookup (db, borrower, &plain, &out, NULL));
		check (nemo_cache_db_thumbnail_forget (db, borrower));
		check (nemo_cache_db_set_digest (db, uri, &with_digest));
		check (nemo_cache_db_lookup_digest (db, uri, 6161, SOURCE_MTIME, back));
		check (nemo_cache_db_thumbnail_lookup (db, uri, &with_digest, &out, NULL));
		nemo_cache_db_note_render (db, uri);
		nemo_cache_db_flush (db);
		check (nemo_cache_db_thumbnail_stats (db, uri, NULL, NULL));

		check (nemo_cache_db_empty (db));
		check (on_disk () < 200 * 1024);
	}

	check (nemo_cache_db_thumbnail_store (db, uri, &plain, &in, image));
	check (nemo_cache_db_thumbnail_lookup (db, uri, &plain, &out, NULL));
	check (g_stat (wal, &info) == 0 && info.st_size > 0);
	nemo_cache_db_quit ();
	check (g_stat (wal, &info) == 0 && info.st_size == 0);
}

int
main (int argc, char *argv[])
{
	g_autofree char *scratch = NULL;
	NemoCacheDb *db;

	(void) argc;
	(void) argv;

	/* Before anything reads a cache root, since that path is cached. */
	scratch = test_scratch_config_home ("nemo-cachedb-XXXXXX");
	db = nemo_cache_db_get ();
	/* a fresh scratch dir, so a store that won't open is the fault, not the box */
	if (db == NULL) {
		g_printerr ("FAIL: couldn't open a file cache in %s\n", scratch);
		return EXIT_FAILURE;
	}

	check_round_trip (db);
	check_stale_misses (db);
	check_moved_file_keeps_thumbnail (db);
	check_digest_finds_restamped_file (db);
	check_restore_replaces_and_keeps_paths (db);
	check_restore_keeps_draw_counts (db);
	check_plain_file_is_recorded (db);
	check_digest_folds_records (db);
	check_late_checksum (db);
	check_empty (db);
	check_note_render (db);
	check_failure_record (db);
	check_old_failure_retried (db);
	check_forget (db);
	check_guess_stays_a_guess (db);
	check_digest_lookup_reads (db);
	check_window_never_waits (db);
	check_draws_written_off_window (db);
	check_forget_later_in_order (db);

	check_corrupt_file_is_rebuilt ();
	check_damage_seen_by_read ();
	check_wrong_version_is_rebuilt ();
	check_second_process_sees_writes ();
	check_unread_version_keeps_file ();
	check_nothing_left_open ();

	nemo_cache_db_close ();

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return 1;
	}

	g_print ("OK\n");
	return 0;
}
