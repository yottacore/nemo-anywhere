/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-prefs-current.c - the Current tab on the Views page.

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

/* With per-folder settings off the Current tab still opens, and shows its
 * controls grayed out, so it is plain what is turned off. Its label is grayed
 * too. Turning the setting off while the tab is up leaves it up, grayed. The
 * tips of the grayed label and page say why.
 * Built from the real dialog resource, with no window to follow. Then again with a stand-in window, for what each field shows and saves. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-folder-settings.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-icon-info.h>
#include <libnemo-private/nemo-metadata.h>
#include <libnemo-private/nemo-tab-list.h>

#include "nemo-prefs-current-folder.h"
#include "nemo-settings-revert.h"
#include "nemo-window.h"
#include "nemo-window-slot.h"

#include "test-scratch.h"
#include "test-check.h"

/* Stands in for the folder window. The tab takes its folder from loading_uri, so no slot is needed. */
typedef struct {
	GtkApplicationWindow parent;
} FakeWindow;

typedef struct {
	GtkApplicationWindowClass parent_class;
} FakeWindowClass;

GType fake_window_get_type (void);

G_DEFINE_TYPE (FakeWindow, fake_window, GTK_TYPE_APPLICATION_WINDOW)

static void
fake_window_class_init (FakeWindowClass *klass)
{
	g_signal_new ("loading_uri", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
fake_window_init (G_GNUC_UNUSED FakeWindow *window)
{
}

GType
nemo_window_get_type (void)
{
	return fake_window_get_type ();
}

/* Returns: (transfer none) */
NemoWindowSlot *
nemo_window_get_active_slot (G_GNUC_UNUSED NemoWindow *window)
{
	return NULL;
}

/* Returns: (transfer full) */
GFile *
nemo_window_slot_get_location (G_GNUC_UNUSED NemoWindowSlot *slot)
{
	return NULL;
}

/* Returns: (transfer full) */
char *
nemo_window_slot_get_location_uri (G_GNUC_UNUSED NemoWindowSlot *slot)
{
	return NULL;
}

void
nemo_window_slot_force_reload (G_GNUC_UNUSED NemoWindowSlot *slot)
{
}

static void
set_remembering (gboolean on)
{
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS, on);
}

#define REMEMBER_WHY "Turn on Remember per-folder settings to use this."

/* The tip starts with why, or has no why at all for NULL. */
static gboolean
tip_starts (GtkWidget *widget, const char *why)
{
	char *tip = nemo_settings_revert_tooltip (widget);
	gboolean ok = why != NULL
		? tip != NULL && g_str_has_prefix (tip, why)
		: tip == NULL || (strstr (tip, REMEMBER_WHY) == NULL && strstr (tip, "No folder window") == NULL);

	if (!ok) {
		g_print ("FAIL: %s's tip is \"%s\"\n", gtk_buildable_get_name (GTK_BUILDABLE (widget)), tip != NULL ? tip : "");
	}
	g_free (tip);

	return ok;
}

typedef struct {
	const char *widget;
	const char *folder_key;
	NemoConfigGroup **group;
	const char *preference;
} Field;

/* The boxes, then the sizes. */
static const Field boxes[] = {
	{ "reverse_sort_checkbox", NEMO_METADATA_KEY_LIST_VIEW_SORT_REVERSED, &nemo_preferences, NEMO_PREFERENCES_DEFAULT_SORT_IN_REVERSE_ORDER },
	{ "sort_folders_first_checkbutton", NEMO_METADATA_KEY_SORT_DIRECTORIES_FIRST, &nemo_preferences, NEMO_PREFERENCES_SORT_DIRECTORIES_FIRST },
	{ "sort_favorites_first_checkbutton", NEMO_METADATA_KEY_SORT_FAVORITES_FIRST, &nemo_preferences, NEMO_PREFERENCES_SORT_FAVORITES_FIRST },
	{ "labels_beside_icons_checkbutton", NEMO_METADATA_KEY_ICON_VIEW_LABELS_BESIDE_ICONS, &nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_LABELS_BESIDE_ICONS },
	{ "all_columns_same_width_checkbutton", NEMO_METADATA_KEY_COMPACT_VIEW_ALL_COLUMNS_SAME_WIDTH, &nemo_compact_view_preferences, NEMO_PREFERENCES_COMPACT_VIEW_ALL_COLUMNS_SAME_WIDTH },
	{ "list_view_show_expanders_checkbutton", NEMO_METADATA_KEY_LIST_VIEW_ENABLE_EXPANSION, &nemo_list_view_preferences, NEMO_PREFERENCES_LIST_VIEW_ENABLE_EXPANSION },
};

static const Field sizes[] = {
	{ "icon_view_size_spinbutton", NEMO_METADATA_KEY_ICON_VIEW_ZOOM_LEVEL, &nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_DEFAULT_ICON_SIZE },
	{ "icon_view_image_size_spinbutton", NEMO_METADATA_KEY_ICON_VIEW_IMAGE_ZOOM_LEVEL, &nemo_icon_view_preferences, NEMO_PREFERENCES_ICON_VIEW_DEFAULT_IMAGE_ICON_SIZE },
	{ "compact_view_size_spinbutton", NEMO_METADATA_KEY_COMPACT_VIEW_ZOOM_LEVEL, &nemo_compact_view_preferences, NEMO_PREFERENCES_COMPACT_VIEW_DEFAULT_ICON_SIZE },
	{ "list_view_size_spinbutton", NEMO_METADATA_KEY_LIST_VIEW_ZOOM_LEVEL, &nemo_list_view_preferences, NEMO_PREFERENCES_LIST_VIEW_DEFAULT_ICON_SIZE },
};

/* NULL, and a failure, when it won't load. */
static GtkBuilder *
load_dialog (void)
{
	GtkBuilder *builder = gtk_builder_new ();
	GError *error = NULL;

	if (!gtk_builder_add_from_resource (builder, "/org/nemo/nemo-file-management-properties.glade", &error)) {
		g_printerr ("FAIL cannot load the dialog: %s\n", error->message);
		failures++;
		g_clear_error (&error);
		g_clear_object (&builder);
	}

	return builder;
}

static GtkWidget *
built (GtkBuilder *builder, const char *id, gboolean current)
{
	char *name = g_strconcat (id, current ? "_current" : "", NULL);
	GtkWidget *widget = GTK_WIDGET (gtk_builder_get_object (builder, name));

	g_free (name);
	return widget;
}

/* The tab reads everything again when a page is picked. */
static void
look_again (GtkBuilder *builder)
{
	GtkStack *views = GTK_STACK (gtk_builder_get_object (builder, "views_stack"));

	gtk_stack_set_visible_child (views, GTK_WIDGET (gtk_builder_get_object (builder, "views_default_page")));
	gtk_stack_set_visible_child (views, GTK_WIDGET (gtk_builder_get_object (builder, "views_current_page")));
}

/* The folder's own value under key is want, or it has none for NULL. */
static gboolean
kept (NemoFile *folder, const char *key, const char *want)
{
	char *value = nemo_folder_settings_get (folder, key, NULL);
	gboolean same = g_strcmp0 (value, want) == 0;

	if (!same) {
		g_printerr ("  %s is %s, wanted %s\n", key, value != NULL ? value : "(none)", want != NULL ? want : "(none)");
	}
	g_free (value);

	return same;
}

static void
forget (GtkBuilder *builder, NemoFile *folder)
{
	gtk_button_clicked (GTK_BUTTON (gtk_builder_get_object (builder, "forget_folder_settings_button")));
	check (!nemo_folder_settings_has_own (folder));
}

typedef struct {
	GtkBuilder *builder;
	NemoFile   *folder;
	char       *uri;
} Tab;

/* On the Current tab, or on Default when current is FALSE. The same for the 2 below. */
static gboolean
box_is (const Tab *tab, const char *id, gboolean current, gboolean on)
{
	return gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (built (tab->builder, id, current))) == on;
}

