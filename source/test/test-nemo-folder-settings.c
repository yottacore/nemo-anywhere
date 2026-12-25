/* Which folder's saved view settings apply: nothing while remembering is off,
 * a folder's own set first, else the nearest parent with a set when inheriting
 * is on. A change in a folder that was inheriting keeps the values it was
 * using, and a set whose values match the defaults still stops inheritance. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-folder-settings.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-metadata.h>
#include <libnemo-private/nemo-metadata-store.h>

#include "test-scratch.h"
#include "test-check.h"

static char *scratch;

/* The first 3 are one in the other. */
static NemoFile *top, *mid, *leaf, *other;

static void
drain (void)
{
	while (g_main_context_iteration (NULL, FALSE)) {
	}
}

static void
set_prefs (gboolean remember, gboolean inherit)
{
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS, remember);
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_INHERIT_VIEW_SETTINGS, inherit);
	drain ();
}

/* Made in the scratch folder. Returns: (transfer full): unref with nemo_file_unref */
static NemoFile *
folder_in (const char *relative)
{
	char *path = g_build_filename (scratch, relative, NULL);
	char *uri = g_filename_to_uri (path, NULL, NULL);
	NemoFile *file;

	check (g_mkdir_with_parents (path, 0700) == 0);
	file = nemo_file_get_by_uri (uri);
	g_free (uri);
	g_free (path);

	return file;
}

static gboolean
source_is (NemoFile *folder, NemoFile *expected)
{
	char *source, *want;
	gboolean same;

	source = nemo_folder_settings_source_uri (folder);
	want = expected != NULL ? nemo_file_get_uri (expected) : NULL;
	same = g_strcmp0 (source, want) == 0;
	if (!same) {
		g_printerr ("  source %s, wanted %s\n", source ? source : "(none)", want ? want : "(none)");
	}
	g_free (source);
	g_free (want);

	return same;
}

static gboolean
view_is (NemoFile *folder, const char *expected)
{
	char *view;
	gboolean same;

	view = nemo_folder_settings_get (folder, NEMO_METADATA_KEY_DEFAULT_VIEW, "default");
	same = g_strcmp0 (view, expected) == 0;
	if (!same) {
		g_printerr ("  view %s, wanted %s\n", view, expected);
	}
	g_free (view);

	return same;
}

/* expected can be NULL, for none. */
static gboolean
sort_is (NemoFile *folder, const char *expected)
{
	g_autofree char *column = nemo_folder_settings_get_sort_column (folder);
	gboolean same = g_strcmp0 (column, expected) == 0;

	if (!same) {
		g_printerr ("  sorted by %s, wanted %s\n", column ? column : "(none)", expected ? expected : "(none)");
	}

	return same;
}

/* What the store has under the key itself, NULL for nothing. */
static gboolean
stored_is (NemoFile *folder, const char *key, const char *expected)
{
	g_autofree char *uri = nemo_file_get_uri (folder);
	g_autofree char *value = nemo_metadata_store_get_string (uri, key);
	gboolean same = g_strcmp0 (value, expected) == 0;

	if (!same) {
		g_printerr ("  %s stored as %s, wanted %s\n", key, value ? value : "(none)", expected ? expected : "(none)");
	}

	return same;
}

static gboolean
stores_nothing (NemoFile *folder)
{
	g_autofree char *uri = nemo_file_get_uri (folder);

	return !nemo_metadata_store_has_any (uri, nemo_folder_settings_keys);
}

static void
store (NemoFile *folder, const char *key, const char *value)
{
	g_autofree char *uri = nemo_file_get_uri (folder);

	nemo_metadata_store_set_string (uri, key, value);
}

/* Off is the default, and while off nothing is read or written. */
static void
check_off_by_default (void)
{
	check (!nemo_global_preferences_get_remember_folder_settings ());
	check (nemo_global_preferences_get_inherit_view_settings ());
	set_prefs (TRUE, TRUE);
	nemo_folder_settings_set (top, NEMO_METADATA_KEY_DEFAULT_VIEW, "default", "list");
	set_prefs (FALSE, TRUE);
	check (source_is (top, NULL));
	check (view_is (top, "default"));
	nemo_folder_settings_set (other, NEMO_METADATA_KEY_DEFAULT_VIEW, "default", "compact");
	set_prefs (TRUE, TRUE);
	check (!nemo_folder_settings_has_own (other));
	check (view_is (other, "default"));
}

