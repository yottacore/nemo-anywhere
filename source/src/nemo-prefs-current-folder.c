/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-prefs-current-folder.c - the Default and Current tabs on Views.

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
#include "nemo-prefs-current-folder.h"

#include <string.h>
#include <glib/gi18n.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-folder-settings.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-metadata.h>
#include <libnemo-private/nemo-tab-list.h>

#include "nemo-settings-revert.h"
#include "nemo-window.h"
#include "nemo-window-slot.h"

enum {
	FIELD_VIEW,
	FIELD_ARRANGE,
	FIELD_REVERSE,
	FIELD_FOLDERS_FIRST,
	FIELD_FAVORITES_FIRST,
	FIELD_ICON_ZOOM,
	FIELD_ICON_IMAGE_ZOOM,
	FIELD_LABELS_BESIDE,
	FIELD_COMPACT_ZOOM,
	FIELD_SAME_WIDTH,
	FIELD_LIST_ZOOM,
	FIELD_EXPANDERS,
	N_FIELDS
};

#define ALL_FIELDS ((1u << N_FIELDS) - 1)

typedef enum { KIND_VIEW, KIND_ARRANGE, KIND_REVERSE, KIND_SIZE, KIND_CHECK } FieldKind;

/* One row per field. group points at the global, since the groups are made at startup. */
static const struct {
	const char       *widget;	/* on the Default tab; the Current tab's ends in "_current" */
	FieldKind         kind;
	NemoConfigGroup **group;
	const char       *preference;
	const char       *folder_key;
} fields[N_FIELDS] = {
	[FIELD_VIEW] = { "default_view_combobox", KIND_VIEW, &nemo_preferences, NEMO_PREFERENCES_DEFAULT_FOLDER_VIEWER, NEMO_METADATA_KEY_DEFAULT_VIEW },
	[FIELD_ARRANGE] = { "sort_order_combobox", KIND_ARRANGE, &nemo_preferences, NEMO_PREFERENCES_DEFAULT_SORT_ORDER, NULL },
	[FIELD_REVERSE] = { "reverse_sort_checkbox", KIND_REVERSE, &nemo_preferences, NEMO_PREFERENCES_DEFAULT_SORT_IN_REVERSE_ORDER, NULL },
	[FIELD_FOLDERS_FIRST] = { "sort_folders_first_checkbutton", KIND_CHECK, &nemo_preferences, NEMO_PREFERENCES_SORT_DIRECTORIES_FIRST, NEMO_METADATA_KEY_SORT_DIRECTORIES_FIRST },
	[FIELD_FAVORITES_FIRST] = { "sort_favorites_first_checkbutton", KIND_CHECK, &nemo_preferences, NEMO_PREFERENCES_SORT_FAVORITES_FIRST, NEMO_METADATA_KEY_SORT_FAVORITES_FIRST },
	[FIELD_ICON_ZOOM] = { "icon_view_size_spinbutton", KIND_SIZE, &nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_DEFAULT_ICON_SIZE, NEMO_METADATA_KEY_ICON_VIEW_ZOOM_LEVEL },
	[FIELD_ICON_IMAGE_ZOOM] = { "icon_view_image_size_spinbutton", KIND_SIZE, &nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_DEFAULT_IMAGE_ICON_SIZE, NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL },
	[FIELD_LABELS_BESIDE] = { "labels_beside_icons_checkbutton", KIND_CHECK, &nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_LABELS_BESIDE_ICONS, NEMO_METADATA_KEY_ICON_VIEW_LABELS_BESIDE_ICONS },
	[FIELD_COMPACT_ZOOM] = { "compact_view_size_spinbutton", KIND_SIZE, &nemo_compact_view_preferences, NEMO_PREFERENCES_COMPACT_VIEW_DEFAULT_ICON_SIZE, NEMO_METADATA_KEY_COMPACT_VIEW_ZOOM_LEVEL },
	[FIELD_SAME_WIDTH] = { "all_columns_same_width_checkbutton", KIND_CHECK, &nemo_compact_view_preferences, NEMO_PREFERENCES_COMPACT_VIEW_ALL_COLUMNS_SAME_WIDTH, NEMO_METADATA_KEY_COMPACT_VIEW_ALL_COLUMNS_SAME_WIDTH },
	[FIELD_LIST_ZOOM] = { "list_view_size_spinbutton", KIND_SIZE, &nemo_list_view_preferences, NEMO_PREFERENCES_LIST_VIEW_DEFAULT_ICON_SIZE, NEMO_METADATA_KEY_LIST_VIEW_ZOOM_LEVEL },
	[FIELD_EXPANDERS] = { "list_view_show_expanders_checkbutton", KIND_CHECK, &nemo_list_view_preferences, NEMO_PREFERENCES_LIST_VIEW_ENABLE_EXPANSION, NEMO_METADATA_KEY_LIST_VIEW_ENABLE_EXPANSION },
};

