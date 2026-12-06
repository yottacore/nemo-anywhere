/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-trash-closed-view-probe.c - a trash job that ends after its
   window closed, from inside the program.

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

/* Preloaded into the program, which opens a folder holding victim.txt in the list view. The file is selected and Move to Trash picked from the Edit menu, and the trash job stops at the delete test guard. The window is closed while it waits, and once the view is freed the guard is answered Cancel, so the job ends canceled. The job's done callback used to set a field on the view it was handed, which by then was gone (2026120111000655).
 *
 * gvfs's trash backend isn't in the test image, so a stand-in trash scheme is registered when the window shows, as the Windows build registers its own. Its folder stays empty, since the trash is canceled.
 *
 * A write into freed memory is silent in a plain build, so free() is wrapped here. The block that held the view is kept back and filled with a pattern rather than freed. A pointer read from it then faults, and a write to it shows when the pattern is checked. A sanitizer build has no wrap at all, since the sanitizer watches freed memory itself, and a preloaded free() comes ahead of the sanitizer's and gets calls before it has started, which crashed the program at start.
 *
 * NEMO_TRASHCLOSED_FOLDER names the folder and NEMO_TRASHCLOSED_TRASH the stand-in trash. Writes "ok"/"FAIL" lines and "done" to NEMO_TRASHCLOSED_OUT, at the end of the steps or at exit, whichever comes first. */

/* Older glibc, such as the release image's 2.35, gives RTLD_NEXT only under _GNU_SOURCE. */
#define _GNU_SOURCE

#include <dlfcn.h>
#ifdef __APPLE__
/* Never loaded on macOS, since the test skips there, but still built. */
#include <malloc/malloc.h>
#define malloc_usable_size malloc_size
#else
#include <malloc.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#if defined (__has_feature)
#if __has_feature (address_sanitizer)
#define PROBE_SANITIZED 1
#endif
#endif
#if defined (__SANITIZE_ADDRESS__)
#define PROBE_SANITIZED 1
#endif

#define POISON 0xa5

static FILE       *out;
static const char *folder_path;
static GtkWidget  *window;
static GtkWidget  *pane;
static GtkWidget  *guard;
static int         waited;
static int         step;
static int         step_at;
static gboolean    finished;
static gboolean    view_finalized;

#ifdef PROBE_SANITIZED
static const gboolean sanitizer = TRUE;
#else
static const gboolean sanitizer = FALSE;
static void (*next_free) (void *);
static __thread gboolean resolving;
static char *watch_at;
#endif
static unsigned char *kept;
static size_t kept_size;

#ifndef PROBE_SANITIZED

/* The view's block, kept back and filled when it would be freed. */
void
free (void *p)
{
	void (*real) (void *) = __atomic_load_n (&next_free, __ATOMIC_ACQUIRE);
	char *at;

	if (real == NULL) {
		/* dlsym can free its own scratch, which is left to leak */
		if (resolving) {
			return;
		}
		resolving = TRUE;
		real = (void (*) (void *)) dlsym (RTLD_NEXT, "free");
		resolving = FALSE;
		__atomic_store_n (&next_free, real, __ATOMIC_RELEASE);
	}

	at = __atomic_load_n (&watch_at, __ATOMIC_ACQUIRE);
	if (at != NULL && p != NULL && (char *) p <= at && at < (char *) p + malloc_usable_size (p)) {
		__atomic_store_n (&watch_at, NULL, __ATOMIC_RELEASE);
		kept_size = malloc_usable_size (p);
		memset (p, POISON, kept_size);
		kept = p;
		return;
	}

	real (p);
}
#endif

static void
report (gboolean passed, const char *what)
{
	fprintf (out, "%s %s\n", passed ? "ok" : "FAIL", what);
	fflush (out);
}

static gboolean
pattern_intact (void)
{
	size_t i;

	for (i = 0; i < kept_size; i++) {
		if (kept[i] != POISON) {
			return FALSE;
		}
	}
	return TRUE;
}

