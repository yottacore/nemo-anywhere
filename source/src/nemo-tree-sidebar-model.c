/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/*
 * Copyright C) 2000, 2001 Eazel, Inc
 * Copyright (C) 2002 Anders Carlsson
 * Copyright (C) 2002 Bent Spoon Software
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
 * Authors: Anders Carlsson <andersca@gnu.org>
 *          Darin Adler <darin@bentspoon.com>
 */

/* fm-tree-model.c - model for the tree view */

#include <config.h>

#include "nemo-tree-sidebar-model.h"

#include <eel/eel-graphic-effects.h>
#include <eel/eel-analyzer.h>

#include <libnemo-private/nemo-dir-enum.h>
#include <libnemo-private/nemo-directory.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-utilities.h>

#include <cairo-gobject.h>
#include <glib/gi18n.h>
#include <gtk/gtk.h>
#include <string.h>

enum {
  ROW_LOADED,
  GET_ICON_SCALE,
  LAST_SIGNAL
};

static guint tree_model_signals[LAST_SIGNAL] = { 0 };

typedef gboolean (* FilePredicate) (NemoFile *);

/* The user_data of the GtkTreeIter is the TreeNode pointer.
 * It's NULL for the dummy node. If it's NULL, then user_data2
 * is the TreeNode pointer to the parent.
 */

typedef struct TreeNode TreeNode;
typedef struct FMTreeModelRoot FMTreeModelRoot;

struct TreeNode {
	/* part of this node for the file itself */
	int ref_count;

	NemoFile *file;
	char *display_name;
	GIcon *icon;
	GMount *mount;
	GIcon *closed_icon;
	GIcon *open_icon;

	FMTreeModelRoot *root;

	TreeNode *parent;
	TreeNode *next;
	TreeNode *prev;

	/* part of the node used only for directories */
	int dummy_child_ref_count;
	int all_children_ref_count;
    guint icon_scale;

	NemoDirectory *directory;
	guint done_loading_id;
	guint files_added_id;
	guint files_changed_id;

	TreeNode *first_child;

	/* misc. flags */
	guint done_loading : 1;
	guint force_has_dummy : 1;
	guint inserted : 1;
	guint no_subfolders : 1;
	guint probe_queued : 1;
    guint pinned : 1;
    guint fav_unavailable : 1;
};

struct FMTreeModelDetails {
	int stamp;

	TreeNode *root_node;

	guint monitoring_update_idle_id;

	gboolean show_hidden_files;

	GQueue probe_queue;
	TreeNode *probing;
	GCancellable *probe_cancellable;
	guint probe_idle_id;

	GList *highlighted_files;
};

struct FMTreeModelRoot {
	FMTreeModel *model;

	/* separate hash table for each root node needed */
	GHashTable *file_to_node_map;
	guint icon_scale;
	TreeNode *root_node;
};

typedef struct {
	NemoDirectory *directory;
	FMTreeModel *model;
} DoneLoadingParameters;

static void fm_tree_model_tree_model_init (GtkTreeModelIface *iface);
static void schedule_monitoring_update     (FMTreeModel *model);
static void destroy_node_without_reporting (FMTreeModel *model,
					    TreeNode          *node);
static void report_node_contents_changed   (FMTreeModel *model,
					    TreeNode          *node);
static void schedule_subfolder_probe       (FMTreeModel *model);
static gboolean directory_has_shown_files  (FMTreeModel *model,
					    TreeNode          *node);

G_DEFINE_TYPE_WITH_CODE (FMTreeModel, fm_tree_model, G_TYPE_OBJECT,
			 G_IMPLEMENT_INTERFACE (GTK_TYPE_TREE_MODEL,
						fm_tree_model_tree_model_init));

static GtkTreeModelFlags
fm_tree_model_get_flags (G_GNUC_UNUSED GtkTreeModel *tree_model)
{
	return GTK_TREE_MODEL_ITERS_PERSIST;
}

static gint
fm_tree_model_get_icon_scale (GtkTreeModel *model)
{
    gint retval = -1;

    g_signal_emit (model, tree_model_signals[GET_ICON_SCALE], 0,
               &retval);

    if (retval == -1) {
        retval = gdk_screen_get_monitor_scale_factor (gdk_screen_get_default (), 0);
    }

    return retval;
}

static FMTreeModelRoot *
tree_model_root_new (FMTreeModel *model)
{
	FMTreeModelRoot *root;

	root = g_new0 (FMTreeModelRoot, 1);
	root->model = model;
	root->file_to_node_map = g_hash_table_new (NULL, NULL);
    root->icon_scale = fm_tree_model_get_icon_scale (GTK_TREE_MODEL (model));

	return root;
}

static TreeNode *
tree_node_new (NemoFile *file, FMTreeModelRoot *root)
{
	TreeNode *node;

	node = g_new0 (TreeNode, 1);
	node->file = nemo_file_ref (file);
	node->root = root;
    node->icon_scale = root->icon_scale;
	return node;
}

static void
tree_node_unparent (FMTreeModel *model, TreeNode *node)
{
	TreeNode *parent, *next, *prev;

	parent = node->parent;
	next = node->next;
	prev = node->prev;

	if (parent == NULL &&
	    node == model->details->root_node) {
		/* it's the first root node -> if there is a next then let it be the first root node */
		model->details->root_node = next;
	}

	if (next != NULL) {
		next->prev = prev;
	}
	if (prev == NULL && parent != NULL) {
		g_assert (parent->first_child == node);
		parent->first_child = next;
	} else if (prev != NULL) {
		prev->next = next;
	}

	node->parent = NULL;
	node->next = NULL;
	node->prev = NULL;
	node->root = NULL;
}

static void
tree_node_destroy (FMTreeModel *model, TreeNode *node)
{
	g_assert (node->first_child == NULL);
	g_assert (node->ref_count == 0);

	if (node->probe_queued) {
		g_queue_remove (&model->details->probe_queue, node);
	}
	if (model->details->probing == node) {
		g_cancellable_cancel (model->details->probe_cancellable);
		g_clear_object (&model->details->probe_cancellable);
		model->details->probing = NULL;
		schedule_subfolder_probe (model);
	}

	tree_node_unparent (model, node);

	g_object_unref (node->file);
	g_free (node->display_name);
    g_clear_object (&node->icon);
    g_clear_object (&node->closed_icon);
    g_clear_object (&node->open_icon);

	g_assert (node->done_loading_id == 0);
	g_assert (node->files_added_id == 0);
	g_assert (node->files_changed_id == 0);
	nemo_directory_unref (node->directory);

	g_free (node);
}

static void
tree_node_parent (TreeNode *node, TreeNode *parent)
{
	TreeNode *first_child;

	g_assert (parent != NULL);
	g_assert (node->parent == NULL);
	g_assert (node->prev == NULL);
	g_assert (node->next == NULL);

	first_child = parent->first_child;

	node->parent = parent;
	node->root = parent->root;
	node->next = first_child;

	if (first_child != NULL) {
		g_assert (first_child->prev == NULL);
		first_child->prev = node;
	}

	parent->first_child = node;
}

static GIcon *
get_menu_icon_for_file (TreeNode *node,
                        NemoFile *file,
                        NemoFileIconFlags flags)
{
    NemoFile *parent_file;
	GIcon *gicon, *emblem_icon, *emblemed_icon;
	GEmblem *emblem;
	int size;
	GList *emblem_icons, *l;

	size = nemo_get_icon_size_for_stock_size (GTK_ICON_SIZE_MENU);
	gicon = G_ICON (nemo_file_get_icon_pixbuf (file, size, TRUE, node->icon_scale, flags));

    parent_file = NULL;

	if (node->parent && node->parent->file) {
        parent_file = node->parent->file;
	}

	emblem_icons = nemo_file_get_emblem_icons (node->file, parent_file);

	/* pick only the first emblem we can render for the tree view */
	for (l = emblem_icons; l != NULL; l = l->next) {
		emblem_icon = l->data;
		emblem = g_emblem_new (emblem_icon);
		emblemed_icon = g_emblemed_icon_new (gicon, emblem);

		g_object_unref (gicon);
		g_object_unref (emblem);
		gicon = emblemed_icon;

		break;
	}

	g_list_free_full (emblem_icons, g_object_unref);

    return gicon;
}

