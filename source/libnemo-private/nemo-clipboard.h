/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* fm-directory-view.h
 *
 * Copyright (C) 1999, 2000  Free Software Foundaton
 * Copyright (C) 2000  Eazel, Inc.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this program; if not, write to the
 * Free Software Foundation, Inc., 51 Franklin Street - Suite 500,
 * Boston, MA 02110-1335, USA.
 *
 * Author: Rebecca Schulman <rebecka@eazel.com>
 */

#ifndef NEMO_CLIPBOARD_H
#define NEMO_CLIPBOARD_H

#include <gtk/gtk.h>

/* This makes this editable or text view put clipboard commands into
 * the passed UI manager when the editable/text view is in focus.
 * Callers in Nemo normally get the UI manager from
 * nemo_window_get_ui_manager. */
/* The shares selection changes argument should be set to true if the
 * widget uses the signal "selection_changed" to tell others about
 * text selection changes.  The NemoEntry widget
 * is currently the only editable in nemo that shares selection
 * changes. */
void nemo_clipboard_set_up_editable            (GtkEditable        *target,
						    GtkUIManager       *ui_manager,
						    gboolean            shares_selection_changes);
void nemo_clipboard_set_up_text_view           (GtkTextView        *target,
						    GtkUIManager       *ui_manager);
void nemo_clipboard_clear_if_colliding_uris    (GtkWidget          *widget,
						    const GList        *item_uris,
						    GdkAtom             copied_files_atom);
GtkClipboard* nemo_clipboard_get                (GtkWidget          *widget);
/* Reads copied files too, which GTK on macOS can't read back. */
GtkSelectionData* nemo_clipboard_wait_for_contents
						   (GtkClipboard       *clipboard,
						    GdkAtom             target);

/* A reply can come long after the widget that asked has closed. These two drop it then, so a callback always has a live owner. user_data is freed with free_data either way. contents reads copied files too. */
typedef void (* NemoClipboardContentsFunc)      (GtkWidget          *owner,
						    GtkSelectionData   *data,
						    gpointer            user_data);
typedef void (* NemoClipboardTargetsFunc)       (GtkWidget          *owner,
						    GdkAtom            *targets,
						    int                 n_targets);
void nemo_clipboard_request_contents            (GtkWidget          *owner,
						    GdkAtom             target,
						    NemoClipboardContentsFunc callback,
						    gpointer            user_data,
						    GDestroyNotify      free_data);
void nemo_clipboard_request_targets             (GtkWidget          *owner,
						    NemoClipboardTargetsFunc callback);
void nemo_clipboard_set_text                    (GtkWidget          *widget,
						    const char         *text);
/* Put a cut or copy of @files (a NemoFile list) on the clipboard, and remember
 * it as what nemo itself last copied. */
void nemo_clipboard_set_files                   (GtkWidget          *widget,
						    GList              *files,
						    gboolean            cut);
void nemo_clipboard_clear                       (GtkWidget          *widget);
GList* nemo_clipboard_get_uri_list_from_selection_data
						   (GtkSelectionData   *selection_data,
						    gboolean           *cut,
						    GdkAtom             copied_files_atom);

#endif /* NEMO_CLIPBOARD_H */