/* Same order as the view combo's rows. */
/* The rows of the shared view dropdown, in View menu order */
static const char * const view_iids[] = {
	NEMO_LIST_VIEW_IID,
	NEMO_COMPACT_VIEW_IID,
	NEMO_ICON_VIEW_IID,
	NEMO_IMAGE_VIEW_IID,
};

/* One row of "Arrange items" as the setting names it and as a folder keeps
 * it, which is a list column whatever the view. */
static const struct {
	const char *preference;
	const char *list_view;
} arrange_rows[] = {
	{ "name", "name" },
	{ "size", "size" },
	{ "type", "type" },
	{ "detailed_type", "detailed_type" },
	{ "mtime", "date_modified" },
	{ "atime", "date_accessed" },
	{ "trash-time", "trashed_on" },
};

typedef struct {
	GtkWidget      *dialog;
	GtkWidget      *views_stack;
	GtkWidget      *current_page;
	GtkWidget      *current_tab_label;
	GtkWidget      *path_label;
	GtkWidget      *copy_to_current_button;
	GtkWidget      *copy_to_default_button;
	GtkWidget      *forget_button;
	GtkWidget      *defaults[N_FIELDS];
	GtkWidget      *current[N_FIELDS];
	GtkApplication *app;
	gulong          active_window_id;
	NemoWindow     *window;
	gulong          loading_id;
	NemoFile       *folder;
	gboolean        syncing;
	char           *why_off;
} CurrentTab;

static gboolean
remembering (void)
{
	return nemo_global_preferences_get_remember_folder_settings ();
}

static int
view_index (const char *iid, int fallback)
{
	guint i;

	for (i = 0; iid != NULL && i < G_N_ELEMENTS (view_iids); i++) {
		if (strcmp (view_iids[i], iid) == 0) {
			return i;
		}
	}

	return fallback;
}

static int
default_view_index (void)
{
	char *iid;
	int index;

	iid = nemo_global_preferences_get_default_folder_viewer_preference_as_iid ();
	index = view_index (iid, 0);
	g_free (iid);

	return index;
}

static int
default_arrange_index (void)
{
	char *name;
	guint i;
	int index = 0;

	name = nemo_config_get_string (nemo_preferences, NEMO_PREFERENCES_DEFAULT_SORT_ORDER);
	for (i = 0; name != NULL && i < G_N_ELEMENTS (arrange_rows); i++) {
		if (strcmp (arrange_rows[i].preference, name) == 0) {
			index = i;
		}
	}
	g_free (name);

	return index;
}

/* A size is stored as pixels and shown as a percent of the standard size. */
static int
size_percent (gint size)
{
	if (nemo_icon_size_is_legacy_level (size)) {
		size = nemo_icon_size_from_legacy_level (size);	/* saved before sizes were pixels */
	}

	return nemo_icon_size_percent (size);
}

/* the preference a field falls back to, as a spin box value, a combo row, or a check state */
static int
field_default (int field)
{
	switch (fields[field].kind) {
	case KIND_VIEW:
		return default_view_index ();
	case KIND_ARRANGE:
		return default_arrange_index ();
	case KIND_SIZE:
		return nemo_config_get_int (*fields[field].group, fields[field].preference);
	case KIND_REVERSE:
	case KIND_CHECK:
	default:
		return nemo_config_get_boolean (*fields[field].group, fields[field].preference);
	}
}

static int
widget_value (GtkWidget *widget)
{
	if (GTK_IS_SPIN_BUTTON (widget)) {
		return gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (widget));
	}

	if (GTK_IS_COMBO_BOX (widget)) {
		return gtk_combo_box_get_active (GTK_COMBO_BOX (widget));
	}

	return gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (widget));
}

static const char *
change_signal (GtkWidget *widget)
{
	if (GTK_IS_SPIN_BUTTON (widget)) {
		return "value-changed";
	}

	return GTK_IS_COMBO_BOX (widget) ? "changed" : "toggled";
}