static GIcon *
tree_node_get_icon (TreeNode *node,
                    NemoFileIconFlags flags)
{
	if (node->parent == NULL) {
		return node->icon;
	}
	return get_menu_icon_for_file (node, node->file, flags);
}

static gboolean
tree_node_update_icon (TreeNode *node,
                       GIcon **icon_storage,
                       NemoFileIconFlags flags)
{
    GIcon *icon;

    if (*icon_storage == NULL) {
		return FALSE;
	}
    icon = tree_node_get_icon (node, flags);
    if (icon == *icon_storage) {
        g_object_unref (icon);
		return FALSE;
	}
    g_object_unref (*icon_storage);
	*icon_storage = icon;
	return TRUE;
}

static gboolean
tree_node_update_closed_icon (TreeNode *node)
{
	return tree_node_update_icon (node, &node->closed_icon, 0);
}

static gboolean
tree_node_update_open_icon (TreeNode *node)
{
	return tree_node_update_icon (node, &node->open_icon, NEMO_FILE_ICON_FLAGS_FOR_OPEN_FOLDER);
}

static gboolean
tree_node_update_display_name (TreeNode *node)
{
	char *display_name;

	if (node->display_name == NULL) {
		return FALSE;
	}
	/* don't update root node display names */
	if (node->parent == NULL) {
		return FALSE;
	}
	display_name = nemo_file_get_display_name (node->file);
	if (strcmp (display_name, node->display_name) == 0) {
		g_free (display_name);
		return FALSE;
	}
	g_free (node->display_name);
	node->display_name = NULL;
	return TRUE;
}

static gboolean
tree_node_update_pinning (TreeNode *node)
{
    gboolean file_value;

    file_value = nemo_file_get_pinning (node->file);

    if (file_value != node->pinned) {
        node->pinned = file_value;

        return TRUE;
    }

    return FALSE;
}

static gboolean
tree_node_update_fav_unavailable (TreeNode *node)
{
    gboolean file_value;

    file_value = nemo_file_is_unavailable_favorite (node->file);

    if (file_value != node->fav_unavailable) {
        node->fav_unavailable = file_value;

        return TRUE;
    }

    return FALSE;
}

static GIcon *
tree_node_get_closed_icon (TreeNode *node)
{
	if (node->closed_icon == NULL) {
		node->closed_icon = tree_node_get_icon (node, 0);
	}
	return node->closed_icon;
}

static GIcon *
tree_node_get_open_icon (TreeNode *node)
{
	if (node->open_icon == NULL) {
		node->open_icon = tree_node_get_icon (node, NEMO_FILE_ICON_FLAGS_FOR_OPEN_FOLDER);
	}
	return node->open_icon;
}

static const char *
tree_node_get_display_name (TreeNode *node)
{
	if (node->display_name == NULL) {
		node->display_name = nemo_file_get_display_name (node->file);
	}
	return node->display_name;
}

/* No "(Empty)" row: a folder known to have nothing to list has no rows at
 * all, and so no expander. */
static gboolean
tree_node_has_dummy_child (TreeNode *node)
{
	return (node->directory != NULL
		&& ((!node->no_subfolders
		     && (!node->done_loading || node->first_child == NULL))
		    || node->force_has_dummy)) ||
		/* Roots always have dummy nodes if directory isn't loaded yet */
		(node->directory == NULL && node->parent == NULL);
}

static gboolean
tree_node_has_rows (TreeNode *node)
{
	return node->first_child != NULL || tree_node_has_dummy_child (node);
}

static int
tree_node_get_child_index (TreeNode *parent, TreeNode *child)
{
	int i;
	TreeNode *node;

	if (child == NULL) {
		g_assert (tree_node_has_dummy_child (parent));
		return 0;
	}

	i = tree_node_has_dummy_child (parent) ? 1 : 0;
	for (node = parent->first_child; node != NULL; node = node->next, i++) {
		if (child == node) {
			return i;
		}
	}

	g_assert_not_reached ();
	return 0;
}

static gboolean
make_iter_invalid (GtkTreeIter *iter)
{
	iter->stamp = 0;
	iter->user_data = NULL;
	iter->user_data2 = NULL;
	iter->user_data3 = NULL;
	return FALSE;
}

static gboolean
make_iter_for_node (TreeNode *node, GtkTreeIter *iter, int stamp)
{
	if (node == NULL) {
		return make_iter_invalid (iter);
	}
	iter->stamp = stamp;
	iter->user_data = node;
	iter->user_data2 = NULL;
	iter->user_data3 = NULL;
	return TRUE;
}

static gboolean
make_iter_for_dummy_row (TreeNode *parent, GtkTreeIter *iter, int stamp)
{
	g_assert (tree_node_has_dummy_child (parent));
	g_assert (parent != NULL);
	iter->stamp = stamp;
	iter->user_data = NULL;
	iter->user_data2 = parent;
	iter->user_data3 = NULL;
	return TRUE;
}

static TreeNode *
get_node_from_file (FMTreeModelRoot *root, NemoFile *file)
{
	return g_hash_table_lookup (root->file_to_node_map, file);
}

static TreeNode *
get_parent_node_from_file (FMTreeModelRoot *root, NemoFile *file)
{
	NemoFile *parent_file;
	TreeNode *parent_node;

	parent_file = nemo_file_get_parent (file);
	parent_node = get_node_from_file (root, parent_file);
	nemo_file_unref (parent_file);
	return parent_node;
}

static TreeNode *
create_node_for_file (FMTreeModelRoot *root, NemoFile *file)
{
	TreeNode *node;

	g_assert (get_node_from_file (root, file) == NULL);
	node = tree_node_new (file, root);
	g_hash_table_insert (root->file_to_node_map, node->file, node);
	return node;
}

#ifdef LOG_REF_COUNTS

static char *
get_node_uri (GtkTreeIter *iter)
{
	TreeNode *node, *parent;
	char *parent_uri, *node_uri;

	node = iter->user_data;
	if (node != NULL) {
		return nemo_file_get_uri (node->file);
	}

	parent = iter->user_data2;
	parent_uri = nemo_file_get_uri (parent->file);
	node_uri = g_strconcat (parent_uri, " -- DUMMY", NULL);
	g_free (parent_uri);
	return node_uri;
}

#endif

static void
decrement_ref_count (FMTreeModel *model, TreeNode *node, int count)
{
	node->all_children_ref_count -= count;
	if (node->all_children_ref_count == 0) {
		schedule_monitoring_update (model);
	}
}

static void
abandon_node_ref_count (FMTreeModel *model, TreeNode *node)
{
	if (node->parent != NULL) {
		decrement_ref_count (model, node->parent, node->ref_count);
#ifdef LOG_REF_COUNTS
		if (node->ref_count != 0) {
			char *uri;

			uri = nemo_file_get_uri (node->file);
			g_message ("abandoning %d ref of %s, count is now %d",
				   node->ref_count, uri, node->parent->all_children_ref_count);
			g_free (uri);
		}
#endif
	}
	node->ref_count = 0;
}

static void
abandon_dummy_row_ref_count (FMTreeModel *model, TreeNode *node)
{
	decrement_ref_count (model, node, node->dummy_child_ref_count);
	if (node->dummy_child_ref_count != 0) {
#ifdef LOG_REF_COUNTS
		char *uri;

		uri = nemo_file_get_uri (node->file);
		g_message ("abandoning %d ref of %s -- DUMMY, count is now %d",
			   node->dummy_child_ref_count, uri, node->all_children_ref_count);
		g_free (uri);
#endif
	}
	node->dummy_child_ref_count = 0;
}

static void
report_row_inserted (FMTreeModel *model, GtkTreeIter *iter)
{
	GtkTreePath *path;

	path = gtk_tree_model_get_path (GTK_TREE_MODEL (model), iter);
	gtk_tree_model_row_inserted (GTK_TREE_MODEL (model), path, iter);
	gtk_tree_path_free (path);
}

