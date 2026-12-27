/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-question-closed.c - windows that close under their own questions.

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


/* Each case opens one of the program's questions from a window, then destroys the window with the question up. The question has to close with it, and nothing that was freed get used, which shows as a critical or a crash with freed memory filled (MALLOC_PERTURB_, set by meson). Edit link and Make link ask a second question on top of the first, and close under that one. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-cache-db.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-link-copy.h>
#include <libnemo-private/nemo-link-edit.h>
#include <libnemo-private/nemo-mime-application-chooser.h>

#include "nemo-application.h"
#include "nemo-prefs-file-cache.h"
#include "nemo-template-config-widget.h"

#include "test-check.h"
#include "test-gui.h"
#include "test-scratch.h"

/* The template page's folder button opens a window through the app, which isn't here.
   Returns: (transfer none): always NULL */
NemoApplication *
nemo_application_get_singleton (void)
{
	return NULL;
}

void
nemo_application_open_location (G_GNUC_UNUSED NemoApplication *application,
				G_GNUC_UNUSED GFile           *location,
				G_GNUC_UNUSED GFile           *selection,
				G_GNUC_UNUSED const char      *startup_id)
{
}

typedef struct {
	const char *what;
	GtkWidget  *window;	/* destroyed with the last question up */
	guint       questions;	/* how many come up, one on another */
	const char *pick;	/* a radio button in the first, or NULL */
	const char *type_over;	/* put in the first question's first entry, or NULL */
	int         answer;	/* the first of 2 gets this. A lone one gets it in the turn the window closes, or 0 for none */
	guint       seen;
	int         waited;
	gboolean    closed;
} Case;

static int complaints;
static GLogFunc old_handler;

static void
count_complaint (const char *domain, GLogLevelFlags level, const char *message, gpointer data)
{
	if (level & G_LOG_LEVEL_CRITICAL) {
		complaints++;
	}
	old_handler (domain, level, message, data);
}

typedef struct {
	GType       type;
	const char *label;	/* or NULL for the first of its type */
	GtkWidget  *found;
} Look;

static void
look_cb (GtkWidget *widget, gpointer data)
{
	Look *look = data;

	if (look->found != NULL) {
		return;
	}
	if (G_TYPE_CHECK_INSTANCE_TYPE (widget, look->type) &&
	    (look->label == NULL || (GTK_IS_BUTTON (widget) && g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), look->label) == 0))) {
		look->found = widget;
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), look_cb, look);
	}
}

/* Returns: (transfer none) (nullable) */
static GtkWidget *
look_for (GtkWidget *within, GType type, const char *label)
{
	Look look = { type, label, NULL };

	look_cb (within, &look);
	return look.found;
}

static guint
questions_up (GtkWidget **newest)
{
	GList *windows = gtk_window_list_toplevels ();
	guint n = 0;

	*newest = NULL;
	for (GList *l = windows; l != NULL; l = l->next) {
		if (GTK_IS_DIALOG (l->data) && gtk_widget_get_mapped (l->data)) {
			n++;
			if (g_object_get_data (G_OBJECT (l->data), "seen") == NULL) {
				*newest = l->data;
			}
		}
	}
	g_list_free (windows);

	return n;
}