static void
finish (void)
{
	char *victim;

	if (finished) {
		return;
	}
	finished = TRUE;

	if (view_finalized) {
		if (sanitizer) {
			report (TRUE, "the freed view is left to the sanitizer to watch");
		} else {
			report (kept != NULL && pattern_intact (), "nothing wrote to the freed view");
		}
		victim = g_build_filename (folder_path, "victim.txt", NULL);
		report (g_file_test (victim, G_FILE_TEST_EXISTS), "the canceled trash left the file");
		g_free (victim);
	}
	fprintf (out, "done\n");
	fflush (out);
}

/* Runs as GObject's finalize clears the view's data, just before its block is freed. */
static void
view_gone (gpointer view)
{
	view_finalized = TRUE;
#ifndef PROBE_SANITIZED
	__atomic_store_n (&watch_at, (char *) view, __ATOMIC_RELEASE);
#else
	(void) view;
#endif
}

/* gvfs's trash isn't here, and without a trash scheme the view hides Move to Trash. Every trash address names an empty folder. */
static GFile *
stand_in_trash (G_GNUC_UNUSED GVfs *vfs, G_GNUC_UNUSED const char *identifier, G_GNUC_UNUSED gpointer data)
{
	return g_file_new_for_path (g_getenv ("NEMO_TRASHCLOSED_TRASH"));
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
find_toplevel (const char *type_name, const char *title)
{
	GList *toplevels, *l;
	GtkWidget *found = NULL;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL; l = l->next) {
		if (is_a (l->data, type_name) && gtk_widget_get_mapped (l->data) &&
		    (title == NULL || g_strcmp0 (gtk_window_get_title (l->data), title) == 0)) {
			found = l->data;
		}
	}
	g_list_free (toplevels);

	return found;
}

/* The menu bar's item for an action, through the submenus. */
static GtkWidget *
find_menu_item (GtkWidget *widget, const char *action_name)
{
	GtkWidget *found = NULL;
	GList *children, *l;

	if (GTK_IS_MENU_ITEM (widget)) {
		G_GNUC_BEGIN_IGNORE_DEPRECATIONS
		GtkAction *action = gtk_activatable_get_related_action (GTK_ACTIVATABLE (widget));
		G_GNUC_END_IGNORE_DEPRECATIONS

		if (action != NULL && g_strcmp0 (gtk_action_get_name (action), action_name) == 0) {
			return widget;
		}
		if (gtk_menu_item_get_submenu (GTK_MENU_ITEM (widget)) != NULL) {
			return find_menu_item (gtk_menu_item_get_submenu (GTK_MENU_ITEM (widget)), action_name);
		}
	}
	if (GTK_IS_CONTAINER (widget)) {
		children = gtk_container_get_children (GTK_CONTAINER (widget));
		for (l = children; l != NULL && found == NULL; l = l->next) {
			found = find_menu_item (l->data, action_name);
		}
		g_list_free (children);
	}
	return found;
}

static gboolean
find_pane (void)
{
	GtkWidget *view = find_widget (window, "NemoView");
	GtkWidget *child = view != NULL ? gtk_bin_get_child (GTK_BIN (view)) : NULL;

	if (child == NULL || !GTK_IS_TREE_VIEW (child) || !gtk_widget_get_mapped (child)) {
		return FALSE;
	}
	pane = child;
	return TRUE;
}

static int
item_count (void)
{
	GtkTreeModel *model = gtk_tree_view_get_model (GTK_TREE_VIEW (pane));

	return model != NULL ? gtk_tree_model_iter_n_children (model, NULL) : 0;
}

