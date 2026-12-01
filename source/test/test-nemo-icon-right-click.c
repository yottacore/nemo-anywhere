/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-icon-right-click.c - a right-click on one icon of a selection.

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

/* The menu from a selected icon is for the whole selection, and the click never opens anything. On Windows the right button drags too, so its release went through the left click's path, which picked the icon alone, took it out with Ctrl, and opened it in single-click mode. Runs the press and release the icon and compact views get, in every selection model. */

#include <config.h>

#include <stdlib.h>
#include <gtk/gtk.h>

#include <eel/eel-gtk-extensions.h>
#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-icon-container.h>
#include <libnemo-private/nemo-icon-private.h>

#include "test-scratch.h"
#include "test-check.h"

#define N_ICONS 4

static const char * const models[] = { "nemo-anywhere", "nemo-anywhere-v1", "nemo-classic" };

static int menus;
static int menu_selected;
static int activations;

static int
count_selected (NemoIconContainer *container)
{
	int n = 0;

	for (GList *l = container->details->icons; l != NULL; l = l->next) {
		n += ((NemoIcon *) l->data)->is_selected ? 1 : 0;
	}
	return n;
}

static void
menu_cb (NemoIconContainer *container, G_GNUC_UNUSED gpointer event, G_GNUC_UNUSED gpointer data)
{
	menus++;
	menu_selected = count_selected (container);
}

static void
activate_cb (G_GNUC_UNUSED NemoIconContainer *container, G_GNUC_UNUSED gpointer files, G_GNUC_UNUSED gpointer data)
{
	activations++;
}

static void
send_button (NemoIconContainer *container, NemoIcon *icon, GdkEventType type, guint button, guint state)
{
	GdkEvent *event = gdk_event_new (type);
	gboolean handled = FALSE;

	/* Past the double-click time, so each click counts as a first one. */
	if (type == GDK_BUTTON_PRESS) {
		g_usleep (20 * 1000);
	}

	event->button.button = button;
	event->button.state = state;
	event->button.x = 10;
	event->button.y = 10;
	event->button.time = GDK_CURRENT_TIME;
	if (type == GDK_BUTTON_PRESS) {
		g_signal_emit_by_name (icon->item, "event", event, &handled);
	} else {
		GTK_WIDGET_GET_CLASS (container)->button_release_event (GTK_WIDGET (container), &event->button);
	}
	gdk_event_free (event);
}

/* Selects the first 3, right-clicks the second with state held, and checks the menu came once with 3 selected, and nothing opened. */
static void
check_right_click (const char *model, NemoIconContainer *container, NemoIcon **icons, gboolean single_click, guint state)
{
	GList *want = NULL;

	nemo_icon_container_set_single_click_mode (container, single_click);
	for (int i = 0; i < 3; i++) {
		want = g_list_prepend (want, icons[i]->data);
	}
	nemo_icon_container_set_selection (container, want);
	g_list_free (want);
	if (count_selected (container) != 3) {
		g_printerr ("FAIL %s: set up 3 selected, got %d\n", model, count_selected (container));
		failures++;
		return;
	}

	menus = 0;
	menu_selected = -1;
	activations = 0;
	send_button (container, icons[1], GDK_BUTTON_PRESS, 3, state);
	send_button (container, icons[1], GDK_BUTTON_RELEASE, 3, state);

	if (menus != 1 || menu_selected != 3 || count_selected (container) != 3 || activations != 0) {
		g_printerr ("FAIL %s, single-click %d, state 0x%x: %d menu(s) with %d selected, %d selected after, %d opened\n",
			    model, single_click, state, menus, menu_selected, count_selected (container), activations);
		failures++;
	}
}

