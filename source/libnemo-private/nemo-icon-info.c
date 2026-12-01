/* -*- Mode: C; indent-tabs-mode: f; c-basic-offset: 4; tab-width: 4 -*- */
/* nemo-icon-info.c
 * Copyright (C) 2007  Red Hat, Inc.,  Alexander Larsson <alexl@redhat.com>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin Street - Suite 500,
 * Boston, MA 02110-1335, USA.
 */

#include <config.h>
#include <string.h>
#include "nemo-icon-info.h"
#include "nemo-icon-names.h"
#include "nemo-default-file-icon.h"
#include "nemo-ui-scale.h"
#include <gtk/gtk.h>
#include <gio/gio.h>

static void
nemo_icon_info_free (NemoIconInfo *icon)
{
    g_return_if_fail (icon != NULL);

    if (icon->pixbuf) {
        g_object_unref (icon->pixbuf);
    }

    g_free (icon->icon_name);
    g_free (icon);
}

/* Returns: (transfer full): @icon with one more ref; drop it with nemo_icon_info_unref */
NemoIconInfo *
nemo_icon_info_ref (NemoIconInfo *icon)
{
    g_return_val_if_fail (icon != NULL, NULL);

    icon->ref_count++;

    return icon;
}

void
nemo_icon_info_unref (NemoIconInfo *icon)
{
    g_return_if_fail (icon != NULL);
    g_return_if_fail (icon->ref_count > 0);

    icon->ref_count--;

    if (icon->ref_count == 0) {
        nemo_icon_info_free (icon);
    }
}

void
nemo_icon_info_clear (NemoIconInfo **info)
{
    gpointer _info;

    _info = *info;

    if (_info) {
        *info = NULL;
        nemo_icon_info_unref (_info);
    }
}

static NemoIconInfo *
nemo_icon_info_create (void)
{
    NemoIconInfo *icon;

    icon = g_new0 (NemoIconInfo, 1);

	icon->last_use_time = g_get_monotonic_time ();
    icon->ref_count = 1;

    return icon;
}

gboolean
nemo_icon_info_is_fallback (NemoIconInfo  *icon)
{
  return icon->pixbuf == NULL;
}

/* Returns: (transfer full): unref with nemo_icon_info_unref */
NemoIconInfo *
nemo_icon_info_new_for_pixbuf (GdkPixbuf *pixbuf,
                                gint      scale)
{
	NemoIconInfo *icon;

	icon = nemo_icon_info_create ();

	if (pixbuf) {
		icon->pixbuf = g_object_ref (pixbuf);
	}

    icon->orig_scale = scale;

	return icon;
}

static NemoIconInfo *
nemo_icon_info_new_for_icon_info (GtkIconInfo *icon_info,
                                  gint         scale)
{
	NemoIconInfo *icon;
	const char *filename;
	char *basename, *p;

	icon = nemo_icon_info_create ();
	icon->orig_scale = scale;

	/* A theme with neither the icon nor text-x-generic. The default file
	 * picture is drawn instead. */
	if (icon_info == NULL) {
		return icon;
	}

	icon->pixbuf = gtk_icon_info_load_icon (icon_info, NULL);

	filename = gtk_icon_info_get_filename (icon_info);
	if (filename != NULL) {
		basename = g_path_get_basename (filename);
		p = strrchr (basename, '.');
		if (p) {
			*p = 0;
		}
		icon->icon_name = basename;
	}

	return icon;
}


typedef struct  {
	GIcon *icon;
	int size;
} IconKey;

static GHashTable *loadable_icon_cache = NULL;
static GHashTable *themed_icon_cache = NULL;
static guint reap_cache_timeout = 0;
static gsize cache_bytes = 0;

/* An entry goes once it hasn't been asked for in this long. A view keeps its own ref on what it shows, so letting go here frees nothing still on screen, and asking again for a theme icon that's still shown gets GTK's same pixbuf back. */
#define ICON_UNUSED_USEC (30 * G_USEC_PER_SEC)