static void
set_widget_value (GtkWidget *widget, int value)
{
	if (GTK_IS_SPIN_BUTTON (widget)) {
		gtk_spin_button_set_value (GTK_SPIN_BUTTON (widget), (gdouble) value);
	} else if (GTK_IS_COMBO_BOX (widget)) {
		gtk_combo_box_set_active (GTK_COMBO_BOX (widget), value);
	} else {
		gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (widget), value);
	}
}

static int
folder_value (CurrentTab *tab, int field)
{
	int fallback = field_default (field);
	char *value;
	int result;
	guint i;

	switch (fields[field].kind) {
	case KIND_VIEW:
		value = nemo_folder_settings_get (tab->folder, fields[field].folder_key, NULL);
		result = view_index (value, fallback);
		g_free (value);
		return result;

	case KIND_ARRANGE:
		result = fallback;
		value = nemo_folder_settings_get_sort_column (tab->folder);
		for (i = 0; value != NULL && i < G_N_ELEMENTS (arrange_rows); i++) {
			if (g_strcmp0 (arrange_rows[i].list_view, value) == 0) {
				result = i;
			}
		}
		g_free (value);
		return result;

	case KIND_REVERSE:
		return nemo_folder_settings_get_sort_reversed (tab->folder, fallback);

	case KIND_SIZE:
		return size_percent (nemo_folder_settings_get_int (tab->folder, fields[field].folder_key, nemo_icon_size_from_percent (fallback)));

	case KIND_CHECK:
	default:
		return nemo_folder_settings_get_boolean (tab->folder, fields[field].folder_key, fallback);
	}
}

static void
update_buttons (CurrentTab *tab)
{
	gboolean usable = remembering () && tab->folder != NULL;

	gtk_widget_set_sensitive (tab->copy_to_current_button, usable);
	gtk_widget_set_sensitive (tab->copy_to_default_button, usable);
	gtk_widget_set_sensitive (tab->forget_button, usable && nemo_folder_settings_has_own (tab->folder));
	/* While it's grayed with the page, the page says why. */
	nemo_settings_revert_set_why (tab->forget_button, usable ? _("This folder has no settings of its own.") : NULL);
}

/* Why the tab is grayed, or NULL. */
static const char *
why_grayed (CurrentTab *tab)
{
	if (!remembering ()) {
		return tab->why_off;
	}
	return tab->folder == NULL ? _("No folder window is open.") : NULL;
}

static void
refresh (CurrentTab *tab)
{
	int field;

	if (tab->folder != NULL) {
		GFile *location = nemo_file_get_location (tab->folder);
		char *shown = g_file_get_parse_name (location);

		gtk_label_set_text (GTK_LABEL (tab->path_label), shown);
		g_free (shown);
		g_object_unref (location);
	} else {
		gtk_label_set_text (GTK_LABEL (tab->path_label), "");
	}

	/* The tab still opens with remembering off, so the controls show what is
	   turned off rather than a blank pane. */
	if (tab->current_tab_label != NULL) {
		gtk_widget_set_sensitive (tab->current_tab_label, remembering ());
		nemo_settings_revert_set_why (tab->current_tab_label, tab->why_off);
	}
	gtk_widget_set_sensitive (tab->current_page, remembering () && tab->folder != NULL);
	nemo_settings_revert_set_why (tab->current_page, why_grayed (tab));

	tab->syncing = TRUE;
	for (field = 0; field < N_FIELDS; field++) {
		set_widget_value (tab->current[field], folder_value (tab, field));
	}
	tab->syncing = FALSE;

	update_buttons (tab);
}

/* Shows a change right away in the window it was made for. */
static void
apply_to_window (CurrentTab *tab)
{
	NemoWindowSlot *slot;
	GFile *shown, *location;

	if (tab->window == NULL || tab->folder == NULL) {
		return;
	}

	slot = nemo_window_get_active_slot (tab->window);
	if (slot == NULL || (shown = nemo_window_slot_get_location (slot)) == NULL) {
		return;
	}

	location = nemo_file_get_location (tab->folder);
	if (g_file_equal (shown, location)) {
		nemo_window_slot_force_reload (slot);
	}
	g_object_unref (location);
	g_object_unref (shown);
}

