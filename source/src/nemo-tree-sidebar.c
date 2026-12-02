/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* 
 * Copyright (C) 2000, 2001 Eazel, Inc
 * Copyright (C) 2002 Anders Carlsson
 * Copyright (C) 2002 Darin Adler
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public
 * License along with this program; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin Street - Suite 500,
 * Boston, MA 02110-1335, USA.
 *
 * Authors: 
 *       Maciej Stachowiak <mjs@eazel.com>
 *       Anders Carlsson <andersca@gnu.org>
 *       Darin Adler <darin@bentspoon.com>
 */

/* fm-tree-view.c - tree sidebar panel
 */

#include <config.h>

#include "nemo-tree-sidebar.h"

#include "nemo-actions.h"
#include "nemo-error-reporting.h"
#include "nemo-tree-sidebar-model.h"
#include "nemo-view.h"
#include "nemo-properties-window.h"
#include "nemo-window-slot.h"

#include <libnemo-private/nemo-clipboard.h>
#include <libnemo-private/nemo-clipboard-monitor.h>
#include <libnemo-private/nemo-dnd.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-affirmative.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-icon-names.h>
#include <libnemo-private/nemo-program-choosing.h>
#include <libnemo-private/nemo-row-hover.h>
#include <libnemo-private/nemo-tree-view-drag-dest.h>
#include <libnemo-private/nemo-module.h>
#include <libnemo-private/nemo-action-manager.h>
#include <libnemo-private/nemo-action.h>
#include <libnemo-private/nemo-ui-utilities.h>
#include <libnemo-private/nemo-user-text.h>

#include <string.h>
#include <eel/eel-gtk-extensions.h>
#include <gtk/gtk.h>
#include <glib/gi18n.h>
#include <gio/gio.h>

#define DEBUG_FLAG NEMO_DEBUG_LIST_VIEW
#include <libnemo-private/nemo-debug.h>

typedef struct {
        GObject parent;
} FMTreeViewProvider;

typedef struct {
        GObjectClass parent;
} FMTreeViewProviderClass;


struct FMTreeViewDetails {
	NemoWindow *window;
	GtkTreeView *tree_widget;
	GtkTreeViewColumn *name_column;
	GtkCellRenderer *name_cell;
	/* The name's entry while a rename is open. */
	GtkCellEditable *rename_entry;
	char *rename_from;
	/* The folder being renamed. A row added above it moves its path, and the edit stays open. */
	NemoFile *rename_file;
	/* Moving the cursor to a row for its rename doesn't pick it. */
	gboolean selection_pinned;
	/* Nemo Anywhere's dim checkmarks. Column 0 under that model, and out
	   of the tree under the others. */
	GtkTreeViewColumn *checkmark_column;
	GtkCellRenderer *checkmark_cell;
	/* The content view the tree has marked whole, weak. */
	NemoView *marked_view;
	GtkTreeModelSort *sort_model;
	FMTreeModel *child_model;

	GVolumeMonitor *volume_monitor;

	NemoFile *activation_file;
	NemoWindowOpenFlags activation_flags;

	NemoTreeViewDragDest *drag_dest;

	char *selection_location;
	gboolean selecting;

	guint show_selection_idle_id;
	guint hscroll_idle_id;
	gboolean hscroll_wanted;
	gulong clipboard_handler_id;

	GtkWidget *popup_menu;
	EelMenuPress menu_press;

	NemoFile *popup_file;
	GtkTreeRowReference *popup_row;
	guint popup_file_idle_handler;
	
	guint selection_changed_timer;
	/* Nemo Anywhere: a Ctrl+Up or Ctrl+Down took the cursor off on its own. */
	gboolean focus_adrift;

    NemoActionManager *action_manager;
    gulong actions_changed_id;
    guint actions_changed_idle_id;

    GtkUIManager *ui_manager;
    GtkActionGroup *tv_action_group;
    guint tv_action_group_merge_id;
    GtkActionGroup *action_action_group;
    guint action_action_group_merge_id;

    gboolean actions_need_update;

    guint hidden_files_changed_id;
    guint sort_directories_first : 1;
    guint sort_favorites_first : 1;
};

typedef struct {
	GList *uris;
	FMTreeView *view;
} PrependURIParameters;

static GdkAtom copied_files_atom;

static NemoWindowOpenFlags tree_rules_open_flags (void);
static void  fm_tree_view_activate_file     (FMTreeView *view, 
			    		     NemoFile *file,
					     NemoWindowOpenFlags flags);

static void popup_menu (FMTreeView *view, GdkEventButton *event);
static void rebuild_menu (FMTreeView *view);
// static void create_popup_menu (FMTreeView *view);

// static void add_action_popup_items (FMTreeView *view);

G_DEFINE_TYPE (FMTreeView, fm_tree_view, GTK_TYPE_SCROLLED_WINDOW)
#define parent_class fm_tree_view_parent_class

static void
notify_clipboard_info (G_GNUC_UNUSED NemoClipboardMonitor *monitor,
                       NemoClipboardInfo *info,
                       FMTreeView *view)
{
	if (info != NULL && info->cut) {
		fm_tree_model_set_highlight_for_files (view->details->child_model, info->files);
	} else {
		fm_tree_model_set_highlight_for_files (view->details->child_model, NULL);
	}
}


static gboolean
show_iter_for_file (FMTreeView *view, NemoFile *file, GtkTreeIter *iter)
{
	GtkTreeModel *model;
	NemoFile *parent_file;
	GtkTreeIter parent_iter;
	GtkTreePath *path, *sort_path;
	GtkTreeIter cur_iter;

	if (view->details->child_model == NULL) {
		return FALSE;
	}
	model = GTK_TREE_MODEL (view->details->child_model);

	/* check if file is visible in the same root as the currently selected folder is */
	gtk_tree_view_get_cursor (view->details->tree_widget, &path, NULL);
	if (path != NULL) {
		if (gtk_tree_model_get_iter (model, &cur_iter, path) &&
		    fm_tree_model_file_get_iter (view->details->child_model, iter,
						 file, &cur_iter)) {
			gtk_tree_path_free (path);
			return TRUE;
		}
		gtk_tree_path_free (path);
	}
	/* check if file is visible at all */
	if (fm_tree_model_file_get_iter (view->details->child_model,
					       iter, file, NULL)) {
		return TRUE;
	}

	parent_file = nemo_file_get_parent (file);

	if (parent_file == NULL) {
		return FALSE;
	}
	if (!show_iter_for_file (view, parent_file, &parent_iter)) {
		nemo_file_unref (parent_file);
		return FALSE;
	}
	nemo_file_unref (parent_file);

	if (parent_iter.user_data == NULL || parent_iter.stamp == 0) {
		return FALSE;
	}
	fm_tree_model_expect_children (view->details->child_model, &parent_iter);
	path = gtk_tree_model_get_path (model, &parent_iter);
	sort_path = gtk_tree_model_sort_convert_child_path_to_path
		(view->details->sort_model, path);
	gtk_tree_path_free (path);
	gtk_tree_view_expand_row (view->details->tree_widget, sort_path, FALSE);
	gtk_tree_path_free (sort_path);

	return FALSE;
}

static void
refresh_highlight (FMTreeView *view)
{
	NemoClipboardMonitor *monitor;
	NemoClipboardInfo *info;

	monitor = nemo_clipboard_monitor_get ();
	info = nemo_clipboard_monitor_get_clipboard_info (monitor);

	notify_clipboard_info (monitor, info, view);
}

static gboolean
cursor_on_selection (GtkTreeView *tree_view)
{
	GtkTreePath *path;
	gboolean on;

	gtk_tree_view_get_cursor (tree_view, &path, NULL);
	if (path == NULL) {
		return TRUE;
	}
	on = gtk_tree_selection_path_is_selected (gtk_tree_view_get_selection (tree_view), path);
	gtk_tree_path_free (path);

	return on;
}

/* Nemo Anywhere shows the cursor only while a Ctrl move has it off the
   selected row, as in the list view. */
static void
focus_outline_update (FMTreeView *view)
{
	GtkTreeView *tree_view = view->details->tree_widget;
	GtkStyleContext *context;
	gboolean quiet;

	if (tree_view == NULL) {
		return;
	}
	context = gtk_widget_get_style_context (GTK_WIDGET (tree_view));
	quiet = nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE &&
		!(view->details->focus_adrift && !cursor_on_selection (tree_view));
	if (quiet == gtk_style_context_has_class (context, "nemo-focus-quiet")) {
		return;
	}
	if (quiet) {
		gtk_style_context_add_class (context, "nemo-focus-quiet");
	} else {
		gtk_style_context_remove_class (context, "nemo-focus-quiet");
	}
}

static void
focus_settle (FMTreeView *view)
{
	view->details->focus_adrift = FALSE;
	focus_outline_update (view);
}

static gboolean
show_selection_idle_callback (gpointer callback_data)
{
	FMTreeView *view;
	NemoFile *file, *old_file;
	GtkTreeIter iter;
	GtkTreePath *path, *sort_path;

	view = FM_TREE_VIEW (callback_data);

	view->details->show_selection_idle_id = 0;

	file = nemo_file_get_by_uri (view->details->selection_location);
	if (file == NULL) {
		return FALSE;
	}

	if (!nemo_file_is_directory (file)) {
		old_file = file;
		file = nemo_file_get_parent (file);
		nemo_file_unref (old_file);
		if (file == NULL) {
			return FALSE;
		}
	}
	
	view->details->selecting = TRUE;
	if (!show_iter_for_file (view, file, &iter)) {
		nemo_file_unref (file);
		return FALSE;
	}
	view->details->selecting = FALSE;

	path = gtk_tree_model_get_path (GTK_TREE_MODEL (view->details->child_model), &iter);
	sort_path = gtk_tree_model_sort_convert_child_path_to_path
		(view->details->sort_model, path);
	gtk_tree_path_free (path);
	gtk_tree_view_set_cursor (view->details->tree_widget, sort_path, NULL, FALSE);
	focus_settle (view);
	if (gtk_widget_get_realized (GTK_WIDGET (view->details->tree_widget))) {
		gtk_tree_view_scroll_to_cell (view->details->tree_widget, sort_path, NULL, FALSE, 0, 0);
	}
	gtk_tree_path_free (sort_path);

	nemo_file_unref (file);
	refresh_highlight (view);	

	return FALSE;
}

static void
schedule_show_selection (FMTreeView *view)
{
	if (view->details->show_selection_idle_id == 0) {
		view->details->show_selection_idle_id = g_idle_add (show_selection_idle_callback, view);
	}
}

static void
schedule_select_and_show_location (FMTreeView *view, char *location)
{
	if (view->details->selection_location != NULL) {
		g_free (view->details->selection_location);
	}
	view->details->selection_location = g_strdup (location);
	schedule_show_selection (view);
}

static void
row_loaded_callback (G_GNUC_UNUSED GtkTreeModel     *tree_model,
		     GtkTreeIter      *iter,
		     FMTreeView *view)
{
	NemoFile *file, *tmp_file, *selection_file;

	if (view->details->selection_location == NULL
	    || !view->details->selecting
	    || iter->user_data == NULL || iter->stamp == 0) {
		return;
	}

	file = fm_tree_model_iter_get_file (view->details->child_model, iter);
	if (file == NULL) {
		return;
	}
	if (!nemo_file_is_directory (file)) {
		nemo_file_unref(file);
		return;
	}

	/* if iter is ancestor of wanted selection_location then update selection */
	selection_file = nemo_file_get_by_uri (view->details->selection_location);
	while (selection_file != NULL) {
		if (file == selection_file) {
			nemo_file_unref (file);
			nemo_file_unref (selection_file);

			schedule_show_selection (view);
			return;
		}
		tmp_file = nemo_file_get_parent (selection_file);
		nemo_file_unref (selection_file);
		selection_file = tmp_file;
	}
	nemo_file_unref (file);
}

static NemoFile *
sort_model_iter_to_file (FMTreeView *view, GtkTreeIter *iter)
{
	GtkTreeIter child_iter;

	gtk_tree_model_sort_convert_iter_to_child_iter (view->details->sort_model, &child_iter, iter);
	return fm_tree_model_iter_get_file (view->details->child_model, &child_iter);
}

static NemoFile *
sort_model_path_to_file (FMTreeView *view, GtkTreePath *path)
{
	GtkTreeIter iter;

	if (!gtk_tree_model_get_iter (GTK_TREE_MODEL (view->details->sort_model), &iter, path)) {
		return NULL;
	}
	return sort_model_iter_to_file (view, &iter);
}

