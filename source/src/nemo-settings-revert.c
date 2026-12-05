/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-settings-revert.c - the revert arrow and tooltip on each setting.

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

#include "nemo-settings-revert.h"

#include <string.h>
#include <glib/gi18n.h>

#include <libnemo-private/nemo-config.h>

/* The Keyboard tab's arrow. */
#define REVERT_ICON "edit-undo-symbolic"

#define ARROW_KEY "nemo-settings-revert-arrow"
#define HOOKS_KEY "nemo-settings-revert-hooks"
#define ROW_KEY   "nemo-settings-revert-row"
#define WHY_KEY   "nemo-settings-revert-why"
#define TIP_KEY   "nemo-settings-revert-tip"

/* One arrow. A radio group shares one, after its last button. */
typedef struct {
	GtkWidget       *arrow;
	GtkWidget       *anchor;
	GPtrArray       *buttons;
	NemoConfigGroup *group;
	char            *key;
} Item;

static void
item_free (Item *item)
{
	if (item->buttons != NULL) {
		g_ptr_array_unref (item->buttons);
	}
	g_free (item->key);
	g_free (item);
}

void
nemo_settings_revert_set_hooks (GtkWidget                     *control,
				const NemoSettingsRevertHooks *hooks)
{
	g_object_set_data (G_OBJECT (control), HOOKS_KEY, (gpointer) hooks);
}

static const NemoSettingsRevertHooks *
hooks_of (GtkWidget *control)
{
	return g_object_get_data (G_OBJECT (control), HOOKS_KEY);
}

static Item *
item_of (GtkWidget *control)
{
	GtkWidget *arrow = g_object_get_data (G_OBJECT (control), ARROW_KEY);

	return arrow != NULL ? g_object_get_data (G_OBJECT (arrow), NEMO_SETTINGS_REVERT_ITEM) : NULL;
}

/* Returns: (transfer none) */
GtkWidget *
nemo_settings_revert_arrow_for (GtkWidget *control)
{
	return g_object_get_data (G_OBJECT (control), ARROW_KEY);
}

gboolean
nemo_settings_revert_is_arrow (GtkWidget *widget)
{
	return g_object_get_data (G_OBJECT (widget), NEMO_SETTINGS_REVERT_ITEM) != NULL;
}

/* Returns: (transfer none) */
GtkWidget *
nemo_settings_revert_placed (GtkWidget *control)
{
	GtkWidget *row = g_object_get_data (G_OBJECT (control), ROW_KEY);

	return row != NULL ? row : control;
}

static gboolean
item_is_default (Item *item)
{
	const NemoSettingsRevertHooks *hooks = hooks_of (item->anchor);

	if (hooks != NULL && hooks->is_default != NULL) {
		return hooks->is_default (item->anchor);
	}
	return nemo_config_is_default (item->group, item->key);
}

static void
item_reset (Item *item)
{
	const NemoSettingsRevertHooks *hooks = hooks_of (item->anchor);

	if (hooks != NULL && hooks->reset != NULL) {
		hooks->reset (item->anchor);
	} else {
		nemo_config_reset (item->group, item->key);
	}
}

/* A label or image after the control in its row that belongs to it, such as
   a unit or a toolbar button's name, which the arrow goes after. */
static GtkWidget *
trailing_part (GtkWidget *control)
{
	GtkWidget *parent = gtk_widget_get_parent (control);
	GList *children, *l;
	GtkWidget *found = NULL;

	if (!GTK_IS_BOX (parent) ||
	    gtk_orientable_get_orientation (GTK_ORIENTABLE (parent)) != GTK_ORIENTATION_HORIZONTAL) {
		return NULL;
	}

	children = gtk_container_get_children (GTK_CONTAINER (parent));
	l = g_list_find (children, control);
	if (l != NULL && l->next != NULL) {
		GtkWidget *next = l->next->data;

		if ((GTK_IS_LABEL (next) && gtk_label_get_mnemonic_widget (GTK_LABEL (next)) == NULL) ||
		    GTK_IS_IMAGE (next)) {
			found = next;
		}
	}
	g_list_free (children);

	return found;
}