static void
report_row_contents_changed (FMTreeModel *model, GtkTreeIter *iter)
{
	GtkTreePath *path;

	path = gtk_tree_model_get_path (GTK_TREE_MODEL (model), iter);
	gtk_tree_model_row_changed (GTK_TREE_MODEL (model), path, iter);
	gtk_tree_path_free (path);
}

static void
report_row_has_child_toggled (FMTreeModel *model, GtkTreeIter *iter)
{
	GtkTreePath *path;

	path = gtk_tree_model_get_path (GTK_TREE_MODEL (model), iter);
	gtk_tree_model_row_has_child_toggled (GTK_TREE_MODEL (model), path, iter);
	gtk_tree_path_free (path);
}

static GtkTreePath *
get_node_path (FMTreeModel *model, TreeNode *node)
{
	GtkTreeIter iter;

	make_iter_for_node (node, &iter, model->details->stamp);
	return gtk_tree_model_get_path (GTK_TREE_MODEL (model), &iter);
}

static void
report_dummy_row_inserted (FMTreeModel *model, TreeNode *parent)
{
	GtkTreeIter iter;

	if (!parent->inserted) {
		return;
	}
	make_iter_for_dummy_row (parent, &iter, model->details->stamp);
	report_row_inserted (model, &iter);
}

static void
report_dummy_row_deleted (FMTreeModel *model, TreeNode *parent)
{
	GtkTreeIter iter;
	GtkTreePath *path;

	if (parent->inserted) {
		make_iter_for_node (parent, &iter, model->details->stamp);
		path = gtk_tree_model_get_path (GTK_TREE_MODEL (model), &iter);
		gtk_tree_path_append_index (path, 0);
		gtk_tree_model_row_deleted (GTK_TREE_MODEL (model), path);
		gtk_tree_path_free (path);
	}
	abandon_dummy_row_ref_count (model, parent);
}

static void
report_node_inserted (FMTreeModel *model, TreeNode *node)
{
	GtkTreeIter iter;

	make_iter_for_node (node, &iter, model->details->stamp);
	report_row_inserted (model, &iter);
	node->inserted = TRUE;

	if (tree_node_has_dummy_child (node)) {
		report_dummy_row_inserted (model, node);
	}

	if (tree_node_has_rows (node)) {
		report_row_has_child_toggled (model, &iter);
	}
}

static void
report_node_contents_changed (FMTreeModel *model, TreeNode *node)
{
	GtkTreeIter iter;

	if (!node->inserted) {
		return;
	}
	make_iter_for_node (node, &iter, model->details->stamp);
	report_row_contents_changed (model, &iter);
}

static void
report_node_has_child_toggled (FMTreeModel *model, TreeNode *node)
{
	GtkTreeIter iter;

	if (!node->inserted) {
		return;
	}
	make_iter_for_node (node, &iter, model->details->stamp);
	report_row_has_child_toggled (model, &iter);
}

static void
report_dummy_row_contents_changed (FMTreeModel *model, TreeNode *parent)
{
	GtkTreeIter iter;

	if (!parent->inserted) {
		return;
	}
	make_iter_for_dummy_row (parent, &iter, model->details->stamp);
	report_row_contents_changed (model, &iter);
}

/* Call after a change that may have made the dummy row come or go. */
static void
report_dummy_row_change (FMTreeModel *model, TreeNode *node, gboolean had_dummy)
{
	if (tree_node_has_dummy_child (node)) {
		if (!had_dummy) {
			report_dummy_row_inserted (model, node);
		}
	} else if (had_dummy) {
		/* Temporarily set this back so that row_deleted is
		 * sent before actually removing the dummy child */
		node->force_has_dummy = TRUE;
		report_dummy_row_deleted (model, node);
		node->force_has_dummy = FALSE;
	}
}

static void
set_no_subfolders (FMTreeModel *model, TreeNode *node, gboolean no_subfolders)
{
	gboolean had_dummy, had_rows;

	no_subfolders = no_subfolders != FALSE;
	if (node->no_subfolders == no_subfolders
	    || (no_subfolders && node->first_child != NULL)) {
		return;
	}

	had_dummy = tree_node_has_dummy_child (node);
	had_rows = tree_node_has_rows (node);
	node->no_subfolders = no_subfolders;
	report_dummy_row_change (model, node, had_dummy);
	if (had_rows != tree_node_has_rows (node)) {
		report_node_has_child_toggled (model, node);
	}
}

static void
stop_monitoring_directory (FMTreeModel *model, TreeNode *node)
{
	if (node->done_loading_id == 0) {
		g_assert (node->files_added_id == 0);
		g_assert (node->files_changed_id == 0);
		return;
	}

	g_signal_handler_disconnect (node->directory, node->done_loading_id);
	g_signal_handler_disconnect (node->directory, node->files_added_id);
	g_signal_handler_disconnect (node->directory, node->files_changed_id);

	node->done_loading_id = 0;
	node->files_added_id = 0;
	node->files_changed_id = 0;

	nemo_directory_file_monitor_remove (node->directory, model);
}

static void
destroy_children_without_reporting (FMTreeModel *model, TreeNode *parent)
{
	while (parent->first_child != NULL) {
		EEL_ANALYZER_SKIP ("use-after-free") // a child's parent is this node, so unparenting it moves first_child on
		destroy_node_without_reporting (model, parent->first_child);
		EEL_ANALYZER_END
	}
}

static void
destroy_node_without_reporting (FMTreeModel *model, TreeNode *node)
{
	abandon_node_ref_count (model, node);
	stop_monitoring_directory (model, node);
	node->inserted = FALSE;
	destroy_children_without_reporting (model, node);
	g_hash_table_remove (node->root->file_to_node_map, node->file);
	tree_node_destroy (model, node);
}

static void
destroy_node (FMTreeModel *model, TreeNode *node)
{
	TreeNode *parent;
	gboolean parent_had_dummy_child, parent_had_rows;
	GtkTreePath *path;

	parent = node->parent;
	parent_had_dummy_child = tree_node_has_dummy_child (parent);
	parent_had_rows = tree_node_has_rows (parent);

	path = get_node_path (model, node);

	/* Report row_deleted before actually deleting */
	gtk_tree_model_row_deleted (GTK_TREE_MODEL (model), path);
	gtk_tree_path_free (path);

	destroy_node_without_reporting (model, node);

	/* The last folder in an open folder went away. A collapse destroys
	 * children too, but has stopped monitoring first. */
	if (parent->first_child == NULL && parent->done_loading
	    && parent->done_loading_id != 0
	    && !directory_has_shown_files (model, parent)) {
		parent->no_subfolders = TRUE;
	}

	if (tree_node_has_dummy_child (parent)) {
		if (!parent_had_dummy_child) {
			report_dummy_row_inserted (model, parent);
		}
	} else {
		g_assert (!parent_had_dummy_child);
	}

	if (parent_had_rows != tree_node_has_rows (parent)) {
		report_node_has_child_toggled (model, parent);
	}
}

static void
destroy_children (FMTreeModel *model, TreeNode *parent)
{
	while (parent->first_child != NULL) {
		destroy_node (model, parent->first_child);
	}
}

static void
destroy_children_by_function (FMTreeModel *model, TreeNode *parent, FilePredicate f)
{
	TreeNode *child, *next;
	gboolean had_children;

	had_children = parent->first_child != NULL;
	for (child = parent->first_child; child != NULL; child = next) {
		next = child->next;
		if (f (child->file)) {
			destroy_node (model, child);
		} else {
			destroy_children_by_function (model, child, f);
		}
	}

	/* Monitoring is stopped by now, so destroy_node couldn't tell this
	 * from a collapse, and the folder would keep a dummy row nobody loads. */
	if (had_children && parent->first_child == NULL && parent->directory != NULL
	    && parent->done_loading
	    && !directory_has_shown_files (model, parent)) {
		set_no_subfolders (model, parent, TRUE);
	}
}