static void
got_activation_uri_callback (NemoFile *file, gpointer callback_data)
{
        char *uri, *file_uri;
        FMTreeView *view;
	GdkScreen *screen;
	GFile *location;
	NemoWindowSlot *slot;
	gboolean open_in_same_slot;
	
        view = FM_TREE_VIEW (callback_data);

	screen = gtk_widget_get_screen (GTK_WIDGET (view->details->tree_widget));

        g_assert (file == view->details->activation_file);

	open_in_same_slot =
		(view->details->activation_flags &
		 (NEMO_WINDOW_OPEN_FLAG_NEW_WINDOW |
		  NEMO_WINDOW_OPEN_FLAG_NEW_TAB)) == 0;

	slot = nemo_window_get_active_slot (view->details->window);

	uri = nemo_file_get_activation_uri (file);
	if (nemo_file_is_launcher (file)) {
		file_uri = nemo_file_get_uri (file);
		DEBUG ("Tree sidebar, launching %s", file_uri);
		nemo_launch_desktop_file (screen, file_uri, NULL, NULL);
		g_free (file_uri);
	} else if (uri != NULL
		   && nemo_file_is_executable (file)
		   && nemo_file_can_execute (file)
		   && !nemo_file_is_directory (file)) {	
		   
		file_uri = g_filename_from_uri (uri, NULL, NULL);

		/* Non-local executables don't get launched. They act like non-executables. */
		if (file_uri == NULL) {
			DEBUG ("Tree sidebar, opening location %s", uri);

			location = g_file_new_for_uri (uri);
			nemo_window_slot_open_location
				// codeql[cpp/missing-null-test] a window has its first pane before this runs
				(slot, location, 
				 view->details->activation_flags);
			g_object_unref (location);
		} else {
			char *quoted_path = nemo_user_text_quote (file_uri);

			DEBUG ("Tree sidebar, launching application for %s", file_uri);
			nemo_launch_application_from_command (screen, quoted_path, FALSE, NULL);
			g_free (quoted_path);
			g_free (file_uri);
		}
		   
	} else if (uri != NULL) {
		if (!open_in_same_slot ||
		    view->details->selection_location == NULL ||
		    strcmp (uri, view->details->selection_location) != 0) {
			if (open_in_same_slot) {
				if (view->details->selection_location != NULL) {
					g_free (view->details->selection_location);
				}
				view->details->selection_location = g_strdup (uri);
			}

			DEBUG ("Tree sidebar, opening location %s", uri);

			location = g_file_new_for_uri (uri);
			nemo_window_slot_open_location
				// codeql[cpp/missing-null-test] a window has its first pane before this runs
				(slot, location,
				 view->details->activation_flags | tree_rules_open_flags ());
			g_object_unref (location);
		}
	}

	g_free (uri);
	nemo_file_unref (view->details->activation_file);
	view->details->activation_file = NULL;
}

static void
cancel_activation (FMTreeView *view)
{
        if (view->details->activation_file == NULL) {
		return;
	}
	
	nemo_file_cancel_call_when_ready
		(view->details->activation_file,
		 got_activation_uri_callback, view);
	nemo_file_unref (view->details->activation_file);
        view->details->activation_file = NULL;
}

static void
row_activated_callback (G_GNUC_UNUSED GtkTreeView *treeview, GtkTreePath *path, 
			G_GNUC_UNUSED GtkTreeViewColumn *column, FMTreeView *view)
{
	if (gtk_tree_view_row_expanded (view->details->tree_widget, path)) {
		gtk_tree_view_collapse_row (view->details->tree_widget, path);
	} else {
		gtk_tree_view_expand_row (view->details->tree_widget, 
					  path, FALSE);
	}
}

static gboolean 
selection_changed_timer_callback(FMTreeView *view)
{
	NemoFileAttributes attributes;
	GtkTreeIter iter;
	GtkTreeSelection *selection;

	/* every return below ends the timeout */
	view->details->selection_changed_timer = 0;

	/* no activation if popup menu is open */
	if (view->details->popup_file != NULL) {
		return FALSE;
	}

	selection = gtk_tree_view_get_selection (GTK_TREE_VIEW (view->details->tree_widget));
	cancel_activation (view);

	if (!gtk_tree_selection_get_selected (selection, NULL, &iter)) {
		return FALSE;
	}

	view->details->activation_file = sort_model_iter_to_file (view, &iter);
	if (view->details->activation_file == NULL) {
		return FALSE;
	}
	view->details->activation_flags = 0;
		
	attributes = NEMO_FILE_ATTRIBUTE_INFO | NEMO_FILE_ATTRIBUTE_LINK_INFO;
	nemo_file_call_when_ready (view->details->activation_file, attributes,
				       got_activation_uri_callback, view);
	return FALSE; /* remove timeout */
}

static void
selection_changed_callback (G_GNUC_UNUSED GtkTreeSelection *selection,
			    FMTreeView *view)
{
	GdkEvent *event;
	gboolean is_keyboard;

	if (view->details->selection_changed_timer) {
		g_source_remove (view->details->selection_changed_timer);
		view->details->selection_changed_timer = 0;
	}
	
	event = gtk_get_current_event ();
	if (event) {
		is_keyboard = (event->type == GDK_KEY_PRESS || event->type == GDK_KEY_RELEASE);
		gdk_event_free (event);

		if (is_keyboard) {
			/* on keyboard event: delay the change */
			/* TODO: make dependent on keyboard repeat rate as per Markus Bertheau ? */
			view->details->selection_changed_timer = g_timeout_add (300, (GSourceFunc) selection_changed_timer_callback, view);
		} else {
			/* on mouse event: show the change immediately */
			selection_changed_timer_callback (view);
		}
	}
}

static int
compare_rows (GtkTreeModel *model, GtkTreeIter *a, GtkTreeIter *b, gpointer callback_data)
{
	NemoFile *file_a, *file_b;
	int result;

	/* Dummy rows are always first */
	if (a->user_data == NULL) {
		return -1;
	}
	else if (b->user_data == NULL) {
		return 1;
	}

	/* don't sort root nodes */
	if (fm_tree_model_iter_is_root (FM_TREE_MODEL (model), a) &&
	    fm_tree_model_iter_is_root (FM_TREE_MODEL (model), b)) {
		return fm_tree_model_iter_compare_roots (FM_TREE_MODEL (model), a, b);
	}

	file_a = fm_tree_model_iter_get_file (FM_TREE_MODEL (model), a);
	file_b = fm_tree_model_iter_get_file (FM_TREE_MODEL (model), b);

	if (file_a == file_b) {
		result = 0;
	} else if (file_a == NULL) {
		result = -1;
	} else if (file_b == NULL) {
		result = +1;
	} else {
        result = nemo_file_compare_for_sort (file_a, file_b,
                                             NEMO_FILE_SORT_BY_DISPLAY_NAME,
                                             FM_TREE_VIEW (callback_data)->details->sort_directories_first,
                                             FM_TREE_VIEW (callback_data)->details->sort_favorites_first,
                                             FALSE,
                                             NULL);
	}

	nemo_file_unref (file_a);
	nemo_file_unref (file_b);

	return result;
}


static char *
get_root_uri_callback (G_GNUC_UNUSED NemoTreeViewDragDest *dest,
		       G_GNUC_UNUSED gpointer user_data)
{
	/* Don't allow drops on background */
	return NULL;
}

static NemoFile *
get_file_for_path_callback (G_GNUC_UNUSED NemoTreeViewDragDest *dest,
			    GtkTreePath *path,
			    gpointer user_data)
{
	FMTreeView *view;
	
	view = FM_TREE_VIEW (user_data);

	return sort_model_path_to_file (view, path);
}

static void
move_copy_items_callback (G_GNUC_UNUSED NemoTreeViewDragDest *dest,
			  const GList *item_uris,
			  const char *target_uri,
			  GdkDragAction action,
			  G_GNUC_UNUSED int x,
			  G_GNUC_UNUSED int y,
			  gpointer user_data)
{
	FMTreeView *view;

	view = FM_TREE_VIEW (user_data);

	if (!nemo_drag_confirm_drop (GTK_WIDGET (view->details->tree_widget),
				     action, item_uris, target_uri)) {
		return;
	}

	nemo_clipboard_clear_if_colliding_uris (GTK_WIDGET (view),
						    item_uris,
						    copied_files_atom);
	nemo_file_operations_copy_move
		(item_uris,
		 NULL,
		 target_uri,
		 action,
		 GTK_WIDGET (view->details->tree_widget),
		 NULL, NULL);
}

static void
add_root_for_mount (FMTreeView *view,
		     GMount *mount)
{
	char *mount_uri, *name;
	GFile *root;
	GIcon *icon;

	if (g_mount_is_shadowed (mount))
		return;

	icon = g_mount_get_icon (mount);
	root = g_mount_get_root (mount);
	mount_uri = g_file_get_uri (root);
	g_object_unref (root);
	name = g_mount_get_name (mount);
	
	fm_tree_model_add_root_uri(view->details->child_model,
				   mount_uri, name, icon, mount);

	g_object_unref (icon);
	g_free (name);
	g_free (mount_uri);
	
}

static void
mount_added_callback (G_GNUC_UNUSED GVolumeMonitor *volume_monitor,
		      GMount *mount,
		      FMTreeView *view)
{
	add_root_for_mount (view, mount);
}

static void
mount_removed_callback (G_GNUC_UNUSED GVolumeMonitor *volume_monitor,
			GMount *mount,
			FMTreeView *view)
{
	GFile *root;
	char *mount_uri;

	root = g_mount_get_root (mount);
	mount_uri = g_file_get_uri (root);
	g_object_unref (root);
	fm_tree_model_remove_root_uri (view->details->child_model,
				       mount_uri);
	g_free (mount_uri);
}

static gboolean
is_parent_writable (NemoFile *file)
{
	NemoFile *parent;
	gboolean result;
	
	parent = nemo_file_get_parent (file);
	
	/* No parent directory, return FALSE */
	if (parent == NULL) {
		return FALSE;
	}
	
	result = nemo_file_can_write (parent);
	nemo_file_unref (parent);
	
	return result;	
}

static gboolean
file_can_be_deleted (NemoFile *file)
{
	return is_parent_writable (file) &&
	       !nemo_file_is_home (file) &&
	       !nemo_file_is_desktop_directory (file);
}

static void
set_action_sensitive (GtkActionGroup *action_group,
                      const gchar    *name,
                      gboolean        sensitive)
{
    GtkAction *action;

    action = gtk_action_group_get_action (action_group, name);
    gtk_action_set_sensitive (action, sensitive);
}

static void
set_action_visible (GtkActionGroup *action_group,
                    const gchar    *name,
                    gboolean        visible)
{
    GtkAction *action;

    action = gtk_action_group_get_action (action_group, name);
    gtk_action_set_visible (action, visible);
}

static void
clipboard_contents_received_callback (G_GNUC_UNUSED GtkClipboard     *clipboard,
                      GtkSelectionData *selection_data,
                      gpointer          data)
{
    FMTreeView *view;

    view = FM_TREE_VIEW (data);

    if (gtk_selection_data_get_data_type (selection_data) == copied_files_atom
        && gtk_selection_data_get_length (selection_data) > 0) {
        set_action_sensitive (view->details->tv_action_group, NEMO_ACTION_PASTE, TRUE);
    }

    g_object_unref (view);
}

/* The row under the click, or the cursor row when the keyboard asked. */
static GtkTreePath *
popup_row (FMTreeView *view,
           const GdkEventButton *event)
{
    GtkTreePath *path = NULL;

    if (event == NULL) {
        gtk_tree_view_get_cursor (view->details->tree_widget, &path, NULL);
    } else if (!gtk_tree_view_get_path_at_pos (view->details->tree_widget, event->x, event->y,
                                               &path, NULL, NULL, NULL)) {
        path = NULL;
    }

    return path;
}

