/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-file-undo-operations.c - Manages undo/redo of file operations
 *
 * Copyright (C) 2007-2011 Amos Brocco
 * Copyright (C) 2010, 2012 Red Hat, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public
 * License along with this library; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin Street - Suite 500,
 * Boston, MA 02110-1335, USA.
 *
 * Authors: Amos Brocco <amos.brocco@gmail.com>
 *          Cosimo Cecchi <cosimoc@redhat.com>
 *
 */

#include <config.h>

#include "nemo-file-undo-operations.h"
#include <eel/eel-glib-extensions.h>

#include <stdlib.h>
#include <string.h>
#include <glib/gi18n.h>


#include "nemo-file-operations.h"
#include "nemo-file.h"
#include "nemo-file-undo-manager.h"
#include "nemo-metadata-store.h"

/* Since we use g_get_current_time for setting "orig_trash_time" in the undo
 * info, there are situations where the difference between this value and the
 * real deletion time can differ enough to make the rounding a difference of 1
 * second, failing the equality check. To make sure we avoid this, and to be
 * preventive, use 2 seconds epsilon.
 */
#define TRASH_TIME_EPSILON 2

#define HEAD(q) (g_queue_peek_head_link(q))

G_DEFINE_TYPE (NemoFileUndoInfo, nemo_file_undo_info, G_TYPE_OBJECT)

enum {
	PROP_OP_TYPE = 1,
	PROP_ITEM_COUNT,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES] = { NULL, };

struct _NemoFileUndoInfoDetails {
	NemoFileUndoOp op_type;
	guint count;		/* Number of items */

	GSimpleAsyncResult *apply_async_result;

	gchar *undo_label;
	gchar *redo_label;
	gchar *undo_description;
	gchar *redo_description;
};

/* description helpers */
static void
nemo_file_undo_info_init (NemoFileUndoInfo *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE (self, NEMO_TYPE_FILE_UNDO_INFO,
						  NemoFileUndoInfoDetails);
	self->priv->apply_async_result = NULL;
}

static void
nemo_file_undo_info_get_property (GObject *object,
				      guint property_id,
				      GValue *value,
				      GParamSpec *pspec)
{
	NemoFileUndoInfo *self = NEMO_FILE_UNDO_INFO (object);

	switch (property_id) {
	case PROP_OP_TYPE:
		g_value_set_int (value, self->priv->op_type);
		break;
	case PROP_ITEM_COUNT:
		g_value_set_int (value, self->priv->count);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
		break;
	}
}

static void
nemo_file_undo_info_set_property (GObject *object,
				      guint property_id,
				      const GValue *value,
				      GParamSpec *pspec)
{
	NemoFileUndoInfo *self = NEMO_FILE_UNDO_INFO (object);

	switch (property_id) {
	case PROP_OP_TYPE:
		self->priv->op_type = g_value_get_int (value);
		break;
	case PROP_ITEM_COUNT:
		self->priv->count = g_value_get_int (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
		break;
	}
}

static void
nemo_file_redo_info_warn_redo (NemoFileUndoInfo *self,
				   G_GNUC_UNUSED GtkWindow *parent_window)
{
	g_critical ("Object %p of type %s doesn't implement redo_func!!", 
		    self, G_OBJECT_TYPE_NAME (self));
}

static void
nemo_file_undo_info_warn_undo (NemoFileUndoInfo *self,
				   G_GNUC_UNUSED GtkWindow *parent_window)
{
	g_critical ("Object %p of type %s doesn't implement undo_func!!", 
		    self, G_OBJECT_TYPE_NAME (self));
}

static void
nemo_file_undo_info_strings_func (G_GNUC_UNUSED NemoFileUndoInfo *self,
				      gchar **undo_label,
				      gchar **undo_description,
				      gchar **redo_label,
				      gchar **redo_description)
{
	if (undo_label != NULL) {
		*undo_label = g_strdup (_("Undo"));
	}
	if (undo_description != NULL) {
		*undo_description = g_strdup (_("Undo last action"));
	}

	if (redo_label != NULL) {
		*redo_label = g_strdup (_("Redo"));
	}
	if (redo_description != NULL) {
		*redo_description = g_strdup (_("Redo last undone action"));
	}
}

static void
nemo_file_undo_info_finalize (GObject *obj)
{
	NemoFileUndoInfo *self = NEMO_FILE_UNDO_INFO (obj);

	g_clear_object (&self->priv->apply_async_result);

	G_OBJECT_CLASS (nemo_file_undo_info_parent_class)->finalize (obj);
}

static void
nemo_file_undo_info_class_init (NemoFileUndoInfoClass *klass)
{
	GObjectClass *oclass = G_OBJECT_CLASS (klass);

	oclass->finalize = nemo_file_undo_info_finalize;
	oclass->get_property = nemo_file_undo_info_get_property;
	oclass->set_property = nemo_file_undo_info_set_property;

	klass->undo_func = nemo_file_undo_info_warn_undo;
	klass->redo_func = nemo_file_redo_info_warn_redo;
	klass->strings_func = nemo_file_undo_info_strings_func;

	properties[PROP_OP_TYPE] =
		g_param_spec_int ("op-type",
				  "Undo info op type",
				  "Type of undo operation",
				  0, NEMO_FILE_UNDO_OP_NUM_TYPES - 1, 0,
				  G_PARAM_READWRITE |
				  G_PARAM_CONSTRUCT_ONLY);
	properties[PROP_ITEM_COUNT] =
		g_param_spec_int ("item-count",
				  "Number of items",
				  "Number of items",
				  0, G_MAXINT, 0,
				  G_PARAM_READWRITE |
				  G_PARAM_CONSTRUCT_ONLY);

	g_type_class_add_private (klass, sizeof (NemoFileUndoInfoDetails));
	g_object_class_install_properties (oclass, N_PROPERTIES, properties);
}

static NemoFileUndoOp
nemo_file_undo_info_get_op_type (NemoFileUndoInfo *self)
{
	return self->priv->op_type;
}

static gint
nemo_file_undo_info_get_item_count (NemoFileUndoInfo *self)
{
	return self->priv->count;
}

void
nemo_file_undo_info_apply_async (NemoFileUndoInfo *self,
				     gboolean undo,
				     GtkWindow *parent_window,
				     GAsyncReadyCallback callback,
				     gpointer user_data)
{
	g_assert (self->priv->apply_async_result == NULL);

	self->priv->apply_async_result = 
		g_simple_async_result_new (G_OBJECT (self),
					   callback, user_data,
					   nemo_file_undo_info_apply_async);

	if (undo) {
		NEMO_FILE_UNDO_INFO_CLASS (G_OBJECT_GET_CLASS (self))->undo_func (self, parent_window);
	} else {
		NEMO_FILE_UNDO_INFO_CLASS (G_OBJECT_GET_CLASS (self))->redo_func (self, parent_window);
	}
}

typedef struct {
	gboolean success;
	gboolean user_cancel;
} FileUndoInfoOpRes;

static void
file_undo_info_op_res_free (gpointer data)
{
	g_free (data);
}

gboolean
nemo_file_undo_info_apply_finish (G_GNUC_UNUSED NemoFileUndoInfo *self,
				      GAsyncResult *res,
				      gboolean *user_cancel,
				      GError **error)
{
	FileUndoInfoOpRes *op_res;

	*user_cancel = FALSE;
	if (g_simple_async_result_propagate_error (G_SIMPLE_ASYNC_RESULT (res), error)) {
		return FALSE;
	}

	op_res = g_simple_async_result_get_op_res_gpointer (G_SIMPLE_ASYNC_RESULT (res));
	*user_cancel = op_res->user_cancel;

	return op_res->success;
}

void
nemo_file_undo_info_get_strings (NemoFileUndoInfo *self,
				     gchar **undo_label,
				     gchar **undo_description,
				     gchar **redo_label,
				     gchar **redo_description)
{
	return NEMO_FILE_UNDO_INFO_CLASS (G_OBJECT_GET_CLASS (self))->strings_func (self,
											undo_label, undo_description,
											redo_label, redo_description);
}

static void
file_undo_info_complete_apply (NemoFileUndoInfo *self,
			       gboolean success,
			       gboolean user_cancel)
{
	FileUndoInfoOpRes *op_res = g_new0 (FileUndoInfoOpRes, 1);

	op_res->user_cancel = user_cancel;
	op_res->success = success;


	g_simple_async_result_set_op_res_gpointer (self->priv->apply_async_result, op_res,
						   file_undo_info_op_res_free);
	g_simple_async_result_complete_in_idle (self->priv->apply_async_result);

	g_clear_object (&self->priv->apply_async_result);
}

static void
file_undo_info_transfer_callback (G_GNUC_UNUSED GHashTable * debuting_uris,
				  gboolean success,
                                  gpointer user_data)
{
	NemoFileUndoInfo *self = user_data;

	/* TODO: we need to forward the cancelled state from 
	 * the file operation to the file undo info object.
	 */
	file_undo_info_complete_apply (self, success, FALSE);
}

static void
file_undo_info_operation_callback (G_GNUC_UNUSED NemoFile * file,
				   G_GNUC_UNUSED GFile * result_location,
				   GError * error,
				   gpointer user_data)
{
	NemoFileUndoInfo *self = user_data;

	file_undo_info_complete_apply (self, (error == NULL),
				       g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED));
}

