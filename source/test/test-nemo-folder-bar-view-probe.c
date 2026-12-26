/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-folder-bar-view-probe.c - the bars above a folder, after a switch
   of view type, from inside the program.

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

/* Preloaded into the program, which opens a folder in the icon view. A switch to the list view replaces the view and keeps the folder's bar, and the bar used to go on using the old view, by then freed (2026112815520063).
 *
 * With NEMO_FOLDERBAR_BIN set, that folder plays the trash. Both files in it are selected, the view is switched, and Restore has to follow the new view's selection and put both back under NEMO_FOLDERBAR_BACK. gvfs's trash backend isn't in the test image, so the GIO calls that tell a trash address are wrapped for what's in that folder.
 *
 * Without it, the folder is the scripts folder, and More info is clicked after the switch. The program it opens leaves NEMO_FOLDERBAR_OPENED.
 *
 * Writes "ok"/"FAIL" lines and "done" to NEMO_FOLDERBAR_OUT. */

#define _GNU_SOURCE

#include <dlfcn.h>
#include <string.h>
#include <gtk/gtk.h>

#include "test-probe-actions.h"
#include "test-probe-view.h"
#include "test-probe.h"

static const int both[] = { 0, 1, -1 };
static const int none[] = { -1 };

static FILE      *out;
static char      *bin;
static char      *back;
static char      *opened;
static GtkWidget *window;
static int        waited;
static int        step;
static int        step_at;

/* The address in the trash of what's in the stand-in folder, or NULL for anything else. Returns: (transfer full) (nullable): free with g_free */
static char *
trash_address (GFile *file)
{
	char *path = bin != NULL ? g_file_get_path (file) : NULL;
	char *address = NULL;

	if (path != NULL && g_str_has_prefix (path, bin) && (path[strlen (bin)] == '\0' || path[strlen (bin)] == '/')) {
		address = g_strconcat ("trash:///", path[strlen (bin)] == '/' ? path + strlen (bin) + 1 : "", NULL);
	}
	g_free (path);

	return address;
}

char *
g_file_get_uri (GFile *file)
{
	static char *(*real) (GFile *);
	char *address = trash_address (file);

	if (real == NULL) {
		*(void **) &real = dlsym (RTLD_NEXT, "g_file_get_uri");
	}

	return address != NULL ? address : real (file);
}

gboolean
g_file_has_uri_scheme (GFile *file, const char *scheme)
{
	static gboolean (*real) (GFile *, const char *);
	char *address = trash_address (file);

	if (real == NULL) {
		*(void **) &real = dlsym (RTLD_NEXT, "g_file_has_uri_scheme");
	}
	if (address != NULL) {
		g_free (address);
		return g_ascii_strcasecmp (scheme, "trash") == 0;
	}

	return real (file, scheme);
}

const char *
g_file_info_get_attribute_byte_string (GFileInfo *info, const char *attribute)
{
	static const char *(*real) (GFileInfo *, const char *);

	if (real == NULL) {
		*(void **) &real = dlsym (RTLD_NEXT, "g_file_info_get_attribute_byte_string");
	}
	if (back != NULL && g_strcmp0 (attribute, "trash::orig-path") == 0 && g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_STANDARD_NAME)) {
		char *path = g_build_filename (back, g_file_info_get_name (info), NULL);
		const char *kept = g_intern_string (path);

		g_free (path);
		return kept;
	}

	return real (info, attribute);
}

static GFile *
stand_in_trash (G_GNUC_UNUSED GVfs *vfs, const char *address, G_GNUC_UNUSED gpointer data)
{
	const char *name = address + strlen ("trash:");
	char *path;
	GFile *file;

	while (*name == '/') {
		name++;
	}
	path = g_build_filename (bin, name, NULL);
	file = g_file_new_for_path (path);
	g_free (path);

	return file;
}

typedef struct {
	const char *label;
	GtkWidget  *found;
} Labeled;

static void
find_labeled_cb (GtkWidget *widget, gpointer data)
{
	Labeled *look = data;

	if (GTK_IS_BUTTON (widget) && g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), look->label) == 0) {
		look->found = widget;
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), find_labeled_cb, data);
	}
}