static gboolean
update_menu_states (FMTreeView *view,
                    GdkEventButton *event)
{
    GtkTreePath *path;
    gboolean can_move_file_to_trash;
    gboolean can_delete_file;
    gboolean using_browser;
    gboolean is_dir;
    gboolean can_write;
    gint is_toplevel;

    using_browser = nemo_config_get_boolean (nemo_preferences,
                                            NEMO_PREFERENCES_ALWAYS_USE_BROWSER);

    gboolean show_unmount = FALSE;
    gboolean show_eject = FALSE;
    GMount *mount = NULL;

    path = popup_row (view, event);
    if (path == NULL) {
        return FALSE;
    }

    NemoFile *file = sort_model_path_to_file (view, path);
    if (file == NULL) {
        gtk_tree_path_free (path);
        return FALSE;
    }
    view->details->popup_file = nemo_file_ref (file);
    g_clear_pointer (&view->details->popup_row, gtk_tree_row_reference_free);
    view->details->popup_row = gtk_tree_row_reference_new (GTK_TREE_MODEL (view->details->sort_model), path);

    NemoFile *parent = nemo_file_get_parent (file);
    GList *selected = g_list_prepend (NULL, file);

    nemo_action_manager_update_action_states (view->details->action_manager,
                                              view->details->action_action_group,
                                              selected,
                                              parent,
                                              FALSE,
                                              FALSE,
                                              GTK_WINDOW (view->details->window));
    nemo_file_list_free (selected);
    nemo_file_unref (parent);

    is_dir = nemo_file_is_directory (file);
    can_write = nemo_file_can_write (file);

    is_toplevel = gtk_tree_path_get_depth (path) == 1;
    gtk_tree_path_free (path);

    set_action_sensitive (view->details->tv_action_group, NEMO_ACTION_OPEN_ALTERNATE, is_dir);
    set_action_sensitive (view->details->tv_action_group, NEMO_ACTION_OPEN_IN_NEW_TAB, is_dir);
    set_action_visible (view->details->tv_action_group, NEMO_ACTION_OPEN_ALTERNATE, using_browser);
    set_action_visible (view->details->tv_action_group, NEMO_ACTION_OPEN_IN_NEW_TAB, using_browser);
    set_action_sensitive (view->details->tv_action_group, NEMO_ACTION_NEW_FOLDER, is_dir && can_write);
    set_action_visible (view->details->tv_action_group, NEMO_ACTION_NEW_FOLDER, !nemo_file_is_in_favorites (file));
    set_action_sensitive (view->details->tv_action_group, NEMO_ACTION_PASTE, FALSE);

    if (is_dir && can_write) {
        nemo_clipboard_request_contents (nemo_clipboard_get (GTK_WIDGET (view->details->tree_widget)),
                                         copied_files_atom,
                                         clipboard_contents_received_callback, g_object_ref (view));
    }

    can_move_file_to_trash = nemo_file_can_trash (file);
    set_action_sensitive (view->details->tv_action_group, NEMO_ACTION_TRASH, can_move_file_to_trash);

    /* The tree takes the content view's edits only under Nemo Anywhere. */
    set_action_visible (view->details->tv_action_group, NEMO_ACTION_RENAME,
                        nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE);
    set_action_sensitive (view->details->tv_action_group, NEMO_ACTION_RENAME, nemo_file_can_rename (file));

    if (nemo_config_get_boolean (nemo_preferences, NEMO_PREFERENCES_ENABLE_DELETE)) {
    	can_delete_file = file_can_be_deleted (file);

        set_action_visible (view->details->tv_action_group, NEMO_ACTION_DELETE, TRUE);
        set_action_sensitive (view->details->tv_action_group, NEMO_ACTION_DELETE, can_delete_file);
    } else {
        set_action_visible (view->details->tv_action_group, NEMO_ACTION_DELETE, FALSE);
    }

    mount = fm_tree_model_get_mount_for_root_node_file (view->details->child_model, file);
    if (mount) {
    	show_unmount = g_mount_can_unmount (mount);
    	show_eject = g_mount_can_eject (mount);
    }

    set_action_visible (view->details->tv_action_group, NEMO_ACTION_UNMOUNT_VOLUME, show_unmount);
    set_action_visible (view->details->tv_action_group, NEMO_ACTION_EJECT_VOLUME, show_eject);

    if (!is_toplevel && !nemo_file_is_in_favorites (file)) {
        set_action_visible (view->details->tv_action_group, NEMO_ACTION_PIN_FILE,  !nemo_file_get_pinning (file));
        set_action_visible (view->details->tv_action_group, NEMO_ACTION_UNPIN_FILE, nemo_file_get_pinning (file));
    } else {
        set_action_visible (view->details->tv_action_group, NEMO_ACTION_PIN_FILE, FALSE);
        set_action_visible (view->details->tv_action_group, NEMO_ACTION_UNPIN_FILE, FALSE);
    }

    return TRUE;
}

static void
long_press_callback (G_GNUC_UNUSED GtkWidget *widget,
                     GdkEventButton *event,
                     gpointer data)
{
    popup_menu (FM_TREE_VIEW (data), event);
}

static gboolean
button_released_callback (GtkTreeView *treeview,
                          GdkEventButton *event,
                          FMTreeView *view)
{
    if (eel_menu_press_held (&view->details->menu_press, event->button)) {
        return GDK_EVENT_STOP;
    }

    if (eel_menu_press_end (&view->details->menu_press, GTK_WIDGET (treeview),
                            event->button, event->x, event->y)) {
        popup_menu (view, event);
        return GDK_EVENT_STOP;
    }

    return GDK_EVENT_PROPAGATE;
}

static gboolean
button_pressed_callback (GtkTreeView *treeview,
                         GdkEventButton *event,
                         FMTreeView *view)
{
    g_return_val_if_fail (FM_IS_TREE_VIEW (view), GDK_EVENT_PROPAGATE);

    /* The menu opens on the release, as in the folder views. */
    if (event->button == 1) {
        /* There is a menu only for a row. */
        if (event->window == gtk_tree_view_get_bin_window (treeview) &&
            gtk_tree_view_get_path_at_pos (treeview, event->x, event->y, NULL, NULL, NULL, NULL)) {
            eel_menu_press_hold (&view->details->menu_press, GTK_WIDGET (treeview), event,
                                 event->x, event->y, long_press_callback, view);
        } else {
            eel_menu_press_cancel (&view->details->menu_press);
        }
    } else if (event->button == 3) {
        eel_menu_press_begin (&view->details->menu_press, event->button, event->x, event->y);
        return GDK_EVENT_STOP;
    } else if (event->button == 2 && event->type == GDK_BUTTON_PRESS) {
        NemoFile *file;
        GtkTreePath *path;
        gboolean using_browser;
        NemoWindowOpenFlags flags = 0;

        using_browser = nemo_config_get_boolean (nemo_preferences,
                            NEMO_PREFERENCES_ALWAYS_USE_BROWSER);

        if (!gtk_tree_view_get_path_at_pos (treeview, event->x, event->y,
                            &path, NULL, NULL, NULL)) {
            return FALSE;
        }

        file = sort_model_path_to_file (view, path);

        if (using_browser) {
            flags = (event->state & eel_gtk_primary_mask (event->window)) ?
                NEMO_WINDOW_OPEN_FLAG_NEW_WINDOW :
                NEMO_WINDOW_OPEN_FLAG_NEW_TAB;
        } else {
            flags = NEMO_WINDOW_OPEN_FLAG_CLOSE_BEHIND;
        }

        if (file) {
            fm_tree_view_activate_file (view, file, flags);
            nemo_file_unref (file);
        }

        gtk_tree_path_free (path);

        return GDK_EVENT_STOP;
    }

    return GDK_EVENT_PROPAGATE;
}

static gboolean
key_press_callback (G_GNUC_UNUSED GtkWidget   *widget,
                    GdkEventKey *event,
                    gpointer     user_data)
{
    FMTreeView *view = FM_TREE_VIEW (user_data);

    if (event->keyval == GDK_KEY_slash ||
        event->keyval == GDK_KEY_KP_Divide ||
        event->keyval == GDK_KEY_asciitilde) {
        if (gtk_bindings_activate_event (G_OBJECT (view->details->window), event)) {
            return GDK_EVENT_STOP;
        }
    }

    return GDK_EVENT_PROPAGATE;
}

static void
fm_tree_view_activate_file (FMTreeView *view, 
			    NemoFile *file,
			    NemoWindowOpenFlags flags)
{
	NemoFileAttributes attributes;

	cancel_activation (view);

	view->details->activation_file = nemo_file_ref (file);
	view->details->activation_flags = flags;
		
	attributes = NEMO_FILE_ATTRIBUTE_INFO | NEMO_FILE_ATTRIBUTE_LINK_INFO;
	nemo_file_call_when_ready (view->details->activation_file, attributes,
				       got_activation_uri_callback, view);
}

static void
fm_tree_view_open_cb (G_GNUC_UNUSED GtkAction *action,
		      FMTreeView *view)
{
	fm_tree_view_activate_file (view, view->details->popup_file, 0);
}

static void
fm_tree_view_open_in_new_tab_cb (G_GNUC_UNUSED GtkAction *action,
				    FMTreeView *view)
{
	fm_tree_view_activate_file (view, view->details->popup_file, NEMO_WINDOW_OPEN_FLAG_NEW_TAB);
}

static void
fm_tree_view_open_in_new_window_cb (G_GNUC_UNUSED GtkAction *action,
				    FMTreeView *view)
{
	fm_tree_view_activate_file (view, view->details->popup_file, NEMO_WINDOW_OPEN_FLAG_NEW_WINDOW);
}

/* data is a weak pointer to the tree, since the window can close before the job ends. */
static void
new_folder_done (GFile *new_folder, 
		 gboolean success,
		 gpointer data)
{
	GtkWidget **weak_tree = data;
	GtkWidget *tree = *weak_tree;
	GList *list;

	if (tree != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (tree), (gpointer *) weak_tree);
	}
	g_free (weak_tree);

	/* NULL on failure or abort. */
	if (!success || new_folder == NULL) {
		return;
	}

	/* show the properties window for the newly created
	 * folder so the user can change its name
	 */
	list = g_list_prepend (NULL, nemo_file_get (new_folder));
	/* Its first name can be a path, as with New folder in a view. */
	nemo_file_set_fresh_folder (list->data, TRUE);

	nemo_properties_window_present (list, tree, NULL);

        nemo_file_list_free (list);
}

static void
fm_tree_view_create_folder_cb (G_GNUC_UNUSED GtkAction *action,
			       FMTreeView *view)
{
	char *parent_uri;
	GtkWidget **weak_tree;

	weak_tree = g_new0 (GtkWidget *, 1);
	*weak_tree = GTK_WIDGET (view->details->tree_widget);
	g_object_add_weak_pointer (G_OBJECT (*weak_tree), (gpointer *) weak_tree);

	parent_uri = nemo_file_get_uri (view->details->popup_file);
	nemo_file_operations_new_folder (GTK_WIDGET (view->details->tree_widget),
					     NULL,
					     parent_uri,
					     new_folder_done, weak_tree);

	g_free (parent_uri);
}

static void
copy_or_cut_files (FMTreeView *view,
		   NemoFile *file,
		   gboolean cut)
{
	char *status_string, *name;
	GList *files;

	files = g_list_prepend (NULL, file);
	nemo_clipboard_set_files (GTK_WIDGET (view), files, cut);
	g_list_free (files);

	name = nemo_file_get_display_name (file);
	if (cut) {
		status_string = g_strdup_printf (_("\"%s\" will be moved "
						   "if you select the Paste command"),
						 name);
	} else {
		status_string = g_strdup_printf (_("\"%s\" will be copied "
						   "if you select the Paste command"),
						 name);
	}
	g_free (name);
	
	nemo_window_push_status (view->details->window,
					  status_string);
	g_free (status_string);
}

static void
fm_tree_view_cut_cb (G_GNUC_UNUSED GtkAction *action,
		     FMTreeView *view)
{
	copy_or_cut_files (view, view->details->popup_file, TRUE);
}

static void
fm_tree_view_copy_cb (G_GNUC_UNUSED GtkAction *action,
		      FMTreeView *view)
{
	copy_or_cut_files (view, view->details->popup_file, FALSE);
}

static void
paste_clipboard_data (FMTreeView *view,
		      GtkSelectionData *selection_data,
		      char *destination_uri)
{
	gboolean cut;
	GList *item_uris;

	cut = FALSE;
	item_uris = nemo_clipboard_get_uri_list_from_selection_data (selection_data, &cut,
									 copied_files_atom);

	if (item_uris == NULL|| destination_uri == NULL) {
		nemo_window_push_status (view->details->window,
						  _("There is nothing on the clipboard to paste."));
	} else {
		nemo_file_operations_copy_move
			(item_uris, NULL, destination_uri,
			 cut ? GDK_ACTION_MOVE : GDK_ACTION_COPY,
			 GTK_WIDGET (view->details->tree_widget),
			 NULL, NULL);

		/* If items are cut then remove from clipboard */
		if (cut) {
			gtk_clipboard_clear (nemo_clipboard_get (GTK_WIDGET (view)));
		}

		g_list_free_full (item_uris, g_free);
	}
}