static void
file_undo_info_delete_callback (G_GNUC_UNUSED GHashTable *debuting_uris,
                                gboolean user_cancel,
                                gpointer user_data)
{
	NemoFileUndoInfo *self = user_data;

	file_undo_info_complete_apply (self,
				       !user_cancel,
				       user_cancel);
}

/* copy/move/duplicate/link/restore from trash */
G_DEFINE_TYPE (NemoFileUndoInfoExt, nemo_file_undo_info_ext, NEMO_TYPE_FILE_UNDO_INFO)

struct _NemoFileUndoInfoExtDetails {
	GFile *src_dir;
	GFile *dest_dir;
	GQueue *sources;	     /* Relative to src_dir */
	GQueue *destinations;    /* Relative to dest_dir */

	/* Make link's answers, for a redo. */
	gboolean link_symlink;
	gboolean link_options_set;
	NemoLinkOptions link_options;
};

static char *
ext_get_first_target_short_name (NemoFileUndoInfoExt *self)
{
	GFile *first_file;
	char *file_name = NULL;

    first_file = G_FILE (g_queue_peek_head (self->priv->destinations));

	if (first_file != NULL) {
		file_name = g_file_get_basename (first_file);
	}

	return file_name;
}

static void
ext_strings_func (NemoFileUndoInfo *info,
		  gchar **undo_label,
		  gchar **undo_description,
		  gchar **redo_label,
		  gchar **redo_description)
{
	NemoFileUndoInfoExt *self = NEMO_FILE_UNDO_INFO_EXT (info);
	NemoFileUndoOp op_type = nemo_file_undo_info_get_op_type (info);
	gint count = nemo_file_undo_info_get_item_count (info);
	gchar *name = NULL, *source, *destination;

	/* A remote folder has no path. */
	source = g_file_get_parse_name (self->priv->src_dir);
	destination = g_file_get_parse_name (self->priv->dest_dir);

	/* NULL when the one item was skipped or failed, which then takes the count form. */
	if (count <= 1) {
		name = ext_get_first_target_short_name (self);
	}

	if (op_type == NEMO_FILE_UNDO_OP_MOVE) {
		if (name == NULL) {
			*undo_description = g_strdup_printf (ngettext ("Move %d item back to '%s'",
								       "Move %d items back to '%s'", count),
							     count, source);
			*redo_description = g_strdup_printf (ngettext ("Move %d item to '%s'",
								       "Move %d items to '%s'", count),
							     count, destination);

			*undo_label = g_strdup_printf (ngettext ("_Undo move %d item",
								 "_Undo move %d items", count),
						       count);
			*redo_label = g_strdup_printf (ngettext ("_Redo move %d item",
								 "_Redo move %d items", count),
						       count);
		} else {
			*undo_description = g_strdup_printf (_("Move '%s' back to '%s'"), name, source);
			*redo_description = g_strdup_printf (_("Move '%s' to '%s'"), name, destination);

			*undo_label = g_strdup (_("_Undo move"));
			*redo_label = g_strdup (_("_Redo move"));
		}
	} else if (op_type == NEMO_FILE_UNDO_OP_RESTORE_FROM_TRASH)  {
		*undo_label = g_strdup (_("_Undo restore from Trash"));
		*redo_label = g_strdup (_("_Redo restore from Trash"));

		if (name == NULL) {
			*undo_description = g_strdup_printf (ngettext ("Move %d item back to trash",
								       "Move %d items back to trash", count),
							     count);
			*redo_description = g_strdup_printf (ngettext ("Restore %d item from trash",
								       "Restore %d items from trash", count),
							     count);
		} else {
			*undo_description = g_strdup_printf (_("Move '%s' back to trash"), name);
			*redo_description = g_strdup_printf (_("Restore '%s' from trash"), name);
		}
	} else if (op_type == NEMO_FILE_UNDO_OP_COPY) {
		if (name == NULL) {
			*undo_description = g_strdup_printf (ngettext ("Delete %d copied item",
								       "Delete %d copied items", count),
							     count);
			*redo_description = g_strdup_printf (ngettext ("Copy %d item to '%s'",
								       "Copy %d items to '%s'", count),
							     count, destination);

			*undo_label = g_strdup_printf (ngettext ("_Undo copy %d item",
								 "_Undo copy %d items", count),
						       count);
			*redo_label = g_strdup_printf (ngettext ("_Redo copy %d item",
								 "_Redo copy %d items", count),
						       count);
		} else {
			*undo_description = g_strdup_printf (_("Delete '%s'"), name);
			*redo_description = g_strdup_printf (_("Copy '%s' to '%s'"), name, destination);

			*undo_label = g_strdup (_("_Undo copy"));
			*redo_label = g_strdup (_("_Redo copy"));
		}
	} else if (op_type == NEMO_FILE_UNDO_OP_DUPLICATE) {
		if (name == NULL) {
			*undo_description = g_strdup_printf (ngettext ("Delete %d duplicated item",
								       "Delete %d duplicated items", count),
							     count);
			*redo_description = g_strdup_printf (ngettext ("Duplicate %d item in '%s'",
								       "Duplicate %d items in '%s'", count),
							     count, destination);

			*undo_label = g_strdup_printf (ngettext ("_Undo duplicate %d item",
								 "_Undo duplicate %d items", count),
						       count);
			*redo_label = g_strdup_printf (ngettext ("_Redo duplicate %d item",
								 "_Redo duplicate %d items", count),
						       count);
		} else {
			*undo_description = g_strdup_printf (_("Delete '%s'"), name);
			*redo_description = g_strdup_printf (_("Duplicate '%s' in '%s'"),
							   name, destination);

			*undo_label = g_strdup (_("_Undo duplicate"));
			*redo_label = g_strdup (_("_Redo duplicate"));
		}
	} else if (op_type == NEMO_FILE_UNDO_OP_CREATE_LINK) {
		if (name == NULL) {
			*undo_description = g_strdup_printf (ngettext ("Delete links to %d item",
								       "Delete links to %d items", count),
							     count);
			*redo_description = g_strdup_printf (ngettext ("Create links to %d item",
								       "Create links to %d items", count),
							     count);

			*undo_label = g_strdup (_("_Undo create link"));
			*redo_label = g_strdup (_("_Redo create link"));
		} else {
			*undo_description = g_strdup_printf (_("Delete link to '%s'"), name);
			*redo_description = g_strdup_printf (_("Create link to '%s'"), name);

			*undo_label = g_strdup (_("_Undo create link"));
			*redo_label = g_strdup (_("_Redo create link"));
		}
	} else {
		g_assert_not_reached ();
	}

	g_free (name);
	g_free (source);
	g_free (destination);
}