/* Every zoom size is a new key, so a slider drag at large sizes would otherwise pile up hundreds of MB before the 30 s are up. */
#define ICON_CACHE_MAX_BYTES ((gsize) 64 * 1024 * 1024)

static gsize
icon_info_bytes (NemoIconInfo *icon)
{
	return icon->pixbuf != NULL ? gdk_pixbuf_get_byte_length (icon->pixbuf) : 0;
}

static void
cached_icon_drop (NemoIconInfo *icon)
{
	cache_bytes -= MIN (cache_bytes, icon_info_bytes (icon));
	/* Unref rather than free: a caller may still hold it. */
	nemo_icon_info_unref (icon);
}

static guint
cached_icon_count (void)
{
	return (loadable_icon_cache != NULL ? g_hash_table_size (loadable_icon_cache) : 0) +
	       (themed_icon_cache != NULL ? g_hash_table_size (themed_icon_cache) : 0);
}

static gboolean
reap_old_icon (G_GNUC_UNUSED gpointer key,
	       gpointer value,
	       gpointer user_info)
{
	NemoIconInfo *icon = value;
	const gint64 *now = user_info;

	return *now - icon->last_use_time > ICON_UNUSED_USEC;
}

static void
reap_cache_at (gint64 now)
{
	if (loadable_icon_cache) {
		g_hash_table_foreach_remove (loadable_icon_cache, reap_old_icon, &now);
	}

	if (themed_icon_cache) {
		g_hash_table_foreach_remove (themed_icon_cache, reap_old_icon, &now);
	}
}

static gboolean
reap_cache (G_GNUC_UNUSED gpointer data)
{
	reap_cache_at (g_get_monotonic_time ());

	if (cached_icon_count () > 0) {
		return G_SOURCE_CONTINUE;
	}

	reap_cache_timeout = 0;
	return G_SOURCE_REMOVE;
}

static void
schedule_reap_cache (void)
{
	if (reap_cache_timeout == 0) {
		reap_cache_timeout = g_timeout_add_seconds_full (0, 5,
								 reap_cache,
								 NULL, NULL);
	}
}

typedef struct {
	GHashTable *table;
	gpointer key;
	gint64 used;
} CacheSlot;

typedef struct {
	GArray *slots;
	GHashTable *table;
} SlotWalk;

static void
collect_slot (gpointer key, gpointer value, gpointer data)
{
	SlotWalk *walk = data;
	CacheSlot slot = { walk->table, key, ((NemoIconInfo *) value)->last_use_time };

	g_array_append_val (walk->slots, slot);
}

static gint
slot_older_first (gconstpointer a, gconstpointer b)
{
	gint64 ua = ((const CacheSlot *) a)->used, ub = ((const CacheSlot *) b)->used;

	return ua < ub ? -1 : ua > ub;
}

static void
collect_slots (GArray *slots, GHashTable *table)
{
	SlotWalk walk = { slots, table };

	if (table != NULL) {
		g_hash_table_foreach (table, collect_slot, &walk);
	}
}

/* Least recently asked for goes first, down to three quarters of the cap so the next insert doesn't sort again. */
static void
trim_cache (void)
{
	GArray *slots;
	guint i;

	if (cache_bytes <= ICON_CACHE_MAX_BYTES) {
		return;
	}

	slots = g_array_new (FALSE, FALSE, sizeof (CacheSlot));
	collect_slots (slots, loadable_icon_cache);
	collect_slots (slots, themed_icon_cache);
	g_array_sort (slots, slot_older_first);

	for (i = 0; i < slots->len && cache_bytes > ICON_CACHE_MAX_BYTES / 4 * 3; i++) {
		CacheSlot *slot = &g_array_index (slots, CacheSlot, i);

		g_hash_table_remove (slot->table, slot->key);
	}

	g_array_free (slots, TRUE);
}