/* Writing back what a folder already uses isn't a change. Views do that as a folder loads, and it used to give every folder opened a set. */
static void
check_same_value_saves_nothing (void)
{
	GList *columns = NULL;

	nemo_folder_settings_set_int (other, NEMO_METADATA_KEY_LIST_VIEW_ZOOM_LEVEL, 2, 2);
	nemo_folder_settings_set (other, NEMO_METADATA_KEY_LIST_VIEW_SORT_COLUMN, "name", NULL);
	nemo_folder_settings_set_list (other, NEMO_METADATA_KEY_LIST_VIEW_COLUMN_ORDER, NULL);
	check (!nemo_folder_settings_has_own (other));

	nemo_folder_settings_set (leaf, NEMO_METADATA_KEY_DEFAULT_VIEW, "default", "list");
	check (!nemo_folder_settings_has_own (leaf));

	columns = g_list_append (columns, (char *) "name");
	nemo_folder_settings_set_list (other, NEMO_METADATA_KEY_LIST_VIEW_COLUMN_ORDER, columns);
	check (nemo_folder_settings_has_own (other));
	g_list_free (columns);
	nemo_folder_settings_forget (other);
}

/* A folder with nothing saved takes the nearest parent's set, but only while inheriting is on. */
static void
check_inherits (void)
{
	check (nemo_folder_settings_has_own (top));
	check (source_is (top, top));
	check (source_is (leaf, top));
	check (view_is (leaf, "list"));

	set_prefs (TRUE, FALSE);
	check (source_is (leaf, NULL));
	check (view_is (leaf, "default"));
	set_prefs (TRUE, TRUE);
}

/* One change in an inheriting folder keeps the rest of what it used. */
static void
check_one_change_keeps_the_rest (void)
{
	nemo_folder_settings_set_int (mid, NEMO_METADATA_KEY_LIST_VIEW_ZOOM_LEVEL, 2, 4);
	check (nemo_folder_settings_has_own (mid));
	check (view_is (mid, "list"));
	check (nemo_folder_settings_get_int (mid, NEMO_METADATA_KEY_LIST_VIEW_ZOOM_LEVEL, 2) == 4);
	check (source_is (leaf, mid));
	check (nemo_folder_settings_get_int (top, NEMO_METADATA_KEY_LIST_VIEW_ZOOM_LEVEL, 2) == 2);

	/* Picking the default in a child of a non-default parent still sticks. */
	nemo_folder_settings_set (leaf, NEMO_METADATA_KEY_DEFAULT_VIEW, "default", "default");
	check (nemo_folder_settings_has_own (leaf));
	check (view_is (leaf, "default"));
}

/* Lists copy as lists. */
static void
check_lists (void)
{
	GList *columns = NULL, *read;

	columns = g_list_append (columns, (char *) "name");
	columns = g_list_append (columns, (char *) "size");
	nemo_folder_settings_set_list (top, NEMO_METADATA_KEY_LIST_VIEW_VISIBLE_COLUMNS, columns);
	g_list_free (columns);

	nemo_folder_settings_forget (mid);
	nemo_folder_settings_set_boolean (mid, NEMO_METADATA_KEY_LIST_VIEW_SORT_REVERSED, FALSE, TRUE);
	read = nemo_folder_settings_get_list (mid, NEMO_METADATA_KEY_LIST_VIEW_VISIBLE_COLUMNS);
	check (g_list_length (read) == 2 && g_strcmp0 (read->data, "name") == 0 && g_strcmp0 (read->next->data, "size") == 0);
	g_list_free_full (read, g_free);
	check (nemo_folder_settings_get_boolean (mid, NEMO_METADATA_KEY_LIST_VIEW_SORT_REVERSED, FALSE));
}

/* Picking the default again, where the view is the only value the parent saved, so nothing but the marker is left to say the child has a set. */
static void
check_lone_view (void)
{
	NemoFile *solo = folder_in ("solo");
	NemoFile *child = folder_in ("solo/child");

	nemo_folder_settings_set (solo, NEMO_METADATA_KEY_DEFAULT_VIEW, "default", "list");
	nemo_folder_settings_set (child, NEMO_METADATA_KEY_DEFAULT_VIEW, "default", "default");
	check (nemo_folder_settings_has_own (child));
	check (view_is (child, "default"));

	nemo_file_unref (solo);
	nemo_file_unref (child);

	/* Forget drops the folder's own set, and it inherits again. */
	nemo_folder_settings_forget (leaf);
	check (!nemo_folder_settings_has_own (leaf));
	check (source_is (leaf, mid));
}