static void
destroy_by_function (FMTreeModel *model, FilePredicate f)
{
	TreeNode *node;
	for (node = model->details->root_node; node != NULL; node = node->next) {
		destroy_children_by_function (model, node, f);
	}
}

/* Finds the folders with no sub-folders at all, so they can go without an
 * expander before anyone opens them. One folder at a time and at low priority,
 * since expanding a big folder queues every folder in it. Never on a share,
 * where one folder that isn't answering costs about 20 seconds, and a link
 * onto one is read as the link, as the folder's own listing does. Hidden
 * folders count too, so a wrong answer only ever leaves an expander that goes
 * away once the folder is opened. */

typedef struct {
	FMTreeModel *model;
	GCancellable *cancellable;
	GFileEnumerator *enumerator;
	guint seen;
	gboolean found_any;
	gboolean found_shown;
} SubfolderProbe;

static void
probe_free (SubfolderProbe *probe)
{
	g_clear_object (&probe->enumerator);
	g_object_unref (probe->cancellable);
	g_free (probe);
}

/* The two answers differ only where hidden files are off and every sub-folder
   is hidden. Taking the expander away needs the first: a folder that has
   nothing at all. Putting one back needs the second, or opening a folder and
   finding it shows nothing would be undone by the next probe. */
static void
probe_done (SubfolderProbe *probe, gboolean has_any, gboolean has_shown)
{
	FMTreeModel *model;
	TreeNode *node;

	model = probe->model;
	node = model->details->probing;
	model->details->probing = NULL;
	g_clear_object (&model->details->probe_cancellable);
	probe_free (probe);

	/* A folder being loaded right now gets its answer from the load. */
	if (node->done_loading_id == 0) {
		if (!has_any) {
			set_no_subfolders (model, node, TRUE);
		} else if (has_shown) {
			set_no_subfolders (model, node, FALSE);
		}
	}

	schedule_subfolder_probe (model);
}

static void
probe_files_ready (GObject *source, GAsyncResult *result, gpointer user_data)
{
	SubfolderProbe *probe;
	GList *infos, *l;
	GError *error;
	GFileType type;

	probe = user_data;
	error = NULL;
	infos = g_file_enumerator_next_files_finish (G_FILE_ENUMERATOR (source), result, &error);

	if (g_cancellable_is_cancelled (probe->cancellable)) {
		g_list_free_full (infos, g_object_unref);
		g_clear_error (&error);
		probe_free (probe);
		return;
	}
	if (error != NULL) {
		g_error_free (error);
		probe_done (probe, TRUE, FALSE);
		return;
	}
	if (infos == NULL) {
		probe_done (probe, probe->found_any, probe->found_shown);
		return;
	}

	for (l = infos; l != NULL && !probe->found_shown; l = l->next) {
		type = nemo_dir_enum_file_type (l->data);
		/* A link that's still a link here is dangling or points to a share, and the tree shows neither. */
		if (type != G_FILE_TYPE_REGULAR && type != G_FILE_TYPE_SPECIAL && type != G_FILE_TYPE_SYMBOLIC_LINK) {
			probe->found_any = TRUE;
			if (probe->model->details->show_hidden_files
			    || !g_file_info_get_is_hidden (l->data)) {
				probe->found_shown = TRUE;
			}
		}
		probe->seen++;
	}
	g_list_free_full (infos, g_object_unref);

	/* A huge folder of plain files isn't worth reading to the end. */
	if (probe->found_shown || probe->seen >= 2000) {
		probe_done (probe, TRUE, probe->found_shown);
		return;
	}

	g_file_enumerator_next_files_async (probe->enumerator, 64, G_PRIORITY_LOW,
					    probe->cancellable, probe_files_ready, probe);
}

static void
probe_enumerated (GObject *source, GAsyncResult *result, gpointer user_data)
{
	SubfolderProbe *probe;
	GError *error;

	probe = user_data;
	error = NULL;
	probe->enumerator = nemo_enumerate_children_finish (G_FILE (source), result, &error);

	if (g_cancellable_is_cancelled (probe->cancellable)) {
		g_clear_error (&error);
		probe_free (probe);
		return;
	}
	if (probe->enumerator == NULL) {
		g_clear_error (&error);
		probe_done (probe, TRUE, FALSE);
		return;
	}

	g_file_enumerator_next_files_async (probe->enumerator, 64, G_PRIORITY_LOW,
					    probe->cancellable, probe_files_ready, probe);
}

static gboolean
probe_next (gpointer user_data)
{
	FMTreeModel *model;
	SubfolderProbe *probe;
	TreeNode *node;
	GFile *location;

	model = FM_TREE_MODEL (user_data);
	model->details->probe_idle_id = 0;

	if (model->details->probing != NULL) {
		return G_SOURCE_REMOVE;
	}
	node = g_queue_pop_head (&model->details->probe_queue);
	if (node == NULL) {
		return G_SOURCE_REMOVE;
	}
	node->probe_queued = FALSE;

	probe = g_new0 (SubfolderProbe, 1);
	probe->model = model;
	probe->cancellable = g_cancellable_new ();
	model->details->probing = node;
	model->details->probe_cancellable = g_object_ref (probe->cancellable);

	location = nemo_file_get_location (node->file);
	nemo_enumerate_listing_async (location,
				      G_FILE_ATTRIBUTE_STANDARD_TYPE ","
				      G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN,
				      G_PRIORITY_LOW,
				      probe->cancellable, probe_enumerated, probe);
	g_object_unref (location);

	return G_SOURCE_REMOVE;
}

/* From idle, so a collapse that destroys a long queue doesn't start and
 * cancel one probe per folder on its way through. */
static void
schedule_subfolder_probe (FMTreeModel *model)
{
	if (model->details->probe_idle_id == 0
	    && model->details->probing == NULL
	    && !g_queue_is_empty (&model->details->probe_queue)) {
		model->details->probe_idle_id = g_idle_add (probe_next, model);
	}
}

static void
queue_subfolder_probe (FMTreeModel *model, TreeNode *node)
{
	if (node->parent == NULL || node->directory == NULL
	    || node->probe_queued || model->details->probing == node) {
		return;
	}
	if (!nemo_file_is_local (node->file) || nemo_file_is_on_a_share (node->file)) {
		return;
	}

	g_queue_push_tail (&model->details->probe_queue, node);
	node->probe_queued = TRUE;
	schedule_subfolder_probe (model);
}

static gboolean
update_node_without_reporting (FMTreeModel *model, TreeNode *node)
{
	gboolean changed;

	changed = FALSE;

	if (node->directory == NULL &&
	    (nemo_file_is_directory (node->file) || node->parent == NULL)) {
		node->directory = nemo_directory_get_for_file (node->file);
		queue_subfolder_probe (model, node);
	} else if (node->directory != NULL &&
		   !(nemo_file_is_directory (node->file) || node->parent == NULL)) {
		stop_monitoring_directory (model, node);
		destroy_children (model, node);
		nemo_directory_unref (node->directory);
		node->directory = NULL;
	}

	changed |= tree_node_update_display_name (node);
	changed |= tree_node_update_closed_icon (node);
    changed |= tree_node_update_open_icon (node);
    changed |= tree_node_update_pinning (node);
    changed |= tree_node_update_fav_unavailable (node);

	return changed;
}

static void
insert_node (FMTreeModel *model, TreeNode *parent, TreeNode *node)
{
	gboolean parent_empty, parent_had_rows;

	/* Only an empty parent that already shows its dummy row can keep it
	 * alive here; forcing one it never reported would shift every index. */
	parent_empty = parent->first_child == NULL && tree_node_has_dummy_child (parent);
	parent_had_rows = tree_node_has_rows (parent);
	if (parent_empty) {
		/* Make sure the dummy lives as we insert the new row */
		parent->force_has_dummy = TRUE;
	}

	tree_node_parent (node, parent);

	update_node_without_reporting (model, node);
	report_node_inserted (model, node);

	if (parent_empty) {
		parent->force_has_dummy = FALSE;
		if (!tree_node_has_dummy_child (parent)) {
			/* Temporarily set this back so that row_deleted is
			 * sent before actually removing the dummy child */
			parent->force_has_dummy = TRUE;
			report_dummy_row_deleted (model, parent);
			parent->force_has_dummy = FALSE;
		}
	}

	if (!parent_had_rows) {
		report_node_has_child_toggled (model, parent);
	}
	set_no_subfolders (model, parent, FALSE);
}

