/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-window-closed-asking-probe.c - closes the window while the program waits for an answer.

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


/* Preloaded into the real program by test-nemo-window-closed-asking. $NEMO_ASKCLOSED_CASE picks what it waits on:
 *   broken  the question before trashing a broken link, opened with Open
 *   many    the question before opening many folders, opened with Open
 *   tabs    the same one, from Open in new tab
 *   tree    the clipboard, asked by the tree's menu. The reply is held back here until the window is gone.
 * The window is then destroyed with the program kept alive. A question has to close with it, and the program has to keep running. One "ok" or "FAIL" line per check goes to $NEMO_ASKCLOSED_OUT, and "done" at the end. */

#define _GNU_SOURCE

#include <dlfcn.h>

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

#include "test-probe-actions.h"
#include "test-probe-tree.h"
#include "test-probe.h"

typedef void (*RequestFunc) (GtkClipboard *, GdkAtom, GtkClipboardReceivedFunc, gpointer);

typedef struct {
	GtkClipboard             *clipboard;
	GdkAtom                   target;
	GtkClipboardReceivedFunc  callback;
	gpointer                  data;
} Held;

static FILE       *out;
static const char *what;
static GtkWidget  *window;
static GtkWidget  *question;
static gboolean    holding;
static GList      *held;
static int         step;
static int         waited;

static RequestFunc
real_request (void)
{
	return (RequestFunc) dlsym (RTLD_NEXT, "gtk_clipboard_request_contents");
}

/* A clipboard owner that's slow to answer. */
void
gtk_clipboard_request_contents (GtkClipboard *clipboard, GdkAtom target, GtkClipboardReceivedFunc callback, gpointer data)
{
	Held *one;

	if (!holding || target != gdk_atom_intern_static_string ("x-special/gnome-copied-files")) {
		real_request () (clipboard, target, callback, data);
		return;
	}
	one = g_new (Held, 1);
	one->clipboard = clipboard;
	one->target = target;
	one->callback = callback;
	one->data = data;
	held = g_list_append (held, one);
}

/* The answer has to be copied files, or nothing is done with it. */
static void
answer_held (void)
{
	for (GList *l = held; l != NULL; l = l->next) {
		Held *one = l->data;

		real_request () (one->clipboard, one->target, one->callback, one->data);
	}
	g_list_free_full (held, g_free);
	held = NULL;
}

static void
get_copied (G_GNUC_UNUSED GtkClipboard *clipboard, GtkSelectionData *data, G_GNUC_UNUSED guint info, G_GNUC_UNUSED gpointer user_data)
{
	static const char text[] = "copy\nfile:///tmp";

	gtk_selection_data_set (data, gtk_selection_data_get_target (data), 8, (const guchar *) text, sizeof (text) - 1);
}

static void
clear_copied (G_GNUC_UNUSED GtkClipboard *clipboard, G_GNUC_UNUSED gpointer user_data)
{
}

static GtkWidget *
find_question (void)
{
	return test_probe_window ("GtkMessageDialog");
}

static void
report (gboolean passed, const char *text)
{
	test_probe_report (out, passed, text);
}

/* Its own source, since the action runs the question's loop. The view's own, since the places pane has an Open too. */
static gboolean
open_selected (G_GNUC_UNUSED gpointer data)
{
	GList *m, *g;

	for (m = test_probe_managers; m != NULL; m = m->next) {
		for (g = gtk_ui_manager_get_action_groups (m->data); g != NULL; g = g->next) {
			if (g_strcmp0 (gtk_action_group_get_name (g->data), "DirViewActions") == 0) {
				gtk_action_activate (gtk_action_group_get_action (g->data, g_str_equal (what, "tabs") ? "OpenInNewTab" : "Open"));
				return G_SOURCE_REMOVE;
			}
		}
	}
	report (FALSE, "the view has its actions");

	return G_SOURCE_REMOVE;
}

static gboolean
start_asking (void)
{
	if (g_str_equal (what, "tree")) {
		GtkTargetEntry entry = { (char *) "x-special/gnome-copied-files", 0, 0 };
		GtkTreeView *tree = test_probe_folder_tree (window);
		GtkTreePath *path = tree != NULL ? test_probe_tree_row (tree, "asking") : NULL;
		gboolean shown = FALSE;

		if (path == NULL) {
			return FALSE;
		}
		gtk_clipboard_set_with_data (gtk_clipboard_get (GDK_SELECTION_CLIPBOARD), &entry, 1, get_copied, clear_copied, NULL);
		gtk_tree_view_set_cursor (tree, path, NULL, FALSE);
		gtk_tree_path_free (path);
		holding = TRUE;
		g_signal_emit_by_name (tree, "popup-menu", &shown);
		report (held != NULL, "the tree's menu asked the clipboard");
	} else {
		g_idle_add (open_selected, NULL);
	}

	return TRUE;
}

/* Up to 60 seconds in all. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	static int total;
	const char *title;

	waited++;
	if (++total > test_probe_limit (600)) {
		report (FALSE, "the steps finished in time");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		title = window != NULL ? gtk_window_get_title (GTK_WINDOW (window)) : NULL;
		if (title == NULL || !g_str_has_prefix (title, "asking") || waited < 20) {
			return G_SOURCE_CONTINUE;
		}
		gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_a, GDK_CONTROL_MASK);
		break;
	case 1:
		/* Selecting updates the menus from an idle, and the tree lists its folders. */
		if (waited < 10 || !start_asking ()) {
			return G_SOURCE_CONTINUE;
		}
		break;
	case 2:
		if (!g_str_equal (what, "tree")) {
			question = find_question ();
			if (question == NULL) {
				return G_SOURCE_CONTINUE;
			}
			report (TRUE, "the question came up");
			g_object_add_weak_pointer (G_OBJECT (question), (gpointer *) &question);
		}
		/* The program ends with its last window otherwise. */
		g_application_hold (g_application_get_default ());
		gtk_widget_destroy (window);
		break;
	case 3:
		if (waited < 10) {
			return G_SOURCE_CONTINUE;
		}
		if (g_str_equal (what, "tree")) {
			holding = FALSE;
			answer_held ();
		} else {
			report (question == NULL, "the question closed with its window");
			if (question != NULL) {
				/* A yes to the orphaned question goes to the freed window. */
				gtk_dialog_response (GTK_DIALOG (question), GTK_RESPONSE_YES);
			}
		}
		break;
	case 4:
		if (waited < 10) {
			return G_SOURCE_CONTINUE;
		}
		report (test_probe_window ("NemoWindow") == NULL && find_question () == NULL, "nothing else opened");
		report (TRUE, "the program is still running");
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	default:
		break;
	}

	step++;
	waited = 0;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	what = g_getenv ("NEMO_ASKCLOSED_CASE");
	if (what == NULL || (out = test_probe_open ("NEMO_ASKCLOSED_OUT")) == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
