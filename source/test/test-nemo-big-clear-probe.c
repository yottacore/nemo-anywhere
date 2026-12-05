/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-big-clear-probe.c - what reloading a big folder costs the list
   view, from inside the program.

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

/* Preloaded into the program, which opens a folder of NEMO_BIGCLEAR_ROWS rows in the list view, the first a sub-folder of NEMO_BIGCLEAR_KIDS files. With the cursor on the first row, Ctrl+R reloads it. Emptying the view must not walk the cursor down the rows, and must stay under NEMO_BIGCLEAR_CPU_MS of CPU, where it took 2.6 s at 30,000 rows (2026112815520020). The view must keep its model and search column, and the rows must come back. Then the sub-folder is opened, the cursor put on its first file, and the sub-folder moved away by another program, with the same limits on its rows going. Writes "ok"/"FAIL" lines and "done" to NEMO_BIGCLEAR_OUT. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

/* The old code moved the cursor once per row. Setting the model back and placing the cursor after a reload take only a few moves. */
#define MAX_CURSOR_MOVES 10

static FILE         *out;
static int           rows;
static int           kids;
static int           deleting;
static gboolean      kids_only;
static const char   *folder_path;
static int           max_clear_cpu_ms;
static GtkWidget    *window;
static GtkTreeView  *tree_view;
static GtkTreeModel *model;
static int           search_column;
static int           waited;
static int           step;
static int           step_at;
static int           cursor_moves;
static int           deleted;
static gint64        clear_cpu_start;
static gint64        clear_cpu_end;

static void
report (gboolean passed, const char *what)
{
	fprintf (out, "%s %s\n", passed ? "ok" : "FAIL", what);
	fflush (out);
}

static void
finish (void)
{
	fprintf (out, "done\n");
	fflush (out);
}

static gint64
thread_cpu_us (void)
{
	struct timespec ts;

	clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
	return (gint64) ts.tv_sec * G_USEC_PER_SEC + ts.tv_nsec / 1000;
}

static gboolean
is_a (gpointer object, const char *type_name)
{
	GType type = g_type_from_name (type_name);

	return type != 0 && object != NULL && g_type_is_a (G_OBJECT_TYPE (object), type);
}

typedef struct {
	const char *type_name;
	GtkWidget  *found;
} Find;

static void
find_cb (GtkWidget *widget, gpointer data)
{
	Find *find = data;

	if (find->found != NULL) {
		return;
	}
	if (is_a (widget, find->type_name) && gtk_widget_get_mapped (widget)) {
		find->found = widget;
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_cb, data);
	}
}

static GtkWidget *
find_widget (GtkWidget *within, const char *type_name)
{
	Find find = { type_name, NULL };

	find_cb (within, &find);
	return find.found;
}

static GtkWidget *
find_toplevel (const char *type_name)
{
	GList *toplevels, *l;
	GtkWidget *found = NULL;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL; l = l->next) {
		if (is_a (l->data, type_name) && gtk_widget_get_mapped (l->data)) {
			found = l->data;
		}
	}
	g_list_free (toplevels);

	return found;
}

static void
send_key_event (GdkEventType type, guint keyval, GdkModifierType state)
{
	GdkDisplay *display = gtk_widget_get_display (window);
	GdkKeymapKey *keys = NULL;
	gint n_keys = 0;
	GdkEvent *event;

	event = gdk_event_new (type);
	event->key.window = g_object_ref (gtk_widget_get_window (window));
	event->key.send_event = TRUE;
	event->key.time = GDK_CURRENT_TIME;
	event->key.keyval = keyval;
	event->key.state = state;
	if (gdk_keymap_get_entries_for_keyval (gdk_keymap_get_for_display (display), keyval,
					       &keys, &n_keys) && n_keys > 0) {
		event->key.hardware_keycode = (guint16) keys[0].keycode;
		event->key.group = (guint8) keys[0].group;
	}
	g_free (keys);
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (display)));
	gtk_main_do_event (event);
	gdk_event_free (event);
}

static void
key (guint keyval, GdkModifierType state)
{
	send_key_event (GDK_KEY_PRESS, keyval, state);
	send_key_event (GDK_KEY_RELEASE, keyval, state);
}

static int
row_count (void)
{
	GtkTreeModel *shown = gtk_tree_view_get_model (tree_view);

	return shown != NULL ? gtk_tree_model_iter_n_children (shown, NULL) : -1;
}

static void
cursor_changed_cb (G_GNUC_UNUSED GtkTreeView *view, G_GNUC_UNUSED gpointer data)
{
	cursor_moves++;
}

/* Times the rows going alone, from the first to the last top-level one, so loading them again doesn't count. For an open folder it's to its last file, since the column widths are measured again before the folder's own row goes, which is 2026112815520123. */
static void
row_deleted_cb (G_GNUC_UNUSED GtkTreeModel *m, GtkTreePath *path, G_GNUC_UNUSED gpointer data)
{
	if (deleted == 0 && clear_cpu_start == 0) {
		clear_cpu_start = thread_cpu_us ();
	}
	if (kids_only && gtk_tree_path_get_depth (path) > 1) {
		clear_cpu_end = thread_cpu_us ();
	} else if (gtk_tree_path_get_depth (path) == 1) {
		deleted++;
		if (deleted == deleting && !kids_only) {
			clear_cpu_end = thread_cpu_us ();
		}
	}
}

