/* Shortcuts shared between windows. Each window is a process of its own and saves its whole map, so a change another window writes to the file is taken here, and a save here keeps it. A change made here and not saved yet survives both. Writing the file the way GTK does stands in for the other window. */

#include <config.h>

#include <string.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>

#ifndef G_OS_WIN32
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

#include <libnemo-private/nemo-shortcuts.h>
#include "test-scratch.h"
#include "test-check.h"
#include "test-main-loop.h"

#define PATH_A "<Actions>/TestActions/Alpha"
#define PATH_B "<Actions>/TestActions/Bravo"
#define PATH_C "<Actions>/TestActions/Charlie"

static char *file;
static int   unsaved_changes;	/* "changed" signals that would queue a save */

static guint
key_of (const char *path)
{
	GtkAccelKey key;

	return gtk_accel_map_lookup_entry (path, &key) ? key.accel_key : 0;
}

static void
other_window_writes (guint a, guint b, guint c)
{
	GString *text = g_string_new ("; nemo GtkAccelMap rc-file         -*- scheme -*-\n;\n");
	const char *paths[] = { PATH_A, PATH_B, PATH_C };
	guint keys[] = { a, b, c };
	guint i;

	/* 0 is a line left at its default, which GTK writes commented. */
	for (i = 0; i < G_N_ELEMENTS (paths); i++) {
		if (keys[i] != 0) {
			char *name = gtk_accelerator_name (keys[i], 0);

			g_string_append_printf (text, "(gtk_accel_path \"%s\" \"%s\")\n", paths[i], name);
			g_free (name);
		} else {
			g_string_append_printf (text, "; (gtk_accel_path \"%s\" \"F1\")\n", paths[i]);
		}
	}
	check (g_file_set_contents (file, text->str, -1, NULL));
	g_string_free (text, TRUE);
}

static gboolean
wait_for (const char *path, guint key)
{
	gint64 until = test_deadline (5);

	while (g_get_monotonic_time () < until) {
		while (g_main_context_iteration (NULL, FALSE)) {
		}
		if (key_of (path) == key) {
			return TRUE;
		}
		g_usleep (20000);
	}

	return FALSE;
}

static gboolean
file_has (const char *path, guint key)
{
	char *contents = NULL, *name, *line;
	gboolean found;

	if (!g_file_get_contents (file, &contents, NULL, NULL)) {
		return FALSE;
	}
	name = gtk_accelerator_name (key, 0);
	line = g_strdup_printf ("\n(gtk_accel_path \"%s\" \"%s\")\n", path, name);
	found = strstr (contents, line) != NULL;
	g_free (line);
	g_free (name);
	g_free (contents);

	return found;
}

static void
map_changed (G_GNUC_UNUSED GtkAccelMap *map, G_GNUC_UNUSED char *path,
	     G_GNUC_UNUSED guint key, G_GNUC_UNUSED GdkModifierType mods,
	     G_GNUC_UNUSED gpointer data)
{
	if (!nemo_shortcuts_file_taking ()) {
		unsaved_changes++;
	}
}

static void
check_other_window (void)
{
	int before;

	/* Changed here, waiting out the save delay. */
	gtk_accel_map_change_entry (PATH_B, GDK_KEY_F7, 0, TRUE);
	check (unsaved_changes == 1);

	/* Another window changes C. Its file still has B as it was when this
	   window read it, which isn't a change, so B stays as it is here. */
	other_window_writes (GDK_KEY_F6, GDK_KEY_F11, GDK_KEY_F8);
	check (wait_for (PATH_C, GDK_KEY_F8));
	check (key_of (PATH_B) == GDK_KEY_F7);
	check (key_of (PATH_A) == GDK_KEY_F6);
	check (unsaved_changes == 1);

	/* Saved before the file's change is seen: the save takes it first. */
	other_window_writes (GDK_KEY_F9, GDK_KEY_F11, GDK_KEY_F8);
	nemo_shortcuts_file_save ();
	check (key_of (PATH_A) == GDK_KEY_F9);
	check (file_has (PATH_A, GDK_KEY_F9));
	check (file_has (PATH_B, GDK_KEY_F7));
	check (file_has (PATH_C, GDK_KEY_F8));

	/* Its own save changes nothing here. */
	before = unsaved_changes;
	test_main_run_for (500);
	check (unsaved_changes == before);
	check (key_of (PATH_A) == GDK_KEY_F9 && key_of (PATH_B) == GDK_KEY_F7 && key_of (PATH_C) == GDK_KEY_F8);
}

