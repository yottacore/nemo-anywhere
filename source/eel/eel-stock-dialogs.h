/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* eel-stock-dialogs.h: Various standard dialogs for Eel.

   Copyright (C) 2000 Eazel, Inc.

   The Gnome Library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Library General Public License as
   published by the Free Software Foundation; either version 2 of the
   License, or (at your option) any later version.

   The Gnome Library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Library General Public License for more details.

   You should have received a copy of the GNU Library General Public
   License along with the Gnome Library; see the file COPYING.LIB.  If not,
   write to the Free Software Foundation, Inc., 51 Franklin Street - Suite 500,
   Boston, MA 02110-1335, USA.

   Authors: Darin Adler <darin@eazel.com>
*/

#ifndef EEL_STOCK_DIALOGS_H
#define EEL_STOCK_DIALOGS_H

#include <gtk/gtk.h>

typedef void (* EelCancelCallback) (gpointer callback_data);

/* Dialog for cancelling something that normally is fast enough not to need a dialog. */
void       eel_timed_wait_start               (EelCancelCallback  cancel_callback,
					       gpointer           callback_data,
					       const char        *wait_message,
					       GtkWindow         *parent_window);
void       eel_timed_wait_start_with_duration (int                duration,
					       EelCancelCallback  cancel_callback,
					       gpointer           callback_data,
					       const char        *wait_message,
					       GtkWindow         *parent_window);
void       eel_timed_wait_stop                (EelCancelCallback  cancel_callback,
					       gpointer           callback_data);

/* Makes response_id the default and gives its button the focus, with the
   focus ring showing. A dialog whose entry takes the focus first sets the
   default response alone. */
void       eel_dialog_set_default             (GtkDialog         *dialog,
					       int                response_id);

/* gtk_dialog_run, for a question whose answer goes to owner. When owner is destroyed the dialog closes with it. Whenever the dialog has gone, *dialog is NULL and the answer is GTK_RESPONSE_NONE, whatever was clicked, so there's nothing stale to use. A dialog that's already NULL returns the same. Otherwise the caller destroys the dialog, with g_clear_pointer.
 * owner is the widget the answer is used on, or NULL for a job's question, which outlives its window. */
int        eel_dialog_run                     (GtkWidget        **dialog,
					       GtkWidget         *owner);

/* The same for a dialog with nothing to read but its answer. Destroys it. */
int        eel_dialog_ask                     (GtkDialog         *dialog,
					       GtkWidget         *owner);

/* Basic dialog with buttons. It closes with parent, and returns GTK_RESPONSE_NONE then. */
int        eel_run_simple_dialog              (GtkWidget         *parent,
					       gboolean           ignore_close_box,
					       GtkMessageType     message_type,
					       const char        *primary_text,
					       const char        *secondary_text,
					       ...);

/* Variations on gnome stock dialogs; these do line wrapping, we don't
 * bother with non-parented versions, we allow setting the title,
 * primary, and secondary messages, and we return GtkDialog pointers 
 * instead of GtkWidget pointers.
 */
GtkDialog *eel_show_info_dialog               (const char        *primary_text,
					       const char        *secondary_text,
					       GtkWindow         *parent);
GtkDialog *eel_show_info_dialog_with_details  (const char        *primary_text,
					       const char        *secondary_text,
					       const char        *detailed_informative_message,
					       GtkWindow         *parent);
GtkDialog *eel_show_warning_dialog            (const char        *primary_text,
					       const char        *secondary_text,
					       GtkWindow         *parent);
GtkDialog *eel_show_error_dialog              (const char        *primary_text,
					       const char        *secondary_text,
					       GtkWindow         *parent);
GtkDialog *eel_show_error_dialog_with_details (const char        *primary_text,
					       const char        *secondary_text,
					       const char        *detailed_error_message,
					       GtkWindow         *parent);
GtkDialog *eel_show_yes_no_dialog             (const char        *primary_text,
					       const char        *secondary_text,
					       const char        *yes_label,
					       const char        *no_label,
					       GtkWindow         *parent);
GtkDialog *eel_create_question_dialog         (const char        *primary_text,
					       const char        *secondary_text,
					       const char        *answer_one,
					       int                response_one,
					       const char        *answer_two,
					       int                response_two,
					       GtkWindow         *parent);
GtkDialog *eel_create_info_dialog             (const char        *primary_text,
					       const char        *secondary_text,
					       GtkWindow         *parent);

#endif /* EEL_STOCK_DIALOGS_H */
