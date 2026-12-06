/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-settings-fields.c - clicks, the wheel and Enter in the Settings window.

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

#include <config.h>

#include "nemo-settings-fields.h"

#define CLICK_KEY "nemo-settings-fields-click"

/* The press that brought the focus, until its release. */
typedef struct {
	gboolean armed;
	gdouble  x;
	gdouble  y;
} Click;

/* GTK already selects all on focus by keyboard. A click puts the caret
   down, so it's told apart by the event that brought the focus. */
static gboolean
field_focused (GtkWidget *field, G_GNUC_UNUSED GdkEventFocus *focus, Click *click)
{
	GdkEvent *event = gtk_get_current_event ();

	click->armed = event != NULL && event->type == GDK_BUTTON_PRESS &&
		       event->button.button == GDK_BUTTON_PRIMARY &&
		       gtk_get_event_widget (event) == field;
	if (click->armed) {
		click->x = event->button.x_root;
		click->y = event->button.y_root;
	}
	if (event != NULL) {
		gdk_event_free (event);
	}

	return GDK_EVENT_PROPAGATE;
}

/* After the field's own handling of the release, so a drag's selection is
   there to keep. */
static void
field_event_after (GtkWidget *field, GdkEvent *event, Click *click)
{
	if (event->type != GDK_BUTTON_RELEASE || event->button.button != GDK_BUTTON_PRIMARY || !click->armed) {
		return;
	}
	click->armed = FALSE;

	if (gtk_drag_check_threshold (field, (gint) click->x, (gint) click->y,
				      (gint) event->button.x_root, (gint) event->button.y_root) &&
	    gtk_editable_get_selection_bounds (GTK_EDITABLE (field), NULL, NULL)) {
		return;
	}
	if (gtk_widget_has_focus (field)) {
		gtk_editable_select_region (GTK_EDITABLE (field), 0, -1);
	}
}

/* Stopped before the control's own handler, and passed on, so it goes up to
   the page's scrolled window. */
static gboolean
wheel_to_page (GtkWidget *widget, G_GNUC_UNUSED GdkEvent *event, G_GNUC_UNUSED gpointer unused)
{
	g_signal_stop_emission_by_name (widget, "scroll-event");

	return GDK_EVENT_PROPAGATE;
}

/* Every change takes effect at once, so Enter means done, as Close does. */
static void
enter_is_close (GtkWidget *field)
{
	if (g_signal_has_handler_pending (field, g_signal_lookup ("activate", GTK_TYPE_ENTRY), 0, FALSE)) {
		return;
	}
	gtk_entry_set_activates_default (GTK_ENTRY (field), TRUE);
}

static void
set_up (GtkWidget *widget)
{
	GList *children, *l;

	if (GTK_IS_ENTRY (widget)) {
		Click *click = g_new0 (Click, 1);

		g_object_set_data_full (G_OBJECT (widget), CLICK_KEY, click, g_free);
		g_signal_connect (widget, "focus-in-event", G_CALLBACK (field_focused), click);
		g_signal_connect (widget, "event-after", G_CALLBACK (field_event_after), click);
		enter_is_close (widget);
	}
	if (GTK_IS_SPIN_BUTTON (widget) || GTK_IS_COMBO_BOX (widget)) {
		g_signal_connect (widget, "scroll-event", G_CALLBACK (wheel_to_page), NULL);
	}

	if (!GTK_IS_CONTAINER (widget)) {
		return;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL; l = l->next) {
		set_up (l->data);
	}
	g_list_free (children);
}

void
nemo_settings_fields_setup (GtkWidget *dialog)
{
	set_up (dialog);
}