/* The bar's button with that label, or NULL. */
static GtkWidget *
bar_button (void)
{
	Labeled look = { bin != NULL ? "Restore selected items" : "More info", NULL };
	GtkWidget *bar = test_probe_find (window, bin != NULL ? "NemoTrashBar" : "NemoInterestingFolderBar", TRUE);

	if (bar != NULL) {
		find_labeled_cb (bar, &look);
	}

	return look.found;
}

static gboolean
came_back (const char *name)
{
	char *path = g_build_filename (back, name, NULL);
	gboolean there = g_file_test (path, G_FILE_TEST_EXISTS);

	g_free (path);
	return there;
}

/* What the step waits for, and then its result line. */
static const char *const steps[] = {
	"the folder opened as icons with its bar",
	"the button can be clicked with the files selected",
	"the switch to the list kept the bar and the selection",
	"clearing the new view's selection turns the button off",
	"selecting in the new view turns it on again",
	"the button did its work",
};

static gboolean
step_ready (void)
{
	GtkWidget *button = window != NULL ? bar_button () : NULL;
	GtkWidget *view;
	gboolean ready;
	char *selected;

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		view = window != NULL ? test_probe_view (window, FALSE) : NULL;
		return view != NULL && bar_button () != NULL && test_probe_item_count (view) == (bin != NULL ? 2 : 0);
	case 1:
	case 4:
		return button != NULL && gtk_widget_is_sensitive (button);
	case 2:
		view = test_probe_view (window, TRUE);
		if (view == NULL || button == NULL) {
			return FALSE;
		}
		selected = test_probe_selection (view);
		ready = g_strcmp0 (selected, bin != NULL ? "0,1" : "") == 0;
		g_free (selected);
		return ready;
	case 3:
		return button != NULL && !gtk_widget_is_sensitive (button);
	default:
		return bin != NULL ? came_back ("one.txt") && came_back ("two.txt") : g_file_test (opened, G_FILE_TEST_EXISTS);
	}
}

/* What to do once the step is reached, which the next one waits on. */
static void
step_done (void)
{
	switch (step) {
	case 0:
		if (bin != NULL) {
			test_probe_select_items (test_probe_view (window, FALSE), both);
		}
		break;
	case 1:
		if (!test_probe_activate ("ListView")) {
			test_probe_report (out, FALSE, "the list view can be picked");
		}
		break;
	case 2:
		if (bin != NULL) {
			test_probe_select_items (test_probe_view (window, TRUE), none);
		} else {
			/* More info doesn't go by the selection. */
			step = 4;
			gtk_button_clicked (GTK_BUTTON (bar_button ()));
		}
		break;
	case 3:
		test_probe_select_items (test_probe_view (window, TRUE), both);
		break;
	case 4:
		gtk_button_clicked (GTK_BUTTON (bar_button ()));
		break;
	default:
		break;
	}
}

/* A step has to hold for half a second, so the last view's late updates are in. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	static int held;

	waited++;
	held = step_ready () ? held + 1 : 0;
	if (held < 5) {
		if (waited - step_at > test_probe_limit (step == 0 ? 200 : 60)) {
			test_probe_report (out, FALSE, steps[step]);
			test_probe_finish (out);
			return G_SOURCE_REMOVE;
		}
		return G_SOURCE_CONTINUE;
	}

	test_probe_report (out, TRUE, steps[step]);
	if (step == G_N_ELEMENTS (steps) - 1) {
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}
	step_done ();
	step++;
	step_at = waited;
	held = 0;

	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
start (void)
{
	const char *folder = g_getenv ("NEMO_FOLDERBAR_BIN");
	const char *mark = g_getenv ("NEMO_FOLDERBAR_OPENED");

	out = test_probe_open ("NEMO_FOLDERBAR_OUT");
	if (out == NULL) {
		return;
	}
	if (folder != NULL) {
		back = g_strdup (g_getenv ("NEMO_FOLDERBAR_BACK"));
		bin = g_strdup (folder);
		g_vfs_register_uri_scheme (g_vfs_get_default (), "trash", stand_in_trash, NULL, NULL, stand_in_trash, NULL, NULL);
	}
	opened = g_strdup (mark != NULL ? mark : "");
	g_timeout_add (100, tick, NULL);
}
