/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-pin-file-probe.c - Pin File and Unpin File from the menu.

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

/* Preloaded into the real program by test-nemo-acts-on-files, case "pin". In
 * the list view of a folder with a.txt, b.txt and c.txt it selects b.txt with
 * Select items matching, runs Pin File, then Unpin File. After each, the menu
 * has to offer the other one, and b.txt has to be the first row while pinned
 * and second after. One "ok" or "FAIL" line per check goes to
 * $NEMO_ACTSON_OUT, and "done" at the end. */

#define _GNU_SOURCE

#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

#include <gtk/gtk.h>

static FILE      *out;
static GList     *managers;
static GtkWidget *window;
static int        step;
static int        waited;

typedef GtkUIManager *(*UiManagerNewFunc) (void);

static void
manager_gone_cb (G_GNUC_UNUSED gpointer data, GObject *gone)
{
	managers = g_list_remove (managers, gone);
}

GtkUIManager *
gtk_ui_manager_new (void)
{
	static UiManagerNewFunc real;
	GtkUIManager *manager;

	if (real == NULL) {
		*(void **) &real = dlsym (RTLD_NEXT, "gtk_ui_manager_new");
	}
	manager = real ();
	managers = g_list_prepend (managers, manager);
	g_object_weak_ref (G_OBJECT (manager), manager_gone_cb, NULL);
	return manager;
}

static GtkAction *
find_action (const char *name)
{
	GList *m, *g;
	GtkAction *action = NULL;

	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	for (m = managers; m != NULL && action == NULL; m = m->next) {
		for (g = gtk_ui_manager_get_action_groups (m->data); g != NULL && action == NULL; g = g->next) {
			action = gtk_action_group_get_action (g->data, name);
		}
	}
	G_GNUC_END_IGNORE_DEPRECATIONS
	return action;
}

static gboolean
activate (const char *name)
{
	GtkAction *action = find_action (name);

	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	if (action == NULL || !gtk_action_is_sensitive (action)) {
		return FALSE;
	}
	gtk_action_activate (action);
	G_GNUC_END_IGNORE_DEPRECATIONS
	return TRUE;
}

static gboolean
shown (const char *name)
{
	GtkAction *action = find_action (name);
	gboolean visible;

	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	visible = action != NULL && gtk_action_get_visible (action);
	G_GNUC_END_IGNORE_DEPRECATIONS
	return visible;
}

static gboolean
is_a (gpointer object, const char *type_name)
{
	GType type = g_type_from_name (type_name);

	return type != 0 && object != NULL && g_type_is_a (G_OBJECT_TYPE (object), type);
}

static GtkWidget *
find_dialog (void)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l;
	GtkWidget *found = NULL;

	for (l = toplevels; l != NULL && found == NULL; l = l->next) {
		if (GTK_IS_DIALOG (l->data) && gtk_widget_get_visible (l->data)) {
			found = l->data;
		}
	}
	g_list_free (toplevels);
	return found;
}

static gboolean
select_by_pattern (const char *pattern)
{
	GtkWidget *dialog = find_dialog ();
	GtkWidget *entry;

	if (dialog == NULL) {
		return FALSE;
	}
	entry = g_object_get_data (G_OBJECT (dialog), "entry");
	if (entry == NULL) {
		return FALSE;
	}
	gtk_entry_set_text (GTK_ENTRY (entry), pattern);
	gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
	return TRUE;
}

static void
find_file_list (GtkWidget *widget, gpointer data)
{
	GtkTreeView **found = data;

	if (*found != NULL) {
		return;
	}
	if (GTK_IS_TREE_VIEW (widget) && gtk_widget_get_mapped (widget) &&
	    is_a (gtk_tree_view_get_model (GTK_TREE_VIEW (widget)), "NemoListModel")) {
		*found = GTK_TREE_VIEW (widget);
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_file_list, data);
	}
}