/* Up to 60 seconds in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const char *title;
	char *base;
	gboolean found;
	GtkTreePath *path;
	GtkWidget *trash_item;
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	GtkAction *action;
	G_GNUC_END_IGNORE_DEPRECATIONS

	if (++waited > 600) {
		report (FALSE, "the steps finished in time");
		finish ();
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = find_toplevel ("NemoWindow", NULL);
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		base = g_path_get_basename (folder_path);
		found = title != NULL && g_str_has_prefix (title, base);
		g_free (base);
		if (!found) {
			return G_SOURCE_CONTINUE;
		}
		/* Before the selection, which sets what the menus show. */
		if (!g_strv_contains (g_vfs_get_supported_uri_schemes (g_vfs_get_default ()), "trash")) {
			g_vfs_register_uri_scheme (g_vfs_get_default (), "trash", stand_in_trash, NULL, NULL, NULL, NULL, NULL);
		}
		break;
	case 1:
		/* Past the delete key's grace after the window takes focus, too. */
		if (waited - step_at < 20 || !find_pane () || item_count () < 1) {
			if (waited - step_at > 200) {
				report (FALSE, "the folder listed its file");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "the folder listed its file");
		g_object_set_data_full (G_OBJECT (find_widget (window, "NemoView")),
					"trash-closed-probe", find_widget (window, "NemoView"), view_gone);
		gtk_widget_grab_focus (pane);
		path = gtk_tree_path_new_from_indices (0, -1);
		gtk_tree_view_set_cursor (GTK_TREE_VIEW (pane), path, NULL, FALSE);
		gtk_tree_path_free (path);
		break;
	case 2:
		/* Edit, Move to Trash, once the selection has set the menus. */
		trash_item = find_menu_item (window, "Trash");
		G_GNUC_BEGIN_IGNORE_DEPRECATIONS
		action = trash_item != NULL ? gtk_activatable_get_related_action (GTK_ACTIVATABLE (trash_item)) : NULL;
		if (action == NULL || !gtk_action_is_sensitive (action) || !gtk_action_is_visible (action)) {
			if (waited - step_at > 100) {
				fprintf (out, "FAIL Move to Trash can be picked (%s)\n",
					 action == NULL ? "no item" : !gtk_action_is_visible (action) ? "hidden" : "grayed");
				fflush (out);
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		gtk_action_activate (action);
		G_GNUC_END_IGNORE_DEPRECATIONS
		break;
	case 3:
		guard = find_toplevel ("GtkDialog", "Delete/overwrite test guard");
		if (guard == NULL) {
			if (waited - step_at > 100) {
				report (FALSE, "the trash stopped at the test guard");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (TRUE, "the trash stopped at the test guard");
		/* As the title bar's close button does. */
		gtk_window_close (GTK_WINDOW (window));
		window = NULL;
		break;
	case 4:
		if (!view_finalized) {
			if (waited - step_at > 100) {
				report (FALSE, "the closed window's view was freed");
				finish ();
				return G_SOURCE_REMOVE;
			}
			return G_SOURCE_CONTINUE;
		}
		report (find_toplevel ("NemoWindow", NULL) == NULL, "the window closed");
		report (TRUE, "the closed window's view was freed");
		gtk_dialog_response (GTK_DIALOG (guard), GTK_RESPONSE_CANCEL);
		break;
	case 5:
		/* The job ends on the next turns of the loop. The program may quit then too, and finish runs at exit. */
		if (waited - step_at < 30) {
			return G_SOURCE_CONTINUE;
		}
		finish ();
		return G_SOURCE_REMOVE;
	}

	step++;
	step_at = waited;
	return G_SOURCE_CONTINUE;
}

__attribute__((destructor)) static void
stop (void)
{
	if (out != NULL) {
		finish ();
	}
}

__attribute__((constructor)) static void
start (void)
{
	const char *path = g_getenv ("NEMO_TRASHCLOSED_OUT");

	folder_path = g_getenv ("NEMO_TRASHCLOSED_FOLDER");
	if (path == NULL || folder_path == NULL) {
		return;
	}
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "w");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
