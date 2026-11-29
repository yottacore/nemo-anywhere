/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-settings-revert.h - the revert arrow and tooltip on each setting.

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

#ifndef NEMO_SETTINGS_REVERT_H
#define NEMO_SETTINGS_REVERT_H

#include <gtk/gtk.h>

/* Object data on every arrow, so a walk of the window can pass over it. */
#define NEMO_SETTINGS_REVERT_ITEM "nemo-settings-revert-item"

/* For a control that writes its key by hand, or only part of it. A NULL
   member leaves that part to the key as a whole. */
typedef struct {
	gboolean (*is_default)   (GtkWidget *control);
	void     (*reset)        (GtkWidget *control);
	/* Returns: (transfer full) the default as the control shows it */
	char    *(*default_text) (GtkWidget *control);
} NemoSettingsRevertHooks;

/* hooks has to outlive the control, as a static does. */
void        nemo_settings_revert_set_hooks (GtkWidget                     *control,
					    const NemoSettingsRevertHooks *hooks);

/* An arrow after every control under pages that writes a settings key, and the
   key's description as the tooltip of any that has none. Call once every
   control is bound. */
void        nemo_settings_revert_setup     (GtkWidget *pages);

/* Returns: (transfer none) the control's arrow, or NULL */
GtkWidget  *nemo_settings_revert_arrow_for (GtkWidget *control);
gboolean    nemo_settings_revert_is_arrow  (GtkWidget *widget);
/* What stands for the control in the layout: the row made around it to hold
   its arrow, or the control itself. Returns: (transfer none) */
GtkWidget  *nemo_settings_revert_placed    (GtkWidget *control);

/* The tooltip shown now, as markup, with the default after it while the value
   differs, and why it's grayed before it while it is. Returns: (transfer full)
   or NULL */
char       *nemo_settings_revert_tooltip   (GtkWidget *control);

/* Why the widget can't be used, put first in its tooltip and in those of what's
   in it while the widget itself is grayed. Copied. NULL takes it off. */
void        nemo_settings_revert_set_why   (GtkWidget  *widget,
					    const char *why);

/* The control's label as shown, with no mnemonic, colon or ending period.
   Returns: (transfer full) or NULL */
char       *nemo_settings_revert_label_of  (GtkWidget *control);

#endif /* NEMO_SETTINGS_REVERT_H */
