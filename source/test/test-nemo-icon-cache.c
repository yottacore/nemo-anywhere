/* The icon cache lets an entry go once nobody has asked for it in 30 s, keeps
 * under a byte cap, and doesn't take keys that can never hit again. Every zoom
 * size is a new key, so without these a sweep across the slider kept hundreds
 * of MB until the window closed. */

#include <config.h>

#include <gtk/gtk.h>

#include <libnemo-private/nemo-icon-info.h>
#include "test-check.h"

#define SEC G_USEC_PER_SEC

static int freed;

static void
gone (G_GNUC_UNUSED gpointer data, G_GNUC_UNUSED GObject *where)
{
	freed++;
}

/* Looks up and drops at once, as a view does with what it draws. Returns
 * whether the pixbuf was there to watch. */
static gboolean
draw_and_drop (const char *name, int size)
{
	NemoIconInfo *info = nemo_icon_info_lookup_from_name (name, size, 1);
	GdkPixbuf *pixbuf = nemo_icon_info_get_pixbuf_nodefault (info);

	nemo_icon_info_unref (info);
	if (pixbuf == NULL) {
		return FALSE;
	}

	g_object_weak_ref (G_OBJECT (pixbuf), gone, NULL);
	g_object_unref (pixbuf);
	return TRUE;
}

static void
check_reap (void)
{
	gint64 start;
	int i, watched = 0;

	nemo_icon_info_clear_caches ();
	freed = 0;
	start = g_get_monotonic_time ();

	/* 20 sizes, as a slider drag makes. */
	for (i = 0; i < 20; i++) {
		watched += draw_and_drop ("text-x-generic", 100 + i);
	}

	check (watched == 20);
	check (nemo_icon_info_cache_count_for_test () == 20);
	check (freed == 0);

	nemo_icon_info_reap_cache_for_test (start + 29 * SEC);
	check (nemo_icon_info_cache_count_for_test () == 20);
	check (freed == 0);

	/* Past 2^32 microseconds of uptime too, where a 32-bit clock wrapped. */
	nemo_icon_info_reap_cache_for_test (MAX (g_get_monotonic_time (), G_GINT64_CONSTANT (1) << 33) + 31 * SEC);
	check (nemo_icon_info_cache_count_for_test () == 0);
	check (freed == 20);
	check (nemo_icon_info_cache_bytes_for_test () == 0);
}

/* A hit counts as a use, so an icon asked for again stays. */
static void
check_hit_restamps (void)
{
	NemoIconInfo *info, *again;

	nemo_icon_info_clear_caches ();
	info = nemo_icon_info_lookup_from_name ("folder", 64, 1);
	info->last_use_time -= 60 * SEC;
	again = nemo_icon_info_lookup_from_name ("folder", 64, 1);
	check (again == info);
	nemo_icon_info_reap_cache_for_test (g_get_monotonic_time () + SEC);
	check (nemo_icon_info_cache_count_for_test () == 1);
	nemo_icon_info_unref (again);
	nemo_icon_info_unref (info);
}

/* An entry reaped while a caller holds it stays good for that caller. */
static void
check_held_survives (void)
{
	NemoIconInfo *info;
	GdkPixbuf *pixbuf;

	nemo_icon_info_clear_caches ();
	info = nemo_icon_info_lookup_from_name ("folder", 72, 1);
	nemo_icon_info_reap_cache_for_test (g_get_monotonic_time () + 31 * SEC);
	check (nemo_icon_info_cache_count_for_test () == 0);
	check (info->ref_count == 1);
	pixbuf = nemo_icon_info_get_pixbuf (info);
	check (GDK_IS_PIXBUF (pixbuf));
	g_object_unref (pixbuf);
	nemo_icon_info_unref (info);
}

/* Each draw of an emblemed thumbnail has a new pixbuf under the emblem, so the
 * key never hits again. An emblem over the cache's own pixbuf does. */
static void
check_emblems (void)
{
	GIcon *mark = g_themed_icon_new ("emblem-readonly");
	GEmblem *emblem = g_emblem_new (mark);
	NemoIconInfo *base, *first, *second;
	GdkPixbuf *base_pixbuf;
	GIcon *emblemed;
	guint before;
	int i;

	nemo_icon_info_clear_caches ();
	before = nemo_icon_info_cache_count_for_test ();

	for (i = 0; i < 50; i++) {
		GdkPixbuf *thumb = gdk_pixbuf_new (GDK_COLORSPACE_RGB, TRUE, 8, 320, 240);
		NemoIconInfo *info;

		gdk_pixbuf_fill (thumb, 0x336699ff);
		emblemed = g_emblemed_icon_new (G_ICON (thumb), emblem);
		info = nemo_icon_info_lookup (emblemed, 320, 1);
		check (info != NULL && info->pixbuf != NULL);
		nemo_icon_info_unref (info);
		g_object_unref (emblemed);
		g_object_unref (thumb);
	}

	check (nemo_icon_info_cache_count_for_test () == before);

	base = nemo_icon_info_lookup_from_name ("folder", 64, 1);
	base_pixbuf = nemo_icon_info_get_pixbuf (base);
	emblemed = g_emblemed_icon_new (G_ICON (base_pixbuf), emblem);
	first = nemo_icon_info_lookup (emblemed, 64, 1);
	second = nemo_icon_info_lookup (emblemed, 64, 1);
	check (first == second);
	check (nemo_icon_info_cache_count_for_test () == before + 2);

	nemo_icon_info_unref (second);
	nemo_icon_info_unref (first);
	g_object_unref (emblemed);
	g_object_unref (base_pixbuf);
	nemo_icon_info_unref (base);
	g_object_unref (emblem);
	g_object_unref (mark);
}

/* A sweep across the large end stays under the cap. */
static void
check_cap (void)
{
	gsize most = 0;
	int size;

	nemo_icon_info_clear_caches ();
	draw_and_drop ("text-x-generic", NEMO_ICON_SIZE_MAX);
	check (nemo_icon_info_cache_bytes_for_test () > 0);

	for (size = NEMO_ICON_SIZE_HUGE; size <= NEMO_ICON_SIZE_MAX; size += 2) {
		draw_and_drop ("text-x-generic", size);
		most = MAX (most, nemo_icon_info_cache_bytes_for_test ());
	}

	check (most > nemo_icon_info_cache_max_bytes_for_test () / 2);
	check (most <= nemo_icon_info_cache_max_bytes_for_test ());

	nemo_icon_info_clear_caches ();
	check (nemo_icon_info_cache_bytes_for_test () == 0);
}

int
main (int argc, char **argv)
{
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	check_reap ();
	check_hit_restamps ();
	check_held_survives ();
	check_emblems ();
	check_cap ();

	return failures == 0 ? 0 : 1;
}