typedef struct {
	FMTreeView *view;
	char *directory_uri;
} PasteRequest;

static void
paste_into_clipboard_received_callback (G_GNUC_UNUSED GtkClipboard     *clipboard,
					GtkSelectionData *selection_data,
					gpointer          data)
{
	PasteRequest *request = data;

	paste_clipboard_data (request->view, selection_data, request->directory_uri);
	g_object_unref (request->view);
	g_free (request->directory_uri);
	g_free (request);
}

/* Takes the folder's uri now, since popup_file can be cleared in idle before
   the clipboard replies. */
static void
paste_into (FMTreeView *view, NemoFile *folder)
{
	// codeql[cpp/memory-never-freed] freed in the clipboard callback
	PasteRequest *request = g_new (PasteRequest, 1);

	request->view = g_object_ref (view);
	request->directory_uri = nemo_file_get_uri (folder);
	nemo_clipboard_request_contents (nemo_clipboard_get (GTK_WIDGET (view->details->tree_widget)),
					copied_files_atom,
					paste_into_clipboard_received_callback, request);
}

static void
fm_tree_view_paste_cb (G_GNUC_UNUSED GtkAction *action,
		       FMTreeView *view)
{
	if (view->details->popup_file != NULL) {
		paste_into (view, view->details->popup_file);
	}
}

static GtkWindow *
fm_tree_view_get_containing_window (FMTreeView *view)
{
	GtkWidget *window;

	g_assert (FM_IS_TREE_VIEW (view));

	window = gtk_widget_get_ancestor (GTK_WIDGET (view), GTK_TYPE_WINDOW);
	if (window == NULL) {
		return NULL;
	}

	return GTK_WINDOW (window);
}

static void
fm_tree_view_pin_unpin_cb (G_GNUC_UNUSED GtkAction *action,
                           FMTreeView *view)
{
    nemo_file_set_pinning (view->details->popup_file,
                           !nemo_file_get_pinning (view->details->popup_file));
}

static void
trash_file (FMTreeView *view, NemoFile *file)
{
	GList *list;

	if (!nemo_file_can_trash (file)) {
		return;
	}
	
	list = g_list_prepend (NULL, nemo_file_get_location (file));
	
	nemo_file_operations_trash_or_delete_by_user (list, 
							  fm_tree_view_get_containing_window (view),
							  NULL, NULL);
	g_list_free_full (list, g_object_unref);
}

static void
fm_tree_view_trash_cb (G_GNUC_UNUSED GtkAction *action,
		       FMTreeView *view)
{
	trash_file (view, view->details->popup_file);
}

static void
delete_file (FMTreeView *view, NemoFile *file)
{
	GList *location_list;
		
	if (!nemo_config_get_boolean (nemo_preferences, NEMO_PREFERENCES_ENABLE_DELETE)) {
		return;
	}
	
	location_list = g_list_prepend (NULL, nemo_file_get_location (file));
	
	nemo_file_operations_delete_by_user (location_list, fm_tree_view_get_containing_window (view), NULL, NULL);
	g_list_free_full (location_list, g_object_unref);
}

static void
fm_tree_view_delete_cb (G_GNUC_UNUSED GtkAction *action,
		        FMTreeView *view)
{
	delete_file (view, view->details->popup_file);
}

static void
fm_tree_view_properties_cb (G_GNUC_UNUSED GtkAction *action,
			    FMTreeView *view)
{
	GList *list;
        
	list = g_list_prepend (NULL, nemo_file_ref (view->details->popup_file));

	nemo_properties_present (list, GTK_WIDGET (view->details->tree_widget), NULL);

        nemo_file_list_free (list);
}

static void
fm_tree_view_unmount_cb (G_GNUC_UNUSED GtkAction *action,
			 FMTreeView *view)
{
	NemoFile *file = view->details->popup_file;
	GMount *mount;
	
	if (file == NULL) {
		return;
	}

	mount = fm_tree_model_get_mount_for_root_node_file (view->details->child_model, file);
	
	if (mount != NULL) {
		nemo_file_operations_unmount_mount (fm_tree_view_get_containing_window (view),
							mount, FALSE, TRUE);
	}
}

static void
fm_tree_view_eject_cb (G_GNUC_UNUSED GtkAction *action,
		       FMTreeView *view)
{
	NemoFile *file = view->details->popup_file;
	GMount *mount;
	
	if (file == NULL) {
		return;
	}

	mount = fm_tree_model_get_mount_for_root_node_file (view->details->child_model, file);
	
	if (mount != NULL) {
		nemo_file_operations_unmount_mount (fm_tree_view_get_containing_window (view),
							mount, TRUE, TRUE);
	}
}

static gboolean
free_popup_file_in_idle_cb (gpointer data)
{
	FMTreeView *view;

	view = FM_TREE_VIEW (data);

	if (view->details->popup_file != NULL) {
		nemo_file_unref (view->details->popup_file);
		view->details->popup_file = NULL;
	}
	g_clear_pointer (&view->details->popup_row, gtk_tree_row_reference_free);
	view->details->popup_file_idle_handler = 0;
	return FALSE;
}

static void
popup_menu_deactivated (G_GNUC_UNUSED GtkMenuShell *menu_shell, gpointer data)
{
	FMTreeView *view;

	view = FM_TREE_VIEW (data);

	/* The popup menu is deactivated. (I.E. hidden)
	   We want to free popup_file, but can't right away as it might immediately get
	   used if we're deactivation due to activating a menu item. So, we free it in
	   idle */
	
	if (view->details->popup_file != NULL &&
	    view->details->popup_file_idle_handler == 0) {
		view->details->popup_file_idle_handler = g_idle_add (free_popup_file_in_idle_cb, view);
	}
}

static void
run_action_callback (GtkAction *action, gpointer user_data)
{
    FMTreeView *view = FM_TREE_VIEW (user_data);
    g_return_if_fail (view->details->popup_file != NULL);

    g_autofree gchar *uri = NULL;

    uri = nemo_file_get_uri (view->details->popup_file);

    if (!uri) {
        return;
    }

    NemoFile *file = nemo_file_get_by_uri (uri);
    NemoFile *parent = nemo_file_get_parent (file);
    GList *selection = g_list_prepend (NULL, file);

    nemo_action_activate (NEMO_ACTION (action), selection, parent, GTK_WINDOW (view->details->window));

    nemo_file_list_free (selection);
    nemo_file_unref (parent);
}

#if GTK_CHECK_VERSION (3, 24, 8)
static void
moved_to_rect_cb (GdkWindow          *window,
                  const GdkRectangle *flipped_rect,
                  const GdkRectangle *final_rect,
                  gboolean            flipped_x,
                  gboolean            flipped_y,
                  GtkMenu            *menu)
{
    g_signal_emit_by_name (menu,
                           "popped-up",
                           0,
                           flipped_rect,
                           final_rect,
                           flipped_x,
                           flipped_y);

    // Don't let the emission run in gtkmenu.c
    g_signal_stop_emission_by_name (window, "moved-to-rect");
}

static void
popup_menu_realized (GtkWidget    *menu,
                     G_GNUC_UNUSED gpointer      user_data)
{
    GdkWindow *toplevel;

    toplevel = gtk_widget_get_window (gtk_widget_get_toplevel (menu));

    g_signal_handlers_disconnect_by_func (toplevel, moved_to_rect_cb, menu);

    g_signal_connect (toplevel, "moved-to-rect", G_CALLBACK (moved_to_rect_cb),
                      menu);
}
#endif

static void
popup_menu (FMTreeView     *view,
            GdkEventButton *event)
{
    GtkTreeView *tree_view = GTK_TREE_VIEW (view->details->tree_widget);
    GtkTreePath *path;
    GdkRectangle item;
    gboolean have_item = FALSE;

    /* Every item acts on a row, so with no row there is no menu. */
    if (!update_menu_states (view, event)) {
        return;
    }

    if (event == NULL) {
        path = popup_row (view, NULL);
        if (path != NULL) {
            have_item = eel_gtk_tree_view_get_row_rect (tree_view, path,
                                                        view->details->name_column,
                                                        &item);
            gtk_tree_path_free (path);
        }
    }

    eel_pop_up_context_menu_at_item (GTK_MENU (view->details->popup_menu),
                                     (GdkEvent *) event,
                                     GTK_WIDGET (tree_view),
                                     have_item ? &item : NULL);
}

/* Callback used for the GtkWidget::popup-menu signal of the shortcuts list */
static gboolean
popup_menu_cb (G_GNUC_UNUSED GtkAction  *widget,
               FMTreeView *view)
{
    popup_menu (view, NULL);
    return TRUE;
}

static void
reset_menu (FMTreeView *view)
{
    view->details->actions_need_update = TRUE;
    rebuild_menu (view);
}

static gboolean
actions_changed_idle_cb (gpointer user_data)
{
    FMTreeView *view = FM_TREE_VIEW (user_data);

    reset_menu (view);

    view->details->actions_changed_idle_id = 0;
    return G_SOURCE_REMOVE;
}

static void
actions_changed (gpointer user_data)
{
    FMTreeView *view = FM_TREE_VIEW (user_data);

    g_clear_handle_id (&view->details->actions_changed_idle_id, g_source_remove);
    view->details->actions_changed_idle_id = g_idle_add (actions_changed_idle_cb, view);
}

static void
add_action_to_ui (NemoActionManager    *manager,
                  GtkAction            *action,
                  GtkUIManagerItemType  type,
                  const gchar          *path,
                  const gchar          *accelerator,
                  gpointer              user_data)
{
    FMTreeView *view = FM_TREE_VIEW (user_data);

    const gchar *roots[] = {
        "/selection/TreeSidebarActionsPlaceholder",
        NULL
    };

    nemo_action_manager_add_action_ui (manager,
                                       view->details->ui_manager,
                                       action,
                                       path,
                                       accelerator,
                                       view->details->action_action_group,
                                       view->details->action_action_group_merge_id,
                                       roots,
                                       type,
                                       G_CALLBACK (run_action_callback),
                                       view);
}

static void
clear_ui (FMTreeView *view)
{
    nemo_ui_unmerge_ui (view->details->ui_manager,
                        &view->details->tv_action_group_merge_id,
                        &view->details->tv_action_group);

    nemo_ui_unmerge_ui (view->details->ui_manager,
                        &view->details->action_action_group_merge_id,
                        &view->details->action_action_group);
}

static gboolean
selection_unpinned (G_GNUC_UNUSED GtkTreeSelection *selection,
		    G_GNUC_UNUSED GtkTreeModel *model,
		    G_GNUC_UNUSED GtkTreePath *path,
		    G_GNUC_UNUSED gboolean selected,
		    gpointer data)
{
	return !FM_TREE_VIEW (data)->details->selection_pinned;
}

/* Folders have no extension, so the whole name is picked, as in the
   content view. A row other than the selected one, from the menu, is
   renamed without opening it. */
static void
rename_row (FMTreeView *view, GtkTreePath *path)
{
	NemoFile *file;
	gboolean can;

	if (view->details->rename_entry != NULL) {
		gtk_editable_select_region (GTK_EDITABLE (view->details->rename_entry), 0, -1);
		return;
	}
	file = sort_model_path_to_file (view, path);
	can = file != NULL && nemo_file_can_rename (file);
	nemo_file_unref (file);
	if (!can) {
		return;
	}

	g_object_set (view->details->name_cell, "editable", TRUE, NULL);
	gtk_tree_view_scroll_to_cell (view->details->tree_widget, path, NULL, FALSE, 0, 0);
	view->details->selection_pinned = TRUE;
	gtk_tree_view_set_cursor_on_cell (view->details->tree_widget, path,
					  view->details->name_column, view->details->name_cell, TRUE);
	view->details->selection_pinned = FALSE;
	view->details->focus_adrift = !cursor_on_selection (view->details->tree_widget);
	focus_outline_update (view);
	if (view->details->rename_entry != NULL) {
		gtk_editable_select_region (GTK_EDITABLE (view->details->rename_entry), 0, -1);
	}
}

