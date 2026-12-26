/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-search-stop.c - a search helper that gets stuck doesn't take the search with it.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4రఠΔթะ9ƾǝu).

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

/* A content search waited on its helper for good, and Stop left the helper
 * and the search's thread running. Each case is a folder with a text file and
 * one document only the helper reads. The helper is this program run again
 * with --stand-in, and the document's name says how it gets stuck. */

#include <config.h>

#include <stdio.h>
#include <string.h>

#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-search-engine-advanced.h>

#include "test-check.h"
#include "test-main-loop.h"
#include "test-mime.h"
#include "test-office.h"
#include "test-process.h"
#include "test-scratch.h"
#include "test-search.h"

#define LIMIT_ENV "NEMO_SEARCH_STOP_TEST_LIMIT"
#define TALK_MS   500

/* Not text, or it would be read without the helper. */
static const char pdf[] = "%PDF-1.4\n\0\xd0\xcf\x11\xe0";

static char *docs_dir;

static void
say (const char *text)
{
	fputs (text, stdout);
	fflush (stdout);
}

static int
stand_in (const char *path)
{
	g_autofree char *mode = g_path_get_basename (path);
	g_autofree char *pid_file = g_strconcat (path, ".pid", NULL);

	*strrchr (mode, '.') = '\0';

	if (strcmp (mode, "slow") == 0) {
		const char *limit = g_getenv (LIMIT_ENV);
		int left = limit != NULL ? 2 * atoi (limit) * 1000 / TALK_MS : 0;

		while (left-- > 0) {
			say ("still going\n");
			g_usleep (TALK_MS * 1000);
		}
		say ("needle\n");
		return 0;
	}
	if (strcmp (mode, "partial") == 0) {
		say ("needle\n");
	} else if (strcmp (mode, "closed") == 0) {
		say ("needle\n");
		close (STDOUT_FILENO);
	}
#ifndef G_OS_WIN32
	else if (strcmp (mode, "family") == 0 && fork () == 0) {
		g_autofree char *child_file = g_strconcat (path, ".child", NULL);

		return test_process_hang (child_file);
	}
#endif

	return test_process_hang (pid_file);
}

/* Returns: (transfer full): free with g_free */
static char *
make_case (const char *mode)
{
	char *dir = g_build_filename (docs_dir, mode, NULL);
	g_autofree char *base = g_strconcat (mode, ".pdf", NULL);
	g_autofree char *doc = g_build_filename (dir, base, NULL);
	g_autofree char *notes = g_build_filename (dir, "notes.txt", NULL);

	check (g_mkdir (dir, 0755) == 0);
	check (g_file_set_contents (doc, pdf, sizeof pdf - 1, NULL));
	check (g_file_set_contents (notes, "a needle in here\n", -1, NULL));

	return dir;
}

static char *
pid_file_of (const char *dir, const char *mode, const char *suffix)
{
	g_autofree char *base = g_strconcat (mode, ".pdf", suffix, NULL);

	return g_build_filename (dir, base, NULL);
}

static void
install_helper (void)
{
	g_autofree char *exe = nemo_get_exe_path ();
	g_autofree char *dir = g_build_filename (g_get_user_data_dir (), NEMO_APP_SLUG, "search-helpers", NULL);
	g_autofree char *path = g_build_filename (dir, "stuck.nemo_search_helper", NULL);
	g_autofree char *probe = g_build_filename (docs_dir, "probe.pdf", NULL);
	g_autofree char *type = NULL;
	g_autofree char *mime = NULL;
	g_autofree char *entry = NULL;

	check (g_file_set_contents (probe, pdf, sizeof pdf - 1, NULL));
	type = test_content_type_of (probe);
	check (type != NULL);
	/* Windows calls the extension the type, and helpers go by the MIME one. */
	mime = type != NULL ? nemo_content_type_get_mime_type (type) : NULL;
	check (mime != NULL);

	entry = g_strdup_printf ("[Nemo Search Helper]\nTryExec=%s;\nExec=\"%s\" --stand-in %%s\nMimeType=%s;\nPriority=500\n", exe, exe, mime != NULL ? mime : "application/pdf");
	check (g_mkdir_with_parents (dir, 0755) == 0);
	check (g_file_set_contents (path, entry, -1, NULL));
}

/* The search finishes, finds the text file, and finds the document when its helper gave the word. */
static void
check_finishes (const char *mode, gboolean doc_found, gboolean stuck)
{
	g_autofree char *dir = make_case (mode);
	g_autofree char *base = g_strconcat (mode, ".pdf", NULL);
	g_autofree char *pid_file = pid_file_of (dir, mode, ".pid");
	NemoQuery *query = test_search_query (dir);
	g_auto (GStrv) names = NULL;

	g_print ("%s\n", mode);
	nemo_query_set_content_pattern (query, "needle");
	names = test_search_run (nemo_search_engine_advanced_new (), query, 30);

	check (test_search_found (names, "notes.txt"));
	check (test_search_found (names, base) == doc_found);
	if (stuck) {
		check (test_process_gone (pid_file));
	}
}