/* An icon not selected is picked alone first, then the menu. */
static void
check_unselected (const char *model, NemoIconContainer *container, NemoIcon **icons)
{
	GList *want = g_list_prepend (NULL, icons[0]->data);

	nemo_icon_container_set_single_click_mode (container, FALSE);
	nemo_icon_container_set_selection (container, want);
	g_list_free (want);

	menus = 0;
	menu_selected = -1;
	send_button (container, icons[3], GDK_BUTTON_PRESS, 3, 0);
	send_button (container, icons[3], GDK_BUTTON_RELEASE, 3, 0);

	if (menus != 1 || menu_selected != 1 || !icons[3]->is_selected) {
		g_printerr ("FAIL %s, unselected icon: %d menu(s) with %d selected, clicked one selected %d\n",
			    model, menus, menu_selected, icons[3]->is_selected);
		failures++;
	}
}

/* The left click opens in single-click mode, so the opened count above can see an open. */
static void
check_left_opens (const char *model, NemoIconContainer *container, NemoIcon **icons)
{
	GList *want = g_list_prepend (NULL, icons[0]->data);

	nemo_icon_container_set_single_click_mode (container, TRUE);
	nemo_icon_container_set_selection (container, want);
	g_list_free (want);

	activations = 0;
	send_button (container, icons[0], GDK_BUTTON_PRESS, 1, 0);
	send_button (container, icons[0], GDK_BUTTON_RELEASE, 1, 0);
	if (activations != 1) {
		g_printerr ("FAIL %s: a left click in single-click mode opened %d time(s)\n", model, activations);
		failures++;
	}
}

int
main (int argc, char *argv[])
{
	g_autofree char *tmp = NULL;
	GtkWidget *window, *container;
	NemoFile *files[N_ICONS];
	NemoIcon *icons[N_ICONS];

	tmp = test_scratch_config_home ("nemo-icon-right-click-XXXXXX");

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	/* Every click here is a first click, never half of a double. */
	g_object_set (gtk_settings_get_default (), "gtk-double-click-time", 5, NULL);
	nemo_global_preferences_init ();

	/* In a window, never shown, since a press can realize it. */
	window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	container = nemo_icon_container_new ();
	gtk_container_add (GTK_CONTAINER (window), container);
	g_signal_connect (container, "context_click_selection", G_CALLBACK (menu_cb), NULL);
	g_signal_connect (container, "activate", G_CALLBACK (activate_cb), NULL);

	for (int i = 0; i < N_ICONS; i++) {
		g_autofree char *name = g_strdup_printf ("file-%d.txt", i);
		g_autofree char *path = g_build_filename (tmp, name, NULL);
		g_autoptr (GFile) location = g_file_new_for_path (path);

		check (g_file_set_contents (path, "x", -1, NULL));
		files[i] = nemo_file_get (location);
		check (nemo_icon_container_add (NEMO_ICON_CONTAINER (container), NEMO_ICON_CONTAINER_ICON_DATA (files[i])));
		icons[i] = NULL;
		for (GList *l = NEMO_ICON_CONTAINER (container)->details->icons; l != NULL; l = l->next) {
			if (((NemoIcon *) l->data)->data == NEMO_ICON_CONTAINER_ICON_DATA (files[i])) {
				icons[i] = l->data;
			}
		}
		g_assert (icons[i] != NULL);
		nemo_icon_container_finish_adding_icon (NEMO_ICON_CONTAINER (container), icons[i]);
	}

	for (guint m = 0; m < G_N_ELEMENTS (models); m++) {
		NemoIconContainer *c = NEMO_ICON_CONTAINER (container);

		nemo_config_set_string (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL, models[m]);
		check_left_opens (models[m], c, icons);
		check_right_click (models[m], c, icons, FALSE, 0);
		check_right_click (models[m], c, icons, FALSE, eel_gtk_primary_mask (NULL));
		check_right_click (models[m], c, icons, FALSE, GDK_SHIFT_MASK);
		check_right_click (models[m], c, icons, TRUE, 0);
		check_right_click (models[m], c, icons, TRUE, eel_gtk_primary_mask (NULL));
		check_unselected (models[m], c, icons);
	}
	nemo_config_reset (nemo_preferences, NEMO_PREFERENCES_SELECTION_MODEL);

	gtk_widget_destroy (window);
	for (int i = 0; i < N_ICONS; i++) {
		nemo_file_unref (files[i]);
	}

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