void
nemo_icon_info_clear_caches (void)
{
	if (loadable_icon_cache) {
		g_hash_table_remove_all (loadable_icon_cache);
	}

	if (themed_icon_cache) {
		g_hash_table_remove_all (themed_icon_cache);
	}
}

static guint
icon_key_hash (IconKey *key)
{
	return g_icon_hash (key->icon) ^ key->size;
}

static gboolean
icon_key_equal (const IconKey *a,
                const IconKey *b)
{
	return a->size == b->size &&
		g_icon_equal (a->icon, b->icon);
}

static IconKey *
icon_key_new (GIcon *icon, int size)
{
	IconKey *key;

	key = g_new0 (IconKey, 1);
	key->icon = g_object_ref (icon);
	key->size = size;

	return key;
}

static void
icon_key_free (IconKey *key)
{
	g_object_unref (key->icon);
	g_free (key);
}

static GQuark
cache_pixbuf_quark (void)
{
	static GQuark quark;

	if (quark == 0) {
		quark = g_quark_from_static_string ("nemo-icon-cache-pixbuf");
	}

	return quark;
}

/* A pixbuf as an icon compares by address, so a key built on one hits again only if that same pixbuf comes back. One the cache made does, such as a theme icon under an emblem. A thumbnail is scaled new for every draw, so caching it emblemed would add an entry per draw and never hit. */
static gboolean
icon_key_can_hit (GIcon *icon)
{
	GIcon *base = icon;

	if (G_IS_EMBLEMED_ICON (icon)) {
		base = g_emblemed_icon_get_icon (G_EMBLEMED_ICON (icon));
	}

	return !GDK_IS_PIXBUF (base) || g_object_get_qdata (G_OBJECT (base), cache_pixbuf_quark ()) != NULL;
}

static GHashTable *
icon_cache_new (void)
{
	return g_hash_table_new_full ((GHashFunc) icon_key_hash,
				      (GEqualFunc) icon_key_equal,
				      (GDestroyNotify) icon_key_free,
				      (GDestroyNotify) cached_icon_drop);
}

static void
icon_cache_insert (GHashTable *cache, GIcon *icon, int size, NemoIconInfo *icon_info)
{
	if (icon_info->pixbuf != NULL) {
		g_object_set_qdata (G_OBJECT (icon_info->pixbuf), cache_pixbuf_quark (), GINT_TO_POINTER (1));
	}

	g_hash_table_insert (cache, icon_key_new (icon, size), nemo_icon_info_ref (icon_info));
	cache_bytes += icon_info_bytes (icon_info);
	trim_cache ();
	schedule_reap_cache ();
}

static NemoIconInfo *
icon_info_load_loadable (GIcon *icon, int size, int scale)
{
    GtkIconInfo *gtkicon_info;
    GdkPixbuf *pixbuf;
    GInputStream *stream;
    NemoIconInfo *icon_info;

    pixbuf = NULL;
    stream = g_loadable_icon_load (G_LOADABLE_ICON (icon),
                       size * scale,
                       NULL, NULL, NULL);

    if (stream) {
        pixbuf = gdk_pixbuf_new_from_stream_at_scale (stream,
                                  size * scale, size * scale,
                                  TRUE,
                                  NULL, NULL);
        g_input_stream_close (stream, NULL, NULL);
        g_object_unref (stream);
    }

    if (!pixbuf) {
        gtkicon_info = gtk_icon_theme_lookup_icon_for_scale (gtk_icon_theme_get_default (),
                                                             "text-x-generic",
                                                             size,
                                                             scale,
                                                             GTK_ICON_LOOKUP_FORCE_SIZE);

        if (gtkicon_info != NULL) {
            pixbuf = gtk_icon_info_load_icon (gtkicon_info, NULL);
            g_object_unref (gtkicon_info);
        }
    }

    icon_info = nemo_icon_info_new_for_pixbuf (pixbuf, scale);
    g_clear_object (&pixbuf);

    return icon_info;
}