/* Dragged column widths belong to the set: a folder that has saved nothing else still counts as having one, a child inherits them, and resetting to the defaults drops them. */
static void
check_widths (void)
{
	NemoFile *owner = folder_in ("widths");
	NemoFile *child = folder_in ("widths/child");
	GList *widths = NULL, *read;
	char **left;
	char *uri;

	widths = g_list_append (widths, (char *) "type:146");
	nemo_folder_settings_set_list (owner, NEMO_METADATA_KEY_LIST_VIEW_COLUMN_WIDTHS, widths);
	g_list_free (widths);

	check (nemo_folder_settings_has_own (owner));
	read = nemo_folder_settings_get_list (child, NEMO_METADATA_KEY_LIST_VIEW_COLUMN_WIDTHS);
	check (g_list_length (read) == 1 && g_strcmp0 (read->data, "type:146") == 0);
	g_list_free_full (read, g_free);

	nemo_folder_settings_forget (owner);
	uri = nemo_file_get_uri (owner);
	left = nemo_metadata_store_get_stringv (uri, NEMO_METADATA_KEY_LIST_VIEW_COLUMN_WIDTHS);
	check (left == NULL || left[0] == NULL);
	g_strfreev (left);

	g_free (uri);
	nemo_file_unref (owner);
	nemo_file_unref (child);
}

/* The icon view keeps 2 sizes per folder, one for when the folder is mostly pictures and one for when it isn't, and both inherit. A child that is full of pictures takes the parent's picture size while its plain sibling takes the parent's other one. */
static void
check_icon_sizes (void)
{
	NemoFile *gallery = folder_in ("top/mid/gallery");

	nemo_folder_settings_set_int (mid, NEMO_METADATA_KEY_ICON_VIEW_ZOOM_LEVEL, 64, 96);
	nemo_folder_settings_set_int (mid, NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL, 320, 448);

	check (source_is (gallery, mid));
	check (nemo_folder_settings_get_int (gallery, NEMO_METADATA_KEY_ICON_VIEW_ZOOM_LEVEL, 64) == 96);
	check (nemo_folder_settings_get_int (gallery, NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL, 320) == 448);

	/* Changing one leaves the other alone, rather than there being one size that both kinds of folder have to share. */
	nemo_folder_settings_set_int (gallery, NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL, 320, 640);
	check (nemo_folder_settings_get_int (gallery, NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL, 320) == 640);
	check (nemo_folder_settings_get_int (gallery, NEMO_METADATA_KEY_ICON_VIEW_ZOOM_LEVEL, 64) == 96);
	check (nemo_folder_settings_get_int (mid, NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL, 320) == 448);

	/* A parent that was only ever zoomed on pictures hands its children nothing for the other kind, so those fall back to the default. */
	nemo_folder_settings_forget (mid);
	nemo_folder_settings_forget (gallery);
	nemo_folder_settings_set_int (mid, NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL, 320, 448);
	check (nemo_folder_settings_get_int (leaf, NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL, 320) == 448);
	check (nemo_folder_settings_get_int (leaf, NEMO_METADATA_KEY_ICON_VIEW_ZOOM_LEVEL, 64) == 64);

	nemo_folder_settings_forget (mid);
	nemo_file_unref (gallery);
}

/* One sort for every view, kept as a list column. An icon view sort saved before that still reads, and the first change moves it over, so it can't come back from under a new one that is the default. */
static void
check_shared_sort (void)
{
	NemoFile *sorted = folder_in ("sorted");
	NemoFile *child = folder_in ("sorted/child");

	check (g_strcmp0 (nemo_folder_settings_icon_sort_for_column ("date_modified"), "modification date") == 0);
	check (g_strcmp0 (nemo_folder_settings_column_for_icon_sort ("trashed"), "trashed_on") == 0);
	check (nemo_folder_settings_icon_sort_for_column ("owner") == NULL);
	check (g_strcmp0 (nemo_folder_settings_default_sort_column (sorted, NULL), "name") == 0);

	store (sorted, NEMO_METADATA_KEY_ICON_VIEW_SORT_BY, "size");
	store (sorted, NEMO_METADATA_KEY_ICON_VIEW_SORT_REVERSED, "true");
	check (sort_is (child, "size"));
	check (nemo_folder_settings_get_sort_reversed (child, FALSE));

	/* Loading writes back what is in use, which saves nothing. */
	nemo_folder_settings_set_sort_column (child, "size");
	nemo_folder_settings_set_sort_reversed (child, TRUE);
	check (!nemo_folder_settings_has_own (child));

	nemo_folder_settings_set_sort_column (sorted, "name");
	check (sort_is (child, NULL));
	check (nemo_folder_settings_get_sort_reversed (child, FALSE));
	check (stored_is (sorted, NEMO_METADATA_KEY_ICON_VIEW_SORT_BY, NULL));

	nemo_folder_settings_set_sort_column (child, "date_modified");
	check (nemo_folder_settings_has_own (child));
	check (sort_is (sorted, NULL));

	nemo_folder_settings_forget_sort (child);
	check (sort_is (child, NULL));
	check (!nemo_folder_settings_get_sort_reversed (child, FALSE));

	nemo_file_unref (sorted);
	nemo_file_unref (child);
}