static void
ext_create_link_redo_func (NemoFileUndoInfoExt *self,
			   GtkWindow *parent_window)
{
	nemo_file_operations_link (HEAD (self->priv->sources), NULL,
				       self->priv->dest_dir, parent_window,
				       self->priv->link_symlink,
				       self->priv->link_options_set ? &self->priv->link_options : NULL,
				       file_undo_info_transfer_callback, self);
}

static void
ext_duplicate_redo_func (NemoFileUndoInfoExt *self,
			 GtkWindow *parent_window)
{
	nemo_file_operations_duplicate (HEAD (self->priv->sources), NULL, parent_window,
					    file_undo_info_transfer_callback, self);
}

static void
ext_copy_redo_func (NemoFileUndoInfoExt *self,
		    GtkWindow *parent_window)
{
	nemo_file_operations_copy (HEAD (self->priv->sources), NULL,
				       self->priv->dest_dir, parent_window,
				       file_undo_info_transfer_callback, self);
}

static void
ext_move_restore_redo_func (NemoFileUndoInfoExt *self,
			    GtkWindow *parent_window)
{
	nemo_file_operations_move (HEAD (self->priv->sources), NULL,
				       self->priv->dest_dir, parent_window,
				       file_undo_info_transfer_callback, self);
}

static void
ext_redo_func (NemoFileUndoInfo *info,
	       GtkWindow *parent_window)
{
	NemoFileUndoInfoExt *self = NEMO_FILE_UNDO_INFO_EXT (info);
	NemoFileUndoOp op_type = nemo_file_undo_info_get_op_type (info);

	if (op_type == NEMO_FILE_UNDO_OP_MOVE ||
	    op_type == NEMO_FILE_UNDO_OP_RESTORE_FROM_TRASH)  {
		ext_move_restore_redo_func (self, parent_window);
	} else if (op_type == NEMO_FILE_UNDO_OP_COPY) {
		ext_copy_redo_func (self, parent_window);
	} else if (op_type == NEMO_FILE_UNDO_OP_DUPLICATE) {
		ext_duplicate_redo_func (self, parent_window);
	} else if (op_type == NEMO_FILE_UNDO_OP_CREATE_LINK) {
		ext_create_link_redo_func (self, parent_window);
	} else {
		g_assert_not_reached ();
	}
}

static void
ext_restore_undo_func (NemoFileUndoInfoExt *self,
		       GtkWindow *parent_window)
{
	nemo_file_operations_trash_or_delete (HEAD (self->priv->destinations), parent_window,
						  file_undo_info_delete_callback, self);
}


static void
ext_move_undo_func (NemoFileUndoInfoExt *self,
		    GtkWindow *parent_window)
{
	nemo_file_operations_move (HEAD (self->priv->destinations), NULL,
				       self->priv->src_dir, parent_window,
				       file_undo_info_transfer_callback, self);
}

static void
ext_copy_duplicate_undo_func (NemoFileUndoInfoExt *self,
			      GtkWindow *parent_window)
{
	GList *files;

	files = g_list_copy (HEAD (self->priv->destinations));
	files = g_list_reverse (files); /* Deleting must be done in reverse */

	nemo_file_operations_delete (files, parent_window,
					 file_undo_info_delete_callback, self);

	g_list_free (files);
}

static void
ext_undo_func (NemoFileUndoInfo *info,
	       GtkWindow *parent_window)
{
	NemoFileUndoInfoExt *self = NEMO_FILE_UNDO_INFO_EXT (info);
	NemoFileUndoOp op_type = nemo_file_undo_info_get_op_type (info);

	if (op_type == NEMO_FILE_UNDO_OP_COPY ||
	    op_type == NEMO_FILE_UNDO_OP_DUPLICATE ||
	    op_type == NEMO_FILE_UNDO_OP_CREATE_LINK) {
		ext_copy_duplicate_undo_func (self, parent_window);
	} else if (op_type == NEMO_FILE_UNDO_OP_MOVE) {
		ext_move_undo_func (self, parent_window);
	} else if (op_type == NEMO_FILE_UNDO_OP_RESTORE_FROM_TRASH) {
		ext_restore_undo_func (self, parent_window);
	} else {
		g_assert_not_reached ();
	}
}

static void
nemo_file_undo_info_ext_init (NemoFileUndoInfoExt *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE (self, nemo_file_undo_info_ext_get_type (),
						  NemoFileUndoInfoExtDetails);
}

static void
nemo_file_undo_info_ext_finalize (GObject *obj)
{
	NemoFileUndoInfoExt *self = NEMO_FILE_UNDO_INFO_EXT (obj);

	if (self->priv->sources) {
		g_queue_free_full (self->priv->sources, g_object_unref);
	}

	if (self->priv->destinations) {
		g_queue_free_full (self->priv->destinations, g_object_unref);
	}

	g_clear_object (&self->priv->src_dir);
	g_clear_object (&self->priv->dest_dir);

	G_OBJECT_CLASS (nemo_file_undo_info_ext_parent_class)->finalize (obj);
}

static void
nemo_file_undo_info_ext_class_init (NemoFileUndoInfoExtClass *klass)
{
	GObjectClass *oclass = G_OBJECT_CLASS (klass);
	NemoFileUndoInfoClass *iclass = NEMO_FILE_UNDO_INFO_CLASS (klass);

	oclass->finalize = nemo_file_undo_info_ext_finalize;

	iclass->undo_func = ext_undo_func;
	iclass->redo_func = ext_redo_func;
	iclass->strings_func = ext_strings_func;

	g_type_class_add_private (klass, sizeof (NemoFileUndoInfoExtDetails));
}

/* Returns: (transfer full): unref with g_object_unref */
NemoFileUndoInfo *
nemo_file_undo_info_ext_new (NemoFileUndoOp op_type,
				 gint item_count,
				 GFile *src_dir,
				 GFile *target_dir)
{
	NemoFileUndoInfoExt *retval;

	retval = g_object_new (NEMO_TYPE_FILE_UNDO_INFO_EXT,
			       "op-type", op_type,
			       "item-count", item_count,
			       NULL);

	retval->priv->src_dir = g_object_ref (src_dir);
	retval->priv->dest_dir = g_object_ref (target_dir);
    retval->priv->destinations = g_queue_new ();
    retval->priv->sources = g_queue_new ();

	return NEMO_FILE_UNDO_INFO (retval);
}

void
nemo_file_undo_info_ext_add_origin_target_pair (NemoFileUndoInfoExt *self,
						    GFile                   *origin,
						    GFile                   *target)
{
    g_queue_push_tail (self->priv->sources, g_object_ref (origin));
    g_queue_push_tail (self->priv->destinations, g_object_ref (target));
}

void
nemo_file_undo_info_ext_set_link (NemoFileUndoInfoExt   *self,
				  gboolean               symlink,
				  const NemoLinkOptions *options)
{
	self->priv->link_symlink = symlink;
	self->priv->link_options_set = options != NULL;
	if (options != NULL) {
		self->priv->link_options = *options;
	}
}

/* create new file/folder */
G_DEFINE_TYPE (NemoFileUndoInfoCreate, nemo_file_undo_info_create, NEMO_TYPE_FILE_UNDO_INFO)

struct _NemoFileUndoInfoCreateDetails {
	char *template;
	GFile *target_file;
	gint length;
	GList *made;		/* a folder named with a path, top first */
};

static void
create_strings_func (NemoFileUndoInfo *info,
		     gchar **undo_label,
		     gchar **undo_description,
		     gchar **redo_label,
		     gchar **redo_description)