static void
reparent_node (FMTreeModel *model, TreeNode *node)
{
	GtkTreePath *path;
	TreeNode *new_parent;

	new_parent = get_parent_node_from_file (node->root, node->file);
	if (new_parent == NULL || new_parent->directory == NULL) {
		destroy_node (model, node);
		return;
	}

	path = get_node_path (model, node);

	/* Report row_deleted before actually deleting */
	gtk_tree_model_row_deleted (GTK_TREE_MODEL (model), path);
	gtk_tree_path_free (path);

	abandon_node_ref_count (model, node);
	tree_node_unparent (model, node);

	insert_node (model, new_parent, node);
}

static gboolean
should_show_file (FMTreeModel *model, NemoFile *file)
{
	gboolean should;
	TreeNode *node;

	should = nemo_file_should_show (file,
					    model->details->show_hidden_files,
					    TRUE);

	if (should && !nemo_file_is_directory (file)) {
		should = FALSE;
	}

	if (should && nemo_file_is_gone (file)) {
		should = FALSE;
	}

	for (node = model->details->root_node; node != NULL; node = node->next) {
		if (!should && node != NULL && file == node->file) {
			should = TRUE;
		}
	}

	return should;
}

static gboolean
directory_has_shown_files (FMTreeModel *model, TreeNode *node)
{
	GList *files, *l;
	gboolean found;

	found = FALSE;
	files = nemo_directory_get_file_list (node->directory);
	for (l = files; l != NULL && !found; l = l->next) {
		found = should_show_file (model, l->data);
	}
	nemo_file_list_free (files);

	return found;
}

static void
update_node (FMTreeModel *model, TreeNode *node)
{
	gboolean had_dummy_child, has_dummy_child;
	gboolean had_directory, has_directory;
	gboolean changed;

	if (!should_show_file (model, node->file)) {
		destroy_node (model, node);
		return;
	}

	if (node->parent != NULL && node->parent->directory != NULL
	    && !nemo_directory_contains_file (node->parent->directory, node->file)) {
		reparent_node (model, node);
		return;
	}

	had_dummy_child = tree_node_has_dummy_child (node);
	had_directory = node->directory != NULL;

	changed = update_node_without_reporting (model, node);

	has_dummy_child = tree_node_has_dummy_child (node);
	has_directory = node->directory != NULL;

	if (had_dummy_child != has_dummy_child) {
		if (has_dummy_child) {
			report_dummy_row_inserted (model, node);
		} else {
			/* Temporarily set this back so that row_deleted is
			 * sent before actually removing the dummy child */
			node->force_has_dummy = TRUE;
			report_dummy_row_deleted (model, node);
			node->force_has_dummy = FALSE;
		}
	}
	if (had_directory != has_directory) {
		report_node_has_child_toggled (model, node);
	}

	/* Something about this folder moved, very likely its mtime because
	   something was put in it. Nothing watches a folder nobody opened, so
	   this is the only chance to ask again. */
	if (node->no_subfolders && node->done_loading_id == 0) {
		queue_subfolder_probe (model, node);
	}

	if (changed) {
		report_node_contents_changed (model, node);
	}
}

static void
process_file_change (FMTreeModelRoot *root,
		     NemoFile *file)
{
	TreeNode *node, *parent;

	node = get_node_from_file (root, file);
	if (node != NULL) {
		update_node (root->model, node);
		return;
	}

	if (!should_show_file (root->model, file)) {
		return;
	}

	parent = get_parent_node_from_file (root, file);
	if (parent == NULL) {
		return;
	}

	insert_node (root->model, parent, create_node_for_file (root, file));
}

static void
files_changed_callback (G_GNUC_UNUSED NemoDirectory *directory,
			GList *changed_files,
			gpointer callback_data)
{
	FMTreeModelRoot *root;
	GList *node;

	root = (FMTreeModelRoot *) (callback_data);

	for (node = changed_files; node != NULL; node = node->next) {
		process_file_change (root, NEMO_FILE (node->data));
	}
}

static void
set_done_loading (FMTreeModel *model, TreeNode *node, gboolean done_loading)
{
	gboolean had_dummy, had_rows;

	if (node == NULL || node->done_loading == done_loading) {
		return;
	}

	had_dummy = tree_node_has_dummy_child (node);
	had_rows = tree_node_has_rows (node);

	node->done_loading = done_loading;
	if (done_loading && node->first_child == NULL) {
		/* Done loading can come before the files are handed over, so ask
		 * the directory rather than go by the rows. */
		node->no_subfolders = !directory_has_shown_files (model, node);
	}

	if (had_dummy && tree_node_has_dummy_child (node)) {
		report_dummy_row_contents_changed (model, node);
	} else {
		report_dummy_row_change (model, node, had_dummy);
	}

	if (had_rows != tree_node_has_rows (node)) {
		report_node_has_child_toggled (model, node);
	}
}

static void
done_loading_callback (NemoDirectory *directory,
		       FMTreeModelRoot *root)
{
	NemoFile *file;
	TreeNode *node;
	GtkTreeIter iter;

	file = nemo_directory_get_corresponding_file (directory);
	node = get_node_from_file (root, file);
	if (node == NULL) {
		/* This can happen for non-existing files as tree roots,
		 * since the directory <-> file object relation gets
		 * broken due to nemo_directory_remove_file()
		 * getting called when i/o fails.
		 */
		return;
	}
	set_done_loading (root->model, node, TRUE);
	nemo_file_unref (file);

	make_iter_for_node (node, &iter, root->model->details->stamp);
	g_signal_emit (root->model,
		       tree_model_signals[ROW_LOADED], 0,
		       &iter);
}

static NemoFileAttributes
get_tree_monitor_attributes (void)
{
	NemoFileAttributes attributes;

	attributes =
		NEMO_FILE_ATTRIBUTES_FOR_ICON |
		NEMO_FILE_ATTRIBUTE_INFO |
		NEMO_FILE_ATTRIBUTE_LINK_INFO;

	return attributes;
}

static void
start_monitoring_directory (FMTreeModel *model, TreeNode *node)
{
	NemoDirectory *directory;
	NemoFileAttributes attributes;

	if (node->done_loading_id != 0) {
		return;
	}

	g_assert (node->files_added_id == 0);
	g_assert (node->files_changed_id == 0);

	directory = node->directory;

	node->done_loading_id = g_signal_connect
		(directory, "done_loading",
		 G_CALLBACK (done_loading_callback), node->root);
	node->files_added_id = g_signal_connect
		(directory, "files_added",
		 G_CALLBACK (files_changed_callback), node->root);
	node->files_changed_id = g_signal_connect
		(directory, "files_changed",
		 G_CALLBACK (files_changed_callback), node->root);

	if (!nemo_directory_are_all_files_seen (directory)) {
		set_done_loading (model, node, FALSE);
	}

	attributes = get_tree_monitor_attributes ();
	nemo_directory_file_monitor_add (directory, model,
					     model->details->show_hidden_files,
					     attributes, files_changed_callback, node->root);

	if (nemo_directory_are_all_files_seen (directory)) {
		set_done_loading (model, node, TRUE);
	}
}

static int
fm_tree_model_get_n_columns (G_GNUC_UNUSED GtkTreeModel *model)
{
	return FM_TREE_MODEL_NUM_COLUMNS;
}

static GType
fm_tree_model_get_column_type (G_GNUC_UNUSED GtkTreeModel *model, int index)
{
	switch (index) {
	case FM_TREE_MODEL_DISPLAY_NAME_COLUMN:
		return G_TYPE_STRING;
	case FM_TREE_MODEL_CLOSED_ICON_COLUMN:
		return G_TYPE_ICON;
	case FM_TREE_MODEL_OPEN_ICON_COLUMN:
		return G_TYPE_ICON;
	case FM_TREE_MODEL_FONT_STYLE_COLUMN:
		return PANGO_TYPE_STYLE;
    case FM_TREE_MODEL_TEXT_WEIGHT_COLUMN:
        return G_TYPE_INT;
	default:
		g_assert_not_reached ();
	}

	return G_TYPE_INVALID;
}