/* Whether any text column of the row at index is name. The list model's columns are made at run time, so none is looked up by number. */
static gboolean
row_is (int index, const char *name)
{
	GtkTreeView *list = NULL;
	GtkTreeModel *model;
	GtkTreeIter iter;
	gboolean found = FALSE;
	int column;

	find_file_list (window, &list);
	if (list == NULL) {
		return FALSE;
	}
	model = gtk_tree_view_get_model (list);
	if (!gtk_tree_model_iter_nth_child (model, &iter, NULL, index)) {
		return FALSE;
	}
	/* By the value's own type, since a column can be declared string and have something else in it. */
	for (column = 0; column < gtk_tree_model_get_n_columns (model) && !found; column++) {
		GValue value = G_VALUE_INIT;

		gtk_tree_model_get_value (model, &iter, column, &value);
		found = G_VALUE_HOLDS_STRING (&value) && g_strcmp0 (g_value_get_string (&value), name) == 0;
		g_value_unset (&value);
	}
	return found;
}

static void
report (gboolean passed, const char *what, const char *how)
{
	fprintf (out, "%s %s: %s\n", passed ? "ok" : "FAIL", what, how);
	fflush (out);
}

static void
finish (void)
{
	fprintf (out, "done\n");
	fflush (out);
}

static void
look (const char *what, gboolean pinned)
{
	gboolean pin = shown ("Pin File");
	gboolean unpin = shown ("Unpin File");
	gboolean first = row_is (0, "b.txt");
	gboolean second = row_is (1, "b.txt");
	char *how = g_strdup_printf ("Pin File shown %d, Unpin File shown %d, b.txt first %d, second %d", pin, unpin, first, second);

	report (pin == !pinned && unpin == pinned && (pinned ? first : second), what, how);
	g_free (how);
}

/* Steps: 1 select b.txt, 2 look, 3 pin, 4 look, 5 unpin, 6 look. Menus update from an idle, so each look waits a second. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	waited++;
	if (step == 0) {
		GList *toplevels, *l;

		/* 30 s, as a sanitizer build on a busy box can take most of 10 to map */
		if (waited > 300) {
			report (FALSE, "start", "timed out waiting for the window");
			finish ();
			return G_SOURCE_REMOVE;
		}
		toplevels = gtk_window_list_toplevels ();
		for (l = toplevels; l != NULL; l = l->next) {
			if (is_a (l->data, "NemoWindow") && gtk_widget_get_mapped (l->data)) {
				window = l->data;
			}
		}
		g_list_free (toplevels);
		if (window != NULL && waited >= 20) {
			step = 1;
			waited = 0;
		}
		return G_SOURCE_CONTINUE;
	}

	switch (step) {
	case 1:
		if (waited == 1 && !activate ("Select Pattern")) {
			report (FALSE, "select", "no Select items matching action");
			finish ();
			return G_SOURCE_REMOVE;
		}
		if (waited < 5) {
			break;
		}
		if (!select_by_pattern ("b.txt")) {
			if (waited > 50) {
				report (FALSE, "select", "Select items matching never opened");
				finish ();
				return G_SOURCE_REMOVE;
			}
			break;
		}
		step++;
		waited = 0;
		break;
	case 2:
	case 4:
	case 6:
		if (waited < 10) {
			break;
		}
		look (step == 2 ? "before" : step == 4 ? "pinned" : "unpinned", step == 4);
		if (step == 6) {
			finish ();
			return G_SOURCE_REMOVE;
		}
		step++;
		waited = 0;
		break;
	case 3:
	case 5:
		if (!activate (step == 3 ? "Pin File" : "Unpin File")) {
			report (FALSE, step == 3 ? "pin" : "unpin", "no action, or not sensitive");
			finish ();
			return G_SOURCE_REMOVE;
		}
		step++;
		waited = 0;
		break;
	default:
		break;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *path = g_getenv ("NEMO_ACTSON_OUT");

	if (path == NULL) {
		return;
	}
	/* Not into what the program starts, which would run this too. */
	g_unsetenv ("LD_PRELOAD");
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "a");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