{
	NemoFileUndoInfoCreate *self = NEMO_FILE_UNDO_INFO_CREATE (info);
	NemoFileUndoOp op_type = nemo_file_undo_info_get_op_type (info);
	char *name;

	name = g_file_get_parse_name (self->priv->target_file);
	*undo_description = g_strdup_printf (_("Delete '%s'"), name);

	if (op_type == NEMO_FILE_UNDO_OP_CREATE_EMPTY_FILE) {
		*redo_description = g_strdup_printf (_("Create an empty file '%s'"), name);

		*undo_label = g_strdup (_("_Undo create empty file"));
		*redo_label = g_strdup (_("_Redo create empty file"));
	} else if (op_type == NEMO_FILE_UNDO_OP_CREATE_FOLDER) {
		*redo_description = g_strdup_printf (_("Create a new folder '%s'"), name);

		*undo_label = g_strdup (_("_Undo create folder"));
		*redo_label = g_strdup (_("_Redo create folder"));
	} else if (op_type == NEMO_FILE_UNDO_OP_CREATE_FILE_FROM_TEMPLATE) {
		*redo_description = g_strdup_printf (_("Create new file '%s' from template "), name);

		*undo_label = g_strdup (_("_Undo create from template"));
		*redo_label = g_strdup (_("_Redo create from template"));
	} else {
		g_assert_not_reached ();
	}

	g_free (name);
}

static void
create_callback (G_GNUC_UNUSED GFile * new_file,
		 gboolean success,
		 gpointer callback_data)
{
	file_undo_info_transfer_callback (NULL, success, callback_data);
}

static void
create_from_template_redo_func (NemoFileUndoInfoCreate *self,
				G_GNUC_UNUSED GtkWindow *parent_window)
{
	GFile *parent;
	gchar *parent_uri, *new_name;

	parent = g_file_get_parent (self->priv->target_file);
	parent_uri = g_file_get_uri (parent);
	new_name = g_file_get_parse_name (self->priv->target_file);
	nemo_file_operations_new_file_from_template (NULL, NULL,
							 parent_uri, new_name,
							 self->priv->template,
							 create_callback, self);

	g_free (parent_uri);
	g_free (new_name);
	g_object_unref (parent);
}

static void
create_folder_redo_func (NemoFileUndoInfoCreate *self,
			 G_GNUC_UNUSED GtkWindow *parent_window)
{
	GFile *parent;
	gchar *parent_uri;

	parent = g_file_get_parent (self->priv->target_file);
	parent_uri = g_file_get_uri (parent);
	nemo_file_operations_new_folder (NULL, NULL, parent_uri,
					     create_callback, self);

	g_free (parent_uri);
	g_object_unref (parent);
}

static void
create_empty_redo_func (NemoFileUndoInfoCreate *self,
			G_GNUC_UNUSED GtkWindow *parent_window)

{
	GFile *parent;
	gchar *parent_uri;
	gchar *new_name;

	parent = g_file_get_parent (self->priv->target_file);
	parent_uri = g_file_get_uri (parent);
	new_name = g_file_get_parse_name (self->priv->target_file);
	nemo_file_operations_new_file (NULL, NULL, parent_uri,
					   new_name,
					   self->priv->template,
					   self->priv->length,
					   create_callback, self);

	g_free (parent_uri);
	g_free (new_name);
	g_object_unref (parent);
}

static void
nest_callback (G_GNUC_UNUSED GFile *top,
	       GError *error,
	       gpointer callback_data)
{
	file_undo_info_complete_apply (NEMO_FILE_UNDO_INFO (callback_data), error == NULL,
				       g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED));
}

static void
create_redo_func (NemoFileUndoInfo *info,
		  GtkWindow *parent_window)
{
	NemoFileUndoInfoCreate *self = NEMO_FILE_UNDO_INFO_CREATE (info);
	NemoFileUndoOp op_type = nemo_file_undo_info_get_op_type (info);

	if (self->priv->made != NULL) {
		nemo_file_operations_nest_make_again (self->priv->made, parent_window,
						      nest_callback, self);
	} else if (op_type == NEMO_FILE_UNDO_OP_CREATE_EMPTY_FILE) {
		create_empty_redo_func (self, parent_window);
	} else if (op_type == NEMO_FILE_UNDO_OP_CREATE_FOLDER) {
		create_folder_redo_func (self, parent_window);
	} else if (op_type == NEMO_FILE_UNDO_OP_CREATE_FILE_FROM_TEMPLATE) {
		create_from_template_redo_func (self, parent_window);
	} else {
		g_assert_not_reached ();
	}
}

static void
create_undo_func (NemoFileUndoInfo *info,
		  GtkWindow *parent_window)
{
	NemoFileUndoInfoCreate *self = NEMO_FILE_UNDO_INFO_CREATE (info);
	GList *files = NULL;

	if (self->priv->made != NULL) {
		nemo_file_operations_nest_unmake (self->priv->made, parent_window,
						  nest_callback, self);
		return;
	}

	files = g_list_append (files, g_object_ref (self->priv->target_file));
	nemo_file_operations_delete (files, parent_window,
					 file_undo_info_delete_callback, self);

	g_list_free_full (files, g_object_unref);
}

static void
nemo_file_undo_info_create_init (NemoFileUndoInfoCreate *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE (self, nemo_file_undo_info_create_get_type (),
						  NemoFileUndoInfoCreateDetails);
}

static void
nemo_file_undo_info_create_finalize (GObject *obj)
{
	NemoFileUndoInfoCreate *self = NEMO_FILE_UNDO_INFO_CREATE (obj);
	g_clear_object (&self->priv->target_file);
	g_free (self->priv->template);	
	g_list_free_full (self->priv->made, g_object_unref);

	G_OBJECT_CLASS (nemo_file_undo_info_create_parent_class)->finalize (obj);
}

static void
nemo_file_undo_info_create_class_init (NemoFileUndoInfoCreateClass *klass)
{
	GObjectClass *oclass = G_OBJECT_CLASS (klass);
	NemoFileUndoInfoClass *iclass = NEMO_FILE_UNDO_INFO_CLASS (klass);

	oclass->finalize = nemo_file_undo_info_create_finalize;

	iclass->undo_func = create_undo_func;
	iclass->redo_func = create_redo_func;
	iclass->strings_func = create_strings_func;

	g_type_class_add_private (klass, sizeof (NemoFileUndoInfoCreateDetails));
}

/* Returns: (transfer full): unref with g_object_unref */
NemoFileUndoInfo *
nemo_file_undo_info_create_new (NemoFileUndoOp op_type)
{
	return g_object_new (NEMO_TYPE_FILE_UNDO_INFO_CREATE,
			     "op-type", op_type,
			     "item-count", 1,
			     NULL);
}

void
nemo_file_undo_info_create_set_data (NemoFileUndoInfoCreate *self,
                                         GFile                      *file,
                                         const char                 *template,
					 gint                        length)
{
	self->priv->target_file = g_object_ref (file);
	self->priv->template = g_strdup (template);
	self->priv->length = length;
}

void
nemo_file_undo_info_create_set_folders (NemoFileUndoInfoCreate *self,
					GList                  *made)
{
	g_return_if_fail (made != NULL);

	g_list_free_full (self->priv->made, g_object_unref);
	self->priv->made = eel_g_object_list_copy (made);
	g_clear_object (&self->priv->target_file);
	self->priv->target_file = g_object_ref (g_list_last (made)->data);
}

/* rename */
G_DEFINE_TYPE (NemoFileUndoInfoRename, nemo_file_undo_info_rename, NEMO_TYPE_FILE_UNDO_INFO)

struct _NemoFileUndoInfoRenameDetails {
	GFile *old_file;
	GFile *new_file;
	gchar *old_display_name;
	gchar *new_display_name;
};

