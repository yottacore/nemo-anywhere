/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-template-errors.c - a template rename or add that fails says so.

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

/* The templates part of Settings renamed and added templates with no callback,
 * so a rename or copy that failed on disk said nothing (2026101416533954).
 * Each is driven here the way its button's dialog ends, and the error has to
 * come up in a message dialog. One that works has to say nothing. */

/* An add whose name is already a template replaced it unasked (2026112815520029). It has to ask with the copy job's conflict question, and Skip has to keep the old one. */

#include <config.h>

#include <string.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file-conflict-dialog.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-progress-info-manager.h>

#include "nemo-application.h"
#include "nemo-template-config-widget.h"

#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"

/* The widget's folder button opens a window through the app, which isn't
   here.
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

static char *said_text;		/* the first message dialog's, until taken */
static int conflict_response;
static int conflicts_asked;

/* A timer, since a file job's dialog runs in gtk_dialog_run's own loop, where only sources like this one get to answer it. */
static gboolean
answer_dialogs (G_GNUC_UNUSED gpointer data)
{
	GList *windows = gtk_window_list_toplevels ();

	for (GList *l = windows; l != NULL; l = l->next) {
		GtkWidget *dialog = l->data;

		if (!GTK_IS_DIALOG (dialog) || !gtk_widget_get_mapped (dialog) ||
		    g_object_get_data (G_OBJECT (dialog), "answered") != NULL) {
			continue;
		}
		g_object_set_data (G_OBJECT (dialog), "answered", GINT_TO_POINTER (1));
		if (NEMO_IS_FILE_CONFLICT_DIALOG (dialog)) {
			conflicts_asked++;
			gtk_dialog_response (GTK_DIALOG (dialog), conflict_response);
		} else if (GTK_IS_MESSAGE_DIALOG (dialog)) {
			g_autofree char *text = NULL;
			g_autofree char *details = NULL;

			g_object_get (dialog, "text", &text, "secondary-text", &details, NULL);
			if (said_text == NULL) {
				said_text = g_strdup_printf ("%s\n%s", text, details != NULL ? details : "");
			}
			/* A destroy would leave a job's gtk_dialog_run spinning. Its button 0 is Cancel. */
			if (gtk_dialog_get_widget_for_response (GTK_DIALOG (dialog), 0) != NULL) {
				gtk_dialog_response (GTK_DIALOG (dialog), 0);
			} else {
				gtk_widget_destroy (dialog);
			}
		}
	}
	g_list_free (windows);

	return G_SOURCE_CONTINUE;
}

/* Runs the main loop until done says so, or limit_ms is up.
   Returns: whether it did */
static gboolean
run_until (gboolean (*done) (gconstpointer data), gconstpointer data, int limit_ms)
{
	gint64 end = test_deadline (limit_ms / 1000.0);

	while (!done (data)) {
		if (g_get_monotonic_time () >= end) {
			return FALSE;
		}
		g_main_context_iteration (NULL, FALSE);
		g_usleep (5000);
	}

	return TRUE;
}

static gboolean
was_said (G_GNUC_UNUSED gconstpointer data)
{
	return said_text != NULL;
}

/* The text of the first message dialog up within limit_ms, closed as it's
   read, or NULL for none.
   Returns: (transfer full) */
static char *
wait_for_message (int limit_ms)
{
	run_until (was_said, NULL, limit_ms);

	return g_steal_pointer (&said_text);
}

#ifndef G_OS_WIN32
/* The cases that use these touch the templates folder, which on Windows is the profile's real one. */

static gboolean
was_asked (gconstpointer data)
{
	return conflicts_asked > *(const int *) data;
}

/* Answers the next conflict question up within limit_ms with response.
   Returns: whether one came up */
static gboolean
answer_conflict (int limit_ms, int response)
{
	int before = conflicts_asked;

	conflict_response = response;
	return run_until (was_asked, &before, limit_ms);
}

typedef struct {
	const char *path;
	const char *text;
} Wanted;

static gboolean
has_text (gconstpointer data)
{
	const Wanted *wanted = data;

	return test_reads_as (wanted->path, wanted->text);
}

/* Runs the main loop until path has text in it, or limit_ms is up.
   Returns: whether it did */
static gboolean
wait_for_text (const char *path, const char *text, int limit_ms)
{
	Wanted wanted = { path, text };

	return run_until (has_text, &wanted, limit_ms);
}

#endif

static void
write_text (const char *path, const char *text)
{
	check (g_file_set_contents (path, text, -1, NULL));
}