/* A timer, since each question runs a loop of its own. */
static gboolean
drive (gpointer data)
{
	Case *c = data;
	GtkWidget *question;
	guint up = questions_up (&question);

	c->waited++;
	if (c->closed) {
		if (up == 0) {
			return G_SOURCE_CONTINUE;
		}
		if (c->waited > 20) {
			g_printerr ("FAIL %s: the question stays up after its window closed\n", c->what);
			failures++;
			/* Its answer would go to what's freed, and it won't end by itself. */
			exit (EXIT_FAILURE);
		}
		return G_SOURCE_CONTINUE;
	}
	if (question == NULL) {
		if (c->waited > 200 * test_slowness ()) {
			g_printerr ("FAIL %s: question %u never came up\n", c->what, c->seen + 1);
			exit (EXIT_FAILURE);
		}
		return G_SOURCE_CONTINUE;
	}

	g_object_set_data (G_OBJECT (question), "seen", GINT_TO_POINTER (1));
	c->seen++;
	c->waited = 0;
	if (c->seen == 1) {
		GtkWidget *radio = c->pick != NULL ? look_for (question, GTK_TYPE_RADIO_BUTTON, c->pick) : NULL;

		if (c->pick != NULL) {
			check (radio != NULL);
			if (radio != NULL) {
				gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (radio), TRUE);
			}
		}
		if (c->type_over != NULL) {
			gtk_entry_set_text (GTK_ENTRY (look_for (question, GTK_TYPE_ENTRY, NULL)), c->type_over);
		}
	}
	if (c->answer != 0 && (c->seen < c->questions || c->questions == 1)) {
		gtk_dialog_response (GTK_DIALOG (question), c->answer);
	}
	if (c->seen == c->questions) {
		gtk_widget_destroy (c->window);
		c->closed = TRUE;
	}

	return G_SOURCE_CONTINUE;
}

static guint
start_case (Case *c)
{
	g_print ("# %s\n", c->what);
	complaints = 0;

	return g_timeout_add (50, drive, c);
}

static void
end_case (const Case *c, guint driver)
{
	GtkWidget *question;

	test_settle ();
	g_source_remove (driver);
	if (!c->closed || questions_up (&question) != 0 || complaints > 0) {
		g_printerr ("FAIL %s: closed %d, %d critical(s)\n", c->what, c->closed, complaints);
		failures++;
	}
}

/* child can be NULL for a label. */
static GtkWidget *
new_window (GtkWidget *child)
{
	GtkWidget *window = gtk_window_new (GTK_WINDOW_TOPLEVEL);

	gtk_container_add (GTK_CONTAINER (window), child != NULL ? child : gtk_label_new ("asker"));
	gtk_widget_show_all (window);
	test_settle ();

	return window;
}

#ifndef G_OS_WIN32
/* Making the link needs a right on Windows that a test account may not have. */
static void
check_edit_link (GFile *link, const char *what, guint questions, const char *type_over)
{
	Case c = { what, new_window (NULL), questions, NULL, type_over, questions > 1 ? GTK_RESPONSE_OK : 0, 0, 0, FALSE };
	guint driver = start_case (&c);

	nemo_link_edit_ask (c.window, link);
	end_case (&c, driver);
}
#endif

static void
check_make_link (GFile *folder, const char *what, guint questions)
{
	Case c = { what, new_window (NULL), questions, questions > 1 ? "_Hardlink" : NULL, NULL, questions > 1 ? GTK_RESPONSE_OK : 0, 0, 0, FALSE };
	NemoLinkOptions options;
	guint driver = start_case (&c);

	check (!nemo_link_options_ask (c.window, folder, 0, 1, FALSE, &options));
	end_case (&c, driver);
}

static void
click_in (Case *c, GtkWidget *button)
{
	guint driver;

	check (button != NULL);
	if (button == NULL) {
		return;
	}
	driver = start_case (c);
	gtk_button_clicked (GTK_BUTTON (button));
	end_case (c, driver);
}

#ifndef G_OS_WIN32
/* The templates folder is the profile's real one on Windows. */
static void
check_templates (void)
{
	g_autofree char *dir = g_build_filename (g_get_home_dir (), "Templates", NULL);
	g_autofree char *path = g_build_filename (dir, "letter.txt", NULL);
	GtkWidget *page, *list;
	Case import = { "template import", NULL, 1, NULL, NULL, 0, 0, 0, FALSE };
	Case renamed = { "template rename, answered as the window closes", NULL, 1, NULL, "memo", GTK_RESPONSE_ACCEPT, 0, 0, FALSE };

	check (g_mkdir_with_parents (dir, 0700) == 0);
	check (g_file_set_contents (path, "letter", -1, NULL));

	page = nemo_template_config_widget_new ();
	import.window = new_window (page);
	click_in (&import, look_for (page, GTK_TYPE_BUTTON, "New"));

	page = nemo_template_config_widget_new ();
	renamed.window = new_window (page);
	list = look_for (page, GTK_TYPE_LIST_BOX, NULL);
	gtk_list_box_select_row (GTK_LIST_BOX (list), gtk_list_box_get_row_at_index (GTK_LIST_BOX (list), 0));
	click_in (&renamed, look_for (page, GTK_TYPE_BUTTON, "Rename"));
	/* The answer went with the window. */
	check (g_file_test (path, G_FILE_TEST_EXISTS));
}
#endif

