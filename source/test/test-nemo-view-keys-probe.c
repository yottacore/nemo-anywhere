/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-view-keys-probe.c - checks the order of the views in the View menu
   and the toolbar, and presses Ctrl+4 down to Ctrl+1 from inside the program.
   With $NEMO_VIEWKEYS_IMAGES set it checks a folder of pictures instead: that
   it opens in Image thumbnail view, and that icon view keeps the plain size there.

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

/* Preloaded into the real program by test-nemo-view-keys. One "ok" or "FAIL"
 * line per check goes to $NEMO_VIEWKEYS_OUT, and "done" at the end. */

#include <stdio.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

#include "test-probe.h"
#include "test-probe-view.h"

static const char *const order[] = { "Detailed view", "Compact view", "Icon view", "Image thumbnail view" };

/* Each press, the view it has to show, and whether that's the list. */
static const struct {
	guint       key;
	const char *label;
	gboolean    list;
} presses[] = {
	{ GDK_KEY_4, "Image thumbnail view", FALSE },
	{ GDK_KEY_3, "Icon view",            FALSE },
	{ GDK_KEY_2, "Compact view",         FALSE },
	{ GDK_KEY_1, "Detailed view",        TRUE },
};

static FILE      *out;
static GtkWidget *window;
static guint      step;
static int        waited;
static guint      image_height;
static gboolean   images;

/* -1 when one of the first n labels is missing or out of place. */
static int
place_in (GList *labels_seen, guint n)
{
	int last = -1;
	guint i;

	for (i = 0; i < n; i++) {
		GList *hit = g_list_find_custom (labels_seen, order[i], (GCompareFunc) g_strcmp0);
		int at = hit != NULL ? g_list_position (labels_seen, hit) : -1;

		if (at <= last) {
			return -1;
		}
		last = at;
	}
	return last;
}

static void
check_menu_order (void)
{
	GtkWidget *first = test_probe_menu_item (order[0]);
	GtkWidget *menu = first != NULL ? gtk_widget_get_parent (first) : NULL;
	GList *children = NULL, *labels = NULL, *l;

	if (GTK_IS_MENU_SHELL (menu)) {
		children = gtk_container_get_children (GTK_CONTAINER (menu));
	}
	for (l = children; l != NULL; l = l->next) {
		if (GTK_IS_MENU_ITEM (l->data)) {
			labels = g_list_append (labels, (gpointer) gtk_menu_item_get_label (l->data));
		}
	}
	test_probe_report (out, place_in (labels, G_N_ELEMENTS (order)) >= 0, "the View menu lists Detailed, Compact, Icon and Image thumbnail view in that order");
	g_list_free (labels);
	g_list_free (children);
}

static void
collect_tips_cb (GtkWidget *widget, gpointer data)
{
	GList **tips = data;
	char *tip;

	if (GTK_IS_BUTTON (widget)) {
		tip = gtk_widget_get_tooltip_text (widget);
		if (tip != NULL) {
			*tips = g_list_append (*tips, tip);
		}
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), collect_tips_cb, data);
	}
}

static void
check_toolbar_order (void)
{
	GList *tips = NULL;

	collect_tips_cb (window, &tips);
	test_probe_report (out, place_in (tips, G_N_ELEMENTS (order)) >= 0, "the toolbar has Detailed, Compact, Icon and Image thumbnail view in that order");
	g_list_free_full (tips, g_free);
}

typedef struct {
	const char *tip;
	GtkWidget  *found;
} TipSearch;

static void
find_tip_cb (GtkWidget *widget, gpointer data)
{
	TipSearch *search = data;
	char *tip;

	if (search->found != NULL) {
		return;
	}
	if (GTK_IS_TOGGLE_BUTTON (widget)) {
		tip = gtk_widget_get_tooltip_text (widget);
		if (g_strcmp0 (tip, search->tip) == 0) {
			search->found = widget;
		}
		g_free (tip);
	}
	if (search->found == NULL && GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_tip_cb, data);
	}
}

