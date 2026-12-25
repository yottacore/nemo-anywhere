/* View, Show thumbnails, as the menu sets it on a folder. With remembering on, an untick is stored, and a tick back to what the folder would show anyway takes the key out. With remembering off, nothing is stored, and the pick stays for every folder until the process ends, or a new default in Settings or Reset view replaces it. */

#include <config.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-metadata.h>
#include <libnemo-private/nemo-metadata-store.h>

#include "test-scratch.h"
#include "test-check.h"
#include "test-file.h"

static NemoFile *
get_ready (const char *path)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	NemoFile *file = nemo_file_get_by_uri (uri);

	test_file_wait_ready (file, NEMO_FILE_ATTRIBUTE_INFO);
	return file;
}

static NemoFile *
make_folder (const char *parent, const char *name, char **path_out)
{
	char *path = g_build_filename (parent, name, NULL);
	NemoFile *folder;

	check (g_mkdir_with_parents (path, 0700) == 0);
	folder = get_ready (path);
	*path_out = path;
	return folder;
}

static NemoFile *
make_picture (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);
	NemoFile *file;

	check (g_file_set_contents (path, "not really a picture", -1, NULL));
	file = get_ready (path);
	g_free (path);
	return file;
}

/* The menu's path: the window slot hands its folder to this. */
static void
pick (NemoFile *folder, gboolean show)
{
	GFile *location = nemo_file_get_location (folder);
	NemoDirectory *directory = nemo_directory_get (location);

	nemo_directory_set_show_thumbnails (directory, show);
	nemo_directory_unref (directory);
	g_object_unref (location);
}

static gboolean
stored_is (NemoFile *file, const char *expected)
{
	char *uri = nemo_file_get_uri (file);
	char *value = nemo_metadata_store_get_string (uri, NEMO_METADATA_KEY_SHOW_THUMBNAILS);
	gboolean same = g_strcmp0 (value, expected) == 0;

	if (!same) {
		g_printerr ("  %s stored %s, wanted %s\n", uri, value ? value : "(none)", expected ? expected : "(none)");
	}
	g_free (value);
	g_free (uri);
	return same;
}

/* other is beside top, sub is in it, and the pictures are in sub and other. */
typedef struct {
	NemoFile *top, *sub, *other;
	NemoFile *in_sub, *in_other;
} Folders;

/* Remembering on, a local folder: the untick is the folder's own pick. */
static void
check_remembered (const Folders *f)
{
	check (nemo_file_should_show_thumbnail (f->in_sub));
	pick (f->sub, FALSE);
	check (stored_is (f->sub, "false"));
	check (!nemo_file_should_show_thumbnail (f->in_sub));
	check (!nemo_file_should_show_thumbnail (f->sub));
	check (nemo_file_should_show_thumbnail (f->in_other));
	pick (f->sub, TRUE);
	check (stored_is (f->sub, NULL));
	check (nemo_file_should_show_thumbnail (f->in_sub));
}

/* Inheriting: the fallback is the parent's pick, so a tick under an untick is kept and a matching untick isn't. */
static void
check_inherited (const Folders *f)
{
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_INHERIT_SHOW_THUMBNAILS, TRUE);
	pick (f->top, FALSE);
	check (stored_is (f->top, "false"));
	check (!nemo_file_should_show_thumbnail (f->in_sub));
	pick (f->sub, TRUE);
	check (stored_is (f->sub, "true"));
	check (nemo_file_should_show_thumbnail (f->in_sub));
	pick (f->sub, FALSE);
	check (stored_is (f->sub, NULL));
	check (!nemo_file_should_show_thumbnail (f->in_sub));
	pick (f->top, TRUE);
	check (stored_is (f->top, NULL));
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_INHERIT_SHOW_THUMBNAILS, FALSE);
}

/* Remembering off, thumbnails Never: a tick applies to every folder and stores nothing. */
static void
check_held (const Folders *f)
{
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS, FALSE);
	nemo_config_set_enum (nemo_preferences, NEMO_PREFERENCES_SHOW_IMAGE_FILE_THUMBNAILS, NEMO_SPEED_TRADEOFF_NEVER);
	check (!nemo_file_should_show_thumbnail (f->in_sub));
	pick (f->sub, TRUE);
	check (stored_is (f->sub, NULL));
	check (nemo_file_should_show_thumbnail (f->in_sub));
	check (nemo_file_should_show_thumbnail (f->sub));
	check (nemo_file_should_show_thumbnail (f->in_other));

	/* A new default in Settings replaces the held pick. */
	nemo_config_set_enum (nemo_preferences, NEMO_PREFERENCES_SHOW_IMAGE_FILE_THUMBNAILS, NEMO_SPEED_TRADEOFF_ALWAYS);
	nemo_config_set_enum (nemo_preferences, NEMO_PREFERENCES_SHOW_IMAGE_FILE_THUMBNAILS, NEMO_SPEED_TRADEOFF_NEVER);
	check (!nemo_file_should_show_thumbnail (f->in_other));

	/* So does Reset view. */
	nemo_config_set_enum (nemo_preferences, NEMO_PREFERENCES_SHOW_IMAGE_FILE_THUMBNAILS, NEMO_SPEED_TRADEOFF_LOCAL_ONLY);
	pick (f->other, FALSE);
	check (stored_is (f->other, NULL));
	check (!nemo_file_should_show_thumbnail (f->in_sub));
	nemo_file_forget_show_thumbnails (f->other);
	check (nemo_file_should_show_thumbnail (f->in_sub));

	/* The held pick isn't read with remembering on. */
	pick (f->other, FALSE);
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS, TRUE);
	check (nemo_file_should_show_thumbnail (f->in_other));
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS, FALSE);
	check (!nemo_file_should_show_thumbnail (f->in_other));
}

int
main (int argc, char *argv[])
{
	char *dir, *scratch_config, *top_path, *sub_path, *other_path;
	Folders f;

	dir = test_scratch_dir ("nemo-showthumbs-XXXXXX", NULL);
	g_assert (dir != NULL);

	scratch_config = g_build_filename (dir, "config", NULL);
	g_mkdir_with_parents (scratch_config, 0700);
	test_scratch_point_config_at (scratch_config);

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS, TRUE);
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_INHERIT_SHOW_THUMBNAILS, FALSE);
	nemo_config_set_enum (nemo_preferences, NEMO_PREFERENCES_SHOW_IMAGE_FILE_THUMBNAILS, NEMO_SPEED_TRADEOFF_LOCAL_ONLY);

	f.top = make_folder (dir, "top", &top_path);
	f.sub = make_folder (top_path, "sub", &sub_path);
	f.other = make_folder (dir, "other", &other_path);
	f.in_sub = make_picture (sub_path, "a.png");
	f.in_other = make_picture (other_path, "b.png");

	/* In this order, since each goes on from the settings the last one left. */
	check_remembered (&f);
	check_inherited (&f);
	check_held (&f);

	nemo_metadata_store_flush ();
	nemo_file_unref (f.in_sub);
	nemo_file_unref (f.in_other);
	nemo_file_unref (f.sub);
	nemo_file_unref (f.other);
	nemo_file_unref (f.top);
	g_free (top_path);
	g_free (sub_path);
	g_free (other_path);
	g_free (scratch_config);
	g_free (dir);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return 1;
	}

	return 0;
}