static void
rename_editing_started (G_GNUC_UNUSED GtkCellRenderer *cell,
			GtkCellEditable *editable,
			const char *path_str,
			FMTreeView *view)
{
	GtkTreePath *path = gtk_tree_path_new_from_string (path_str);
	NemoFile *file = path != NULL ? sort_model_path_to_file (view, path) : NULL;

	gtk_tree_path_free (path);
	view->details->rename_entry = editable;
	g_free (view->details->rename_from);
	view->details->rename_from = NULL;
	nemo_file_unref (view->details->rename_file);
	view->details->rename_file = file;
	if (file != NULL && GTK_IS_ENTRY (editable)) {
		view->details->rename_from = nemo_file_get_rename_name (file);
		// codeql[cpp/use-after-free] rename_from was set again just above
		gtk_entry_set_text (GTK_ENTRY (editable), view->details->rename_from);
	}
}

static void
rename_editing_over (FMTreeView *view)
{
	view->details->rename_entry = NULL;
	g_clear_pointer (&view->details->rename_file, nemo_file_unref);
	g_object_set (view->details->name_cell, "editable", FALSE, NULL);
}

static void
rename_editing_canceled (G_GNUC_UNUSED GtkCellRenderer *cell, FMTreeView *view)
{
	rename_editing_over (view);
}

static void
rename_edited (G_GNUC_UNUSED GtkCellRendererText *cell,
	       G_GNUC_UNUSED const char *path_str,
	       const char *new_text,
	       FMTreeView *view)
{
	/* Not path_str: it's the row's place when the edit started, and a row added above since then moves the folder down. */
	NemoFile *file = g_steal_pointer (&view->details->rename_file);

	rename_editing_over (view);
	/* An empty name goes back to the old one, as in the content view. */
	if (file != NULL && new_text[0] != '\0' && g_strcmp0 (new_text, view->details->rename_from) != 0) {
		nemo_rename_file (file, new_text, NULL, NULL);
	}
	nemo_file_unref (file);
}

static void
fm_tree_view_rename_cb (G_GNUC_UNUSED GtkAction *action,
			FMTreeView *view)
{
	GtkTreePath *path = view->details->popup_row != NULL ?
		gtk_tree_row_reference_get_path (view->details->popup_row) : NULL;

	if (path != NULL) {
		rename_row (view, path);
		gtk_tree_path_free (path);
	}
}

static const GtkActionEntry tree_sidebar_menu_entries[] = {
    { NEMO_ACTION_OPEN,                    "folder-open-symbolic",        N_("_Open"),                NULL, NULL, G_CALLBACK (fm_tree_view_open_cb)               },
    { NEMO_ACTION_OPEN_IN_NEW_TAB,         NULL,                          N_("Open in new _tab"),     NULL, NULL, G_CALLBACK (fm_tree_view_open_in_new_tab_cb)    },
    { NEMO_ACTION_OPEN_ALTERNATE,          NULL,                          N_("Open in new _window"),  NULL, NULL, G_CALLBACK (fm_tree_view_open_in_new_window_cb) },
    { NEMO_ACTION_NEW_FOLDER,              NULL,                          N_("Create new _folder"),   NULL, NULL, G_CALLBACK (fm_tree_view_create_folder_cb)      },
    { NEMO_ACTION_CUT,                     "edit-cut-symbolic",           N_("Cu_t"),                 NULL, NULL, G_CALLBACK (fm_tree_view_cut_cb)                },
    { NEMO_ACTION_COPY,                    "edit-copy-symbolic",          N_("_Copy"),                NULL, NULL, G_CALLBACK (fm_tree_view_copy_cb)               },
    { NEMO_ACTION_PASTE,                   "edit-paste-symbolic",         N_("_Paste into folder"),   NULL, NULL, G_CALLBACK (fm_tree_view_paste_cb)              },
    { NEMO_ACTION_PIN_FILE,                "view-pin-symbolic",           N_("P_in"),                 NULL, NULL, G_CALLBACK (fm_tree_view_pin_unpin_cb)          },
    { NEMO_ACTION_UNPIN_FILE,              "view-pin-symbolic",         N_("Unp_in"),               NULL, NULL, G_CALLBACK (fm_tree_view_pin_unpin_cb)          },
    { NEMO_ACTION_RENAME,                  NULL,                          N_("_Rename..."),           NULL, NULL, G_CALLBACK (fm_tree_view_rename_cb)             },
    { NEMO_ACTION_TRASH,                   "user-trash-full-symbolic",    N_("Mo_ve to Trash"),       NULL, NULL, G_CALLBACK (fm_tree_view_trash_cb)              },
    { NEMO_ACTION_DELETE,                  "edit-delete-symbolic",        N_("_Delete"),              NULL, NULL, G_CALLBACK (fm_tree_view_delete_cb)             },
    { NEMO_ACTION_UNMOUNT_VOLUME,          NULL,                          N_("_Unmount"),             NULL, NULL, G_CALLBACK (fm_tree_view_unmount_cb)            },
    { NEMO_ACTION_EJECT_VOLUME,            NULL,                          N_("_Eject"),               NULL, NULL, G_CALLBACK (fm_tree_view_eject_cb)              },
    { NEMO_ACTION_PROPERTIES,             "document-properties-symbolic", N_("_Properties"),          NULL, NULL, G_CALLBACK (fm_tree_view_properties_cb)         },
};

static void
rebuild_menu (FMTreeView *view)
{
    if (!view->details->actions_need_update) {
        return;
    }

    clear_ui (view);

    nemo_ui_prepare_merge_ui (view->details->ui_manager,
                              "NemoTreeviewSidebarFileActions",
                              &view->details->tv_action_group_merge_id,
                              &view->details->tv_action_group);

    nemo_ui_prepare_merge_ui (view->details->ui_manager,
                              "NemoTreeviewSidebarActionActions",
                              &view->details->action_action_group_merge_id,
                              &view->details->action_action_group);

    view->details->tv_action_group_merge_id =
            gtk_ui_manager_add_ui_from_resource (view->details->ui_manager, "/org/nemo/nemo-tree-sidebar-ui.xml", NULL);

    nemo_action_manager_iterate_actions (view->details->action_manager,
                                         (NemoActionManagerIterFunc) add_action_to_ui,
                                         view);

    gtk_action_group_add_actions (view->details->tv_action_group,
                                  tree_sidebar_menu_entries,
                                  G_N_ELEMENTS (tree_sidebar_menu_entries),
                                  view);

    if (view->details->popup_menu == NULL) {
        GtkWidget *menu = gtk_ui_manager_get_widget (view->details->ui_manager, "/selection");
        gtk_menu_set_screen (GTK_MENU (menu), gtk_widget_get_screen (GTK_WIDGET (view->details->window)));
        view->details->popup_menu = menu;
        g_signal_connect (view->details->popup_menu, "deactivate",
                          G_CALLBACK (popup_menu_deactivated),
                          view);

#if GTK_CHECK_VERSION (3, 24, 8)
        g_signal_connect (view->details->popup_menu, "realize",
                          G_CALLBACK (popup_menu_realized),
                          view->details);
        gtk_widget_realize (view->details->popup_menu);
#endif

        gtk_widget_show (menu);
    }

    view->details->actions_need_update = FALSE;
}


static gint
get_icon_scale_callback (G_GNUC_UNUSED FMTreeModel *model,
                         FMTreeView  *view)
{
   return gtk_widget_get_scale_factor (GTK_WIDGET (view->details->tree_widget));
}

static void
icon_data_func (G_GNUC_UNUSED GtkTreeViewColumn *tree_column,
                  GtkCellRenderer *cell,
                     GtkTreeModel *tree_model,
                      GtkTreeIter *iter,
                         G_GNUC_UNUSED gpointer  data)
{
    gboolean expanded;
    GIcon *icon;

    g_object_get (cell,
                  "is-expanded", &expanded,
                  NULL);

    gtk_tree_model_get (tree_model, iter,
                        expanded ? FM_TREE_MODEL_OPEN_ICON_COLUMN : FM_TREE_MODEL_CLOSED_ICON_COLUMN,
                        &icon,
                        -1);

    g_object_set (cell,
                  "gicon", icon,
                  NULL);
}

/* The tree pane's selection and focus rules, one set per selection model.
   GtkTreeView's own key and click handling is part of each set, through what
   these let pass. See design_docs/20261020-103804_behavior-models.md,
   "The setting". */
typedef struct {
	void (*selection_changed) (GtkTreeSelection *selection, FMTreeView *view);
	gboolean (*button_press) (GtkTreeView *treeview, GdkEventButton *event, FMTreeView *view);
	gboolean (*button_release) (GtkTreeView *treeview, GdkEventButton *event, FMTreeView *view);
	gboolean (*key_press) (GtkWidget *widget, GdkEventKey *event, gpointer user_data);
	NemoWindowOpenFlags open_flags;
} TreeRules;

static const TreeRules rules_anywhere_v1 = {
	.selection_changed = selection_changed_callback,
	.button_press = button_pressed_callback,
	.button_release = button_released_callback,
	.key_press = key_press_callback,
};

/* Upstream 6.6.4: the menu opens on the press, and a long press is a press. */
static gboolean
classic_button_pressed_callback (GtkTreeView *treeview, GdkEventButton *event, FMTreeView *view)
{
	g_return_val_if_fail (FM_IS_TREE_VIEW (view), GDK_EVENT_PROPAGATE);

	if (event->button == 3) {
		popup_menu (view, event);
		return GDK_EVENT_STOP;
	}
	/* The middle click is the same in both. */
	if (event->button == 2) {
		return button_pressed_callback (treeview, event, view);
	}
	return GDK_EVENT_PROPAGATE;
}

static gboolean
classic_button_released_callback (G_GNUC_UNUSED GtkTreeView *treeview,
				  G_GNUC_UNUSED GdkEventButton *event,
				  G_GNUC_UNUSED FMTreeView *view)
{
	return GDK_EVENT_PROPAGATE;
}

static const TreeRules rules_classic = {
	.selection_changed = selection_changed_callback,
	.button_press = classic_button_pressed_callback,
	.button_release = classic_button_released_callback,
	.key_press = key_press_callback,
};

typedef enum {
	TREE_EDIT_NONE,
	TREE_EDIT_COPY,
	TREE_EDIT_CUT,
	TREE_EDIT_PASTE,
	TREE_EDIT_TRASH,
	TREE_EDIT_DELETE,
	TREE_EDIT_RENAME,
} TreeEditKey;

static TreeEditKey
tree_edit_key (const GdkEventKey *event)
{
	GdkModifierType mods = event->state & gtk_accelerator_get_default_mod_mask ();
	guint keyval = gdk_keyval_to_lower (event->keyval);

	if (keyval == GDK_KEY_Delete || keyval == GDK_KEY_KP_Delete) {
		return mods == 0 ? TREE_EDIT_TRASH :
		       mods == GDK_SHIFT_MASK ? TREE_EDIT_DELETE : TREE_EDIT_NONE;
	}
	if (keyval == GDK_KEY_F2) {
		return mods == 0 ? TREE_EDIT_RENAME : TREE_EDIT_NONE;
	}
	if (mods != GDK_CONTROL_MASK) {
		return TREE_EDIT_NONE;
	}
	switch (keyval) {
	case GDK_KEY_c:
		return TREE_EDIT_COPY;
	case GDK_KEY_x:
		return TREE_EDIT_CUT;
	case GDK_KEY_v:
		return TREE_EDIT_PASTE;
	default:
		return TREE_EDIT_NONE;
	}
}

/* The same rules as the row's right-click menu, on the selected row. After a
   Ctrl move the cursor can be elsewhere. */
static gboolean
tree_edit (FMTreeView *view, GtkTreeView *tree_view, TreeEditKey edit)
{
	GtkTreeModel *model;
	GtkTreeIter iter;
	GtkTreePath *path;
	NemoFile *file;

	/* The rename entry keeps its own keys. */
	if (view->details->rename_entry != NULL && edit != TREE_EDIT_RENAME) {
		return GDK_EVENT_PROPAGATE;
	}
	if (!gtk_tree_selection_get_selected (gtk_tree_view_get_selection (tree_view), &model, &iter)) {
		return GDK_EVENT_PROPAGATE;
	}
	if (edit == TREE_EDIT_RENAME) {
		path = gtk_tree_model_get_path (model, &iter);
		rename_row (view, path);
		gtk_tree_path_free (path);
		return GDK_EVENT_STOP;
	}
	file = sort_model_iter_to_file (view, &iter);
	if (file == NULL) {
		return GDK_EVENT_PROPAGATE;
	}

	switch (edit) {
	case TREE_EDIT_COPY:
		copy_or_cut_files (view, file, FALSE);
		break;
	case TREE_EDIT_CUT:
		copy_or_cut_files (view, file, TRUE);
		break;
	case TREE_EDIT_PASTE:
		if (nemo_file_is_directory (file) && nemo_file_can_write (file)) {
			paste_into (view, file);
		}
		break;
	case TREE_EDIT_TRASH:
		trash_file (view, file);
		break;
	case TREE_EDIT_DELETE:
		if (file_can_be_deleted (file)) {
			delete_file (view, file);
		}
		break;
	case TREE_EDIT_RENAME:
	case TREE_EDIT_NONE:
		break;
	}
	nemo_file_unref (file);

	return GDK_EVENT_STOP;
}