static gboolean
iter_is_valid (FMTreeModel *model, const GtkTreeIter *iter)
{
	TreeNode *node, *parent;

	if (iter->stamp != model->details->stamp) {
		return FALSE;
	}

	node = iter->user_data;
	parent = iter->user_data2;
	if (node == NULL) {
		if (parent != NULL) {
			if (!NEMO_IS_FILE (parent->file)) {
				return FALSE;
			}
			if (!tree_node_has_dummy_child (parent)) {
				return FALSE;
			}
		}
	} else {
		if (!NEMO_IS_FILE (node->file)) {
			return FALSE;
		}
		if (parent != NULL) {
			return FALSE;
		}
	}
	if (iter->user_data3 != NULL) {
		return FALSE;
	}
	return TRUE;
}

static gboolean
fm_tree_model_get_iter (GtkTreeModel *model, GtkTreeIter *iter, GtkTreePath *path)
{
	int *indices;
	GtkTreeIter parent;
	int depth, i;

	indices = gtk_tree_path_get_indices (path);
	depth = gtk_tree_path_get_depth (path);

	if (! gtk_tree_model_iter_nth_child (model, iter, NULL, indices[0])) {
		return FALSE;
	}

	for (i = 1; i < depth; i++) {
		parent = *iter;

		if (! gtk_tree_model_iter_nth_child (model, iter, &parent, indices[i])) {
			return FALSE;
		}
	}

	return TRUE;
}

static GtkTreePath *
fm_tree_model_get_path (GtkTreeModel *model, GtkTreeIter *iter)
{
	FMTreeModel *tree_model;
	TreeNode *node, *parent, *cnode;
	GtkTreePath *path;
	GtkTreeIter parent_iter;
	int i;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), NULL);
	tree_model = FM_TREE_MODEL (model);
	g_return_val_if_fail (iter_is_valid (tree_model, iter), NULL);

	node = iter->user_data;
	if (node == NULL) {
		parent = iter->user_data2;
		if (parent == NULL) {
			return gtk_tree_path_new ();
		}
	} else {
		parent = node->parent;
		if (parent == NULL) {
			i = 0;
			for (cnode = tree_model->details->root_node; cnode != node; cnode = cnode->next) {
				i++;
			}
			path = gtk_tree_path_new ();
			gtk_tree_path_append_index (path, i);
			return path;
		}
	}

	parent_iter.stamp = iter->stamp;
	parent_iter.user_data = parent;
	parent_iter.user_data2 = NULL;
	parent_iter.user_data3 = NULL;

	path = fm_tree_model_get_path (model, &parent_iter);

	gtk_tree_path_append_index (path, tree_node_get_child_index (parent, node));

	return path;
}

static void
fm_tree_model_get_value (GtkTreeModel *model, GtkTreeIter *iter, int column, GValue *value)
{
	TreeNode *node;

	g_return_if_fail (FM_IS_TREE_MODEL (model));
	g_return_if_fail (iter_is_valid (FM_TREE_MODEL (model), iter));

	node = iter->user_data;

	switch (column) {
	case FM_TREE_MODEL_DISPLAY_NAME_COLUMN:
		g_value_init (value, G_TYPE_STRING);
		if (node == NULL) {
			g_value_set_static_string (value, _("Loading..."));
		} else {
			g_value_set_string (value, tree_node_get_display_name (node));
		}
		break;
	case FM_TREE_MODEL_CLOSED_ICON_COLUMN:
        g_value_init (value, G_TYPE_ICON);
        g_value_set_object (value, node == NULL ? NULL : tree_node_get_closed_icon (node));
        break;
    case FM_TREE_MODEL_OPEN_ICON_COLUMN:
        g_value_init (value, G_TYPE_ICON);
        g_value_set_object (value, node == NULL ? NULL : tree_node_get_open_icon (node));
		break;
	case FM_TREE_MODEL_FONT_STYLE_COLUMN:
		g_value_init (value, PANGO_TYPE_STYLE);
		if (node == NULL) {
			g_value_set_enum (value, PANGO_STYLE_ITALIC);
		} else {
			g_value_set_enum (value, PANGO_STYLE_NORMAL);
		}
		break;
    case FM_TREE_MODEL_TEXT_WEIGHT_COLUMN:
        g_value_init (value, G_TYPE_INT);

        if (node != NULL) {
            if (node->fav_unavailable) {
                g_value_set_int (value, UNAVAILABLE_TEXT_WEIGHT);
            }
            else
            if (node->pinned) {
                g_value_set_int (value, PINNED_TEXT_WEIGHT);
            }
            else {
                g_value_set_int (value, NORMAL_TEXT_WEIGHT);
            }
        } else {
            g_value_set_int (value, NORMAL_TEXT_WEIGHT);
        }

        break;
	default:
		g_assert_not_reached ();
	}
}

static gboolean
fm_tree_model_iter_next (GtkTreeModel *model, GtkTreeIter *iter)
{
	TreeNode *node, *parent, *next;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), FALSE);
	g_return_val_if_fail (iter_is_valid (FM_TREE_MODEL (model), iter), FALSE);

	node = iter->user_data;

	if (node == NULL) {
		parent = iter->user_data2;
		next = parent->first_child;
	} else {
		next = node->next;
	}

	return make_iter_for_node (next, iter, iter->stamp);
}

static gboolean
fm_tree_model_iter_children (GtkTreeModel *model, GtkTreeIter *iter, GtkTreeIter *parent_iter)
{
	TreeNode *parent;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), FALSE);
	g_return_val_if_fail (iter_is_valid (FM_TREE_MODEL (model), parent_iter), FALSE);

	parent = parent_iter->user_data;
	if (parent == NULL) {
		return make_iter_invalid (iter);
	}

	if (tree_node_has_dummy_child (parent)) {
		return make_iter_for_dummy_row (parent, iter, parent_iter->stamp);
	}
	return make_iter_for_node (parent->first_child, iter, parent_iter->stamp);
}

static gboolean
fm_tree_model_iter_parent (GtkTreeModel *model, GtkTreeIter *iter, GtkTreeIter *child_iter)
{	TreeNode *child, *parent;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), FALSE);
	g_return_val_if_fail (iter_is_valid (FM_TREE_MODEL (model), child_iter), FALSE);

	child = child_iter->user_data;

	if (child == NULL) {
		parent = child_iter->user_data2;
	} else {
		parent = child->parent;
	}

	return make_iter_for_node (parent, iter, child_iter->stamp);
}

static gboolean
fm_tree_model_iter_has_child (GtkTreeModel *model, GtkTreeIter *iter)
{
	gboolean has_child;
	TreeNode *node;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), FALSE);
	g_return_val_if_fail (iter_is_valid (FM_TREE_MODEL (model), iter), FALSE);

	node = iter->user_data;

	has_child = node != NULL && tree_node_has_rows (node);

#if 0
	g_warning ("Node '%s' %s",
		   node && node->file ? nemo_file_get_uri (node->file) : "no name",
		   has_child ? "has child" : "no child");
#endif

	return has_child;
}

static int
fm_tree_model_iter_n_children (GtkTreeModel *model, GtkTreeIter *iter)
{
	TreeNode *parent, *node;
	int n;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), FALSE);
	g_return_val_if_fail (iter == NULL || iter_is_valid (FM_TREE_MODEL (model), iter), FALSE);

	if (iter == NULL) {
		n = 0;
		for (node = FM_TREE_MODEL (model)->details->root_node; node != NULL; node = node->next) {
			n++;
		}
		return n;
	}

	parent = iter->user_data;
	if (parent == NULL) {
		return 0;
	}

	n = tree_node_has_dummy_child (parent) ? 1 : 0;
	for (node = parent->first_child; node != NULL; node = node->next) {
		n++;
	}

	return n;
}