static NemoIconInfo *
icon_info_load_themed (GIcon *icon, int size, int scale)
{
    GtkIconTheme *icon_theme;
    GtkIconInfo *gtkicon_info;
    NemoIconInfo *icon_info;

    icon_theme = gtk_icon_theme_get_default ();

    gtkicon_info = gtk_icon_theme_lookup_by_gicon_for_scale (icon_theme,
                                                             icon,
                                                             size,
                                                             scale,
                                                             GTK_ICON_LOOKUP_FORCE_SIZE);

    if (!gtkicon_info) {
        gtkicon_info = gtk_icon_theme_lookup_icon_for_scale (icon_theme,
                                                             "text-x-generic",
                                                             size,
                                                             scale,
                                                             GTK_ICON_LOOKUP_FORCE_SIZE);
    }

    icon_info = nemo_icon_info_new_for_icon_info (gtkicon_info, scale);
    g_clear_object (&gtkicon_info);

    return icon_info;
}

/* Returns: (transfer full): unref with nemo_icon_info_unref */
NemoIconInfo *
nemo_icon_info_lookup (GIcon *icon,
               int size,
               int scale)
{
    GHashTable **cache;
    NemoIconInfo *icon_info;
    gboolean loadable, keep;

    loadable = G_IS_LOADABLE_ICON (icon);
    cache = loadable ? &loadable_icon_cache : &themed_icon_cache;
    keep = icon_key_can_hit (icon);

    if (keep) {
        IconKey lookup_key;

        if (*cache == NULL) {
            *cache = icon_cache_new ();
        }

        lookup_key.icon = icon;
        lookup_key.size = size;

        icon_info = g_hash_table_lookup (*cache, &lookup_key);
        if (icon_info) {
            icon_info->last_use_time = g_get_monotonic_time ();
            return nemo_icon_info_ref (icon_info);
        }
    }

    icon_info = loadable ? icon_info_load_loadable (icon, size, scale)
                         : icon_info_load_themed (icon, size, scale);

    if (keep) {
        icon_cache_insert (*cache, icon, size, icon_info);
    }

    return icon_info;
}

void
nemo_icon_info_reap_cache_for_test (gint64 now)
{
	reap_cache_at (now);
}

guint
nemo_icon_info_cache_count_for_test (void)
{
	return cached_icon_count ();
}

gsize
nemo_icon_info_cache_bytes_for_test (void)
{
	return cache_bytes;
}

gsize
nemo_icon_info_cache_max_bytes_for_test (void)
{
	return ICON_CACHE_MAX_BYTES;
}

/* Returns: (transfer full): unref with nemo_icon_info_unref */
NemoIconInfo *
nemo_icon_info_lookup_from_name (const char *name,
                                 int size,
                                 int scale)
{
	GIcon *icon;
	NemoIconInfo *info;

	icon = g_themed_icon_new (name);
	info = nemo_icon_info_lookup (icon, size, scale);
	g_object_unref (icon);
	return info;
}

/* Returns: (transfer full): unref with nemo_icon_info_unref */
NemoIconInfo *
nemo_icon_info_lookup_from_path (const char *path,
                                 int size,
                                 int scale)
{
	GFile *icon_file;
	GIcon *icon;
	NemoIconInfo *info;

	icon_file = g_file_new_for_path (path);
	icon = g_file_icon_new (icon_file);
	info = nemo_icon_info_lookup (icon, size, scale);
	g_object_unref (icon);
	g_object_unref (icon_file);
	return info;
}

/* Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_icon_info_get_pixbuf_nodefault (NemoIconInfo  *icon)
{
	GdkPixbuf *res;

	if (icon->pixbuf == NULL) {
		res = NULL;
	} else {
		res = g_object_ref (icon->pixbuf);
	}

	return res;
}


/* Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_icon_info_get_pixbuf (NemoIconInfo *icon)
{
	GdkPixbuf *res;

	res = nemo_icon_info_get_pixbuf_nodefault (icon);
	if (res == NULL) {
		res = gdk_pixbuf_new_from_data (nemo_default_file_icon,
						GDK_COLORSPACE_RGB,
						TRUE,
						8,
						nemo_default_file_icon_width,
						nemo_default_file_icon_height,
						nemo_default_file_icon_width * 4, /* stride */
						NULL, /* don't destroy info */
						NULL);
	}

	return res;
}

/* Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_icon_info_get_pixbuf_nodefault_at_size (NemoIconInfo  *icon,
						 gsize              forced_size)
{
	GdkPixbuf *pixbuf, *scaled_pixbuf;
	guint w, h, s;
	double scale;

	pixbuf = nemo_icon_info_get_pixbuf_nodefault (icon);

	if (pixbuf == NULL)
	  return NULL;

	w = gdk_pixbuf_get_width (pixbuf) / icon->orig_scale;
	h = gdk_pixbuf_get_height (pixbuf) / icon->orig_scale;
	s = MAX (w, h);
	if (s == forced_size) {
		return pixbuf;
	}

	scale = (double)forced_size / s;
	scaled_pixbuf = gdk_pixbuf_scale_simple (pixbuf,
						 MAX (w * scale, 1), MAX (h * scale, 1),
						 GDK_INTERP_BILINEAR);
	g_object_unref (pixbuf);
	return scaled_pixbuf;
}


/* Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_icon_info_get_pixbuf_at_size (NemoIconInfo  *icon,
				       gsize              forced_size)
{
	GdkPixbuf *pixbuf, *scaled_pixbuf;
	guint w, h, s;
	double scale;

	pixbuf = nemo_icon_info_get_pixbuf (icon);

	w = gdk_pixbuf_get_width (pixbuf) / icon->orig_scale;
	h = gdk_pixbuf_get_height (pixbuf) / icon->orig_scale;
	s = MAX (w, h);
	if (s == forced_size) {
		return pixbuf;
	}

	scale = (double)forced_size / s;
	scaled_pixbuf = gdk_pixbuf_scale_simple (pixbuf,
						 MAX (w * scale, 1), MAX (h * scale, 1),
						 GDK_INTERP_BILINEAR);
	g_object_unref (pixbuf);
	return scaled_pixbuf;
}

/* Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_icon_info_get_desktop_pixbuf_at_size (NemoIconInfo  *icon,
                                           gsize          max_height,
                                           gsize          max_width)
{
    GdkPixbuf *pixbuf, *scaled_pixbuf;
    guint w, h;
    double scale;

    pixbuf = nemo_icon_info_get_pixbuf (icon);

    w = gdk_pixbuf_get_width (pixbuf) / icon->orig_scale;
    h = gdk_pixbuf_get_height (pixbuf) / icon->orig_scale;

    if (w == max_width || h == max_height) {
        return pixbuf;
    }

    scale = (gdouble) max_height / h;

    if (w * scale > max_width) {
        scale = (gdouble) max_width / w;
    }

    scaled_pixbuf = gdk_pixbuf_scale_simple (pixbuf,
                         MAX (w * scale, 1), MAX (h * scale, 1),
                         GDK_INTERP_BILINEAR);
    g_object_unref (pixbuf);
    return scaled_pixbuf;
}

/* Returns: (transfer none): owned by @icon */
const char *
nemo_icon_info_get_used_name (NemoIconInfo  *icon)
{
	return icon->icon_name;
}