static char *
label_text (GtkWidget *widget)
{
	GList *labels;
	char *text = NULL;

	labels = gtk_widget_list_mnemonic_labels (widget);
	if (labels != NULL && GTK_IS_LABEL (labels->data)) {
		text = g_strdup (gtk_label_get_text (labels->data));
	}
	g_list_free (labels);

	if (text == NULL && GTK_IS_BUTTON (widget) && GTK_IS_LABEL (gtk_bin_get_child (GTK_BIN (widget)))) {
		text = g_strdup (gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (GTK_BIN (widget)))));
	}
	if (text == NULL) {
		GtkWidget *part = trailing_part (widget);

		if (part != NULL && GTK_IS_LABEL (part)) {
			text = g_strdup (gtk_label_get_text (GTK_LABEL (part)));
		}
	}
	if (text == NULL) {
		return NULL;
	}

	g_strstrip (text);
	if (g_str_has_suffix (text, ":")) {
		text[strlen (text) - 1] = '\0';
		g_strchomp (text);
	}
	return text;
}

/* Returns: (transfer full) */
char *
nemo_settings_revert_label_of (GtkWidget *control)
{
	char *text = label_text (control);

	if (text != NULL && g_str_has_suffix (text, ".")) {
		text[strlen (text) - 1] = '\0';
	}
	return text;
}

/* The bold heading over a widget, for a radio group, whose buttons each name
   only one choice. */
static char *
heading_over (GtkWidget *widget)
{
	GtkWidget *w, *parent;

	for (w = widget; (parent = gtk_widget_get_parent (w)) != NULL && !GTK_IS_STACK (parent); w = parent) {
		GList *children, *l;
		const char *found = NULL;

		if (!GTK_IS_CONTAINER (parent)) {
			continue;
		}
		children = gtk_container_get_children (GTK_CONTAINER (parent));
		for (l = children; l != NULL && l->data != w; l = l->next) {
			if (GTK_IS_LABEL (l->data) && gtk_label_get_use_markup (l->data) &&
			    g_str_has_prefix (gtk_label_get_label (l->data), "<b>")) {
				found = gtk_label_get_text (l->data);
			}
		}
		g_list_free (children);
		if (found != NULL) {
			return g_strdup (found);
		}
	}

	return NULL;
}

/* The first string column, which is what a dropdown in this window shows. */
static char *
row_text (GtkComboBox *combo, int row)
{
	GtkTreeModel *model = gtk_combo_box_get_model (combo);
	GtkTreeIter iter;
	char *text = NULL;
	int column;

	if (model == NULL || row < 0 || !gtk_tree_model_iter_nth_child (model, &iter, NULL, row)) {
		return NULL;
	}
	for (column = 0; column < gtk_tree_model_get_n_columns (model); column++) {
		if (gtk_tree_model_get_column_type (model, column) == G_TYPE_STRING) {
			gtk_tree_model_get (model, &iter, column, &text, -1);
			break;
		}
	}
	return text;
}

static char *
shown_as (GtkWidget *control, const GValue *value)
{
	if (GTK_IS_TOGGLE_BUTTON (control) && G_VALUE_HOLDS_BOOLEAN (value)) {
		return g_strdup (g_value_get_boolean (value) ? _("On") : _("Off"));
	}
	if (GTK_IS_COMBO_BOX (control) && G_VALUE_HOLDS_INT (value)) {
		return row_text (GTK_COMBO_BOX (control), g_value_get_int (value));
	}
	if (GTK_IS_SPIN_BUTTON (control) && G_VALUE_HOLDS_DOUBLE (value)) {
		GtkWidget *unit = trailing_part (control);
		char *number = g_strdup_printf ("%.*f", (int) gtk_spin_button_get_digits (GTK_SPIN_BUTTON (control)),
						g_value_get_double (value));

		if (unit != NULL && GTK_IS_LABEL (unit)) {
			char *both = g_strdup_printf ("%s %s", number, gtk_label_get_text (GTK_LABEL (unit)));

			g_free (number);
			return both;
		}
		return number;
	}
	if (GTK_IS_ENTRY (control) && G_VALUE_HOLDS_STRING (value)) {
		const char *text = g_value_get_string (value);

		return g_strdup (text != NULL && *text != '\0' ? text : _("empty"));
	}
	return NULL;
}