static gboolean
fm_tree_model_iter_nth_child (GtkTreeModel *model, GtkTreeIter *iter,
				    GtkTreeIter *parent_iter, int n)
{
	FMTreeModel *tree_model;
	TreeNode *parent, *node;
	int i;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), FALSE);
	g_return_val_if_fail (parent_iter == NULL
			      || iter_is_valid (FM_TREE_MODEL (model), parent_iter), FALSE);

	tree_model = FM_TREE_MODEL (model);

	if (parent_iter == NULL) {
		node = tree_model->details->root_node;
		for (i = 0; i < n && node != NULL; i++, node = node->next);
		return make_iter_for_node (node, iter,
		                           tree_model->details->stamp);
	}

	parent = parent_iter->user_data;
	if (parent == NULL) {
		return make_iter_invalid (iter);
	}

	i = tree_node_has_dummy_child (parent) ? 1 : 0;
	if (n == 0 && i == 1) {
		return make_iter_for_dummy_row (parent, iter, parent_iter->stamp);
	}
	for (node = parent->first_child; i != n; i++, node = node->next) {
		if (node == NULL) {
			return make_iter_invalid (iter);
		}
	}

	return make_iter_for_node (node, iter, parent_iter->stamp);
}

static void
update_monitoring (FMTreeModel *model, TreeNode *node)
{
	TreeNode *child;

	if (node->all_children_ref_count == 0) {
		stop_monitoring_directory (model, node);
		destroy_children (model, node);
	} else {
		for (child = node->first_child; child != NULL; child = child->next) {
			update_monitoring (model, child);
		}
		start_monitoring_directory (model, node);
	}
}

static gboolean
update_monitoring_idle_callback (gpointer callback_data)
{
	FMTreeModel *model;
	TreeNode *node;

	model = FM_TREE_MODEL (callback_data);
	model->details->monitoring_update_idle_id = 0;
	for (node = model->details->root_node; node != NULL; node = node->next) {
		update_monitoring (model, node);
	}
	return FALSE;
}

static void
schedule_monitoring_update (FMTreeModel *model)
{
	if (model->details->monitoring_update_idle_id == 0) {
		model->details->monitoring_update_idle_id =
			g_idle_add (update_monitoring_idle_callback, model);
	}
}

static void
stop_monitoring_directory_and_children (FMTreeModel *model, TreeNode *node)
{
	TreeNode *child;

	stop_monitoring_directory (model, node);
	for (child = node->first_child; child != NULL; child = child->next) {
		stop_monitoring_directory_and_children (model, child);
	}
}

static void
stop_monitoring (FMTreeModel *model)
{
	TreeNode *node;

	for (node = model->details->root_node; node != NULL; node = node->next) {
		stop_monitoring_directory_and_children (model, node);
	}
}

static void
fm_tree_model_ref_node (GtkTreeModel *model, GtkTreeIter *iter)
{
	TreeNode *node, *parent;
#ifdef LOG_REF_COUNTS
	char *uri;
#endif

	g_return_if_fail (FM_IS_TREE_MODEL (model));
	g_return_if_fail (iter_is_valid (FM_TREE_MODEL (model), iter));

	node = iter->user_data;
	if (node == NULL) {
		parent = iter->user_data2;
		g_assert (parent->dummy_child_ref_count >= 0);
		++parent->dummy_child_ref_count;
	} else {
		parent = node->parent;
		g_assert (node->ref_count >= 0);
		++node->ref_count;
	}

	if (parent != NULL) {
		g_assert (parent->all_children_ref_count >= 0);
		if (++parent->all_children_ref_count == 1) {
			if (parent->first_child == NULL) {
				parent->done_loading = FALSE;
			}
			schedule_monitoring_update (FM_TREE_MODEL (model));
		}
#ifdef LOG_REF_COUNTS
		uri = get_node_uri (iter);
		g_message ("ref of %s, count is now %d",
			   uri, parent->all_children_ref_count);
		g_free (uri);
#endif
	}
}

static void
fm_tree_model_unref_node (GtkTreeModel *model, GtkTreeIter *iter)
{
	TreeNode *node, *parent;
#ifdef LOG_REF_COUNTS
	char *uri;
#endif

	g_return_if_fail (FM_IS_TREE_MODEL (model));
	g_return_if_fail (iter_is_valid (FM_TREE_MODEL (model), iter));

	node = iter->user_data;
	if (node == NULL) {
		parent = iter->user_data2;
		g_assert (parent->dummy_child_ref_count > 0);
		--parent->dummy_child_ref_count;
	} else {
		parent = node->parent;
		g_assert (node->ref_count > 0);
		--node->ref_count;
	}

	if (parent != NULL) {
		g_assert (parent->all_children_ref_count > 0);
#ifdef LOG_REF_COUNTS
		uri = get_node_uri (iter);
		g_message ("unref of %s, count is now %d",
			   uri, parent->all_children_ref_count - 1);
		g_free (uri);
#endif
		if (--parent->all_children_ref_count == 0) {
			schedule_monitoring_update (FM_TREE_MODEL (model));
		}
	}
}

void
fm_tree_model_add_root_uri (FMTreeModel *model, const char *root_uri, const char *display_name, GIcon *icon, GMount *mount)
{
	NemoFile *file;
	TreeNode *node, *cnode;
	FMTreeModelRoot *newroot;

	file = nemo_file_get_by_uri (root_uri);

	newroot = tree_model_root_new (model);
	node = create_node_for_file (newroot, file);
	node->display_name = g_strdup (display_name);
	node->icon = g_object_ref (icon);
	if (mount) {
		node->mount = g_object_ref (mount);
	}
	newroot->root_node = node;
	node->parent = NULL;
	if (model->details->root_node == NULL) {
		model->details->root_node = node;
	} else {
		/* append it */
		for (cnode = model->details->root_node; cnode->next != NULL; cnode = cnode->next);
		cnode->next = node;
		node->prev = cnode;
	}

	nemo_file_unref (file);

	update_node_without_reporting (model, node);
	report_node_inserted (model, node);
}

/* Returns: (transfer none): owned by @model */
GMount *
fm_tree_model_get_mount_for_root_node_file (FMTreeModel *model, NemoFile *file)
{
	TreeNode *node;

	for (node = model->details->root_node; node != NULL; node = node->next) {
		if (file == node->file) {
			break;
		}
	}

	if (node) {
		return node->mount;
	}

	return NULL;
}

void
fm_tree_model_remove_root_uri (FMTreeModel *model, const char *uri)
{
	TreeNode *node;
	GtkTreePath *path;
	FMTreeModelRoot *root;
	NemoFile *file;

	file = nemo_file_get_by_uri (uri);
	for (node = model->details->root_node; node != NULL; node = node->next) {
		if (file == node->file) {
			break;
		}
	}
	nemo_file_unref (file);

	if (node) {
		/* remove the node */

		if (node->mount) {
			g_object_unref (node->mount);
			node->mount = NULL;
		}

		nemo_file_monitor_remove (node->file, model);
		path = get_node_path (model, node);

		/* Report row_deleted before actually deleting */
		gtk_tree_model_row_deleted (GTK_TREE_MODEL (model), path);
		gtk_tree_path_free (path);

		if (node->prev) {
			node->prev->next = node->next;
		}
		if (node->next) {
			node->next->prev = node->prev;
		}
		if (node == model->details->root_node) {
			model->details->root_node = node->next;
		}

		/* destroy the root identifier */
		root = node->root;
		destroy_node_without_reporting (model, node);
		g_hash_table_destroy (root->file_to_node_map);
		g_free (root);
	}
}

/* Returns: (transfer full): unref with g_object_unref */
FMTreeModel *
fm_tree_model_new (void)
{
	FMTreeModel *model;

	model = g_object_new (FM_TYPE_TREE_MODEL, NULL);

	return model;
}