static void
rename_strings_func (NemoFileUndoInfo *info,
		     gchar **undo_label,
		     gchar **undo_description,
		     gchar **redo_label,
		     gchar **redo_description)
{
	NemoFileUndoInfoRename *self = NEMO_FILE_UNDO_INFO_RENAME (info);
	gchar *new_name, *old_name;

	new_name = g_file_get_parse_name (self->priv->new_file);
	old_name = g_file_get_parse_name (self->priv->old_file);

	*undo_description = g_strdup_printf (_("Rename '%s' as '%s'"), new_name, old_name);
	*redo_description = g_strdup_printf (_("Rename '%s' as '%s'"), old_name, new_name);

	*undo_label = g_strdup (_("_Undo rename"));
	*redo_label = g_strdup (_("_Redo rename"));

	g_free (old_name);
	g_free (new_name);
}

static void
rename_redo_func (NemoFileUndoInfo *info,
		  G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoRename *self = NEMO_FILE_UNDO_INFO_RENAME (info);
	NemoFile *file;

	file = nemo_file_get (self->priv->old_file);
	nemo_file_rename (file, self->priv->new_display_name,
			      file_undo_info_operation_callback, self);

	nemo_file_unref (file);
}

static void
rename_undo_func (NemoFileUndoInfo *info,
		  G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoRename *self = NEMO_FILE_UNDO_INFO_RENAME (info);
	NemoFile *file;

	file = nemo_file_get (self->priv->new_file);
	nemo_file_rename (file, self->priv->old_display_name,
			      file_undo_info_operation_callback, self);

	nemo_file_unref (file);
}

static void
nemo_file_undo_info_rename_init (NemoFileUndoInfoRename *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE (self, nemo_file_undo_info_rename_get_type (),
						  NemoFileUndoInfoRenameDetails);
}

static void
nemo_file_undo_info_rename_finalize (GObject *obj)
{
	NemoFileUndoInfoRename *self = NEMO_FILE_UNDO_INFO_RENAME (obj);
	g_clear_object (&self->priv->old_file);
	g_clear_object (&self->priv->new_file);
	g_free (self->priv->old_display_name);
	g_free (self->priv->new_display_name);

	G_OBJECT_CLASS (nemo_file_undo_info_rename_parent_class)->finalize (obj);
}

static void
nemo_file_undo_info_rename_class_init (NemoFileUndoInfoRenameClass *klass)
{
	GObjectClass *oclass = G_OBJECT_CLASS (klass);
	NemoFileUndoInfoClass *iclass = NEMO_FILE_UNDO_INFO_CLASS (klass);

	oclass->finalize = nemo_file_undo_info_rename_finalize;

	iclass->undo_func = rename_undo_func;
	iclass->redo_func = rename_redo_func;
	iclass->strings_func = rename_strings_func;

	g_type_class_add_private (klass, sizeof (NemoFileUndoInfoRenameDetails));
}

/* Returns: (transfer full): unref with g_object_unref */
NemoFileUndoInfo *
nemo_file_undo_info_rename_new (void)
{
	return g_object_new (NEMO_TYPE_FILE_UNDO_INFO_RENAME,
			     "op-type", NEMO_FILE_UNDO_OP_RENAME,
			     "item-count", 1,
			     NULL);
}

void
nemo_file_undo_info_rename_set_data_pre (NemoFileUndoInfoRename *self,
					     GFile                      *old_file,
					     gchar                      *old_display_name,
					     gchar                      *new_display_name)
{
	self->priv->old_file = g_object_ref (old_file);
	self->priv->old_display_name = g_strdup (old_display_name);
	self->priv->new_display_name = g_strdup (new_display_name);
}

void
nemo_file_undo_info_rename_set_data_post (NemoFileUndoInfoRename *self,
					      GFile                      *new_file)
{
	self->priv->new_file = g_object_ref (new_file);
}

/* trash */
G_DEFINE_TYPE (NemoFileUndoInfoTrash, nemo_file_undo_info_trash, NEMO_TYPE_FILE_UNDO_INFO)

struct _NemoFileUndoInfoTrashDetails {
	GHashTable *trashed;
};

static void
trash_strings_func (NemoFileUndoInfo *info,
		    gchar **undo_label,
		    gchar **undo_description,
		    gchar **redo_label,
		    gchar **redo_description)
{
	NemoFileUndoInfoTrash *self = NEMO_FILE_UNDO_INFO_TRASH (info);
	gint count = g_hash_table_size (self->priv->trashed);

	if (count != 1) {
		*undo_description = g_strdup_printf (ngettext ("Restore %d item from trash",
							       "Restore %d items from trash", count),
						     count);
		*redo_description = g_strdup_printf (ngettext ("Move %d item to trash",
							       "Move %d items to trash", count),
						     count);
	} else {
		GList *keys;
		char *name, *orig_path;
		GFile *file;

		keys = g_hash_table_get_keys (self->priv->trashed);
		file = keys->data;
		name = g_file_get_basename (file);
		orig_path = g_file_get_parse_name (file);
		*undo_description = g_strdup_printf (_("Restore '%s' to '%s'"), name, orig_path);

		g_free (name);
		g_free (orig_path);
		g_list_free (keys);

		name = g_file_get_parse_name (file);
		*redo_description = g_strdup_printf (_("Move '%s' to trash"), name);

		g_free (name);

		*undo_label = g_strdup (_("_Undo Trash"));
		*redo_label = g_strdup (_("_Redo Trash"));
	}
}

static void
trash_redo_func_callback (GHashTable *debuting_uris,
			  gboolean user_cancel,
			  gpointer user_data)
{
	NemoFileUndoInfoTrash *self = user_data;
	GHashTable *new_trashed_files;
	GTimeVal current_time;
	gsize updated_trash_time;
	GFile *file;
	GList *keys, *l;

	if (!user_cancel) {
		new_trashed_files = 
			g_hash_table_new_full (g_file_hash, (GEqualFunc) g_file_equal, 
					       g_object_unref, NULL);

		keys = g_hash_table_get_keys (self->priv->trashed);

		g_get_current_time (&current_time);
		updated_trash_time = current_time.tv_sec;

		for (l = keys; l != NULL; l = l->next) {
			file = l->data;
			g_hash_table_insert (new_trashed_files,
					     g_object_ref (file), GSIZE_TO_POINTER (updated_trash_time));
		}

		g_list_free (keys);
		g_hash_table_destroy (self->priv->trashed);

		self->priv->trashed = new_trashed_files;
	}

	file_undo_info_delete_callback (debuting_uris, user_cancel, user_data);
}

static void
trash_redo_func (NemoFileUndoInfo *info,
		 GtkWindow *parent_window)
{
	NemoFileUndoInfoTrash *self = NEMO_FILE_UNDO_INFO_TRASH (info);

	if (g_hash_table_size (self->priv->trashed) > 0) {
		GList *locations;

		locations = g_hash_table_get_keys (self->priv->trashed);
		nemo_file_operations_trash_or_delete (locations, parent_window,
							  trash_redo_func_callback, self);

		g_list_free (locations);
	}
}

static GHashTable *
trash_retrieve_files_to_restore_finish (G_GNUC_UNUSED NemoFileUndoInfoTrash *self,
					GAsyncResult *res,
					GError **error)
{
	GHashTable *retval = g_simple_async_result_get_op_res_gpointer (G_SIMPLE_ASYNC_RESULT (res));

	if (retval == NULL) {
		g_simple_async_result_propagate_error (G_SIMPLE_ASYNC_RESULT (res), error);
	}

	return retval;
}