static void
check_missing_lines (void)
{
	int before = unsaved_changes;

	/* A file with some lines missing takes nothing back, and a change in it
	   still counts. */
	check (g_file_set_contents (file, "(gtk_accel_path \"" PATH_C "\" \"F10\")\n", -1, NULL));
	check (wait_for (PATH_C, GDK_KEY_F10));
	check (key_of (PATH_A) == GDK_KEY_F9 && key_of (PATH_B) == GDK_KEY_F7);

	/* A key turned off in another window. */
	check (g_file_set_contents (file, "(gtk_accel_path \"" PATH_A "\" \"\")\n", -1, NULL));
	check (wait_for (PATH_A, 0));
	check (unsaved_changes == before);
}

#ifndef G_OS_WIN32
/* A save that can't be written whole, as on a full disk, leaves the old file as it was. */
static void
check_full_disk (void)
{
	struct rlimit had, tight;
	char *was = NULL, *now = NULL;

	nemo_shortcuts_file_save ();
	check (g_file_get_contents (file, &was, NULL, NULL));
	gtk_accel_map_change_entry (PATH_B, GDK_KEY_F12, 0, TRUE);
	check (getrlimit (RLIMIT_FSIZE, &had) == 0);
	tight = had;
	tight.rlim_cur = 32;
	signal (SIGXFSZ, SIG_IGN);
	check (setrlimit (RLIMIT_FSIZE, &tight) == 0);
	nemo_shortcuts_file_save ();
	check (setrlimit (RLIMIT_FSIZE, &had) == 0);
	check (g_file_get_contents (file, &now, NULL, NULL));
	check (g_strcmp0 (was, now) == 0);
	g_free (was);
	g_free (now);
	test_main_run_for (500);
}

/* A shortcut file that is a link into a dotfiles folder stays one, and what it leads to is what changes. */
static void
check_linked_file (const char *dir)
{
	char *dotfiles = g_build_filename (dir, "dotfiles", NULL);
	char *real = g_build_filename (dotfiles, "accels", NULL);

	check (g_mkdir (dotfiles, 0700) == 0);
	check (g_file_set_contents (real, "", -1, NULL));
	check (g_unlink (file) == 0);
	check (symlink (real, file) == 0);
	nemo_shortcuts_file_watch (file);
	gtk_accel_map_change_entry (PATH_C, GDK_KEY_F5, 0, TRUE);
	nemo_shortcuts_file_save ();
	check (g_file_test (file, G_FILE_TEST_IS_SYMLINK));
	check (file_has (PATH_C, GDK_KEY_F5));
	g_free (real);
	g_free (dotfiles);
}
#endif

int
main (int argc, char **argv)
{
	char *dir;

	/* Key names need the display's keymap. */
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	dir = test_scratch_dir ("nemo-shortcuts-file-XXXXXX", NULL);
	g_assert_nonnull (dir);
	file = g_build_filename (dir, "accels", NULL);

	gtk_accel_map_add_entry (PATH_A, GDK_KEY_F1, 0);
	gtk_accel_map_add_entry (PATH_B, GDK_KEY_F2, 0);
	gtk_accel_map_add_entry (PATH_C, GDK_KEY_F3, 0);

	/* Start up the way the app does: load, then watch. */
	other_window_writes (GDK_KEY_F6, GDK_KEY_F11, 0);
	gtk_accel_map_load (file);
	nemo_shortcuts_file_watch (file);
	check (key_of (PATH_A) == GDK_KEY_F6);
	check (key_of (PATH_B) == GDK_KEY_F11);
	g_signal_connect (gtk_accel_map_get (), "changed", G_CALLBACK (map_changed), NULL);

	check_other_window ();
	check_missing_lines ();
#ifndef G_OS_WIN32
	check_full_disk ();
	check_linked_file (dir);
#endif

	g_free (file);
	g_free (dir);

	return failures == 0 ? 0 : 1;
}