/* Adding a stop is a row here and nothing else. */
static const gint icon_size_steps[] = {
	NEMO_ICON_SIZE_SMALLEST,
	NEMO_ICON_SIZE_SMALLER,
	NEMO_ICON_SIZE_SMALL,
	NEMO_ICON_SIZE_STANDARD,
	NEMO_ICON_SIZE_LARGE,
	NEMO_ICON_SIZE_LARGER,
	NEMO_ICON_SIZE_LARGEST,
	NEMO_ICON_SIZE_HUGE,
	NEMO_ICON_SIZE_HUGEST,
	NEMO_ICON_SIZE_MAXIMUM
};

/* The 7 levels a size was until 2026-09, in order, so an older settings
 * file or a folder's saved size still reads as what it meant. */
static const gint legacy_icon_sizes[] = {
	NEMO_ICON_SIZE_SMALLEST,
	NEMO_ICON_SIZE_SMALLER,
	NEMO_ICON_SIZE_SMALL,
	NEMO_ICON_SIZE_STANDARD,
	NEMO_ICON_SIZE_LARGE,
	NEMO_ICON_SIZE_LARGER,
	NEMO_ICON_SIZE_LARGEST
};

static const gint legacy_list_icon_sizes[] = {
	NEMO_LIST_ICON_SIZE_SMALLEST,
	NEMO_LIST_ICON_SIZE_SMALLER,
	NEMO_LIST_ICON_SIZE_SMALL,
	NEMO_LIST_ICON_SIZE_STANDARD,
	NEMO_LIST_ICON_SIZE_LARGE,
	NEMO_LIST_ICON_SIZE_LARGER,
	NEMO_LIST_ICON_SIZE_LARGEST
};

#define N_LEGACY_LEVELS ((gint) G_N_ELEMENTS (legacy_icon_sizes))

/* Returns: (transfer none): a static table */
const gint *
nemo_icon_size_steps (guint *n_steps)
{
	if (n_steps != NULL) {
		*n_steps = G_N_ELEMENTS (icon_size_steps);
	}

	return icon_size_steps;
}

gint
nemo_icon_size_clamp (gint size)
{
	return CLAMP (size, NEMO_ICON_SIZE_MIN, NEMO_ICON_SIZE_MAX);
}

gdouble
nemo_icon_size_position (gint size)
{
	gint i, n;

	size = nemo_icon_size_clamp (size);
	n = G_N_ELEMENTS (icon_size_steps);

	for (i = 0; i < n - 1; i++) {
		if (size <= icon_size_steps[i + 1]) {
			return i + (gdouble) (size - icon_size_steps[i])
				   / (icon_size_steps[i + 1] - icon_size_steps[i]);
		}
	}

	return n - 1;
}

gint
nemo_icon_size_at_position (gdouble position)
{
	gint i, n;
	gdouble frac;

	n = G_N_ELEMENTS (icon_size_steps);
	position = CLAMP (position, 0.0, (gdouble) (n - 1));

	i = (gint) position;
	if (i >= n - 1) {
		return icon_size_steps[n - 1];
	}

	frac = position - i;

	return nemo_icon_size_clamp ((gint) (icon_size_steps[i]
			+ frac * (icon_size_steps[i + 1] - icon_size_steps[i]) + 0.5));
}

gint
nemo_icon_size_step (gint size, gint direction)
{
	gint i;

	size = nemo_icon_size_clamp (size);

	if (direction > 0) {
		for (i = 0; i < (gint) G_N_ELEMENTS (icon_size_steps); i++) {
			if (icon_size_steps[i] > size) {
				return icon_size_steps[i];
			}
		}
	} else if (direction < 0) {
		for (i = G_N_ELEMENTS (icon_size_steps) - 1; i >= 0; i--) {
			if (icon_size_steps[i] < size) {
				return icon_size_steps[i];
			}
		}
	}

	/* Already at the end it was asked to move toward. */
	return size;
}

gint
nemo_icon_size_from_percent (gint percent)
{
	return nemo_icon_size_clamp ((percent * NEMO_ICON_SIZE_STANDARD + 50) / 100);
}