static char *
default_text (Item *item)
{
	const NemoSettingsRevertHooks *hooks = hooks_of (item->anchor);
	GValue value = G_VALUE_INIT;
	char *text = NULL;
	guint i;

	if (hooks != NULL && hooks->default_text != NULL) {
		return hooks->default_text (item->anchor);
	}

	if (item->buttons != NULL) {
		for (i = 0; i < item->buttons->len && text == NULL; i++) {
			GtkWidget *button = item->buttons->pdata[i];

			if (nemo_config_control_default (button, &value)) {
				if (G_VALUE_HOLDS_BOOLEAN (&value) && g_value_get_boolean (&value)) {
					text = label_text (button);
				}
				g_value_unset (&value);
			}
		}
		return text;
	}

	if (nemo_config_control_default (item->anchor, &value)) {
		text = shown_as (item->anchor, &value);
		g_value_unset (&value);
	}
	return text;
}

/* The widget that grayed this one is the one that knows why. */
static const char *
grayed_why (GtkWidget *widget)
{
	GtkWidget *w;

	if (gtk_widget_is_sensitive (widget)) {
		return NULL;
	}
	for (w = widget; w != NULL; w = gtk_widget_get_parent (w)) {
		const char *why = g_object_get_data (G_OBJECT (w), WHY_KEY);

		if (why != NULL && !gtk_widget_get_sensitive (w)) {
			return why;
		}
	}
	return NULL;
}

static char *
add_why (GtkWidget *widget, char *tip)
{
	const char *why = grayed_why (widget);
	char *escaped, *out;

	if (why == NULL) {
		return tip;
	}
	escaped = g_markup_escape_text (why, -1);
	out = tip != NULL && *tip != '\0' ? g_strconcat (escaped, "\n\n", tip, NULL) : g_strdup (escaped);
	g_free (escaped);
	g_free (tip);

	return out;
}

/* Returns: (transfer full) */
char *
nemo_settings_revert_tooltip (GtkWidget *control)
{
	Item *item = item_of (control);
	char *base = gtk_widget_get_tooltip_markup (control);
	char *shown, *line, *escaped, *out;

	if (item == NULL || item_is_default (item)) {
		return add_why (control, base);
	}
	shown = default_text (item);
	if (shown == NULL) {
		return add_why (control, base);
	}

	line = g_strdup_printf (_("Default value: %s"), shown);
	escaped = g_markup_escape_text (line, -1);
	out = base != NULL && *base != '\0' ? g_strconcat (base, "\n\n", escaped, NULL) : g_strdup (escaped);

	g_free (shown);
	g_free (line);
	g_free (escaped);
	g_free (base);

	return add_why (control, out);
}

/* Connected first, so the default goes after the control's current tip, whether the layout set it or code changed it since. */
static gboolean
query_tooltip (GtkWidget  *control,
	       G_GNUC_UNUSED gint x,
	       G_GNUC_UNUSED gint y,
	       G_GNUC_UNUSED gboolean keyboard,
	       GtkTooltip *tooltip,
	       G_GNUC_UNUSED gpointer user_data)
{
	char *markup = nemo_settings_revert_tooltip (control);

	if (markup == NULL || *markup == '\0') {
		g_free (markup);
		return FALSE;
	}
	gtk_tooltip_set_markup (tooltip, markup);
	g_free (markup);

	return TRUE;
}

static void
hook_tooltip (GtkWidget *widget)
{
	if (g_object_get_data (G_OBJECT (widget), TIP_KEY) != NULL) {
		return;
	}
	g_object_set_data (G_OBJECT (widget), TIP_KEY, GINT_TO_POINTER (TRUE));
	gtk_widget_set_has_tooltip (widget, TRUE);
	g_signal_connect (widget, "query-tooltip", G_CALLBACK (query_tooltip), NULL);
}

static void
hook_tipped (GtkWidget *widget, G_GNUC_UNUSED gpointer unused)
{
	if (gtk_widget_get_has_tooltip (widget)) {
		hook_tooltip (widget);
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_foreach (GTK_CONTAINER (widget), hook_tipped, NULL);
	}
}

void
nemo_settings_revert_set_why (GtkWidget *widget, const char *why)
{
	g_object_set_data_full (G_OBJECT (widget), WHY_KEY, g_strdup (why), g_free);
	if (why == NULL || g_object_get_data (G_OBJECT (widget), TIP_KEY) != NULL) {
		return;
	}
	/* A child with a tip of its own shows that tip, so it needs the why too. The other children fall through to the widget's tip. */
	hook_tipped (widget, NULL);
	hook_tooltip (widget);
}