#ifdef __linux__
/* The search's thread and the one that watches its helper, by name. */
static guint
search_threads (void)
{
	g_autoptr (GDir) tasks = g_dir_open ("/proc/self/task", 0, NULL);
	const char *id;
	guint n = 0;

	while (tasks != NULL && (id = g_dir_read_name (tasks)) != NULL) {
		g_autofree char *path = g_build_filename ("/proc/self/task", id, "comm", NULL);
		g_autofree char *name = NULL;

		if (g_file_get_contents (path, &name, NULL, NULL) && (g_str_has_prefix (name, "nemo-search") || g_str_has_prefix (name, "search-helper"))) {
			n++;
		}
	}

	return n;
}
#endif

/* What the Stop command comes to. The limit is still far off here. */
static void
check_stop (const char *mode)
{
	g_autofree char *dir = make_case (mode);
	g_autofree char *pid_file = pid_file_of (dir, mode, ".pid");
	g_autofree char *child_file = pid_file_of (dir, mode, ".child");
	gboolean family = strcmp (mode, "family") == 0;
	NemoSearchEngine *engine = nemo_search_engine_advanced_new ();
	NemoQuery *query = test_search_query (dir);
	TestSearch search = { g_ptr_array_new_with_free_func (g_free), FALSE };
	gint64 end = test_deadline (10);

	g_print ("stop, %s\n", mode);
	nemo_query_set_content_pattern (query, "needle");
	g_signal_connect (engine, "hits-added", G_CALLBACK (test_search_hits_cb), &search);
	g_signal_connect (engine, "finished", G_CALLBACK (test_search_finished_cb), &search);
	nemo_search_engine_set_query (engine, query);
	g_object_unref (query);
	nemo_search_engine_start (engine);

	while ((!g_file_test (pid_file, G_FILE_TEST_EXISTS) || (family && !g_file_test (child_file, G_FILE_TEST_EXISTS))) && g_get_monotonic_time () < end) {
		test_main_run_for (10);
	}
	check (g_file_test (pid_file, G_FILE_TEST_EXISTS));
	check (!search.done);

	nemo_search_engine_stop (engine);
	check (test_process_gone (pid_file));

#ifdef __linux__
	end = test_deadline (3);
	while (search_threads () > 0 && g_get_monotonic_time () < end) {
		test_main_run_for (10);
	}
	check (search_threads () == 0);
#endif
	/* The search's own end, which still comes through the main loop. */
	test_main_run_for (200);
	check (!search.done);

	g_signal_handlers_disconnect_by_data (engine, &search);
	g_object_unref (engine);
	g_ptr_array_unref (search.names);

	/* What a helper starts isn't followed. This one still has the helper's output open, and is ended here. */
	if (family) {
		test_process_gone (child_file);
	}
}

int
main (int argc, char *argv[])
{
	guint limit;
	g_autofree char *limit_text = NULL;
	g_autofree char *home_dir = NULL;
	g_autofree char *system_dir = NULL;

	if (argc > 2 && strcmp (argv[1], "--stand-in") == 0) {
		return stand_in (argv[2]);
	}

	home_dir = test_scratch_config_home ("nemo-search-stop-home-XXXXXX");
	docs_dir = test_scratch_dir ("nemo-search-stop-XXXXXX", NULL);
	limit = (guint) (3 * test_slowness ());
	/* None of the box's own helpers. */
	system_dir = g_build_filename (home_dir, "system", NULL);
	check (g_mkdir (system_dir, 0755) == 0);
	test_mime_link (system_dir, "application/pdf.xml");
	g_setenv ("XDG_DATA_DIRS", system_dir, TRUE);
	limit_text = g_strdup_printf ("%u", limit);
	g_setenv (LIMIT_ENV, limit_text, TRUE);

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();
	install_helper ();

	check_stop ("silent-stop");
#ifndef G_OS_WIN32
	check_stop ("family");
#endif

	nemo_search_engine_advanced_set_helper_limit_for_test (limit);
	check_finishes ("silent", FALSE, TRUE);
	check_finishes ("partial", TRUE, TRUE);
	check_finishes ("closed", TRUE, TRUE);
	check_finishes ("slow", TRUE, FALSE);

	free_search_helpers ();
	g_free (docs_dir);

	return failures == 0 ? 0 : 1;
}