static gboolean
size_is (const Tab *tab, const char *id, gboolean current, int percent)
{
	return gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (built (tab->builder, id, current))) == percent;
}

static gboolean
combo_is (const Tab *tab, const char *id, gboolean current, int row)
{
	return gtk_combo_box_get_active (GTK_COMBO_BOX (built (tab->builder, id, current))) == row;
}

static void
check_boxes (const Tab *tab)
{
	guint i;
	int on;

	for (i = 0; i < G_N_ELEMENTS (boxes); i++) {
		const char *id = boxes[i].widget;

		for (on = 0; on <= 1; on++) {
			g_print ("%s, default %d\n", id, on);
			nemo_config_set_boolean (*boxes[i].group, boxes[i].preference, on);
			look_again (tab->builder);
			check (box_is (tab, id, TRUE, on));
			gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (built (tab->builder, id, TRUE)), !on);
			check (kept (tab->folder, boxes[i].folder_key, on ? "false" : "true"));
			look_again (tab->builder);
			check (box_is (tab, id, TRUE, !on));
			forget (tab->builder, tab->folder);
			check (box_is (tab, id, TRUE, on));
		}
		nemo_config_reset (*boxes[i].group, boxes[i].preference);
	}
}

static void
check_sizes (const Tab *tab)
{
	g_autofree char *want = g_strdup_printf ("%d", nemo_icon_size_from_percent (200));
	guint i;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		const char *id = sizes[i].widget;

		g_print ("%s\n", id);
		nemo_config_set_int (*sizes[i].group, sizes[i].preference, 150);
		look_again (tab->builder);
		check (size_is (tab, id, TRUE, 150));
		gtk_spin_button_set_value (GTK_SPIN_BUTTON (built (tab->builder, id, TRUE)), 200);
		check (kept (tab->folder, sizes[i].folder_key, want));
		look_again (tab->builder);
		check (size_is (tab, id, TRUE, 200));
		forget (tab->builder, tab->folder);
		check (size_is (tab, id, TRUE, 150));
		nemo_config_reset (*sizes[i].group, sizes[i].preference);
	}
}