/* dir is where the files picked in the dialogs are. */
static void
check_rename (NemoTemplateConfigWidget *widget, const char *dir)
{
	g_autofree char *taken_from = g_build_filename (dir, "letter.odt", NULL);
	g_autofree char *taken_to = g_build_filename (dir, "memo.odt", NULL);
	g_autofree char *free_from = g_build_filename (dir, "sheet.ods", NULL);
	g_autofree char *free_to = g_build_filename (dir, "budget.ods", NULL);
	char *said;

	write_text (taken_from, "letter");
	write_text (taken_to, "memo");
	write_text (free_from, "sheet");

	/* Onto a name that's taken, which fails the same as root or not. */
	nemo_template_config_widget_rename (widget, taken_from, "memo.odt");
	said = wait_for_message (5000);
	check (said != NULL && strstr (said, "The item couldn't be renamed.") != NULL &&
	       strstr (said, "\"memo.odt\" is already used") != NULL);
	if (said == NULL) {
		g_printerr ("a failed rename said nothing\n");
	}
	g_free (said);
	check (g_file_test (taken_from, G_FILE_TEST_EXISTS));

	nemo_template_config_widget_rename (widget, free_from, "budget.ods");
	said = wait_for_message (1000);
	check (said == NULL);
	g_free (said);
	check (g_file_test (free_to, G_FILE_TEST_EXISTS));
}

#ifndef G_OS_WIN32
static void
check_add (NemoTemplateConfigWidget *widget, const char *dir)
{
	g_autofree char *missing = g_build_filename (dir, "not there.odt", NULL);
	g_autofree char *memo = g_build_filename (dir, "memo.odt", NULL);
	g_autofree char *added = g_build_filename (g_get_home_dir (), "Templates", "memo.odt", NULL);
	char *said;

	nemo_template_config_widget_import (widget, missing);
	said = wait_for_message (5000);
	/* An add goes through the copy job since 2026112815520029, so the error is the job's own. */
	check (said != NULL && strstr (said, "Error while copying.") != NULL && strstr (said, "not there.odt") != NULL);
	if (said == NULL) {
		g_printerr ("a failed add said nothing\n");
	}
	g_free (said);

	nemo_template_config_widget_import (widget, memo);
	said = wait_for_message (1000);
	check (said == NULL);
	g_free (said);
	check (wait_for_text (added, "memo", 5000));
	check (g_file_test (added, G_FILE_TEST_EXISTS));
}

/* An add whose name is already a template asks first. */
static void
check_add_over (NemoTemplateConfigWidget *widget, const char *dir)
{
	g_autofree char *picked = g_build_filename (dir, "Report.txt", NULL);
	g_autofree char *kept = g_build_filename (g_get_home_dir (), "Templates", "Report.txt", NULL);
	char *said;

	write_text (kept, "old");
	write_text (picked, "new");

	/* Skip keeps the template that was there. */
	nemo_template_config_widget_import (widget, picked);
	if (!answer_conflict (5000, CONFLICT_RESPONSE_SKIP)) {
		g_printerr ("an add over a template's name asked nothing\n");
		check (FALSE);
	}
	/* A job that isn't waiting on a question gets to finish. */
	test_main_run_for (500);
	check (wait_for_text (kept, "old", 100));
	said = wait_for_message (200);
	check (said == NULL);
	g_free (said);

	/* Replace, asked for, does. */
	nemo_template_config_widget_import (widget, picked);
	check (answer_conflict (5000, CONFLICT_RESPONSE_REPLACE));
	check (wait_for_text (kept, "new", 5000));
	said = wait_for_message (200);
	check (said == NULL);
	g_free (said);
}
#endif

int
main (int argc, char **argv)
{
	g_autofree char *tmp = NULL;
	g_autofree char *dir = NULL;
	GtkWidget *window, *widget;
	NemoProgressInfoManager *manager;

	tmp = test_scratch_config_home ("nemo-template-errors-XXXXXX");
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	nemo_global_preferences_init ();
	/* Replace below is asked for, so the test build's overwrite guard would only ask again. */
	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);

	/* The app's manager keeps each job's progress until the queue has started the next; test-nemo-link-copy-job.c says why. */
	manager = nemo_progress_info_manager_new ();
	g_timeout_add (20, answer_dialogs, NULL);
	conflict_response = GTK_RESPONSE_CANCEL;

	window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	widget = nemo_template_config_widget_new ();
	gtk_container_add (GTK_CONTAINER (window), widget);
	gtk_widget_show_all (window);

	dir = g_build_filename (tmp, "picked", NULL);
	check (g_mkdir (dir, 0700) == 0);

	check_rename (NEMO_TEMPLATE_CONFIG_WIDGET (widget), dir);
#ifndef G_OS_WIN32
	check_add (NEMO_TEMPLATE_CONFIG_WIDGET (widget), dir);
	check_add_over (NEMO_TEMPLATE_CONFIG_WIDGET (widget), dir);
#endif

	gtk_widget_destroy (window);
	g_object_unref (manager);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return 1;
	}

	g_print ("OK\n");
	return 0;
}
