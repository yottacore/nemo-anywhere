/* Leaving a field on the Shortcut page saves it only when it was edited. A
 * shortcut that couldn't be read shows empty fields, and leaving one of those
 * once counted as an edit. Windows-only. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-shortcut-win32.h>

#include "nemo-shortcut-properties.h"

#include "test-scratch.h"
#include "test-check.h"

static void
settle (void)
{
	int i;

	for (i = 0; i < 10; i++) {
		while (gtk_events_pending ()) {
			gtk_main_iteration ();
		}
		g_usleep (10000);
	}
}

static gboolean
dialog_up (void)
{
	GList *windows = gtk_window_list_toplevels ();
	GList *l;
	gboolean found = FALSE;

	for (l = windows; l != NULL; l = l->next) {
		found = found || GTK_IS_DIALOG (l->data);
	}
	g_list_free (windows);

	return found;
}

static void
leave (GtkWidget *entry)
{
	GdkEvent *event = gdk_event_new (GDK_FOCUS_CHANGE);

	event->focus_change.window = g_object_ref (gtk_widget_get_window (entry));
	event->focus_change.in = FALSE;
	gtk_widget_send_focus_change (entry, event);
	gdk_event_free (event);
	settle ();
}

/* The page in a window, as Properties shows it. */
static GtkWidget *
open_page (const char *path, GtkWidget **grid)
{
	GtkWidget *window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	GtkSizeGroup *labels = gtk_size_group_new (GTK_SIZE_GROUP_HORIZONTAL);
	char *uri = g_filename_to_uri (path, NULL, NULL);
	GList *files = g_list_prepend (NULL, nemo_file_get_by_uri (uri));
	GtkWidget *box = nemo_shortcut_properties_make_box (labels, files);
	GList *children = gtk_container_get_children (GTK_CONTAINER (box));

	*grid = children->data;
	gtk_container_add (GTK_CONTAINER (window), box);
	gtk_widget_show_all (window);
	settle ();

	g_list_free (children);
	nemo_file_list_free (files);
	g_object_unref (labels);
	g_free (uri);

	return window;
}

/* In the order they're shown. */
static GtkWidget *
entry_at (GtkWidget *grid, int row)
{
	return gtk_grid_get_child_at (GTK_GRID (grid), 1, row);
}

static void
leave_every_field (GtkWidget *grid)
{
	int row;

	for (row = 0; row < 4; row++) {
		GtkWidget *entry = entry_at (grid, row);

		check (GTK_IS_ENTRY (entry));
		if (GTK_IS_ENTRY (entry)) {
			leave (entry);
		}
	}
}

static gboolean
same_bytes (const char *path, const char *want, gsize want_length)
{
	char *got = NULL;
	gsize length = 0;
	gboolean same = g_file_get_contents (path, &got, &length, NULL) &&
		length == want_length && memcmp (got, want, length) == 0;

	g_free (got);
	return same;
}

static void
check_unreadable (const char *dir)
{
	static const char junk[] = "this was never a shortcut";
	char *path = g_build_filename (dir, "junk.lnk", NULL);
	GtkWidget *window, *grid;

	check (g_file_set_contents (path, junk, sizeof (junk), NULL));
	window = open_page (path, &grid);
	check (!gtk_widget_get_sensitive (grid));
	leave_every_field (grid);
	check (same_bytes (path, junk, sizeof (junk)));
	check (!dialog_up ());

	gtk_widget_destroy (window);
	g_free (path);
}

static void
check_good (const char *dir)
{
	char *target = g_build_filename (dir, "target.txt", NULL);
	char *path = g_build_filename (dir, "good.lnk", NULL);
	char *before = NULL;
	gsize length = 0;
	NemoShortcutInfo info;
	GtkWidget *window, *grid;

	check (g_file_set_contents (target, "x", -1, NULL));
	check (nemo_shortcut_win32_create (target, path, NULL, NULL, NULL, NULL));
	check (g_file_get_contents (path, &before, &length, NULL));

	window = open_page (path, &grid);
	check (gtk_widget_get_sensitive (grid));
	leave_every_field (grid);
	check (same_bytes (path, before, length));

	/* An edit is still saved. */
	gtk_entry_set_text (GTK_ENTRY (entry_at (grid, 3)), "a comment");
	leave (entry_at (grid, 3));
	check (nemo_shortcut_win32_read_info (path, &info, NULL));
	check (g_strcmp0 (info.description, "a comment") == 0);
	check (info.target != NULL && g_str_has_suffix (info.target, "target.txt"));
	check (!dialog_up ());
	nemo_shortcut_info_clear (&info);

	gtk_widget_destroy (window);
	g_free (before);
	g_free (path);
	g_free (target);
}

int
main (int argc, char *argv[])
{
	char *tmp = test_scratch_config_home ("nemo-shortcut-props-XXXXXX");

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		g_free (tmp);
		return 77;
	}
	nemo_global_preferences_init ();

	check_unreadable (tmp);
	check_good (tmp);
	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("PASS\n");
	return EXIT_SUCCESS;
}
