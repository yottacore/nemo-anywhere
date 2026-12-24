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

static GtkBuilder *
load_dialog (void)
{
	GtkBuilder *builder = gtk_builder_new ();
	GError *error = NULL;

	if (!gtk_builder_add_from_resource (builder, "/org/nemo/nemo-file-management-properties.glade", &error)) {
		g_printerr ("FAIL cannot load the dialog: %s\n", error->message);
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

/* Each field shows its preference while the folder has no settings, and a change to it is kept under the folder's own key. */
static void
check_fields (const char *folder_path)
{
	GtkBuilder *builder = load_dialog ();
	GtkWidget *dialog, *window, *view, *arrange;
	NemoFile *folder;
	char *uri;
	guint i;
	int on;

	if (builder == NULL) {
		failures++;
		return;
	}
	set_remembering (TRUE);
	nemo_config_set_boolean (nemo_preferences, NEMO_PREFERENCES_INHERIT_VIEW_SETTINGS, FALSE);

	uri = g_filename_to_uri (folder_path, NULL, NULL);
	folder = nemo_file_get_by_uri (uri);
	dialog = GTK_WIDGET (gtk_builder_get_object (builder, "file_management_dialog"));
	window = g_object_new (fake_window_get_type (), NULL);
	nemo_prefs_current_folder_setup (builder, dialog, GTK_WINDOW (window));
	g_signal_emit_by_name (window, "loading_uri", uri);
	check (gtk_widget_get_sensitive (GTK_WIDGET (gtk_builder_get_object (builder, "views_current_page"))));

	for (i = 0; i < G_N_ELEMENTS (boxes); i++) {
		GtkToggleButton *box = GTK_TOGGLE_BUTTON (built (builder, boxes[i].widget, TRUE));

		for (on = 0; on <= 1; on++) {
			g_print ("%s, default %d\n", boxes[i].widget, on);
			nemo_config_set_boolean (*boxes[i].group, boxes[i].preference, on);
			look_again (builder);
			check (gtk_toggle_button_get_active (box) == on);
			gtk_toggle_button_set_active (box, !on);
			check (kept (folder, boxes[i].folder_key, on ? "false" : "true"));
			look_again (builder);
			check (gtk_toggle_button_get_active (box) == !on);
			forget (builder, folder);
			check (gtk_toggle_button_get_active (box) == on);
		}
		nemo_config_reset (*boxes[i].group, boxes[i].preference);
	}

	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		GtkSpinButton *spin = GTK_SPIN_BUTTON (built (builder, sizes[i].widget, TRUE));
		char *want = g_strdup_printf ("%d", nemo_icon_size_from_percent (200));

		g_print ("%s\n", sizes[i].widget);
		nemo_config_set_int (*sizes[i].group, sizes[i].preference, 150);
		look_again (builder);
		check (gtk_spin_button_get_value_as_int (spin) == 150);
		gtk_spin_button_set_value (spin, 200);
		check (kept (folder, sizes[i].folder_key, want));
		look_again (builder);
		check (gtk_spin_button_get_value_as_int (spin) == 200);
		forget (builder, folder);
		check (gtk_spin_button_get_value_as_int (spin) == 150);
		nemo_config_reset (*sizes[i].group, sizes[i].preference);
		g_free (want);
	}

	view = built (builder, "default_view_combobox", TRUE);
	nemo_config_set_string (nemo_preferences, NEMO_PREFERENCES_DEFAULT_FOLDER_VIEWER, "compact-view");
	look_again (builder);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (view)) == 1);
	gtk_combo_box_set_active (GTK_COMBO_BOX (view), 2);
	check (kept (folder, NEMO_METADATA_KEY_DEFAULT_VIEW, NEMO_ICON_VIEW_IID));
	look_again (builder);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (view)) == 2);
	forget (builder, folder);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (view)) == 1);

	arrange = built (builder, "sort_order_combobox", TRUE);
	nemo_config_set_string (nemo_preferences, NEMO_PREFERENCES_DEFAULT_SORT_ORDER, "size");
	look_again (builder);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (arrange)) == 1);
	gtk_combo_box_set_active (GTK_COMBO_BOX (arrange), 4);
	check (kept (folder, NEMO_METADATA_KEY_LIST_VIEW_SORT_COLUMN, "date_modified"));
	look_again (builder);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (arrange)) == 4);
	forget (builder, folder);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (arrange)) == 1);

	/* Copy to current keeps every field, and copy to default sets the other tab's controls. */
	for (i = 0; i < G_N_ELEMENTS (boxes); i++) {
		GtkToggleButton *box = GTK_TOGGLE_BUTTON (built (builder, boxes[i].widget, FALSE));

		gtk_toggle_button_set_active (box, !nemo_config_get_boolean (*boxes[i].group, boxes[i].preference));
	}
	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		gtk_spin_button_set_value (GTK_SPIN_BUTTON (built (builder, sizes[i].widget, FALSE)), 250);
	}
	gtk_combo_box_set_active (GTK_COMBO_BOX (built (builder, "default_view_combobox", FALSE)), 2);
	gtk_combo_box_set_active (GTK_COMBO_BOX (built (builder, "sort_order_combobox", FALSE)), 4);
	gtk_button_clicked (GTK_BUTTON (gtk_builder_get_object (builder, "copy_to_current_button")));
	look_again (builder);
	for (i = 0; i < G_N_ELEMENTS (boxes); i++) {
		on = nemo_config_get_boolean (*boxes[i].group, boxes[i].preference);
		check (kept (folder, boxes[i].folder_key, on ? "false" : "true"));
		check (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (built (builder, boxes[i].widget, TRUE))) == !on);
	}
	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		check (gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (built (builder, sizes[i].widget, TRUE))) == 250);
	}
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (view)) == 2);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (arrange)) == 4);

	gtk_spin_button_set_value (GTK_SPIN_BUTTON (built (builder, "list_view_size_spinbutton", TRUE)), 300);
	gtk_combo_box_set_active (GTK_COMBO_BOX (view), 0);
	gtk_button_clicked (GTK_BUTTON (gtk_builder_get_object (builder, "copy_to_default_button")));
	check (gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (built (builder, "list_view_size_spinbutton", FALSE))) == 300);
	check (gtk_combo_box_get_active (GTK_COMBO_BOX (built (builder, "default_view_combobox", FALSE))) == 0);

	gtk_widget_destroy (dialog);
	gtk_widget_destroy (window);
	g_object_unref (builder);
	nemo_file_unref (folder);
	g_free (uri);
}

int
main (int argc, char *argv[])
{
	GtkBuilder *builder;
	GtkWidget *dialog, *current_page, *current_tab;
	GtkStack *views;
	GtkWidget *default_page;
	char *tmp;

	tmp = test_scratch_config_home ("nemo-prefs-current-test-XXXXXX");

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		g_free (tmp);
		return 77;
	}

	nemo_global_preferences_init ();

	g_type_ensure (NEMO_TYPE_TAB_LIST);
	builder = load_dialog ();
	if (builder == NULL) {
		return EXIT_FAILURE;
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

	check_fields (tmp);
	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("PASS\n");
	return EXIT_SUCCESS;
}