static void
trash_retrieve_files_to_restore_thread (GSimpleAsyncResult *res,
					GObject *object,
					G_GNUC_UNUSED GCancellable *cancellable)
{
	NemoFileUndoInfoTrash *self = NEMO_FILE_UNDO_INFO_TRASH (object);
	GFileEnumerator *enumerator;
	GHashTable *to_restore;
	GFile *trash;
	GError *error = NULL;

	to_restore = g_hash_table_new_full (g_file_hash, (GEqualFunc) g_file_equal, 
					    g_object_unref, g_object_unref);

	trash = g_file_new_for_uri ("trash:///");

	enumerator = g_file_enumerate_children (trash,
			G_FILE_ATTRIBUTE_STANDARD_NAME","
			G_FILE_ATTRIBUTE_TRASH_DELETION_DATE","
			G_FILE_ATTRIBUTE_TRASH_ORIG_PATH,
			G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
			NULL, &error);

	if (enumerator) {
		GFileInfo *info;
		gpointer lookupvalue;
		GFile *item;
		GTimeVal timeval;
		glong trash_time, orig_trash_time;
		const char *origpath;
		GFile *origfile;
		const char *time_string;

		while ((info = g_file_enumerator_next_file (enumerator, NULL, &error)) != NULL) {
			/* Retrieve the original file uri */
			origpath = g_file_info_get_attribute_byte_string (info, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH);
			origfile = g_file_new_for_path (origpath);

			lookupvalue = g_hash_table_lookup (self->priv->trashed, origfile);

			if (lookupvalue) {
				orig_trash_time = GPOINTER_TO_SIZE (lookupvalue);
				time_string = g_file_info_get_attribute_string (info, G_FILE_ATTRIBUTE_TRASH_DELETION_DATE);
				if (time_string != NULL) {
					g_time_val_from_iso8601 (time_string, &timeval);
					trash_time = timeval.tv_sec;
				} else {
					trash_time = 0;
				}

				if (ABS (orig_trash_time - trash_time) <= TRASH_TIME_EPSILON) {
					/* File in the trash */
					item = g_file_get_child (trash, g_file_info_get_name (info));
					g_hash_table_insert (to_restore, item, g_object_ref (origfile));
				}
			}

			g_object_unref (origfile);

		}
		g_file_enumerator_close (enumerator, FALSE, NULL);
		g_object_unref (enumerator);
	}
	g_object_unref (trash);

	if (error != NULL) {
		g_simple_async_result_take_error (res, error);
		g_hash_table_destroy (to_restore);
	} else {
		g_simple_async_result_set_op_res_gpointer (res, to_restore, NULL);
	}
}

static void
trash_retrieve_files_to_restore_async (NemoFileUndoInfoTrash *self,
				 GAsyncReadyCallback callback,
				 gpointer user_data)
{
	GSimpleAsyncResult *async_op;

	async_op = g_simple_async_result_new (G_OBJECT (self), callback, user_data,
					      trash_retrieve_files_to_restore_async);
	g_simple_async_result_run_in_thread (async_op, trash_retrieve_files_to_restore_thread,
					     G_PRIORITY_DEFAULT, NULL);

	g_object_unref (async_op);
}

static void
trash_retrieve_files_ready (GObject *source,
			    GAsyncResult *res,
			    G_GNUC_UNUSED gpointer user_data)
{
	NemoFileUndoInfoTrash *self = NEMO_FILE_UNDO_INFO_TRASH (source);
	GHashTable *files_to_restore;
	GError *error = NULL;

	files_to_restore = trash_retrieve_files_to_restore_finish (self, res, &error);

	if (error == NULL && g_hash_table_size (files_to_restore) > 0) {
		GList *gfiles_in_trash, *l;
		GFile *item;
		GFile *dest;

		gfiles_in_trash = g_hash_table_get_keys (files_to_restore);

		for (l = gfiles_in_trash; l != NULL; l = l->next) {
			item = l->data;
			dest = g_hash_table_lookup (files_to_restore, item);

			/* A plain move, so the store's move hook doesn't see it; bring back what the trash set aside. */
			if (g_file_move (item, dest, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, NULL)) {
				char *dest_uri = g_file_get_uri (dest);

				nemo_metadata_store_untrash (dest_uri);
				g_free (dest_uri);
			}
		}

		g_list_free (gfiles_in_trash);

		/* Here we must do what's necessary for the callback */
		file_undo_info_transfer_callback (NULL, (error == NULL), self);
	} else {
		file_undo_info_transfer_callback (NULL, FALSE, self);
	}

	if (files_to_restore != NULL) {
		g_hash_table_destroy (files_to_restore);
	}

	g_clear_error (&error);
}

static void
trash_undo_func (NemoFileUndoInfo *info,
		 G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoTrash *self = NEMO_FILE_UNDO_INFO_TRASH (info);

	/* Internally managed op, pop flag. */
	nemo_file_undo_manager_pop_flag ();

	trash_retrieve_files_to_restore_async (self, trash_retrieve_files_ready, NULL);
}

static void
nemo_file_undo_info_trash_init (NemoFileUndoInfoTrash *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE (self, nemo_file_undo_info_trash_get_type (),
						  NemoFileUndoInfoTrashDetails);
	self->priv->trashed =
		g_hash_table_new_full (g_file_hash, (GEqualFunc) g_file_equal, 
				       g_object_unref, NULL);
}

static void
nemo_file_undo_info_trash_finalize (GObject *obj)
{
	NemoFileUndoInfoTrash *self = NEMO_FILE_UNDO_INFO_TRASH (obj);
	g_hash_table_destroy (self->priv->trashed);

	G_OBJECT_CLASS (nemo_file_undo_info_trash_parent_class)->finalize (obj);
}

static void
nemo_file_undo_info_trash_class_init (NemoFileUndoInfoTrashClass *klass)
{
	GObjectClass *oclass = G_OBJECT_CLASS (klass);
	NemoFileUndoInfoClass *iclass = NEMO_FILE_UNDO_INFO_CLASS (klass);

	oclass->finalize = nemo_file_undo_info_trash_finalize;

	iclass->undo_func = trash_undo_func;
	iclass->redo_func = trash_redo_func;
	iclass->strings_func = trash_strings_func;

	g_type_class_add_private (klass, sizeof (NemoFileUndoInfoTrashDetails));
}

/* Returns: (transfer full): unref with g_object_unref */
NemoFileUndoInfo *
nemo_file_undo_info_trash_new (gint item_count)
{
	return g_object_new (NEMO_TYPE_FILE_UNDO_INFO_TRASH,
			     "op-type", NEMO_FILE_UNDO_OP_MOVE_TO_TRASH,
			     "item-count", item_count,
			     NULL);
}

void
nemo_file_undo_info_trash_add_file (NemoFileUndoInfoTrash *self,
					GFile                     *file)
{
	GTimeVal current_time;
	gsize orig_trash_time;

	g_get_current_time (&current_time);
	orig_trash_time = current_time.tv_sec;

	g_hash_table_insert (self->priv->trashed, g_object_ref (file), GSIZE_TO_POINTER (orig_trash_time));
}

/* recursive permissions */
G_DEFINE_TYPE (NemoFileUndoInfoRecPermissions, nemo_file_undo_info_rec_permissions, NEMO_TYPE_FILE_UNDO_INFO)

struct _NemoFileUndoInfoRecPermissionsDetails {
	GFile *dest_dir;
	GHashTable *original_permissions;
	guint32 dir_mask;
	guint32 dir_permissions;
	guint32 file_mask;
	guint32 file_permissions;
};

static void
rec_permissions_strings_func (NemoFileUndoInfo *info,
			      gchar **undo_label,
			      gchar **undo_description,
			      gchar **redo_label,
			      gchar **redo_description)
{
	NemoFileUndoInfoRecPermissions *self = NEMO_FILE_UNDO_INFO_REC_PERMISSIONS (info);
	char *name;

	name = g_file_get_parse_name (self->priv->dest_dir);

	*undo_description = g_strdup_printf (_("Restore original permissions of items enclosed in '%s'"), name);
	*redo_description = g_strdup_printf (_("Set permissions of items enclosed in '%s'"), name);

	*undo_label = g_strdup (_("_Undo change permissions"));
	*redo_label = g_strdup (_("_Redo change permissions"));

	g_free (name);
}