gint
nemo_icon_size_percent (gint size)
{
	return (nemo_icon_size_clamp (size) * 100 + NEMO_ICON_SIZE_STANDARD / 2)
	       / NEMO_ICON_SIZE_STANDARD;
}

gboolean
nemo_icon_size_is_legacy_level (gint saved)
{
	/* No real size is this small, so the two can't be confused. */
	return saved >= 0 && saved < N_LEGACY_LEVELS;
}

gint
nemo_icon_size_from_legacy_level (gint level)
{
	if (!nemo_icon_size_is_legacy_level (level)) {
		return NEMO_ICON_SIZE_STANDARD;
	}

	return legacy_icon_sizes[level];
}

gint
nemo_list_icon_size_from_legacy_level (gint level)
{
	if (!nemo_icon_size_is_legacy_level (level)) {
		return NEMO_LIST_ICON_SIZE_STANDARD;
	}

	return legacy_list_icon_sizes[level];
}

gint
nemo_icon_size_legacy_level (gint size)
{
	gint i;

	size = nemo_icon_size_clamp (size);

	for (i = 0; i < N_LEGACY_LEVELS; i++) {
		if (size <= legacy_icon_sizes[i]) {
			return i;
		}
	}

	return N_LEGACY_LEVELS - 1;
}

/* A list row is a good deal shorter than an icon view cell, so it keeps its own
 * scale rather than showing the icon view's size. Held to the old ladder, since
 * the list view has no slider and a 640px row is no use to anyone. */
guint
nemo_get_list_icon_size (gint size)
{
	return legacy_list_icon_sizes[nemo_icon_size_legacy_level (size)];
}

/* The desktop covers a narrower range than anything else and always did. */
guint
nemo_get_desktop_icon_size (gint size)
{
	return (guint) CLAMP (size, NEMO_DESKTOP_ICON_SIZE_SMALLER,
			      NEMO_DESKTOP_ICON_SIZE_LARGER);
}

guint
nemo_get_desktop_text_width (gint size)
{
	gint icon = (gint) nemo_get_desktop_icon_size (size);

	/* The old table ran 64, 84, 110, 150, 200 against icons of 24, 32, 48,
	 * 64, 96, which is a little over twice the icon with a floor under it. */
	return (guint) MAX (NEMO_DESKTOP_TEXT_WIDTH_SMALLER, icon * 21 / 10);
}

gint
nemo_get_icon_size_for_stock_size (GtkIconSize size)
{
  gint w, h;

  if (gtk_icon_size_lookup (size, &w, &h)) {
    return nemo_ui_scale_pixels (MAX (w, h), nemo_ui_scale_leftover ());
  }
  return NEMO_ICON_SIZE_STANDARD;
}


guint
nemo_icon_get_emblem_size_for_icon_size (guint size)
{
	if (size >= 96)
		return 48;
	if (size >= 64)
		return 32;
	if (size >= 48)
		return 24;
	if (size >= 24)
		return 16;
	if (size >= 16)
		return 12;

	return 0; /* no emblems for smaller sizes */
}

/* Returns: (transfer full): unref with g_object_unref */
GIcon *
nemo_user_special_directory_get_gicon (GUserDirectory directory)
{

	#define ICON_CASE(x) \
		case G_USER_DIRECTORY_ ## x:\
			return g_themed_icon_new (NEMO_ICON_FOLDER_ ## x);

	switch (directory) {

		ICON_CASE (DESKTOP);
		ICON_CASE (DOCUMENTS);
		ICON_CASE (DOWNLOAD);
		ICON_CASE (MUSIC);
		ICON_CASE (PICTURES);
		ICON_CASE (PUBLIC_SHARE);
		ICON_CASE (TEMPLATES);
		ICON_CASE (VIDEOS);

    case G_USER_N_DIRECTORIES:
	default:
		return g_themed_icon_new ("folder");
	}

	#undef ICON_CASE
}