/* The selected row, or NULL. Free with gtk_tree_path_free. */
static GtkTreePath *
selected_path (GtkTreeView *tree_view)
{
	GtkTreeModel *model;
	GtkTreeIter iter;

	if (!gtk_tree_selection_get_selected (gtk_tree_view_get_selection (tree_view), &model, &iter)) {
		return NULL;
	}
	return gtk_tree_model_get_path (model, &iter);
}

/* Setting the cursor on the row that is already selected changes nothing
   else, so no folder opens. */
static void
cursor_to_selection (GtkTreeView *tree_view)
{
	GtkTreePath *path = selected_path (tree_view);

	if (path != NULL && !cursor_on_selection (tree_view)) {
		gtk_tree_view_set_cursor (tree_view, path, NULL, FALSE);
	}
	gtk_tree_path_free (path);
}

static gboolean
anywhere_right_left (GtkTreeView *tree_view, FMTreeView *view, guint keyval)
{
	GtkTreePath *path;

	gtk_tree_view_get_cursor (tree_view, &path, NULL);
	if (path == NULL) {
		return GDK_EVENT_STOP;
	}
	if (keyval == GDK_KEY_Right) {
		gtk_tree_view_expand_row (tree_view, path, FALSE);
	} else if (!gtk_tree_view_collapse_row (tree_view, path) &&
		   gtk_tree_path_get_depth (path) > 1 && gtk_tree_path_up (path)) {
		/* Already closed, or nothing in it. */
		gtk_tree_view_set_cursor (tree_view, path, NULL, FALSE);
		view->details->focus_adrift = FALSE;
	}
	gtk_tree_path_free (path);
	focus_outline_update (view);

	return GDK_EVENT_STOP;
}

/* Ctrl+Space selects the focused row, which opens it. A single-select tree
   has nothing to take out, so on the selected row it does nothing. */
static gboolean
anywhere_select_focus (GtkTreeView *tree_view, FMTreeView *view)
{
	GtkTreePath *path;

	gtk_tree_view_get_cursor (tree_view, &path, NULL);
	if (path != NULL && !cursor_on_selection (tree_view)) {
		gtk_tree_selection_select_path (gtk_tree_view_get_selection (tree_view), path);
	}
	gtk_tree_path_free (path);
	focus_settle (view);

	return GDK_EVENT_STOP;
}

/* The space key's checkmark rules go here (2026102019174514). Until then
   it's the key it is with the switch off. */
static gboolean
space_checkmarks (GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	return key_press_callback (widget, event, user_data);
}

/* The content view's keys, as far as a single-select tree takes them: see
   the design doc's "Keyboard" and "Tree view". Right and Left are as in list
   view's tree column, and the edit keys act on the tree's own folder rather
   than the content view's selection. */
static gboolean
anywhere_key_press_callback (GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	FMTreeView *view = FM_TREE_VIEW (user_data);
	GtkTreeView *tree_view = GTK_TREE_VIEW (widget);
	GdkModifierType mods = event->state & gtk_accelerator_get_default_mod_mask ();
	gboolean ctrl = (mods & GDK_CONTROL_MASK) != 0;
	gboolean page = FALSE;
	TreeEditKey edit = tree_edit_key (event);
	gboolean handled;

	if (edit != TREE_EDIT_NONE) {
		return tree_edit (view, tree_view, edit);
	}

	switch (event->keyval) {
	case GDK_KEY_Right:
	case GDK_KEY_Left:
		return anywhere_right_left (tree_view, view, event->keyval);
	case GDK_KEY_space:
	case GDK_KEY_KP_Space:
		if (mods == 0 && nemo_affirmative_at (NEMO_AFFIRM_SPACE)) {
			return space_checkmarks (widget, event, user_data);
		}
		if (mods != GDK_CONTROL_MASK) {
			return key_press_callback (widget, event, user_data);
		}
		return anywhere_select_focus (tree_view, view);
	case GDK_KEY_Escape:
		if (mods != 0 || !view->details->focus_adrift) {
			return key_press_callback (widget, event, user_data);
		}
		cursor_to_selection (tree_view);
		focus_settle (view);
		return GDK_EVENT_STOP;
	case GDK_KEY_Home:
	case GDK_KEY_KP_Home:
	case GDK_KEY_End:
	case GDK_KEY_KP_End:
		event->state &= ~GDK_CONTROL_MASK;
		view->details->focus_adrift = FALSE;
		handled = key_press_callback (widget, event, user_data);
		focus_outline_update (view);
		return handled;
	case GDK_KEY_Page_Up:
	case GDK_KEY_KP_Page_Up:
	case GDK_KEY_Page_Down:
	case GDK_KEY_KP_Page_Down:
		page = TRUE;
		break;
	case GDK_KEY_Up:
	case GDK_KEY_KP_Up:
	case GDK_KEY_Down:
	case GDK_KEY_KP_Down:
		break;
	default:
		return key_press_callback (widget, event, user_data);
	}

	if (ctrl && page) {
		return key_press_callback (widget, event, user_data);
	}
	if (ctrl) {
		/* There's no run to add in a single-select tree, so Ctrl+Shift
		   moves the focus as Ctrl does. */
		event->state &= ~GDK_SHIFT_MASK;
		view->details->focus_adrift = TRUE;
		handled = key_press_callback (widget, event, user_data);
		focus_outline_update (view);
		return handled;
	}
	/* Single-select, so the range ends are the selected row. */
	if (!(view->details->focus_adrift && !cursor_on_selection (tree_view))) {
		cursor_to_selection (tree_view);
	}
	view->details->focus_adrift = FALSE;
	handled = key_press_callback (widget, event, user_data);
	focus_outline_update (view);

	return handled;
}

static gboolean
anywhere_button_pressed_callback (GtkTreeView *treeview, GdkEventButton *event, FMTreeView *view)
{
	focus_settle (view);

	return button_pressed_callback (treeview, event, view);
}

/* Nemo Anywhere: v1's mouse rules, with its own focus and keys, and a folder
   change that leaves the content view unselected. */
static const TreeRules rules_anywhere = {
	.selection_changed = selection_changed_callback,
	.button_press = anywhere_button_pressed_callback,
	.button_release = button_released_callback,
	.key_press = anywhere_key_press_callback,
	.open_flags = NEMO_WINDOW_OPEN_FLAG_SELECT_NOTHING,
};

static const TreeRules *
tree_rules (void)
{
	switch (nemo_global_preferences_get_selection_model ()) {
	case NEMO_SELECTION_MODEL_ANYWHERE_V1:
		return &rules_anywhere_v1;
	case NEMO_SELECTION_MODEL_CLASSIC:
		return &rules_classic;
	case NEMO_SELECTION_MODEL_ANYWHERE:
		return &rules_anywhere;
	}
	g_return_val_if_reached (&rules_anywhere_v1);
}

static NemoWindowOpenFlags
tree_rules_open_flags (void)
{
	return tree_rules ()->open_flags;
}

static void
model_selection_changed (GtkTreeSelection *selection, FMTreeView *view)
{
	tree_rules ()->selection_changed (selection, view);
}

static gboolean
model_button_press (GtkTreeView *treeview, GdkEventButton *event, FMTreeView *view)
{
	return tree_rules ()->button_press (treeview, event, view);
}

static gboolean
model_button_release (GtkTreeView *treeview, GdkEventButton *event, FMTreeView *view)
{
	return tree_rules ()->button_release (treeview, event, view);
}

static gboolean
model_key_press (GtkWidget *widget, GdkEventKey *event, gpointer user_data)
{
	return tree_rules ()->key_press (widget, event, user_data);
}

/* Right edge of a row's icon and name, in tree coordinates. */
static int
row_right (GtkTreeView *tree_view, GtkTreeViewColumn *column, GtkTreePath *path, int *left)
{
	GtkTreeModel *model = gtk_tree_view_get_model (tree_view);
	GtkTreeIter iter;
	GdkRectangle area;
	int width = 0;

	gtk_tree_view_get_cell_area (tree_view, path, column, &area);
	if (gtk_tree_model_get_iter (model, &iter, path)) {
		gtk_tree_view_column_cell_set_cell_data (column, model, &iter, FALSE, FALSE);
		gtk_tree_view_column_cell_get_size (column, NULL, NULL, NULL, &width, NULL);
	}
	if (left != NULL) {
		*left = area.x;
	}
	return area.x + width;
}

/* Scrolls sideways to show the selected rows' names and their open children's,
   as far left as that allows, but never past the selected rows' own start. */
static gboolean
hscroll_idle_callback (gpointer callback_data)
{
	FMTreeView *view = FM_TREE_VIEW (callback_data);
	GtkTreeView *tree_view = view->details->tree_widget;
	GtkTreeViewColumn *column = view->details->name_column;
	GtkAdjustment *adjustment = gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (tree_view));
	GtkTreeModel *model = gtk_tree_view_get_model (tree_view);
	GList *rows, *l;
	int left = G_MAXINT, right = 0, x, expander = 0;
	double page, value;

	view->details->hscroll_idle_id = 0;
	if (column == NULL || adjustment == NULL) {
		return G_SOURCE_REMOVE;
	}

	rows = gtk_tree_selection_get_selected_rows (gtk_tree_view_get_selection (tree_view), NULL);
	for (l = rows; l != NULL; l = l->next) {
		GtkTreeIter iter, child;
		gboolean more;

		right = MAX (right, row_right (tree_view, column, l->data, &x));
		left = MIN (left, x);
		if (!gtk_tree_view_row_expanded (tree_view, l->data) ||
		    !gtk_tree_model_get_iter (model, &iter, l->data)) {
			continue;
		}
		for (more = gtk_tree_model_iter_children (model, &child, &iter); more;
		     more = gtk_tree_model_iter_next (model, &child)) {
			GtkTreePath *path = gtk_tree_model_get_path (model, &child);

			right = MAX (right, row_right (tree_view, column, path, NULL));
			gtk_tree_path_free (path);
		}
	}
	g_list_free_full (rows, (GDestroyNotify) gtk_tree_path_free);
	if (left == G_MAXINT) {
		view->details->hscroll_wanted = FALSE;
		return G_SOURCE_REMOVE;
	}

	/* Leave the selected row's own expander showing too, and the checkmarks
	   when a top row is selected. */
	gtk_widget_style_get (GTK_WIDGET (tree_view), "expander-size", &expander, NULL);
	page = gtk_adjustment_get_page_size (adjustment);
	value = MIN (MAX (0, right - page),
		     MAX (0, left - expander - gtk_tree_view_column_get_x_offset (column)));
	/* Until the tree has grown wide enough, the next allocation tries again. */
	view->details->hscroll_wanted =
		value > gtk_adjustment_get_upper (adjustment) - page;
	gtk_adjustment_set_value (adjustment, value);

	return G_SOURCE_REMOVE;
}

static void
tree_size_allocate_callback (G_GNUC_UNUSED GtkWidget *widget,
			     G_GNUC_UNUSED GdkRectangle *allocation,
			     FMTreeView *view)
{
	if (view->details->hscroll_wanted && view->details->hscroll_idle_id == 0) {
		view->details->hscroll_idle_id = g_idle_add (hscroll_idle_callback, view);
	}
}

/* Waits for the layout, which gives the rows their place and the tree its width. */
static void
schedule_hscroll (FMTreeView *view)
{
	view->details->hscroll_wanted = TRUE;
	gtk_widget_queue_resize (GTK_WIDGET (view->details->tree_widget));
}

static void
hscroll_selection_changed (G_GNUC_UNUSED GtkTreeSelection *selection, FMTreeView *view)
{
	schedule_hscroll (view);
}