static void
rec_permissions_callback (gboolean success,
			  gpointer callback_data)
{
	file_undo_info_transfer_callback (NULL, success, callback_data);
}

static void
rec_permissions_redo_func (NemoFileUndoInfo *info,
			   G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoRecPermissions *self = NEMO_FILE_UNDO_INFO_REC_PERMISSIONS (info);
	gchar *parent_uri;

	parent_uri = g_file_get_uri (self->priv->dest_dir);
	nemo_file_set_permissions_recursive (parent_uri,
						 self->priv->file_permissions,
						 self->priv->file_mask,
						 self->priv->dir_permissions,
						 self->priv->dir_mask,
						 rec_permissions_callback, self);
	g_free (parent_uri);
}

static void
rec_permissions_undo_func (NemoFileUndoInfo *info,
			   G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoRecPermissions *self = NEMO_FILE_UNDO_INFO_REC_PERMISSIONS (info);

	/* Internally managed op, pop flag. */
	/* TODO: why? */
	nemo_file_undo_manager_pop_flag ();

	if (g_hash_table_size (self->priv->original_permissions) > 0) {
		GList *gfiles_list;
		guint32 perm, current;
		GList *l;
		GFile *dest;
		GFileInfo *finfo;
		char *item;
		GHashTable *held;

		/* A folder going back to a mode without the owner's read and search would lock out what's inside it, so folders come first with those kept, then go back to their own mode after everything inside. A parent's URI sorts before its children's. */
		held = g_hash_table_new (g_str_hash, g_str_equal);
		gfiles_list = g_list_sort (g_hash_table_get_keys (self->priv->original_permissions), (GCompareFunc) strcmp);
		for (l = gfiles_list; l != NULL; l = l->next) {
			item = l->data;
			perm = GPOINTER_TO_UINT (g_hash_table_lookup (self->priv->original_permissions, item));
			dest = g_file_new_for_uri (item);
			finfo = g_file_query_info (dest, G_FILE_ATTRIBUTE_STANDARD_TYPE "," G_FILE_ATTRIBUTE_UNIX_MODE,
						  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
			if (finfo != NULL && g_file_info_get_file_type (finfo) == G_FILE_TYPE_DIRECTORY) {
				current = g_file_info_get_attribute_uint32 (finfo, G_FILE_ATTRIBUTE_UNIX_MODE);
				if ((perm | (current & 0500)) != perm) {
					perm |= current & 0500;
					g_hash_table_add (held, item);
				}
			}
			g_clear_object (&finfo);
			g_file_set_attribute_uint32 (dest,
						     G_FILE_ATTRIBUTE_UNIX_MODE,
						     perm, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
			g_object_unref (dest);
		}
		for (l = g_list_last (gfiles_list); l != NULL; l = l->prev) {
			item = l->data;
			if (!g_hash_table_contains (held, item)) {
				continue;
			}
			perm = GPOINTER_TO_UINT (g_hash_table_lookup (self->priv->original_permissions, item));
			dest = g_file_new_for_uri (item);
			g_file_set_attribute_uint32 (dest,
						     G_FILE_ATTRIBUTE_UNIX_MODE,
						     perm, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
			g_object_unref (dest);
		}

		g_hash_table_destroy (held);
		g_list_free (gfiles_list);
		/* Here we must do what's necessary for the callback */
		file_undo_info_transfer_callback (NULL, TRUE, self);
	}
}

static void
nemo_file_undo_info_rec_permissions_init (NemoFileUndoInfoRecPermissions *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE (self, nemo_file_undo_info_rec_permissions_get_type (),
						  NemoFileUndoInfoRecPermissionsDetails);

	self->priv->original_permissions =
		g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
}

static void
nemo_file_undo_info_rec_permissions_finalize (GObject *obj)
{
	NemoFileUndoInfoRecPermissions *self = NEMO_FILE_UNDO_INFO_REC_PERMISSIONS (obj);

	g_hash_table_destroy (self->priv->original_permissions);
	g_clear_object (&self->priv->dest_dir);

	G_OBJECT_CLASS (nemo_file_undo_info_rec_permissions_parent_class)->finalize (obj);
}

static void
nemo_file_undo_info_rec_permissions_class_init (NemoFileUndoInfoRecPermissionsClass *klass)
{
	GObjectClass *oclass = G_OBJECT_CLASS (klass);
	NemoFileUndoInfoClass *iclass = NEMO_FILE_UNDO_INFO_CLASS (klass);

	oclass->finalize = nemo_file_undo_info_rec_permissions_finalize;

	iclass->undo_func = rec_permissions_undo_func;
	iclass->redo_func = rec_permissions_redo_func;
	iclass->strings_func = rec_permissions_strings_func;

	g_type_class_add_private (klass, sizeof (NemoFileUndoInfoRecPermissionsDetails));
}

/* Returns: (transfer full): unref with g_object_unref */
NemoFileUndoInfo *
nemo_file_undo_info_rec_permissions_new (GFile   *dest,
					     guint32 file_permissions,
					     guint32 file_mask,
					     guint32 dir_permissions,
					     guint32 dir_mask)
{
	NemoFileUndoInfoRecPermissions *retval;

	retval = g_object_new (NEMO_TYPE_FILE_UNDO_INFO_REC_PERMISSIONS,
			       "op-type", NEMO_FILE_UNDO_OP_RECURSIVE_SET_PERMISSIONS,
			       "item-count", 1,
			       NULL);

	retval->priv->dest_dir = g_object_ref (dest);
	retval->priv->file_permissions = file_permissions;
	retval->priv->file_mask = file_mask;
	retval->priv->dir_permissions = dir_permissions;
	retval->priv->dir_mask = dir_mask;

	return NEMO_FILE_UNDO_INFO (retval);
}

void
nemo_file_undo_info_rec_permissions_add_file (NemoFileUndoInfoRecPermissions *self,
						  GFile                              *file,
						  guint32                             permission)
{
	gchar *original_uri = g_file_get_uri (file);
	g_hash_table_insert (self->priv->original_permissions, original_uri, GUINT_TO_POINTER (permission));
}

/* single file change permissions */
G_DEFINE_TYPE (NemoFileUndoInfoPermissions, nemo_file_undo_info_permissions, NEMO_TYPE_FILE_UNDO_INFO)

struct _NemoFileUndoInfoPermissionsDetails {
	GFile *target_file;
	guint32 current_permissions;
	guint32 new_permissions;
};

static void
permissions_strings_func (NemoFileUndoInfo *info,
			  gchar **undo_label,
			  gchar **undo_description,
			  gchar **redo_label,
			  gchar **redo_description)
{
	NemoFileUndoInfoPermissions *self = NEMO_FILE_UNDO_INFO_PERMISSIONS (info);
	gchar *name;

	name = g_file_get_parse_name (self->priv->target_file);
	*undo_description = g_strdup_printf (_("Restore original permissions of '%s'"), name);
	*redo_description = g_strdup_printf (_("Set permissions of '%s'"), name);

	*undo_label = g_strdup (_("_Undo change permissions"));
	*redo_label = g_strdup (_("_Redo change permissions"));

	g_free (name);
}

static void
permissions_real_func (NemoFileUndoInfoPermissions *self,
		       guint32 permissions)
{
	NemoFile *file;

	file = nemo_file_get (self->priv->target_file);
	nemo_file_set_permissions (file, permissions,
				       file_undo_info_operation_callback, self);

	nemo_file_unref (file);
}

static void
permissions_redo_func (NemoFileUndoInfo *info, 
		       G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoPermissions *self = NEMO_FILE_UNDO_INFO_PERMISSIONS (info);
	permissions_real_func (self, self->priv->new_permissions);
}

static void
permissions_undo_func (NemoFileUndoInfo *info, 
		       G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoPermissions *self = NEMO_FILE_UNDO_INFO_PERMISSIONS (info);
	permissions_real_func (self, self->priv->current_permissions);
}

static void
nemo_file_undo_info_permissions_init (NemoFileUndoInfoPermissions *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE (self, nemo_file_undo_info_permissions_get_type (),
						  NemoFileUndoInfoPermissionsDetails);
}

static void
nemo_file_undo_info_permissions_finalize (GObject *obj)
{
	NemoFileUndoInfoPermissions *self = NEMO_FILE_UNDO_INFO_PERMISSIONS (obj);
	g_clear_object (&self->priv->target_file);

	G_OBJECT_CLASS (nemo_file_undo_info_permissions_parent_class)->finalize (obj);
}

static void
nemo_file_undo_info_permissions_class_init (NemoFileUndoInfoPermissionsClass *klass)
{
	GObjectClass *oclass = G_OBJECT_CLASS (klass);
	NemoFileUndoInfoClass *iclass = NEMO_FILE_UNDO_INFO_CLASS (klass);

	oclass->finalize = nemo_file_undo_info_permissions_finalize;

	iclass->undo_func = permissions_undo_func;
	iclass->redo_func = permissions_redo_func;
	iclass->strings_func = permissions_strings_func;

	g_type_class_add_private (klass, sizeof (NemoFileUndoInfoPermissionsDetails));
}

/* Returns: (transfer full): unref with g_object_unref */
NemoFileUndoInfo *
nemo_file_undo_info_permissions_new (GFile   *file,
					 guint32  current_permissions,
					 guint32  new_permissions)
{
	NemoFileUndoInfoPermissions *retval;

	retval = g_object_new (NEMO_TYPE_FILE_UNDO_INFO_PERMISSIONS,
			     "op-type", NEMO_FILE_UNDO_OP_SET_PERMISSIONS,
			     "item-count", 1,
			     NULL);

	retval->priv->target_file = g_object_ref (file);
	retval->priv->current_permissions = current_permissions;
	retval->priv->new_permissions = new_permissions;

	return NEMO_FILE_UNDO_INFO (retval);
}

/* group and owner change */
G_DEFINE_TYPE (NemoFileUndoInfoOwnership, nemo_file_undo_info_ownership, NEMO_TYPE_FILE_UNDO_INFO)

struct _NemoFileUndoInfoOwnershipDetails {
	GFile *target_file;
	char *original_ownership;
	char *new_ownership;
};

static void
ownership_strings_func (NemoFileUndoInfo *info,
			gchar **undo_label,
			gchar **undo_description,
			gchar **redo_label,
			gchar **redo_description)
{
	NemoFileUndoInfoOwnership *self = NEMO_FILE_UNDO_INFO_OWNERSHIP (info);
	NemoFileUndoOp op_type = nemo_file_undo_info_get_op_type (info);
	gchar *name;

	name = g_file_get_parse_name (self->priv->target_file);

	if (op_type == NEMO_FILE_UNDO_OP_CHANGE_GROUP) {
		*undo_description = g_strdup_printf (_("Restore group of '%s' to '%s'"),
						     name, self->priv->original_ownership);
		*redo_description = g_strdup_printf (_("Set group of '%s' to '%s'"),
						     name, self->priv->new_ownership);

		*undo_label = g_strdup (_("_Undo change group"));
		*redo_label = g_strdup (_("_Redo change group"));
	} else if (op_type == NEMO_FILE_UNDO_OP_CHANGE_OWNER) {
		*undo_description = g_strdup_printf (_("Restore owner of '%s' to '%s'"),
						     name, self->priv->original_ownership);
		*redo_description = g_strdup_printf (_("Set owner of '%s' to '%s'"),
						     name, self->priv->new_ownership);

		*undo_label = g_strdup (_("_Undo change owner"));
		*redo_label = g_strdup (_("_Redo change owner"));
	}

	g_free (name);
}

static void
ownership_real_func (NemoFileUndoInfoOwnership *self,
		     const gchar *ownership)
{
	NemoFileUndoOp op_type = nemo_file_undo_info_get_op_type (NEMO_FILE_UNDO_INFO (self));
	NemoFile *file;

	file = nemo_file_get (self->priv->target_file);

	if (op_type == NEMO_FILE_UNDO_OP_CHANGE_OWNER) {
		nemo_file_set_owner (file,
					 ownership,
					 file_undo_info_operation_callback, self);
	} else if (op_type == NEMO_FILE_UNDO_OP_CHANGE_GROUP) {
		nemo_file_set_group (file,
					 ownership,
					 file_undo_info_operation_callback, self);
	}

	nemo_file_unref (file);
}

static void
ownership_redo_func (NemoFileUndoInfo *info,
		     G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoOwnership *self = NEMO_FILE_UNDO_INFO_OWNERSHIP (info);
	ownership_real_func (self, self->priv->new_ownership);
}

static void
ownership_undo_func (NemoFileUndoInfo *info,
		     G_GNUC_UNUSED GtkWindow *parent_window)
{
	NemoFileUndoInfoOwnership *self = NEMO_FILE_UNDO_INFO_OWNERSHIP (info);
	ownership_real_func (self, self->priv->original_ownership);
}

static void
nemo_file_undo_info_ownership_init (NemoFileUndoInfoOwnership *self)
{
	self->priv = G_TYPE_INSTANCE_GET_PRIVATE (self, nemo_file_undo_info_ownership_get_type (),
						  NemoFileUndoInfoOwnershipDetails);
}

static void
nemo_file_undo_info_ownership_finalize (GObject *obj)
{
	NemoFileUndoInfoOwnership *self = NEMO_FILE_UNDO_INFO_OWNERSHIP (obj);

	g_clear_object (&self->priv->target_file);
	g_free (self->priv->original_ownership);
	g_free (self->priv->new_ownership);

	G_OBJECT_CLASS (nemo_file_undo_info_ownership_parent_class)->finalize (obj);
}

static void
nemo_file_undo_info_ownership_class_init (NemoFileUndoInfoOwnershipClass *klass)
{
	GObjectClass *oclass = G_OBJECT_CLASS (klass);
	NemoFileUndoInfoClass *iclass = NEMO_FILE_UNDO_INFO_CLASS (klass);

	oclass->finalize = nemo_file_undo_info_ownership_finalize;

	iclass->undo_func = ownership_undo_func;
	iclass->redo_func = ownership_redo_func;
	iclass->strings_func = ownership_strings_func;

	g_type_class_add_private (klass, sizeof (NemoFileUndoInfoOwnershipDetails));
}

/* Returns: (transfer full): unref with g_object_unref */
NemoFileUndoInfo *
nemo_file_undo_info_ownership_new (NemoFileUndoOp  op_type,
				       GFile              *file,
				       const char         *current_data,
				       const char         *new_data)
{
	NemoFileUndoInfoOwnership *retval;

	retval = g_object_new (NEMO_TYPE_FILE_UNDO_INFO_OWNERSHIP,
			       "item-count", 1,
			       "op-type", op_type,
			       NULL);

	retval->priv->target_file = g_object_ref (file);
	retval->priv->original_ownership = g_strdup (current_data);
	retval->priv->new_ownership = g_strdup (new_data);

	return NEMO_FILE_UNDO_INFO (retval);
}

gboolean
nemo_file_undo_info_is_empty (NemoFileUndoInfo *self)
{
	if (NEMO_IS_FILE_UNDO_INFO_EXT (self)) {
		return g_queue_is_empty (NEMO_FILE_UNDO_INFO_EXT (self)->priv->destinations);
	}
	if (NEMO_IS_FILE_UNDO_INFO_CREATE (self)) {
		NemoFileUndoInfoCreate *create = NEMO_FILE_UNDO_INFO_CREATE (self);

		return create->priv->target_file == NULL && create->priv->made == NULL;
	}
	if (NEMO_IS_FILE_UNDO_INFO_TRASH (self)) {
		return g_hash_table_size (NEMO_FILE_UNDO_INFO_TRASH (self)->priv->trashed) == 0;
	}
	return FALSE;
}