static void
update_arrow (GtkWidget *arrow)
{
	Item *item = g_object_get_data (G_OBJECT (arrow), NEMO_SETTINGS_REVERT_ITEM);

	/* Only the value decides whether the arrow is live, so a grayed control can still be put back. */
	gtk_widget_set_sensitive (arrow, !item_is_default (item));
}

static void
key_changed (GtkWidget *arrow, G_GNUC_UNUSED const char *key, G_GNUC_UNUSED gpointer group)
{
	update_arrow (arrow);
}

/* A press from the keyboard leaves the focus on the control, since the arrow
   stops taking it once the value is back. A click never took it. */
static void
arrow_clicked (GtkWidget *arrow, Item *item)
{
	gboolean had_focus = gtk_widget_is_focus (arrow);
	guint i;

	if (had_focus) {
		gtk_widget_grab_focus (item->anchor);
	}
	item_reset (item);

	if (had_focus && item->buttons != NULL) {
		for (i = 0; i < item->buttons->len; i++) {
			if (gtk_toggle_button_get_active (item->buttons->pdata[i])) {
				gtk_widget_grab_focus (item->buttons->pdata[i]);
				break;
			}
		}
	}
}

/* Its own row box around the control, packed as the control was, for a
   parent that isn't a row already. */
static GtkWidget *
wrap (GtkWidget *control)
{
	GtkWidget *parent = gtk_widget_get_parent (control);
	GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
	GParamSpec **specs;
	GValue *values;
	guint n = 0, i;

	specs = gtk_container_class_list_child_properties (G_OBJECT_GET_CLASS (parent), &n);
	values = g_new0 (GValue, MAX (n, 1));
	for (i = 0; i < n; i++) {
		if ((specs[i]->flags & G_PARAM_READWRITE) != G_PARAM_READWRITE) {
			continue;
		}
		g_value_init (&values[i], specs[i]->value_type);
		gtk_container_child_get_property (GTK_CONTAINER (parent), control, specs[i]->name, &values[i]);
	}

	g_object_ref (control);
	gtk_container_remove (GTK_CONTAINER (parent), control);
	gtk_box_pack_start (GTK_BOX (row), control, gtk_widget_get_hexpand (control), TRUE, 0);
	gtk_container_add (GTK_CONTAINER (parent), row);
	for (i = 0; i < n; i++) {
		if (G_IS_VALUE (&values[i])) {
			gtk_container_child_set_property (GTK_CONTAINER (parent), row, specs[i]->name, &values[i]);
			g_value_unset (&values[i]);
		}
	}
	g_object_unref (control);
	g_free (values);
	g_free (specs);

	g_object_bind_property (control, "visible", row, "visible", G_BINDING_SYNC_CREATE);
	g_object_set_data (G_OBJECT (control), ROW_KEY, row);

	return row;
}

static void
place (GtkWidget *control, GtkWidget *arrow)
{
	GtkWidget *after = trailing_part (control);
	GtkWidget *parent = gtk_widget_get_parent (control);
	GtkPackType pack = GTK_PACK_START;
	gint position = 0;

	if (after == NULL) {
		after = control;
	}
	if (!GTK_IS_BOX (parent) ||
	    gtk_orientable_get_orientation (GTK_ORIENTABLE (parent)) != GTK_ORIENTATION_HORIZONTAL) {
		parent = wrap (control);
	}

	gtk_container_child_get (GTK_CONTAINER (parent), after, "position", &position, "pack-type", &pack, NULL);
	if (pack == GTK_PACK_START) {
		gtk_box_pack_start (GTK_BOX (parent), arrow, FALSE, FALSE, 0);
		gtk_box_reorder_child (GTK_BOX (parent), arrow, position + 1);
	} else {
		/* End-packed children run right to left. */
		gtk_box_pack_end (GTK_BOX (parent), arrow, FALSE, FALSE, 0);
		gtk_box_reorder_child (GTK_BOX (parent), arrow, position);
	}
	g_object_bind_property (control, "visible", arrow, "visible", G_BINDING_SYNC_CREATE);
}