static void
hscroll_row_toggled (G_GNUC_UNUSED GtkTreeView *tree_view,
		     G_GNUC_UNUSED GtkTreeIter *iter,
		     G_GNUC_UNUSED GtkTreePath *path,
		     FMTreeView *view)
{
	schedule_hscroll (view);
}

/* A selected folder's children come in after it's opened. */
static void
hscroll_row_inserted (G_GNUC_UNUSED GtkTreeModel *model,
		      GtkTreePath *path,
		      G_GNUC_UNUSED GtkTreeIter *iter,
		      FMTreeView *view)
{
	GtkTreePath *parent = gtk_tree_path_copy (path);

	if (gtk_tree_path_up (parent) && gtk_tree_path_get_depth (parent) > 0 &&
	    gtk_tree_selection_path_is_selected (gtk_tree_view_get_selection (view->details->tree_widget), parent)) {
		schedule_hscroll (view);
	}
	gtk_tree_path_free (parent);
}

#define CHECKMARK_TEXT "\u2713"

/* The tree is single-select, so there's one mark at most. Dim is the cell's
   insensitive look, as in the list view. */
static void
checkmark_cell_data_func (GtkTreeViewColumn *column,
			  GtkCellRenderer   *renderer,
			  G_GNUC_UNUSED GtkTreeModel *model,
			  GtkTreeIter       *iter,
			  G_GNUC_UNUSED gpointer data)
{
	GtkWidget *tree = gtk_tree_view_column_get_tree_view (column);
	gboolean marked = tree != NULL &&
		gtk_tree_selection_iter_is_selected (gtk_tree_view_get_selection (GTK_TREE_VIEW (tree)), iter);

	g_object_set (renderer, "text", marked ? CHECKMARK_TEXT : "", NULL);
}

static void
checkmark_column_fit (FMTreeView *view)
{
	gint width = 0;

	if (view->details->checkmark_cell == NULL) {
		return;
	}
	g_object_set (view->details->checkmark_cell, "text", CHECKMARK_TEXT, NULL);
	gtk_cell_renderer_get_preferred_width (view->details->checkmark_cell,
					       GTK_WIDGET (view->details->tree_widget),
					       NULL, &width);
	gtk_tree_view_column_set_fixed_width (view->details->checkmark_column, MAX (width, 1));
}

/* Under Nemo Anywhere, while the tree has the focus on the viewed folder,
   every item in the content view takes the dim mark (#2026111013031729). */
static void
update_content_marks (FMTreeView *view)
{
	NemoWindowSlot *slot = view->details->window != NULL ?
		nemo_window_get_active_slot (view->details->window) : NULL;
	NemoView *content = slot != NULL ? nemo_window_slot_get_current_view (slot) : NULL;
	GtkTreeView *tree_view = view->details->tree_widget;
	gboolean marks_all = FALSE;
	GtkTreeIter iter;

	if (content != NULL && tree_view != NULL &&
	    nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE &&
	    gtk_widget_has_focus (GTK_WIDGET (tree_view)) &&
	    gtk_tree_selection_get_selected (gtk_tree_view_get_selection (tree_view), NULL, &iter)) {
		NemoFile *file = sort_model_iter_to_file (view, &iter);
		GFile *location = nemo_window_slot_get_location (slot);

		if (file != NULL && location != NULL) {
			GFile *row = nemo_file_get_location (file);

			marks_all = g_file_equal (row, location);
			g_object_unref (row);
		}
		nemo_file_unref (file);
		g_clear_object (&location);
	}

	if (view->details->marked_view != NULL && view->details->marked_view != content) {
		nemo_view_set_marks_all (view->details->marked_view, FALSE);
		g_object_remove_weak_pointer (G_OBJECT (view->details->marked_view),
					      (gpointer *) &view->details->marked_view);
		view->details->marked_view = NULL;
	}
	if (content == NULL) {
		return;
	}
	if (view->details->marked_view == NULL) {
		view->details->marked_view = content;
		g_object_add_weak_pointer (G_OBJECT (content), (gpointer *) &view->details->marked_view);
	}
	nemo_view_set_marks_all (content, marks_all);
}

static void
content_marks_changed (FMTreeView *view)
{
	update_content_marks (view);
}

static void
checkmark_column_update (FMTreeView *view)
{
	GtkTreeView *tree_view = view->details->tree_widget;
	gboolean shown = nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE;

	if (tree_view == NULL || view->details->checkmark_column == NULL ||
	    (gtk_tree_view_column_get_tree_view (view->details->checkmark_column) != NULL) == shown) {
		return;
	}
	if (shown) {
		gtk_tree_view_insert_column (tree_view, view->details->checkmark_column, 0);
		checkmark_column_fit (view);
	} else {
		gtk_tree_view_remove_column (tree_view, view->details->checkmark_column);
	}
	schedule_hscroll (view);
}

static void
create_tree (FMTreeView *view)
{
	GtkCellRenderer *cell;
	GtkTreeViewColumn *column;
	GVolumeMonitor *volume_monitor;
	char *home_uri;
	GList *mounts, *l;
	char *location;
	GIcon *icon;
	NemoWindowSlot *slot;
	
	view->details->child_model = fm_tree_model_new ();
	view->details->sort_model = GTK_TREE_MODEL_SORT
		(gtk_tree_model_sort_new_with_model (GTK_TREE_MODEL (view->details->child_model)));
	view->details->tree_widget = GTK_TREE_VIEW
		(gtk_tree_view_new_with_model (GTK_TREE_MODEL (view->details->sort_model)));
    gtk_tree_view_set_search_column (GTK_TREE_VIEW (view->details->tree_widget), FM_TREE_MODEL_DISPLAY_NAME_COLUMN);

	g_object_unref (view->details->sort_model);

    g_signal_connect (view->details->tree_widget, "popup-menu", G_CALLBACK (popup_menu_cb), view);

	gtk_style_context_add_class (gtk_widget_get_style_context (GTK_WIDGET (view->details->tree_widget)),
				     "NemoSidebar");
	nemo_row_hover_attach (GTK_WIDGET (view->details->tree_widget));

	gtk_tree_sortable_set_default_sort_func (GTK_TREE_SORTABLE (view->details->sort_model),
						 compare_rows, view, NULL);

	g_signal_connect_object (view->details->child_model, "row_loaded",
		                     G_CALLBACK (row_loaded_callback),
                             view, G_CONNECT_AFTER);
    g_signal_connect_object (view->details->child_model, "get-icon-scale",
                             G_CALLBACK (get_icon_scale_callback), view, 0);

#ifdef NOT_YET_USABLE /* Do we really want this? */
	icon = g_themed_icon_new (NEMO_ICON_COMPUTER);
	fm_tree_model_add_root_uri (view->details->child_model, "computer:///", _("Computer"), icon, NULL);
	g_object_unref (icon);
#endif
 	home_uri = nemo_get_home_directory_uri ();
	icon = g_themed_icon_new (NEMO_ICON_HOME);
	fm_tree_model_add_root_uri (view->details->child_model, home_uri, _("Home"), icon, NULL);
	g_object_unref (icon);
	g_free (home_uri);

    icon = g_themed_icon_new (NEMO_ICON_FAVORITES);
    fm_tree_model_add_root_uri (view->details->child_model, "favorites:///", _("Favorites"), icon, NULL);
    g_object_unref (icon);

	icon = g_themed_icon_new (NEMO_ICON_FILESYSTEM);
	fm_tree_model_add_root_uri (view->details->child_model, "file:///", _("File system"), icon, NULL);
	g_object_unref (icon);
#ifdef NOT_YET_USABLE /* Do we really want this? */
	icon = g_themed_icon_new (NEMO_ICON_NETWORK);
	fm_tree_model_add_root_uri (view->details->child_model, "network:///", _("Network"), icon, NULL);
	g_object_unref (icon);
#endif
	
	volume_monitor = g_volume_monitor_get ();
	view->details->volume_monitor = volume_monitor;
	mounts = nemo_get_mounts (volume_monitor);
	for (l = mounts; l != NULL; l = l->next) {
		add_root_for_mount (view, l->data);
		g_object_unref (l->data);
	}
	g_list_free (mounts);
	
	g_signal_connect_object (volume_monitor, "mount_added",
				 G_CALLBACK (mount_added_callback), view, 0);
	g_signal_connect_object (volume_monitor, "mount_removed",
				 G_CALLBACK (mount_removed_callback), view, 0);
	
	g_object_unref (view->details->child_model);

	gtk_tree_view_set_headers_visible (view->details->tree_widget, FALSE);

	view->details->drag_dest = 
		nemo_tree_view_drag_dest_new (view->details->tree_widget, FALSE);
	g_signal_connect_object (view->details->drag_dest, 
				 "get_root_uri",
				 G_CALLBACK (get_root_uri_callback),
				 view, 0);
	g_signal_connect_object (view->details->drag_dest, 
				 "get_file_for_path",
				 G_CALLBACK (get_file_for_path_callback),
				 view, 0);
	g_signal_connect_object (view->details->drag_dest,
				 "move_copy_items",
				 G_CALLBACK (move_copy_items_callback),
				 view, 0);

	/* Create column */
	column = gtk_tree_view_column_new ();

	cell = gtk_cell_renderer_pixbuf_new ();
	gtk_tree_view_column_pack_start (column, cell, FALSE);

    gtk_tree_view_column_set_cell_data_func (column, cell,
                                             (GtkTreeCellDataFunc) icon_data_func,
                                             NULL, NULL);

    g_object_set (cell,
                  "follow-state", TRUE,
                  NULL);

	cell = gtk_cell_renderer_text_new ();
	gtk_tree_view_column_pack_start (column, cell, TRUE);
	gtk_tree_view_column_set_attributes (column, cell,
                                         "text", FM_TREE_MODEL_DISPLAY_NAME_COLUMN,
                                         "style", FM_TREE_MODEL_FONT_STYLE_COLUMN,
                                         "weight", FM_TREE_MODEL_TEXT_WEIGHT_COLUMN,
                                         NULL);
	view->details->name_cell = cell;
	gtk_tree_selection_set_select_function (gtk_tree_view_get_selection (view->details->tree_widget),
						selection_unpinned, view, NULL);
	g_signal_connect_object (cell, "editing-started", G_CALLBACK (rename_editing_started), view, 0);
	g_signal_connect_object (cell, "editing-canceled", G_CALLBACK (rename_editing_canceled), view, 0);
	g_signal_connect_object (cell, "edited", G_CALLBACK (rename_edited), view, 0);

	gtk_tree_view_append_column (view->details->tree_widget, column);
	view->details->name_column = column;
	gtk_tree_view_set_expander_column (view->details->tree_widget, column);

	view->details->checkmark_cell = gtk_cell_renderer_text_new ();
	g_object_set (view->details->checkmark_cell,
		      "xalign", 0.5,
		      "xpad", 2,
		      "sensitive", FALSE,
		      NULL);
	view->details->checkmark_column = gtk_tree_view_column_new ();
	g_object_ref_sink (view->details->checkmark_column);
	gtk_tree_view_column_pack_start (view->details->checkmark_column,
					 view->details->checkmark_cell, TRUE);
	gtk_tree_view_column_set_cell_data_func (view->details->checkmark_column,
						 view->details->checkmark_cell,
						 checkmark_cell_data_func, NULL, NULL);
	gtk_tree_view_column_set_sizing (view->details->checkmark_column, GTK_TREE_VIEW_COLUMN_FIXED);
	checkmark_column_update (view);
	g_signal_connect_object (nemo_preferences,
				 "changed::" NEMO_PREFERENCES_SELECTION_MODEL,
				 G_CALLBACK (checkmark_column_update),
				 view, G_CONNECT_SWAPPED);
	g_signal_connect_object (view->details->tree_widget, "style-updated",
				 G_CALLBACK (checkmark_column_fit), view, G_CONNECT_SWAPPED);
	g_signal_connect_object (view->details->tree_widget, "notify::has-focus",
				 G_CALLBACK (content_marks_changed), view, G_CONNECT_SWAPPED);
	g_signal_connect_object (gtk_tree_view_get_selection (view->details->tree_widget), "changed",
				 G_CALLBACK (content_marks_changed), view, G_CONNECT_SWAPPED);
	g_signal_connect_object (nemo_preferences,
				 "changed::" NEMO_PREFERENCES_SELECTION_MODEL,
				 G_CALLBACK (content_marks_changed),
				 view, G_CONNECT_SWAPPED);
	focus_settle (view);
	g_signal_connect_object (nemo_preferences,
				 "changed::" NEMO_PREFERENCES_SELECTION_MODEL,
				 G_CALLBACK (focus_settle),
				 view, G_CONNECT_SWAPPED);
	g_signal_connect_object (view->details->tree_widget, "cursor-changed",
				 G_CALLBACK (focus_outline_update), view, G_CONNECT_SWAPPED);
	g_signal_connect_object (gtk_tree_view_get_selection (view->details->tree_widget), "changed",
				 G_CALLBACK (focus_outline_update), view, G_CONNECT_SWAPPED);

	gtk_widget_show (GTK_WIDGET (view->details->tree_widget));

	gtk_container_add (GTK_CONTAINER (view),
			   GTK_WIDGET (view->details->tree_widget));

	g_signal_connect_object (gtk_tree_view_get_selection (GTK_TREE_VIEW (view->details->tree_widget)), "changed",
				 G_CALLBACK (model_selection_changed), view, 0);
	g_signal_connect_object (gtk_tree_view_get_selection (GTK_TREE_VIEW (view->details->tree_widget)), "changed",
				 G_CALLBACK (hscroll_selection_changed), view, 0);
	g_signal_connect_object (view->details->tree_widget, "row-expanded",
				 G_CALLBACK (hscroll_row_toggled), view, 0);
	g_signal_connect_object (view->details->tree_widget, "row-collapsed",
				 G_CALLBACK (hscroll_row_toggled), view, 0);
	g_signal_connect_object (view->details->tree_widget, "size-allocate",
				 G_CALLBACK (tree_size_allocate_callback), view, G_CONNECT_AFTER);
	g_signal_connect_object (view->details->sort_model, "row-inserted",
				 G_CALLBACK (hscroll_row_inserted), view, 0);

	g_signal_connect (G_OBJECT (view->details->tree_widget), 
			  "row-activated", G_CALLBACK (row_activated_callback),
			  view);

	g_signal_connect (G_OBJECT (view->details->tree_widget), 
			  "button_press_event", G_CALLBACK (model_button_press),
			  view);
	g_signal_connect (G_OBJECT (view->details->tree_widget),
			  "button-release-event", G_CALLBACK (model_button_release),
			  view);

    g_signal_connect (G_OBJECT (view->details->tree_widget), 
              "key-press-event", G_CALLBACK (model_key_press),
              view);

	slot = nemo_window_get_active_slot (view->details->window);
	// codeql[cpp/missing-null-test] a window has its first pane before this runs
	location = nemo_window_slot_get_current_uri (slot);
	schedule_select_and_show_location (view, location);
	g_free (location);

    reset_menu (view);
}