static void
save_fields (CurrentTab *tab, guint changed)
{
	int field;

	if (tab->folder == NULL || !remembering ()) {
		return;
	}

	nemo_folder_settings_adopt (tab->folder);

	for (field = 0; field < N_FIELDS; field++) {
		int value, fallback;

		if ((changed & (1u << field)) == 0) {
			continue;
		}

		value = widget_value (tab->current[field]);
		fallback = field_default (field);
		if (value < 0) {
			continue;
		}

		switch (fields[field].kind) {
		case KIND_VIEW:
			nemo_folder_settings_set (tab->folder, fields[field].folder_key, view_iids[fallback], view_iids[value]);
			break;

		case KIND_ARRANGE:
			nemo_folder_settings_set_sort_column (tab->folder, arrange_rows[value].list_view);
			break;

		case KIND_REVERSE:
			nemo_folder_settings_set_sort_reversed (tab->folder, value);
			break;

		case KIND_SIZE:
			nemo_folder_settings_set_int (tab->folder, fields[field].folder_key, nemo_icon_size_from_percent (fallback), nemo_icon_size_from_percent (value));
			break;

		case KIND_CHECK:
		default:
			nemo_folder_settings_set_boolean (tab->folder, fields[field].folder_key, fallback, value);
			break;
		}
	}

	apply_to_window (tab);
	update_buttons (tab);
}

static void
current_field_changed (GtkWidget *widget, CurrentTab *tab)
{
	int field;

	if (tab->syncing) {
		return;
	}

	for (field = 0; field < N_FIELDS; field++) {
		if (tab->current[field] == widget) {
			save_fields (tab, 1u << field);
		}
	}
}

/* the Default widgets are bound to the preferences, so writing them is enough */
static void
copy_to_default_clicked (G_GNUC_UNUSED GtkButton *button, CurrentTab *tab)
{
	int field;

	for (field = 0; field < N_FIELDS; field++) {
		set_widget_value (tab->defaults[field], widget_value (tab->current[field]));
	}
}

static void
copy_to_current_clicked (G_GNUC_UNUSED GtkButton *button, CurrentTab *tab)
{
	int field;

	tab->syncing = TRUE;
	for (field = 0; field < N_FIELDS; field++) {
		set_widget_value (tab->current[field], widget_value (tab->defaults[field]));
	}
	tab->syncing = FALSE;

	save_fields (tab, ALL_FIELDS);
	refresh (tab);
}

static void
forget_clicked (G_GNUC_UNUSED GtkButton *button, CurrentTab *tab)
{
	nemo_folder_settings_forget (tab->folder);
	apply_to_window (tab);
	refresh (tab);
}

static void
set_folder_uri (CurrentTab *tab, const char *uri)
{
	g_clear_pointer (&tab->folder, nemo_file_unref);
	if (uri != NULL) {
		tab->folder = nemo_file_get_by_uri (uri);
	}
	refresh (tab);
}

static void
loading_uri (G_GNUC_UNUSED NemoWindow *window, const char *uri, CurrentTab *tab)
{
	set_folder_uri (tab, uri);
}

static void
follow_window (CurrentTab *tab, NemoWindow *window)
{
	NemoWindowSlot *slot;
	char *uri = NULL;

	if (window == tab->window) {
		return;
	}

	if (tab->window != NULL) {
		g_signal_handler_disconnect (tab->window, tab->loading_id);
		g_object_remove_weak_pointer (G_OBJECT (tab->window), (gpointer *) &tab->window);
	}

	tab->window = window;
	tab->loading_id = 0;
	if (window == NULL) {
		return;
	}

	g_object_add_weak_pointer (G_OBJECT (window), (gpointer *) &tab->window);
	tab->loading_id = g_signal_connect (window, "loading_uri", G_CALLBACK (loading_uri), tab);

	slot = nemo_window_get_active_slot (window);
	if (slot != NULL) {
		uri = nemo_window_slot_get_location_uri (slot);
	}
	set_folder_uri (tab, uri);
	g_free (uri);
}

static void
active_window_changed (GtkApplication *app, G_GNUC_UNUSED GParamSpec *pspec, CurrentTab *tab)
{
	GtkWindow *window = gtk_application_get_active_window (app);

	if (NEMO_IS_WINDOW (window)) {
		follow_window (tab, NEMO_WINDOW (window));
	}
}

static void
page_switched (G_GNUC_UNUSED GObject *stack, G_GNUC_UNUSED GParamSpec *pspec, CurrentTab *tab)
{
	refresh (tab);
}