static gboolean
toolbar_pressed (const char *tip)
{
	TipSearch search = { tip, NULL };

	find_tip_cb (window, &search);
	return search.found != NULL && gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (search.found));
}

/* Presses Ctrl and the key, and goes on to the next step. */
static void
press (guint key)
{
	gtk_accel_groups_activate (G_OBJECT (window), key, GDK_CONTROL_MASK);
	step++;
	waited = 0;
}

/* Each step gets up to 10 seconds. */
static gboolean
given_up (void)
{
	return waited > test_probe_limit (100);
}

/* Whether that view has been up for a while, for the icons to be laid out, or it's been given up on. */
static gboolean
shown (const char *label, gboolean list)
{
	return given_up () || (test_probe_ticked (label) && test_probe_view (window, list) != NULL && waited >= 15);
}

/* Icon view against the height image thumbnail view had. */
static void
check_plain_size (const char *what)
{
	guint icon_height = test_probe_laid_out_height (window);
	gboolean smaller = icon_height > 0 && icon_height < image_height;

	if (!smaller) {
		fprintf (out, "# laid out %u high in image thumbnail view, %u in icon view\n", image_height, icon_height);
	}
	test_probe_report (out, smaller, what);
}

/* A folder of pictures: the switch has to move it from Detailed view to Image thumbnail view once it has loaded, and Ctrl+3 then shows it in icon view at the plain size, smaller than in Image thumbnail view. */
static gboolean
tick_images (void)
{
	if (!shown (step == 0 ? "Image thumbnail view" : "Icon view", FALSE)) {
		return G_SOURCE_CONTINUE;
	}

	if (step == 0) {
		test_probe_report (out, !given_up (), "a folder of pictures opens in Image thumbnail view");
		test_probe_report (out, toolbar_pressed ("Image thumbnail view"), "the toolbar shows Image thumbnail view pressed");
		image_height = test_probe_laid_out_height (window);
		press (GDK_KEY_3);
		return G_SOURCE_CONTINUE;
	}

	if (given_up ()) {
		test_probe_report (out, FALSE, "Ctrl+3 shows Icon view in a folder of pictures");
	} else {
		check_plain_size ("icon view keeps the plain size in a folder of pictures");
	}
	test_probe_finish (out);

	return G_SOURCE_REMOVE;
}

static gboolean
wait_for_folder (void)
{
	/* Let the first layout settle. */
	if (test_probe_view (window, TRUE) != NULL && waited >= 20) {
		check_menu_order ();
		check_toolbar_order ();
		press (presses[0].key);
	} else if (given_up ()) {
		test_probe_report (out, FALSE, "timed out waiting for the folder in Detailed view");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	return G_SOURCE_CONTINUE;
}

/* What the view shows after the key at that place in presses. */
static void
check_press (guint at)
{
	g_autofree char *what = g_strdup_printf ("Ctrl+%s shows %s", gdk_keyval_name (presses[at].key), presses[at].label);

	test_probe_report (out, !given_up (), what);
	if (presses[at].key == GDK_KEY_4) {
		image_height = test_probe_laid_out_height (window);
	} else if (presses[at].key == GDK_KEY_3) {
		check_plain_size ("Image thumbnail view shows the icons bigger than icon view");
	}
}

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	waited++;

	if (window == NULL) {
		window = test_probe_window ("NemoWindow");
	}
	if (window == NULL) {
		if (!given_up ()) {
			return G_SOURCE_CONTINUE;
		}
		test_probe_report (out, FALSE, "timed out waiting for the window");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	if (images) {
		return tick_images ();
	}
	if (step == 0) {
		return wait_for_folder ();
	}

	if (!shown (presses[step - 1].label, presses[step - 1].list)) {
		return G_SOURCE_CONTINUE;
	}
	check_press (step - 1);
	if (step == G_N_ELEMENTS (presses) || given_up ()) {
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	press (presses[step].key);

	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	images = g_getenv ("NEMO_VIEWKEYS_IMAGES") != NULL;
	out = test_probe_open ("NEMO_VIEWKEYS_OUT");
	if (out != NULL) {
		g_timeout_add (100, tick, NULL);
	}
}