static void
forget_no_subfolders (FMTreeModel *model, TreeNode *node)
{
	for (; node != NULL; node = node->next) {
		forget_no_subfolders (model, node->first_child);
		if (node->no_subfolders) {
			set_no_subfolders (model, node, FALSE);
			queue_subfolder_probe (model, node);
		}
	}
}

void
fm_tree_model_set_show_hidden_files (FMTreeModel *model,
					   gboolean show_hidden_files)
{
	g_return_if_fail (FM_IS_TREE_MODEL (model));
	g_return_if_fail (show_hidden_files == FALSE || show_hidden_files == TRUE);

	show_hidden_files = show_hidden_files != FALSE;
	if (model->details->show_hidden_files == show_hidden_files) {
		return;
	}
	model->details->show_hidden_files = show_hidden_files;
	stop_monitoring (model);
	if (!show_hidden_files) {
		destroy_by_function (model, nemo_file_is_hidden_file);
	} else {
		/* A folder holding only hidden folders was read as having none. */
		forget_no_subfolders (model, model->details->root_node);
	}
	schedule_monitoring_update (model);
}

void
fm_tree_model_expect_children (FMTreeModel *model, GtkTreeIter *iter)
{
	TreeNode *node;

	g_return_if_fail (FM_IS_TREE_MODEL (model));
	g_return_if_fail (iter_is_valid (model, iter));

	node = iter->user_data;
	if (node != NULL && node->directory != NULL) {
		set_no_subfolders (model, node, FALSE);
	}
}

/* Returns: (transfer full): unref with nemo_file_unref */
NemoFile *
fm_tree_model_iter_get_file (FMTreeModel *model, GtkTreeIter *iter)
{
	TreeNode *node;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), NULL);
	g_return_val_if_fail (iter_is_valid (FM_TREE_MODEL (model), iter), NULL);

	node = iter->user_data;
	return node == NULL ? NULL : nemo_file_ref (node->file);
}

/* This is used to work around some sort order stability problems
   with gtktreemodelsort */
int
fm_tree_model_iter_compare_roots (FMTreeModel *model,
				  GtkTreeIter *iter_a,
				  GtkTreeIter *iter_b)
{
	TreeNode *a, *b, *n;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), 0);
	g_return_val_if_fail (iter_is_valid (model, iter_a), 0);
	g_return_val_if_fail (iter_is_valid (model, iter_b), 0);

	a = iter_a->user_data;
	b = iter_b->user_data;

	g_assert (a != NULL && a->parent == NULL);
	g_assert (b != NULL && b->parent == NULL);

	if (a == b) {
		return 0;
	}

	for (n = model->details->root_node; n != NULL; n = n->next) {
		if (n == a) {
			return -1;
		}
		if (n == b) {
			return 1;
		}
	}
	g_assert_not_reached ();
}

gboolean
fm_tree_model_iter_is_root (FMTreeModel *model, GtkTreeIter *iter)
{
	TreeNode *node;

	g_return_val_if_fail (FM_IS_TREE_MODEL (model), 0);
	g_return_val_if_fail (iter_is_valid (model, iter), 0);
	node = iter->user_data;
	if (node == NULL) {
		return FALSE;
	} else {
		return (node->parent == NULL);
	}
}

gboolean
fm_tree_model_file_get_iter (FMTreeModel *model,
				   GtkTreeIter *iter,
				   NemoFile *file,
				   GtkTreeIter *current_iter)
{
	TreeNode *node, *root_node;

	if (current_iter != NULL && current_iter->user_data != NULL) {
		node = get_node_from_file (((TreeNode *) current_iter->user_data)->root, file);
		return make_iter_for_node (node, iter, model->details->stamp);
	}

	for (root_node = model->details->root_node; root_node != NULL; root_node = root_node->next) {
		node = get_node_from_file (root_node->root, file);
		if (node != NULL) {
			return make_iter_for_node (node, iter, model->details->stamp);
		}
	}
	return FALSE;
}

static void
do_update_node (NemoFile *file,
                  FMTreeModel *model)
{
	TreeNode *root, *node = NULL;

	for (root = model->details->root_node; root != NULL; root = root->next) {
		node = get_node_from_file (root->root, file);

		if (node != NULL) {
			break;
		}
	}

	if (node == NULL) {
		return;
	}

	update_node (model, node);
}

void
fm_tree_model_set_highlight_for_files (FMTreeModel *model,
                                       GList *files)
{
	GList *old_files;

	if (model->details->highlighted_files != NULL) {
		old_files = model->details->highlighted_files;
		model->details->highlighted_files = NULL;

		g_list_foreach (old_files,
		                (GFunc) do_update_node, model);

		nemo_file_list_free (old_files);
	}

	if (files != NULL) {
		model->details->highlighted_files =
			nemo_file_list_copy (files);
		g_list_foreach (model->details->highlighted_files,
		                (GFunc) do_update_node, model);
	}
}

static void
fm_tree_model_init (FMTreeModel *model)
{
	model->details = g_new0 (FMTreeModelDetails, 1);

	do {
		model->details->stamp = g_random_int ();
	} while (model->details->stamp == 0);
}

static void
fm_tree_model_finalize (GObject *object)
{
	FMTreeModel *model;
	TreeNode *root_node, *next_root;
	FMTreeModelRoot *root;

	model = FM_TREE_MODEL (object);

	if (model->details->probe_cancellable != NULL) {
		g_cancellable_cancel (model->details->probe_cancellable);
		g_clear_object (&model->details->probe_cancellable);
	}
	model->details->probing = NULL;
	g_queue_clear (&model->details->probe_queue);

	for (root_node = model->details->root_node; root_node != NULL; root_node = next_root) {
		next_root = root_node->next;
		root = root_node->root;
		destroy_node_without_reporting (model, root_node);
		g_hash_table_destroy (root->file_to_node_map);
		g_free (root);
	}

	if (model->details->monitoring_update_idle_id != 0) {
		g_source_remove (model->details->monitoring_update_idle_id);
	}
	if (model->details->probe_idle_id != 0) {
		g_source_remove (model->details->probe_idle_id);
	}

	if (model->details->highlighted_files != NULL) {
		nemo_file_list_free (model->details->highlighted_files);
	}

	g_free (model->details);

	G_OBJECT_CLASS (fm_tree_model_parent_class)->finalize (object);
}

static void
fm_tree_model_class_init (FMTreeModelClass *class)
{
	G_OBJECT_CLASS (class)->finalize = fm_tree_model_finalize;

	tree_model_signals[ROW_LOADED] =
		g_signal_new ("row_loaded",
                      FM_TYPE_TREE_MODEL,
                      G_SIGNAL_RUN_LAST,
                      G_STRUCT_OFFSET (FMTreeModelClass, row_loaded),
                      NULL, NULL,
                      g_cclosure_marshal_VOID__BOXED,
                      G_TYPE_NONE, 1,
                      GTK_TYPE_TREE_ITER);

    tree_model_signals[GET_ICON_SCALE] =
         g_signal_new ("get-icon-scale",
                       FM_TYPE_TREE_MODEL,
                       G_SIGNAL_RUN_FIRST | G_SIGNAL_RUN_LAST,
                       0, NULL, NULL,
                       NULL,
                       G_TYPE_INT, 0);
}

static void
fm_tree_model_tree_model_init (GtkTreeModelIface *iface)
{
	iface->get_flags = fm_tree_model_get_flags;
	iface->get_n_columns = fm_tree_model_get_n_columns;
	iface->get_column_type = fm_tree_model_get_column_type;
	iface->get_iter = fm_tree_model_get_iter;
	iface->get_path = fm_tree_model_get_path;
	iface->get_value = fm_tree_model_get_value;
	iface->iter_next = fm_tree_model_iter_next;
	iface->iter_children = fm_tree_model_iter_children;
	iface->iter_has_child = fm_tree_model_iter_has_child;
	iface->iter_n_children = fm_tree_model_iter_n_children;
	iface->iter_nth_child = fm_tree_model_iter_nth_child;
	iface->iter_parent = fm_tree_model_iter_parent;
	iface->ref_node = fm_tree_model_ref_node;
	iface->unref_node = fm_tree_model_unref_node;
}