/* The folder's settings can change behind the dialog, from the view itself. */
static void
dialog_activated (GtkWindow *dialog, G_GNUC_UNUSED GParamSpec *pspec, CurrentTab *tab)
{
	if (gtk_window_is_active (dialog)) {
		refresh (tab);
	}
}

static void
preference_changed (CurrentTab *tab)
{
	refresh (tab);
}

static void
dialog_destroyed (G_GNUC_UNUSED GtkWidget *dialog, CurrentTab *tab)
{
	follow_window (tab, NULL);
	if (tab->app != NULL) {
		g_signal_handler_disconnect (tab->app, tab->active_window_id);
		g_object_unref (tab->app);
	}
	g_signal_handlers_disconnect_by_data (nemo_preferences, tab);
	/* The stack picks another page as its pages go, after this. */
	g_signal_handlers_disconnect_by_data (tab->views_stack, tab);
	g_clear_pointer (&tab->folder, nemo_file_unref);
	g_free (tab->why_off);
	g_free (tab);
}

void
nemo_prefs_current_folder_setup (GtkBuilder *builder,
				 GtkWidget  *dialog,
				 GtkWindow  *parent)
{
	CurrentTab *tab;
	char *label;
	int field;

	tab = g_new0 (CurrentTab, 1);
	tab->dialog = dialog;
	tab->views_stack = GTK_WIDGET (gtk_builder_get_object (builder, "views_stack"));
	tab->current_page = GTK_WIDGET (gtk_builder_get_object (builder, "views_current_page"));
	tab->current_tab_label = nemo_tab_list_get_label (NEMO_TAB_LIST (gtk_builder_get_object (builder, "page_sidebar")),
							  tab->current_page);
	tab->path_label = GTK_WIDGET (gtk_builder_get_object (builder, "current_folder_path_label"));
	tab->copy_to_current_button = GTK_WIDGET (gtk_builder_get_object (builder, "copy_to_current_button"));
	tab->copy_to_default_button = GTK_WIDGET (gtk_builder_get_object (builder, "copy_to_default_button"));
	tab->forget_button = GTK_WIDGET (gtk_builder_get_object (builder, "forget_folder_settings_button"));
	label = nemo_settings_revert_label_of (GTK_WIDGET (gtk_builder_get_object (builder, "remember_folder_settings_checkbutton")));
	tab->why_off = g_strdup_printf (_("Turn on %s to use this."), label != NULL ? label : "");
	g_free (label);

	for (field = 0; field < N_FIELDS; field++) {
		char *name = g_strconcat (fields[field].widget, "_current", NULL);

		tab->defaults[field] = GTK_WIDGET (gtk_builder_get_object (builder, fields[field].widget));
		tab->current[field] = GTK_WIDGET (gtk_builder_get_object (builder, name));
		g_free (name);

		g_signal_connect (tab->current[field], change_signal (tab->current[field]),
				  G_CALLBACK (current_field_changed), tab);
	}

	g_signal_connect (tab->copy_to_current_button, "clicked", G_CALLBACK (copy_to_current_clicked), tab);
	g_signal_connect (tab->copy_to_default_button, "clicked", G_CALLBACK (copy_to_default_clicked), tab);
	g_signal_connect (tab->forget_button, "clicked", G_CALLBACK (forget_clicked), tab);
	g_signal_connect (tab->views_stack, "notify::visible-child", G_CALLBACK (page_switched), tab);
	g_signal_connect (dialog, "notify::is-active", G_CALLBACK (dialog_activated), tab);
	g_signal_connect (dialog, "destroy", G_CALLBACK (dialog_destroyed), tab);

	g_signal_connect_swapped (nemo_preferences, "changed::" NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS,
				  G_CALLBACK (preference_changed), tab);
	g_signal_connect_swapped (nemo_preferences, "changed::" NEMO_PREFERENCES_INHERIT_VIEW_SETTINGS,
				  G_CALLBACK (preference_changed), tab);

	if (parent != NULL && gtk_window_get_application (parent) != NULL) {
		tab->app = g_object_ref (gtk_window_get_application (parent));
		tab->active_window_id = g_signal_connect (tab->app, "notify::active-window",
							  G_CALLBACK (active_window_changed), tab);
	}

	follow_window (tab, NEMO_IS_WINDOW (parent) ? NEMO_WINDOW (parent) : NULL);
	refresh (tab);
}