/* An icon view sort saved before the views shared one still reads, and moves over on the first change. */
static void
check_old_icon_sort (void)
{
	NemoFile *old = folder_in ("sortold");

	store (old, NEMO_METADATA_KEY_ICON_VIEW_SORT_BY, "type");
	check (sort_is (old, "type"));
	nemo_folder_settings_set_sort_reversed (old, TRUE);
	check (stored_is (old, NEMO_METADATA_KEY_ICON_VIEW_SORT_BY, NULL));
	check (sort_is (old, "type"));
	check (nemo_folder_settings_get_sort_reversed (old, FALSE));

	nemo_file_unref (old);
}

/* Remember sorting per folder keeps only the sort, and a folder with none takes the nearest parent's whatever the inherit setting says. */
static void
check_sort_only (void)
{
	NemoFile *a = folder_in ("sortonly");
	NemoFile *b = folder_in ("sortonly/kid");
	NemoFile *c = folder_in ("sortonly/kid/grand");

	check (!nemo_global_preferences_get_remember_folder_sort ());
	set_prefs (FALSE, FALSE);
	check (!nemo_folder_settings_sort_per_folder ());
	nemo_folder_settings_set_sort_column (a, "size");
	check (stores_nothing (a));

	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SORT, TRUE);
	drain ();
	check (nemo_global_preferences_get_remember_folder_sort ());
	check (nemo_folder_settings_sort_per_folder ());
	check (sort_is (c, NULL));

	nemo_folder_settings_set_sort_column (a, "size");
	nemo_folder_settings_set_sort_reversed (a, TRUE);
	check (sort_is (c, "size"));
	check (nemo_folder_settings_get_sort_reversed (c, FALSE));

	/* Only the sort is saved: no set marker, nothing else. */
	check (stored_is (a, NEMO_METADATA_KEY_FOLDER_SETTINGS_SAVED, NULL));
	check (!nemo_folder_settings_has_own (a));
	check (view_is (a, "default"));

	/* Loading writes back what is in use, which saves nothing. */
	nemo_folder_settings_set_sort_column (b, "size");
	nemo_folder_settings_set_sort_reversed (b, TRUE);
	check (stores_nothing (b));

	/* The default picked in a folder that inherits is kept, with the direction it had, and its children follow it. */
	nemo_folder_settings_set_sort_column (b, "name");
	check (stored_is (b, NEMO_METADATA_KEY_LIST_VIEW_SORT_COLUMN, "name"));
	check (sort_is (c, "name"));
	check (nemo_folder_settings_get_sort_reversed (c, FALSE));
	nemo_folder_settings_set_sort_reversed (b, FALSE);
	check (!nemo_folder_settings_get_sort_reversed (c, TRUE));
	check (sort_is (a, "size"));
	check (nemo_folder_settings_get_sort_reversed (a, FALSE));

	nemo_folder_settings_forget_sort (b);
	check (stores_nothing (b));
	check (sort_is (c, "size"));

	check_old_icon_sort ();

	/* With every view setting remembered too, a folder's saved sort is part of its set. */
	set_prefs (TRUE, FALSE);
	check (nemo_folder_settings_has_own (a));
	check (sort_is (a, "size"));
	check (sort_is (c, NULL));

	set_prefs (FALSE, TRUE);
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SORT, FALSE);
	drain ();
	check (sort_is (a, NULL));
	check (!nemo_folder_settings_sort_per_folder ());
	set_prefs (TRUE, TRUE);

	nemo_file_unref (a);
	nemo_file_unref (b);
	nemo_file_unref (c);
}

/* A set saved before the marker existed still counts. */
static void
check_old_set (void)
{
	store (other, NEMO_METADATA_KEY_ICON_VIEW_ZOOM_LEVEL, "3");
	check (nemo_folder_settings_has_own (other));
}

int
main (int argc, char *argv[])
{
	char *config;

	scratch = test_scratch_dir ("nemo-foldersettings-XXXXXX", NULL);
	g_assert (scratch != NULL);

	config = g_build_filename (scratch, "config", NULL);
	g_mkdir_with_parents (config, 0700);
	test_scratch_point_config_at (config);
	g_free (config);

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	top = folder_in ("top");
	mid = folder_in ("top/mid");
	leaf = folder_in ("top/mid/leaf");
	other = folder_in ("other");

	/* In this order, since each starts from what the last one saved. */
	check_off_by_default ();
	check_same_value_saves_nothing ();
	check_inherits ();
	check_one_change_keeps_the_rest ();
	check_lists ();
	check_lone_view ();
	check_widths ();
	check_icon_sizes ();
	check_shared_sort ();
	check_sort_only ();
	check_old_set ();

	nemo_file_unref (top);
	nemo_file_unref (mid);
	nemo_file_unref (leaf);
	nemo_file_unref (other);
	g_free (scratch);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return 1;
	}

	return 0;
}