static void
check_empty_cache (void)
{
	static const char ui[] =
		"<interface><object class='GtkBox' id='page'><property name='visible'>1</property>"
		"<child><object class='GtkSpinButton' id='file_cache_size_spinbutton'/></child>"
		"<child><object class='GtkSpinButton' id='file_cache_memory_spinbutton'/></child>"
		"<child><object class='GtkSpinButton' id='file_cache_age_spinbutton'/></child>"
		"<child><object class='GtkCheckButton' id='file_cache_drop_missing_checkbutton'/></child>"
		"<child><object class='GtkLabel' id='file_cache_usage_label'/></child>"
		"<child><object class='GtkButton' id='file_cache_cleanup_button'/></child>"
		"<child><object class='GtkButton' id='file_cache_empty_button'><property name='label'>Empty</property></object></child>"
		"</object></interface>";
	GtkBuilder *builder = gtk_builder_new_from_string (ui, -1);
	Case c = { "Empty cache, answered as the window closes", NULL, 1, NULL, NULL, GTK_RESPONSE_ACCEPT, 0, 0, FALSE };
	GtkWidget *button;

	nemo_prefs_file_cache_setup (builder);
	button = GTK_WIDGET (gtk_builder_get_object (builder, "file_cache_empty_button"));
	c.window = new_window (GTK_WIDGET (gtk_builder_get_object (builder, "page")));
	/* So the page goes with the window. */
	g_object_unref (builder);
	click_in (&c, button);
}

static void
check_open_with (const char *path)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	GtkWidget *ok = g_object_ref_sink (gtk_button_new ());
	GtkWidget *page = nemo_mime_application_chooser_new (uri, NULL, "text/plain", ok);
	Case c = { "Open With's browse", new_window (page), 1, NULL, NULL, 0, 0, 0, FALSE };
	GtkWidget *image, *button = NULL;

	/* The browse button is the one with only a picture. */
	image = look_for (page, GTK_TYPE_ENTRY, NULL);
	if (image != NULL) {
		button = look_for (gtk_widget_get_parent (image), GTK_TYPE_BUTTON, NULL);
	}
	click_in (&c, button);
	g_object_unref (ok);
}

int
main (int argc, char **argv)
{
	g_autofree char *root = NULL;
	g_autofree char *file = NULL;
	g_autoptr(GFile) folder = NULL;

	/* Runs the test again under a display of its own, so before anything is made. */
	test_own_display (argc, argv, NULL);

	root = test_scratch_config_home ("nemo-question-closed-XXXXXX");
	file = g_build_filename (root, "plain.txt", NULL);
	folder = g_file_new_for_path (root);
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	nemo_global_preferences_init ();
	old_handler = g_log_set_default_handler (count_complaint, NULL);
	check (g_file_set_contents (file, "plain", -1, NULL));

#ifndef G_OS_WIN32
	{
		g_autofree char *link_path = g_build_filename (root, "link", NULL);
		g_autoptr(GFile) link = g_file_new_for_path (link_path);

		check (symlink ("plain.txt", link_path) == 0);
		check_edit_link (link, "Edit link", 1, NULL);
		/* An empty name or target can't be saved, so the error comes up. */
		check_edit_link (link, "Edit link, under its error", 2, "");
		check (g_file_test (link_path, G_FILE_TEST_IS_SYMLINK));
	}
	check_templates ();
#endif
	check_make_link (folder, "Make link", 1);
	check_make_link (folder, "Make link, under the hardlink warning", 2);
	check_empty_cache ();
	check_open_with (file);
	/* The cache page opened it, and Windows won't remove an open file. */
	nemo_cache_db_close ();

	g_log_set_default_handler (old_handler, NULL);
	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("OK\n");
	return EXIT_SUCCESS;
}