/* value is the preference's, shown as row. Picking other_row keeps want under folder_key. */
static void
check_combo (const Tab *tab, const char *id, const char *preference, const char *value, int row, int other_row, const char *folder_key, const char *want)
{
	nemo_config_set_string (nemo_preferences, preference, value);
	look_again (tab->builder);
	check (combo_is (tab, id, TRUE, row));
	gtk_combo_box_set_active (GTK_COMBO_BOX (built (tab->builder, id, TRUE)), other_row);
	check (kept (tab->folder, folder_key, want));
	look_again (tab->builder);
	check (combo_is (tab, id, TRUE, other_row));
	forget (tab->builder, tab->folder);
	check (combo_is (tab, id, TRUE, row));
}

/* Copy to current keeps every field, and copy to default sets the other tab's controls. */
static void
check_copies (const Tab *tab)
{
	GtkBuilder *builder = tab->builder;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (boxes); i++) {
		gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (built (builder, boxes[i].widget, FALSE)), !nemo_config_get_boolean (*boxes[i].group, boxes[i].preference));
	}
	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		gtk_spin_button_set_value (GTK_SPIN_BUTTON (built (builder, sizes[i].widget, FALSE)), 250);
	}
	gtk_combo_box_set_active (GTK_COMBO_BOX (built (builder, "default_view_combobox", FALSE)), 2);
	gtk_combo_box_set_active (GTK_COMBO_BOX (built (builder, "sort_order_combobox", FALSE)), 4);
	gtk_button_clicked (GTK_BUTTON (gtk_builder_get_object (builder, "copy_to_current_button")));
	look_again (builder);
	for (i = 0; i < G_N_ELEMENTS (boxes); i++) {
		gboolean on = nemo_config_get_boolean (*boxes[i].group, boxes[i].preference);

		check (kept (tab->folder, boxes[i].folder_key, on ? "false" : "true"));
		check (box_is (tab, boxes[i].widget, TRUE, !on));
	}
	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		check (size_is (tab, sizes[i].widget, TRUE, 250));
	}
	check (combo_is (tab, "default_view_combobox", TRUE, 2));
	check (combo_is (tab, "sort_order_combobox", TRUE, 4));

	gtk_spin_button_set_value (GTK_SPIN_BUTTON (built (builder, "list_view_size_spinbutton", TRUE)), 300);
	gtk_combo_box_set_active (GTK_COMBO_BOX (built (builder, "default_view_combobox", TRUE)), 0);
	gtk_button_clicked (GTK_BUTTON (gtk_builder_get_object (builder, "copy_to_default_button")));
	check (size_is (tab, "list_view_size_spinbutton", FALSE, 300));
	check (combo_is (tab, "default_view_combobox", FALSE, 0));
}

/* Each field shows its preference while the folder has no settings, and a change to it is kept under the folder's own key. */
static void
check_fields (const char *folder_path)
{
	Tab tab = { load_dialog (), NULL, NULL };
	GtkWidget *dialog, *window;

	if (tab.builder == NULL) {
		return;
	}
	set_remembering (TRUE);
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_INHERIT_VIEW_SETTINGS, FALSE);

	tab.uri = g_filename_to_uri (folder_path, NULL, NULL);
	tab.folder = nemo_file_get_by_uri (tab.uri);
	dialog = GTK_WIDGET (gtk_builder_get_object (tab.builder, "file_management_dialog"));
	window = g_object_new (fake_window_get_type (), NULL);
	nemo_prefs_current_folder_setup (tab.builder, dialog, GTK_WINDOW (window));
	g_signal_emit_by_name (window, "loading_uri", tab.uri);
	check (gtk_widget_get_sensitive (GTK_WIDGET (gtk_builder_get_object (tab.builder, "views_current_page"))));

	check_boxes (&tab);
	check_sizes (&tab);
	check_combo (&tab, "default_view_combobox", NEMO_PREFERENCES_DEFAULT_FOLDER_VIEWER, "compact-view", 1, 2, NEMO_METADATA_KEY_DEFAULT_VIEW, NEMO_ICON_VIEW_IID);
	check_combo (&tab, "sort_order_combobox", NEMO_PREFERENCES_DEFAULT_SORT_ORDER, "size", 1, 4, NEMO_METADATA_KEY_LIST_VIEW_SORT_COLUMN, "date_modified");
	check_copies (&tab);

	gtk_widget_destroy (dialog);
	gtk_widget_destroy (window);
	g_object_unref (tab.builder);
	nemo_file_unref (tab.folder);
	g_free (tab.uri);
}

