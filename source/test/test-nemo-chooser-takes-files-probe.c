/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-chooser-takes-files-probe.c - changes the selection while Move to
   or Copy to is up.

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

/* Preloaded into the real program by test-nemo-chooser-takes-files. For Move
 * to and Copy to in turn, it selects one file with Select items matching,
 * opens the chooser, selects another file the same way, and answers the
 * chooser with $NEMO_ACTSON_DEST. The file selected when the chooser opened
 * has to be the one moved or copied. One "ok" or "FAIL" line per check goes
 * to $NEMO_ACTSON_OUT, and "done" at the end. */

#define _GNU_SOURCE

#include <dlfcn.h>
#include <stdio.h>

#include <gtk/gtk.h>

typedef struct {
	const char *action;
	const char *what;
	const char *opened_for;
	const char *selected_after;
	gboolean    move;
} Case;

static const Case cases[] = {
	{ "BrowseMoveTo", "Move to", "a.txt", "b.txt", TRUE },
	{ "BrowseCopyTo", "Copy to", "c.txt", "d.txt", FALSE },
};

static FILE      *out;
static GList     *managers;
static GtkWidget *window;
static GtkWidget *chooser;
static const char *folder;
static const char *dest;
static guint      which;
static int        step;
static int        waited;

typedef GtkUIManager *(*UiManagerNewFunc) (void);

static void
manager_gone_cb (G_GNUC_UNUSED gpointer data, GObject *gone)
{
	managers = g_list_remove (managers, gone);
}

GtkUIManager *
gtk_ui_manager_new (void)
{
	static UiManagerNewFunc real;
	GtkUIManager *manager;

	if (real == NULL) {
		*(void **) &real = dlsym (RTLD_NEXT, "gtk_ui_manager_new");
	}
	manager = real ();
	managers = g_list_prepend (managers, manager);
	g_object_weak_ref (G_OBJECT (manager), manager_gone_cb, NULL);
	return manager;
}

static gboolean
activate (const char *name)
{
	GList *m, *g;

	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	for (m = managers; m != NULL; m = m->next) {
		for (g = gtk_ui_manager_get_action_groups (m->data); g != NULL; g = g->next) {
			GtkAction *action = gtk_action_group_get_action (g->data, name);

			if (action != NULL && gtk_action_is_sensitive (action)) {
				gtk_action_activate (action);
				return TRUE;
			}
		}
	}
	G_GNUC_END_IGNORE_DEPRECATIONS
	return FALSE;
}

static gboolean
is_a (gpointer object, const char *type_name)
{
	GType type = g_type_from_name (type_name);

	return type != 0 && object != NULL && g_type_is_a (G_OBJECT_TYPE (object), type);
}

static GtkWidget *
find_dialog (gboolean want_chooser)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GList *l;
	GtkWidget *found = NULL;

	for (l = toplevels; l != NULL && found == NULL; l = l->next) {
		if (GTK_IS_DIALOG (l->data) && gtk_widget_get_visible (l->data) &&
		    GTK_IS_FILE_CHOOSER (l->data) == want_chooser) {
			found = l->data;
		}
	}
	g_list_free (toplevels);
	return found;
}

/* Fills in the Select items matching dialog, which selects in the window as a click would. */
static gboolean
select_by_pattern (const char *pattern)
{
	GtkWidget *dialog = find_dialog (FALSE);
	GtkWidget *entry;

	if (dialog == NULL) {
		return FALSE;
	}
	entry = g_object_get_data (G_OBJECT (dialog), "entry");
	if (entry == NULL) {
		return FALSE;
	}
	gtk_entry_set_text (GTK_ENTRY (entry), pattern);
	gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
	return TRUE;
}

static gboolean
exists_in (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);
	gboolean there = g_file_test (path, G_FILE_TEST_EXISTS);

	g_free (path);
	return there;
}

static void
report (gboolean passed, const char *what, const char *how)
{
	fprintf (out, "%s %s: %s\n", passed ? "ok" : "FAIL", what, how);
	fflush (out);
}

static void
finish (void)
{
	fprintf (out, "done\n");
	fflush (out);
}

static void
next_case (void)
{
	if (chooser != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (chooser), (gpointer *) &chooser);
		gtk_widget_destroy (chooser);
		chooser = NULL;
	}
	which++;
	step = 1;
	waited = 0;
}

