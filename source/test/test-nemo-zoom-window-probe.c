/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-zoom-window-probe.c - zooms with the keyboard from inside the
   program and watches the window size.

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

/* Preloaded into the real program by test-nemo-zoom-window. Once the folder
 * shows, it presses Ctrl+plus through the window's own shortcuts, then
 * Ctrl+minus. With $NEMO_ZOOMWIN_EXPECT at "grow" the window has to get
 * bigger and then come back to where it was. At "stay" the icons have to do
 * that, and the window has to keep its size. One "ok" or "FAIL" line per check
 * goes to $NEMO_ZOOMWIN_OUT, and "done" at the end. */

#include <stdio.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

#include "test-probe.h"
#include "test-probe-view.h"

static FILE       *out;
static GtkWidget  *window;
static int         step;
static int         waited;
static int         start_width, start_height;
static int         big_width, big_height;
static guint       start_icons;

/* Presses Ctrl and the key, and goes on to the next step. */
static void
press (guint key)
{
	gtk_accel_groups_activate (G_OBJECT (window), key, GDK_CONTROL_MASK);
	step++;
	waited = 0;
}

/* The first step of both runs. */
static gboolean
zoom_in_once_shown (void)
{
	window = test_probe_window ("NemoWindow");
	/* Let the first layout settle. */
	if (window != NULL && test_probe_find (window, "NemoView", TRUE) != NULL && waited >= 20) {
		gtk_window_get_size (GTK_WINDOW (window), &start_width, &start_height);
		start_icons = test_probe_laid_out_height (window);
		press (GDK_KEY_plus);
	} else if (waited > test_probe_limit (100)) {
		test_probe_report (out, FALSE, "timed out waiting for the folder");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	return G_SOURCE_CONTINUE;
}

/* Each step waits for what the one before set going, up to 10 seconds. */
static gboolean
tick_grow (G_GNUC_UNUSED gpointer data)
{
	int width, height;

	waited++;
	if (step == 0) {
		return zoom_in_once_shown ();
	}

	gtk_window_get_size (GTK_WINDOW (window), &width, &height);
	/* A compact view grows only its rows. */
	if (step == 1 && width >= start_width && height > start_height) {
		big_width = width;
		big_height = height;
		test_probe_report (out, TRUE, "zooming in grows the window");
		press (GDK_KEY_minus);
		return G_SOURCE_CONTINUE;
	}
	if (step == 2 && width == start_width && height == start_height) {
		test_probe_report (out, TRUE, "zooming back out goes back to the size it had");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	if (waited <= test_probe_limit (100)) {
		return G_SOURCE_CONTINUE;
	}

	fprintf (out, "# size %dx%d, then %dx%d, now %dx%d\n", start_width, start_height, big_width, big_height, width, height);
	test_probe_report (out, FALSE, step == 1 ? "zooming in grows the window" : "zooming back out goes back to the size it had");
	test_probe_finish (out);

	return G_SOURCE_REMOVE;
}

static void
check_icons (guint icons, gboolean passed, const char *what)
{
	if (!passed) {
		fprintf (out, "# icons laid out %u high, now %u\n", start_icons, icons);
	}
	test_probe_report (out, passed, what);
}

static void
check_size_kept (const char *what)
{
	int width, height;

	gtk_window_get_size (GTK_WINDOW (window), &width, &height);
	if (width != start_width || height != start_height) {
		fprintf (out, "# size %dx%d, now %dx%d\n", start_width, start_height, width, height);
	}
	test_probe_report (out, width == start_width && height == start_height, what);
}

/* A size that shouldn't change is watched for 3 seconds after each key. The icons show that the key did something. */
static gboolean
tick_stay (G_GNUC_UNUSED gpointer data)
{
	guint icons;

	waited++;
	if (step == 0) {
		return zoom_in_once_shown ();
	}
	if (waited < test_probe_limit (30)) {
		return G_SOURCE_CONTINUE;
	}

	icons = test_probe_laid_out_height (window);
	if (step == 1) {
		check_icons (icons, start_icons > 0 && icons > start_icons, "zooming in makes the icons bigger");
		check_size_kept ("zooming in keeps the size");
		press (GDK_KEY_minus);
		return G_SOURCE_CONTINUE;
	}
	check_icons (icons, icons == start_icons, "zooming out puts the icons back");
	check_size_kept ("zooming out keeps the size");
	test_probe_finish (out);

	return G_SOURCE_REMOVE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	gboolean grow = g_strcmp0 (g_getenv ("NEMO_ZOOMWIN_EXPECT"), "grow") == 0;

	out = test_probe_open ("NEMO_ZOOMWIN_OUT");
	if (out != NULL) {
		g_timeout_add (100, grow ? tick_grow : tick_stay, NULL);
	}
}