static void
watch (int how_many, gboolean only_kids)
{
	kids_only = only_kids;
	cursor_moves = 0;
	deleted = 0;
	deleting = how_many;
	clear_cpu_start = clear_cpu_end = 0;
	g_signal_connect (tree_view, "cursor-changed", G_CALLBACK (cursor_changed_cb), NULL);
	g_signal_connect (model, "row-deleted", G_CALLBACK (row_deleted_cb), NULL);
}

static void
report_cost (const char *what_went)
{
	char *what;

	g_signal_handlers_disconnect_by_func (tree_view, cursor_changed_cb, NULL);
	g_signal_handlers_disconnect_by_func (model, row_deleted_cb, NULL);

	what = g_strdup_printf ("the cursor moved %d times while %s went (at most %d)",
				cursor_moves, what_went, MAX_CURSOR_MOVES);
	report (cursor_moves <= MAX_CURSOR_MOVES, what);
	g_free (what);

	what = g_strdup_printf ("removing %s took %d ms of CPU (under %d)",
				what_went, (int) ((clear_cpu_end - clear_cpu_start) / 1000), max_clear_cpu_ms);
	report (clear_cpu_end > 0 && (clear_cpu_end - clear_cpu_start) / 1000 < max_clear_cpu_ms, what);
	g_free (what);
}

static int
kid_count (void)
{
	GtkTreeIter iter;
	GtkTreeModel *shown = gtk_tree_view_get_model (tree_view);

	return shown != NULL && gtk_tree_model_get_iter_first (shown, &iter) ?
		gtk_tree_model_iter_n_children (shown, &iter) : -1;
}

static gboolean
give_up (int limit, const char *what)
{
	if (waited - step_at <= limit) {
		return FALSE;
	}
	report (FALSE, what);
	finish ();
	return TRUE;
}

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	GtkWidget *list;
	GtkTreePath *path;
	char *what, *from, *to;

	waited++;
	switch (step) {
	case 0:
		window = find_toplevel ("NemoWindow");
		list = window != NULL ? find_widget (window, "NemoListView") : NULL;
		if (list != NULL) {
			tree_view = GTK_TREE_VIEW (find_widget (list, "GtkTreeView"));
		}
		if (tree_view == NULL || row_count () != rows) {
			return give_up (1200, "the list view showed the folder") ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
		}
		break;
	case 1:
		/* Let the folder settle before the clock starts. */
		if (waited - step_at < 20) {
			return G_SOURCE_CONTINUE;
		}
		model = gtk_tree_view_get_model (tree_view);
		search_column = gtk_tree_view_get_search_column (tree_view);
		path = gtk_tree_path_new_first ();
		gtk_tree_view_set_cursor (tree_view, path, NULL, FALSE);
		gtk_tree_path_free (path);
		watch (rows, FALSE);
		key (GDK_KEY_r, GDK_CONTROL_MASK);
		break;
	case 2:
		if (deleted < rows || row_count () != rows) {
			return give_up (1200, "the reload ended") ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
		}
		what = g_strdup_printf ("%d rows", rows);
		report_cost (what);
		g_free (what);
		report (gtk_tree_view_get_model (tree_view) == model, "the view kept its model");
		report (gtk_tree_view_get_search_column (tree_view) == search_column,
			"the view kept its search column");
		report (row_count () == rows, "the rows came back");

		/* The sub-folder sorts first. */
		path = gtk_tree_path_new_first ();
		gtk_tree_view_expand_row (tree_view, path, FALSE);
		gtk_tree_path_free (path);
		break;
	case 3:
		if (kid_count () != kids) {
			return give_up (1200, "the sub-folder opened") ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
		}
		break;
	case 4:
		if (waited - step_at < 20) {
			return G_SOURCE_CONTINUE;
		}
		path = gtk_tree_path_new_from_string ("0:0");
		gtk_tree_view_set_cursor (tree_view, path, NULL, FALSE);
		gtk_tree_path_free (path);
		watch (1, TRUE);
		/* Another program moves it away, so the open folder's rows go with it. */
		from = g_build_filename (folder_path, "aaa_sub", NULL);
		to = g_strconcat (folder_path, "-sub-gone", NULL);
		if (g_rename (from, to) != 0) {
			report (FALSE, "the sub-folder was moved away");
			finish ();
			g_free (from);
			g_free (to);
			return G_SOURCE_REMOVE;
		}
		g_free (from);
		g_free (to);
		break;
	case 5:
		if (deleted < 1) {
			return give_up (1200, "the sub-folder left the view") ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
		}
		what = g_strdup_printf ("an open folder of %d files", kids);
		report_cost (what);
		g_free (what);
		report (row_count () == rows - 1, "the rest of the folder stayed");
		finish ();
		return G_SOURCE_REMOVE;
	}

	step++;
	step_at = waited;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
start (void)
{
	const char *path = g_getenv ("NEMO_BIGCLEAR_OUT");
	const char *count = g_getenv ("NEMO_BIGCLEAR_ROWS");
	const char *limit = g_getenv ("NEMO_BIGCLEAR_CPU_MS");
	const char *kid_number = g_getenv ("NEMO_BIGCLEAR_KIDS");

	folder_path = g_getenv ("NEMO_BIGCLEAR_FOLDER");
	if (path == NULL || count == NULL || limit == NULL || kid_number == NULL || folder_path == NULL) {
		return;
	}
	rows = atoi (count);
	kids = atoi (kid_number);
	max_clear_cpu_ms = atoi (limit);
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "w");
	/* Thumbnailers inherit LD_PRELOAD, and their copy would truncate the file. */
	g_unsetenv ("NEMO_BIGCLEAR_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