static void
check_result (const Case *c)
{
	gboolean took_first = exists_in (dest, c->opened_for);
	gboolean took_second = exists_in (dest, c->selected_after);
	gboolean first_left = exists_in (folder, c->opened_for);
	char *how;

	if (took_first && !took_second && (c->move ? !first_left : first_left)) {
		how = g_strdup_printf ("%s %s, and %s stays", c->opened_for,
				       c->move ? "moved" : "copied", c->selected_after);
		report (TRUE, c->what, how);
	} else {
		how = g_strdup_printf ("in the target: %s %d, %s %d; %s left in place %d",
				       c->opened_for, took_first, c->selected_after, took_second,
				       c->opened_for, first_left);
		report (FALSE, c->what, how);
	}
	g_free (how);
}

/* Steps per case: 1 select the first file, 2 open the chooser, 3 select the
   second file, 4 point the chooser at the target, 5 answer it, 6 look. */
static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	const Case *c;

	waited++;
	if (step == 0) {
		GList *toplevels, *l;

		/* 30 s, as a sanitizer build on a busy box can take most of 10 to map */
		if (waited > 300) {
			report (FALSE, "start", "timed out waiting for the window");
			finish ();
			return G_SOURCE_REMOVE;
		}
		toplevels = gtk_window_list_toplevels ();
		for (l = toplevels; l != NULL; l = l->next) {
			if (is_a (l->data, "NemoWindow") && gtk_widget_get_mapped (l->data)) {
				window = l->data;
			}
		}
		g_list_free (toplevels);
		/* Let the first load settle. */
		if (window != NULL && waited >= 20) {
			step = 1;
			waited = 0;
		}
		return G_SOURCE_CONTINUE;
	}

	if (which >= G_N_ELEMENTS (cases)) {
		finish ();
		return G_SOURCE_REMOVE;
	}
	c = &cases[which];

	switch (step) {
	case 1:
	case 3:
		if (waited == 1 && !activate ("Select Pattern")) {
			report (FALSE, c->what, "no Select items matching action");
			next_case ();
			break;
		}
		if (waited < 5) {
			break;
		}
		if (!select_by_pattern (step == 1 ? c->opened_for : c->selected_after)) {
			if (waited > 50) {
				report (FALSE, c->what, "Select items matching never opened");
				next_case ();
			}
			break;
		}
		step++;
		waited = 0;
		break;
	case 2:
		/* Selecting updates the menus from an idle. */
		if (waited < 10) {
			break;
		}
		if (waited == 10 && !activate (c->action)) {
			report (FALSE, c->what, "no action, or not sensitive");
			next_case ();
			break;
		}
		chooser = find_dialog (TRUE);
		if (chooser == NULL) {
			if (waited > 60) {
				report (FALSE, c->what, "the chooser never opened");
				next_case ();
			}
			break;
		}
		g_object_add_weak_pointer (G_OBJECT (chooser), (gpointer *) &chooser);
		step = 3;
		waited = 0;
		break;
	case 4:
		if (waited < 10) {
			break;
		}
		if (chooser == NULL) {
			report (FALSE, c->what, "the chooser closed by itself");
			next_case ();
			break;
		}
		gtk_file_chooser_set_current_folder (GTK_FILE_CHOOSER (chooser), dest);
		step = 5;
		waited = 0;
		break;
	case 5:
		if (waited < 15) {
			break;
		}
		if (chooser == NULL) {
			report (FALSE, c->what, "the chooser closed by itself");
			next_case ();
			break;
		}
		gtk_dialog_response (GTK_DIALOG (chooser), GTK_RESPONSE_OK);
		step = 6;
		waited = 0;
		break;
	case 6:
		/* Long enough for a second file to arrive too. */
		if (waited < 40) {
			break;
		}
		check_result (c);
		next_case ();
		break;
	default:
		break;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
probe_start (void)
{
	const char *path = g_getenv ("NEMO_ACTSON_OUT");

	folder = g_getenv ("NEMO_ACTSON_FOLDER");
	dest = g_getenv ("NEMO_ACTSON_DEST");
	if (path == NULL || folder == NULL || dest == NULL) {
		return;
	}
	/* Not into what the program starts, which would run this too. */
	g_unsetenv ("LD_PRELOAD");
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "a");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