/* With the setting off, and with no window to follow. */
static void
check_grayed (void)
{
	GtkBuilder *builder = load_dialog ();
	GtkWidget *dialog, *current_page, *default_page, *current_tab;
	GtkStack *views;

	if (builder == NULL) {
		return;
	}
	dialog = GTK_WIDGET (gtk_builder_get_object (builder, "file_management_dialog"));
	/* Default and Current were tabs on top until 2026101009150769 made
	   them sub-tabs in the list, so the switches below go through the
	   stack and the tab is the row's label. */
	views = GTK_STACK (gtk_builder_get_object (builder, "views_stack"));
	current_page = GTK_WIDGET (gtk_builder_get_object (builder, "views_current_page"));
	default_page = GTK_WIDGET (gtk_builder_get_object (builder, "views_default_page"));
	current_tab = nemo_tab_list_get_label (NEMO_TAB_LIST (gtk_builder_get_object (builder, "page_sidebar")),
					       current_page);
	check (views != NULL && default_page != NULL && current_page != NULL && current_tab != NULL);
	check (current_tab != NULL && g_strcmp0 (gtk_label_get_text (GTK_LABEL (current_tab)), "Current") == 0);

	set_remembering (FALSE);
	nemo_prefs_current_folder_setup (builder, dialog, NULL);

	/* Off: the tab is grayed, and it opens on grayed controls. It used to
	   refuse the switch and leave Default up, back when it opened on a blank
	   pane; 2026101009150768 went back to opening it.
	check (gtk_notebook_get_current_page (notebook) == 0); */
	check (!gtk_widget_get_sensitive (current_tab));
	check (tip_starts (current_tab, REMEMBER_WHY));
	gtk_stack_set_visible_child (views, current_page);
	check (gtk_stack_get_visible_child (views) == current_page);
	check (gtk_widget_get_visible (current_page));
	check (!gtk_widget_is_sensitive (current_page));
	check (tip_starts (current_page, REMEMBER_WHY));
	check (tip_starts (GTK_WIDGET (gtk_builder_get_object (builder, "forget_folder_settings_button")), REMEMBER_WHY));
	/* The switch that turns it back on stays live above it. */
	check (gtk_widget_is_sensitive (GTK_WIDGET (gtk_builder_get_object (builder, "remember_folder_settings_checkbutton"))));
	gtk_stack_set_visible_child (views, default_page);

	/* On: the tab opens. With no folder window to follow, its page stays
	   grayed, for that reason. */
	set_remembering (TRUE);
	check (gtk_widget_get_sensitive (current_tab));
	check (tip_starts (current_tab, NULL));
	check (!gtk_widget_is_sensitive (current_page));
	check (tip_starts (current_page, "No folder window is open."));
	gtk_stack_set_visible_child (views, current_page);
	check (gtk_stack_get_visible_child (views) == current_page);

	/* Turned off while it is up, it stays up and grays out. Default used to
	   come back here, for the same reason as above.
	check (gtk_notebook_get_current_page (notebook) == 0); */
	set_remembering (FALSE);
	check (gtk_stack_get_visible_child (views) == current_page);
	check (!gtk_widget_is_sensitive (current_page));
	check (!gtk_widget_get_sensitive (current_tab));
	check (tip_starts (current_page, REMEMBER_WHY));

	gtk_widget_destroy (dialog);
	g_object_unref (builder);
}

int
main (int argc, char *argv[])
{
	char *tmp;

	tmp = test_scratch_config_home ("nemo-prefs-current-test-XXXXXX");

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		g_free (tmp);
		return 77;
	}

	nemo_global_preferences_init ();

	g_type_ensure (NEMO_TYPE_TAB_LIST);
	check_grayed ();
	check_fields (tmp);
	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("PASS\n");
	return EXIT_SUCCESS;
}
