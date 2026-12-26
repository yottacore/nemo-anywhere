/* -*- Mode: C; tab-width: 8; indent-tabs-mode: t; c-basic-offset: 8 -*- */
/*
 * Copyright (C) 2006 Paolo Borelli <pborelli@katamail.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street - Suite 500, Boston, MA 02110-1335, USA.
 *
 * Authors: Paolo Borelli <pborelli@katamail.com>
 *
 */

#include "config.h"

#include <glib/gi18n.h>
#include <gtk/gtk.h>

#include "nemo-trash-bar.h"

#include "nemo-view.h"
#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-trash-monitor.h>

#define NEMO_TRASH_BAR_GET_PRIVATE(o)\
	(G_TYPE_INSTANCE_GET_PRIVATE ((o), NEMO_TYPE_TRASH_BAR, NemoTrashBarPrivate))

enum {
	PROP_SLOT = 1,
	NUM_PROPERTIES
};

enum {
	TRASH_BAR_RESPONSE_EMPTY = 1,
	TRASH_BAR_RESPONSE_RESTORE
};

struct NemoTrashBarPrivate
{
	NemoWindowSlot *slot;
};

G_DEFINE_TYPE (NemoTrashBar, nemo_trash_bar, GTK_TYPE_INFO_BAR);

static void
update_restore_button (NemoTrashBar *bar)
{
	NemoView *view = nemo_window_slot_get_current_view (bar->priv->slot);
	int count;
    gchar *uri;

    uri = nemo_view_get_uri (view);

	count = nemo_view_get_selection_count (view);

    /* You can't currently restore individual files that aren't in the trash:/// root,
     * so make the button insensitive if that's the case.  We should allow it (along with
     * deleting individual files permanently) but it's not trivial. */

	gtk_info_bar_set_response_sensitive (GTK_INFO_BAR (bar),
					     TRASH_BAR_RESPONSE_RESTORE,
					     (count > 0 && g_strcmp0 (uri, "trash:///") == 0));

    g_free (uri);
}

/* The old view takes its handler with it. */
static void
follow_current_view (NemoTrashBar *bar)
{
	g_signal_connect_object (nemo_window_slot_get_current_view (bar->priv->slot), "selection-changed",
				 G_CALLBACK (update_restore_button), bar, G_CONNECT_SWAPPED);
	update_restore_button (bar);
}

static void
nemo_trash_bar_set_property (GObject      *object,
				 guint         prop_id,
				 const GValue *value,
				 GParamSpec   *pspec)
{
	NemoTrashBar *bar;

	bar = NEMO_TRASH_BAR (object);

	switch (prop_id) {
	case PROP_SLOT:
		bar->priv->slot = g_value_get_object (value);
		g_signal_connect_object (bar->priv->slot, "view-changed",
					 G_CALLBACK (follow_current_view), bar, G_CONNECT_SWAPPED);
		follow_current_view (bar);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
nemo_trash_bar_trash_state_changed (G_GNUC_UNUSED NemoTrashMonitor *trash_monitor,
					G_GNUC_UNUSED gboolean              state,
					gpointer              data)
{
	NemoTrashBar *bar;

	bar = NEMO_TRASH_BAR (data);

	gtk_info_bar_set_response_sensitive (GTK_INFO_BAR (bar),
					     TRASH_BAR_RESPONSE_EMPTY,
					     !nemo_trash_monitor_is_empty ());
}

static void
nemo_trash_bar_class_init (NemoTrashBarClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS (klass);

	object_class->set_property = nemo_trash_bar_set_property;

	g_object_class_install_property (object_class,
					 PROP_SLOT,
					 g_param_spec_object ("slot",
							      "slot",
							      "the NemoWindowSlot the bar is in",
							      NEMO_TYPE_WINDOW_SLOT,
							      G_PARAM_WRITABLE |
							      G_PARAM_CONSTRUCT_ONLY |
							      G_PARAM_STATIC_STRINGS));

	g_type_class_add_private (klass, sizeof (NemoTrashBarPrivate));
}

static void
trash_bar_response_cb (GtkInfoBar *infobar,
		       gint response_id,
		       G_GNUC_UNUSED gpointer user_data)
{
	NemoTrashBar *bar;
	GtkWidget *window;
	GList *files;

	bar = NEMO_TRASH_BAR (infobar);
	window = gtk_widget_get_toplevel (GTK_WIDGET (bar));

	switch (response_id) {
	case TRASH_BAR_RESPONSE_EMPTY:
		nemo_file_operations_empty_trash_by_user (window);
		break;
	case TRASH_BAR_RESPONSE_RESTORE:
		files = nemo_view_get_selection (nemo_window_slot_get_current_view (bar->priv->slot));
		nemo_restore_files_from_trash (files, GTK_WINDOW (window));
		nemo_file_list_free (files);
		break;
	default:
		break;
	}
}

static void
nemo_trash_bar_init (NemoTrashBar *bar)
{
	GtkWidget *content_area, *action_area, *w;
	GtkWidget *label;

	bar->priv = NEMO_TRASH_BAR_GET_PRIVATE (bar);
	content_area = gtk_info_bar_get_content_area (GTK_INFO_BAR (bar));
	action_area = gtk_info_bar_get_action_area (GTK_INFO_BAR (bar));

	gtk_orientable_set_orientation (GTK_ORIENTABLE (action_area),
					GTK_ORIENTATION_HORIZONTAL);

	label = gtk_label_new (_("Trash"));
	gtk_style_context_add_class (gtk_widget_get_style_context (label),
				     "nemo-cluebar-label");
	gtk_widget_show (label);
	gtk_container_add (GTK_CONTAINER (content_area), label);

	w = gtk_info_bar_add_button (GTK_INFO_BAR (bar),
				     _("Restore selected items"),
				     TRASH_BAR_RESPONSE_RESTORE);
	gtk_widget_set_tooltip_text (w,
				     _("Restore selected items to their original position"));

	w = gtk_info_bar_add_button (GTK_INFO_BAR (bar),
				     _("Empty _Trash"),
				     TRASH_BAR_RESPONSE_EMPTY);
	gtk_widget_set_tooltip_text (w,
				     _("Delete all items in the Trash"));

	g_signal_connect_object (nemo_trash_monitor_get (),
				 "trash_state_changed",
				 G_CALLBACK (nemo_trash_bar_trash_state_changed),
				 bar,
				 0);
	nemo_trash_bar_trash_state_changed (nemo_trash_monitor_get (),
						FALSE, bar);

	g_signal_connect (bar, "response",
			  G_CALLBACK (trash_bar_response_cb), bar);
}

/* Returns: (transfer floating) */
GtkWidget *
nemo_trash_bar_new (NemoWindowSlot *slot)
{
	return g_object_new (NEMO_TYPE_TRASH_BAR,
			     "slot", slot,
			     NULL);
}
