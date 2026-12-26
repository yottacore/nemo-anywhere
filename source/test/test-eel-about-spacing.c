/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-eel-about-spacing.c - About leaves room above its buttons.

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

/* The last line on the About page sits well clear of the buttons under it.
 *
 * Needs a display. */

#include <config.h>

#include <gtk/gtk.h>
#include <eel/eel-gtk-extensions.h>

#include "test-check.h"
#include "test-gui.h"
#include "test-scratch.h"

/* GTK's own gap is 7 px. */
#define WANTED_GAP 20

static void
find_edges (GtkWidget *widget, gpointer data)
{
	int *edges = data;
	GtkAllocation alloc;
	int y;

	if (!gtk_widget_get_mapped (widget)) {
		return;
	}
	if (gtk_widget_translate_coordinates (widget, gtk_widget_get_toplevel (widget), 0, 0, NULL, &y)) {
		gtk_widget_get_allocation (widget, &alloc);
		if (GTK_IS_BUTTON (widget) && !GTK_IS_LINK_BUTTON (widget)) {
			edges[1] = MIN (edges[1], y);
			return;
		}
		if (GTK_IS_LABEL (widget)) {
			edges[0] = MAX (edges[0], y + alloc.height);
		}
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_edges, data);
	}
}

int
main (int argc, char *argv[])
{
	GtkWidget *about;
	int edges[2] = { 0, G_MAXINT };	/* lowest text, highest button */

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	about = g_object_new (GTK_TYPE_ABOUT_DIALOG, "program-name", "Spacing", "version", "1.0", "comments", "Comments.",
			      "website", "https://example.invalid/", "copyright", "Copyright line one\nand two",
			      "license", "Some license text.", "wrap-license", TRUE, NULL);
	eel_gtk_about_dialog_space_buttons (about);
	gtk_widget_show (about);
	test_settle ();

	gtk_container_forall (GTK_CONTAINER (about), find_edges, edges);
	check (edges[0] > 0);
	check (edges[1] < G_MAXINT);
	check (edges[1] - edges[0] >= WANTED_GAP);
	g_print ("gap %d\n", edges[1] - edges[0]);

	gtk_widget_destroy (about);
	test_pump ();

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return 1;
	}
	g_print ("OK\n");
	return 0;
}