static GtkWidget *
make_arrow (Item *item)
{
	GtkWidget *arrow = gtk_button_new_from_icon_name (REVERT_ICON, GTK_ICON_SIZE_MENU);
	char *label, *name;

	gtk_widget_set_name (arrow, "settings_revert");
	gtk_button_set_always_show_image (GTK_BUTTON (arrow), TRUE);
	gtk_button_set_relief (GTK_BUTTON (arrow), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click (arrow, FALSE);
	gtk_widget_set_valign (arrow, GTK_ALIGN_CENTER);
	gtk_widget_set_tooltip_text (arrow, _("Back to the default."));

	label = item->buttons != NULL ? heading_over (item->anchor) : NULL;
	if (label == NULL) {
		label = label_text (item->buttons != NULL ? item->buttons->pdata[0] : item->anchor);
	}
	if (label != NULL) {
		name = g_strdup_printf (_("Revert %s"), label);
		atk_object_set_name (gtk_widget_get_accessible (arrow), name);
		g_free (name);
		g_free (label);
	}

	item->arrow = arrow;
	g_object_set_data_full (G_OBJECT (arrow), NEMO_SETTINGS_REVERT_ITEM, item, (GDestroyNotify) item_free);

	return arrow;
}

static void
collect (GtkWidget *widget, GPtrArray *found)
{
	GList *children, *l;

	if (g_object_get_data (G_OBJECT (widget), NEMO_CONFIG_BOUND_KEY) != NULL) {
		g_ptr_array_add (found, widget);
		return;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL; l = l->next) {
		collect (l->data, found);
	}
	g_list_free (children);
}

/* The key's own words, where the layout and the code gave the control none. */
static void
add_tooltip (GtkWidget *control, NemoConfigGroup *group, const char *key)
{
	const char *summary = nemo_config_get_summary (group, key);
	char *own = gtk_widget_get_tooltip_markup (control);

	/* A why can have hooked it already, so has-tooltip says nothing. */
	if ((own == NULL || *own == '\0') && summary != NULL) {
		gtk_widget_set_tooltip_text (control, summary);
	}
	g_free (own);
	hook_tooltip (control);
}

void
nemo_settings_revert_setup (GtkWidget *pages)
{
	GPtrArray *controls = g_ptr_array_new ();
	GPtrArray *items = g_ptr_array_new ();
	GHashTable *groups = g_hash_table_new (g_str_hash, g_str_equal);
	guint i;

	collect (pages, controls);

	for (i = 0; i < controls->len; i++) {
		GtkWidget *control = controls->pdata[i];
		NemoConfigGroup *group;
		const char *key;
		Item *item;

		if (!nemo_config_control_key (control, &group, &key)) {
			continue;
		}
		add_tooltip (control, group, key);

		if (GTK_IS_RADIO_BUTTON (control)) {
			const char *full = g_object_get_data (G_OBJECT (control), NEMO_CONFIG_BOUND_KEY);

			item = g_hash_table_lookup (groups, full);
			if (item != NULL) {
				g_ptr_array_add (item->buttons, control);
				item->anchor = control;
				continue;
			}
		}

		item = g_new0 (Item, 1);
		item->anchor = control;
		item->group = group;
		item->key = g_strdup (key);
		if (GTK_IS_RADIO_BUTTON (control)) {
			item->buttons = g_ptr_array_new ();
			g_ptr_array_add (item->buttons, control);
			g_hash_table_insert (groups, g_object_get_data (G_OBJECT (control), NEMO_CONFIG_BOUND_KEY), item);
		}
		g_ptr_array_add (items, item);
	}

	for (i = 0; i < items->len; i++) {
		Item *item = items->pdata[i];
		GtkWidget *arrow = make_arrow (item);
		char *detailed = g_strdup_printf ("changed::%s", item->key);
		guint j;

		place (item->anchor, arrow);
		if (item->buttons != NULL) {
			for (j = 0; j < item->buttons->len; j++) {
				g_object_set_data (G_OBJECT (item->buttons->pdata[j]), ARROW_KEY, arrow);
			}
		} else {
			g_object_set_data (G_OBJECT (item->anchor), ARROW_KEY, arrow);
		}

		g_signal_connect_object (item->group, detailed, G_CALLBACK (key_changed), arrow, G_CONNECT_SWAPPED);
		g_signal_connect (arrow, "clicked", G_CALLBACK (arrow_clicked), item);
		g_free (detailed);

		update_arrow (arrow);
	}

	g_hash_table_destroy (groups);
	g_ptr_array_free (items, TRUE);
	g_ptr_array_free (controls, TRUE);
}