static void
update_filtering_from_preferences (FMTreeView *view)
{
    NemoWindowShowHiddenFilesMode mode;

    if (view->details->child_model == NULL) {
        return;
    }

    mode = nemo_window_get_hidden_files_mode (view->details->window);

    fm_tree_model_set_show_hidden_files (view->details->child_model,
                                         mode == NEMO_WINDOW_SHOW_HIDDEN_FILES_ENABLE);
}

static void
parent_set_callback (GtkWidget        *widget,
		     G_GNUC_UNUSED GtkWidget        *previous_parent,
		     gpointer          callback_data)
{
	FMTreeView *view;

	view = FM_TREE_VIEW (callback_data);

	if (gtk_widget_get_parent (widget) != NULL && view->details->tree_widget == NULL) {
		create_tree (view);
		update_filtering_from_preferences (view);
	}
}

static void
loading_uri_callback (G_GNUC_UNUSED NemoWindow *window,
		      char *location,
		      gpointer callback_data)
{
	FMTreeView *view;

	view = FM_TREE_VIEW (callback_data);
	schedule_select_and_show_location (view, location);
	update_content_marks (view);
}

static void
sort_directories_first_changed_callback (gpointer callback_data)
{
    FMTreeView *view;
    gboolean preference_value;

    view = FM_TREE_VIEW (callback_data);

    preference_value = nemo_config_get_boolean (nemo_preferences,
                                               NEMO_PREFERENCES_SORT_DIRECTORIES_FIRST);

    if (preference_value != view->details->sort_directories_first) {
        view->details->sort_directories_first = preference_value;
    }

    gtk_tree_model_sort_reset_default_sort_func (GTK_TREE_MODEL_SORT (view->details->sort_model));

    gtk_tree_sortable_set_default_sort_func (GTK_TREE_SORTABLE (view->details->sort_model),
                         compare_rows, view, NULL);
}

static void
sort_favorites_first_changed_callback (gpointer callback_data)
{
    FMTreeView *view;
    gboolean preference_value;

    view = FM_TREE_VIEW (callback_data);

    preference_value = nemo_config_get_boolean (nemo_preferences,
                                               NEMO_PREFERENCES_SORT_FAVORITES_FIRST);

    if (preference_value != view->details->sort_favorites_first) {
        view->details->sort_favorites_first = preference_value;
    }

    gtk_tree_model_sort_reset_default_sort_func (GTK_TREE_MODEL_SORT (view->details->sort_model));

    gtk_tree_sortable_set_default_sort_func (GTK_TREE_SORTABLE (view->details->sort_model),
                         compare_rows, view, NULL);
}

static void
fm_tree_view_init (FMTreeView *view)
{
	view->details = g_new0 (FMTreeViewDetails, 1);
	
	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (view), 
					GTK_POLICY_AUTOMATIC,
					GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_hadjustment (GTK_SCROLLED_WINDOW (view), NULL);
	gtk_scrolled_window_set_vadjustment (GTK_SCROLLED_WINDOW (view), NULL);
	gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (view), GTK_SHADOW_IN);
	
	gtk_widget_show (GTK_WIDGET (view));

	g_signal_connect_object (view, "parent_set",
				 G_CALLBACK (parent_set_callback), view, 0);

	view->details->selection_location = NULL;
	
	view->details->selecting = FALSE;


    view->details->action_manager = nemo_action_manager_new ();

    view->details->actions_changed_id = g_signal_connect_swapped (view->details->action_manager,
                                                                         "changed",
                                                                         G_CALLBACK (actions_changed),
                                                                         view);
    view->details->ui_manager = gtk_ui_manager_new ();

    g_signal_connect_object (nemo_preferences,
                  "changed::" NEMO_PREFERENCES_SORT_DIRECTORIES_FIRST,
                  G_CALLBACK (sort_directories_first_changed_callback), view, G_CONNECT_SWAPPED);
                  
    g_signal_connect_object (nemo_preferences,
                  "changed::" NEMO_PREFERENCES_SORT_FAVORITES_FIRST,
                  G_CALLBACK (sort_favorites_first_changed_callback), view, G_CONNECT_SWAPPED);

    view->details->sort_directories_first = nemo_config_get_boolean (nemo_preferences,
                                                                    NEMO_PREFERENCES_SORT_DIRECTORIES_FIRST);
    view->details->sort_favorites_first = nemo_config_get_boolean (nemo_preferences,
                                                                    NEMO_PREFERENCES_SORT_FAVORITES_FIRST);

	view->details->popup_file = NULL;

	view->details->clipboard_handler_id =
		g_signal_connect (nemo_clipboard_monitor_get (),
				  "clipboard_info",
				  G_CALLBACK (notify_clipboard_info), view);
}

static void 
hidden_files_mode_changed_callback (G_GNUC_UNUSED NemoWindow *window,
                    FMTreeView *view)
{
    update_filtering_from_preferences (view);
}

static void
fm_tree_view_dispose (GObject *object)
{
	FMTreeView *view;
	
	view = FM_TREE_VIEW (object);
	
    g_clear_handle_id (&view->details->actions_changed_idle_id, g_source_remove);

	if (view->details->selection_changed_timer) {
		g_source_remove (view->details->selection_changed_timer);
		view->details->selection_changed_timer = 0;
	}

	if (view->details->drag_dest) {
		g_object_unref (view->details->drag_dest);
		view->details->drag_dest = NULL;
	}

	if (view->details->show_selection_idle_id) {
		g_source_remove (view->details->show_selection_idle_id);
		view->details->show_selection_idle_id = 0;
	}

	if (view->details->hscroll_idle_id) {
		g_source_remove (view->details->hscroll_idle_id);
		view->details->hscroll_idle_id = 0;
	}

	if (view->details->clipboard_handler_id != 0) {
		g_signal_handler_disconnect (nemo_clipboard_monitor_get (),
		                             view->details->clipboard_handler_id);
		view->details->clipboard_handler_id = 0;
	}

	cancel_activation (view);

	if (view->details->popup_file_idle_handler != 0) {
		g_source_remove (view->details->popup_file_idle_handler);
		view->details->popup_file_idle_handler = 0;
	}
	
	if (view->details->popup_file != NULL) {
		nemo_file_unref (view->details->popup_file);
		view->details->popup_file = NULL;
	}
	g_clear_pointer (&view->details->popup_row, gtk_tree_row_reference_free);
	g_clear_pointer (&view->details->rename_from, g_free);
	g_clear_pointer (&view->details->rename_file, nemo_file_unref);

	if (view->details->selection_location != NULL) {
		g_free (view->details->selection_location);
		view->details->selection_location = NULL;
	}

	if (view->details->volume_monitor != NULL) {
		g_object_unref (view->details->volume_monitor);
		view->details->volume_monitor = NULL;
	}

    if (view->details->hidden_files_changed_id != 0) {
        g_signal_handler_disconnect (view->details->window,
                                     view->details->hidden_files_changed_id);
        view->details->hidden_files_changed_id = 0;
    }

    if (view->details->actions_changed_id != 0) {
        g_signal_handler_disconnect (view->details->action_manager,
                                     view->details->actions_changed_id);
        view->details->actions_changed_id = 0;
    }

    g_clear_object (&view->details->action_manager);
    g_clear_object (&view->details->ui_manager);

	g_signal_handlers_disconnect_by_func (nemo_preferences, checkmark_column_update, view);
	g_signal_handlers_disconnect_by_func (nemo_preferences, content_marks_changed, view);
	if (view->details->marked_view != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (view->details->marked_view),
					      (gpointer *) &view->details->marked_view);
		view->details->marked_view = NULL;
	}
	view->details->checkmark_cell = NULL;
	g_clear_object (&view->details->checkmark_column);

	view->details->window = NULL;

	G_OBJECT_CLASS (parent_class)->dispose (object);
}

static void
fm_tree_view_finalize (GObject *object)
{
	FMTreeView *view;

	view = FM_TREE_VIEW (object);

	g_free (view->details);

	G_OBJECT_CLASS (parent_class)->finalize (object);
}

static void
fm_tree_view_class_init (FMTreeViewClass *class)
{
	G_OBJECT_CLASS (class)->dispose = fm_tree_view_dispose;
	G_OBJECT_CLASS (class)->finalize = fm_tree_view_finalize;

	copied_files_atom = gdk_atom_intern ("x-special/gnome-copied-files", FALSE);
}

static void
fm_tree_view_set_parent_window (FMTreeView *view,
                                NemoWindow *window)
{
	char *location;
	NemoWindowSlot *slot;

	view->details->window = window;

	slot = nemo_window_get_active_slot (window);

	g_signal_connect_object (window, "loading_uri",
				 G_CALLBACK (loading_uri_callback), view, 0);
	// codeql[cpp/missing-null-test] a window has its first pane before this runs
	location = nemo_window_slot_get_current_uri (slot);
	loading_uri_callback (window, location, view);
	g_free (location);

	view->details->hidden_files_changed_id = 
                    g_signal_connect_object (window, "hidden-files-mode-changed",
                                             G_CALLBACK (hidden_files_mode_changed_callback), view, 0);

}

/* Returns: (transfer floating) */
GtkWidget *
nemo_tree_sidebar_new (NemoWindow *window)
{
	FMTreeView *sidebar;
	
	sidebar = g_object_new (fm_tree_view_get_type (), NULL);
	fm_tree_view_set_parent_window (sidebar, window);

	return GTK_WIDGET (sidebar);
}

/* The window's accelerators come ahead of the focused widget, and its edit
   keys act on the content view. Under Nemo Anywhere the tree gets them first
   when it has the focus. */
gboolean
fm_tree_view_takes_key (GtkWidget *focus, const GdkEventKey *event)
{
	return nemo_global_preferences_get_selection_model () == NEMO_SELECTION_MODEL_ANYWHERE &&
	       tree_edit_key (event) != TREE_EDIT_NONE &&
	       gtk_widget_get_ancestor (focus, FM_TYPE_TREE_VIEW) != NULL;
}
