/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tool-start-win32.c - how the archive tools, the search
   converters and the thumbnailers are started on Windows.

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

/* Each of these used to open a console window, since the app has no console
 * and the tool it started was given one of its own. Stand-ins first on PATH
 * say whether they got a window. Through the real jobs: compress to rar, with
 * the tool's own words in the error when it fails and a stop that ends it
 * while it says nothing; unpack a rar that only the tool reads; a content
 * search through a converter; and a thumbnail from a thumbnailer program. The
 * converter and the thumbnailer are also named by a Windows path as written
 * there, with single backslashes, and once with them doubled.
 *
 * Each is started by the app itself, never through GLib's spawn helper, which
 * no bundle has. A helper that won't start is told once, not per file. */

#include <config.h>

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <windows.h>

#include <libnemo-private/nemo-archive.h>
#include <libnemo-private/nemo-desktop-thumbnail.h>
#include <libnemo-private/nemo-extract.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-launch-win32.h>
#include <libnemo-private/nemo-progress-info.h>
#include <libnemo-private/nemo-progress-info-manager.h>
#include <libnemo-private/nemo-query.h>
#include <libnemo-private/nemo-search-engine-advanced.h>

#include "test-scratch.h"
#include "test-check.h"

#define JOB_SECONDS 20

static char *scratch;
static GtkWidget *window;
static gboolean job_done;
static gboolean job_ok;
static NemoProgressInfo *stopping;
static gint64 stopped_at;
static char *started_here;
static int helper_failures;

static char *
report_of (const char *tool)
{
	g_autofree char *name = g_strconcat (tool, ".report", NULL);
	g_autofree char *path = g_build_filename (scratch, name, NULL);
	char *text = NULL;

	return g_file_get_contents (path, &text, NULL, NULL) ? text : g_strdup ("");
}

static gboolean
reported (const char *tool, const char *line)
{
	g_autofree char *text = report_of (tool);
	g_autofree char *wanted = g_strdup_printf ("%s\n", line);

	return strstr (text, wanted) != NULL;
}

/* By this program, as the app, and not by a spawn helper in between. */
static gboolean
ours (const char *tool)
{
	return reported (tool, started_here);
}

static void
forget_report (const char *tool)
{
	g_autofree char *name = g_strconcat (tool, ".report", NULL);
	g_autofree char *path = g_build_filename (scratch, name, NULL);

	g_remove (path);
}

static void
archive_done (G_GNUC_UNUSED GFile *file, gboolean success, G_GNUC_UNUSED gpointer data)
{
	job_ok = success;
	job_done = TRUE;
	gtk_main_quit ();
}

static void
extract_done (G_GNUC_UNUSED GFile *dir, gboolean success, G_GNUC_UNUSED gpointer data)
{
	job_ok = success;
	job_done = TRUE;
	gtk_main_quit ();
}

static gboolean
give_up (G_GNUC_UNUSED gpointer data)
{
	gtk_main_quit ();
	return G_SOURCE_REMOVE;
}

static void
wait_for_job (void)
{
	guint timeout = g_timeout_add_seconds (JOB_SECONDS, give_up, NULL);

	gtk_main ();
	if (job_done) {
		g_source_remove (timeout);
	}
	check (job_done);
}

/* What the error dialogs a job left up said, closed as they are read. */
static char *
take_messages (void)
{
	GString *said = g_string_new (NULL);
	GList *windows, *l;

	while (g_main_context_iteration (NULL, FALSE)) {
	}

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		char *text = NULL;

		if (!GTK_IS_MESSAGE_DIALOG (l->data)) {
			continue;
		}
		g_object_get (l->data, "secondary-text", &text, NULL);
		g_string_append_printf (said, "%s\n", text != NULL ? text : "");
		g_free (text);
		gtk_widget_destroy (GTK_WIDGET (l->data));
	}
	g_list_free (windows);

	return g_string_free (said, FALSE);
}

static gboolean
compress_locked (const char *name, const char *password)
{
	g_autofree char *source = g_build_filename (scratch, "files", NULL);
	g_autofree char *target = g_build_filename (scratch, name, NULL);
	g_autoptr (GFile) from = g_file_new_for_path (source);
	g_autoptr (GFile) to = g_file_new_for_path (target);
	GList *sources = g_list_append (NULL, from);
	NemoArchiveOptions options;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_RAR;
	options.password = g_strdup (password);
	check (nemo_archive_pick_backend (options.format, &options) == NEMO_ARCHIVE_BACKEND_RAR);

	job_done = job_ok = FALSE;
	nemo_archive_create (sources, to, &options, GTK_WINDOW (window), archive_done, NULL);
	wait_for_job ();

	nemo_archive_options_clear (&options);
	g_list_free (sources);
	return job_ok;
}

static gboolean
compress (const char *name)
{
	return compress_locked (name, NULL);
}

/* The next word of line as 7-Zip splits its own (CPP/Common/CommandLineParser.cpp,
   SplitCommandLine): a " turns quoting on or off and is dropped, and a
   backslash is only a backslash. With doubled, as rar does (unrar strfn.cpp,
   GetCmdParam), "" is one ". NULL at the end. */
static char *
tool_word (const char **line, gboolean doubled)
{
	GString *word = g_string_new (NULL);
	const char *p = *line;
	gboolean quoted = FALSE;

	while (*p == ' ' || *p == '\t') {
		p++;
	}
	if (*p == '\0') {
		*line = p;
		return g_string_free (word, TRUE);
	}
	for (; *p != '\0' && (quoted || (*p != ' ' && *p != '\t')); p++) {
		if (*p == '"' && doubled && p[1] == '"') {
			g_string_append_c (word, '"');
			p++;
		} else if (*p == '"') {
			quoted = !quoted;
		} else {
			g_string_append_c (word, *p);
		}
	}
	*line = p;
	return g_string_free (word, FALSE);
}

/* Whether the tool, splitting its own line either way, reads wanted as one word of it. */
static gboolean
tool_reads (const char *tool, const char *wanted)
{
	g_autofree char *text = report_of (tool);
	g_autofree char *wanted_line = g_strdup_printf ("arg=%s\n", wanted);
	const char *at = strstr (text, "\nline=");
	g_autofree char *line = NULL;
	gboolean found[2] = { FALSE, FALSE };

	if (at == NULL) {
		return FALSE;
	}
	line = g_strndup (at + 6, strcspn (at + 6, "\r\n"));
	for (int doubled = 0; doubled < 2; doubled++) {
		const char *rest = line;
		char *word;

		while ((word = tool_word (&rest, doubled)) != NULL) {
			found[doubled] = found[doubled] || strcmp (word, wanted) == 0;
			g_free (word);
		}
		if (!found[doubled]) {
			g_printerr ("  %s split %s doesn't read \"%s\" from: %s\n", tool, doubled ? "as rar" : "as 7-Zip", wanted, line);
		}
	}

	/* And the C runtime's own split, as the stand-in got it. */
	return found[0] && found[1] && strstr (text, wanted_line) != NULL;
}

static void
check_compress (void)
{
	g_autofree char *said = NULL;
	g_autofree char *cwd = g_strdup_printf ("cwd=%s", scratch);

	forget_report ("rar");
	check (compress ("one.rar"));
	check (reported ("rar", "window=0"));
	check (reported ("rar", "bytes=0"));
	check (reported ("rar", cwd));
	check (reported ("rar", "arg=a"));
	check (ours ("rar"));
	g_free (take_messages ());

	/* Both outputs end up in the error, which is all a tool has to say why. */
	g_setenv ("NEMO_FAKE_TOOL_FAIL", "1", TRUE);
	check (!compress ("two.rar"));
	g_unsetenv ("NEMO_FAKE_TOOL_FAIL");
	said = take_messages ();
	check (strstr (said, "fake out said no") != NULL);
	check (strstr (said, "fake err said no") != NULL);
	g_clear_pointer (&said, g_free);

	/* A password arrives as typed. A space and a backslash at the end used to
	   reach rar and 7-Zip with the backslash doubled, and a " can't reach
	   either one, so it's refused before anything runs (2026112815520031). */
	forget_report ("rar");
	check (compress_locked ("locked.rar", "a b\\"));
	check (tool_reads ("rar", "-pa b\\"));
	g_free (take_messages ());

	forget_report ("rar");
	check (!compress_locked ("quoted.rar", "pa\"ss"));
	said = take_messages ();
	check (strstr (said, "password") != NULL);
	g_clear_pointer (&said, g_free);
	said = report_of ("rar");
	check (said[0] == '\0');
}

static void
stop_once_going (NemoProgressInfo *info, G_GNUC_UNUSED gpointer data)
{
	/* Once the tool itself is going, not on progress from before it. */
	if (info == stopping && stopped_at == 0 && nemo_progress_info_get_progress (info) > 0 &&
	    reported ("rar", "arg=a")) {
		stopped_at = g_get_monotonic_time ();
		nemo_progress_info_cancel (info);
	}
}

static void
watch_new_progress (G_GNUC_UNUSED NemoProgressInfoManager *manager,
		    NemoProgressInfo *info,
		    G_GNUC_UNUSED gpointer data)
{
	if (stopping == NULL) {
		stopping = g_object_ref (info);
		g_signal_connect (info, "progress-changed", G_CALLBACK (stop_once_going), NULL);
	}
}

/* The tool says how far it got and then nothing more, so only a read that
   gives up on a stop lets the job end. */
static void
check_compress_stop (NemoProgressInfoManager *manager)
{
	gulong watch = g_signal_connect (manager, "new-progress-info",
					 G_CALLBACK (watch_new_progress), NULL);

	forget_report ("rar");
	g_setenv ("NEMO_FAKE_TOOL_SLEEP", "1", TRUE);
	check (!compress ("three.rar"));
	g_unsetenv ("NEMO_FAKE_TOOL_SLEEP");
	g_signal_handler_disconnect (manager, watch);

	check (stopped_at != 0);
	if (stopped_at != 0) {
		check (g_get_monotonic_time () - stopped_at < 10 * G_USEC_PER_SEC);
	}
	if (stopping != NULL) {
		g_signal_handlers_disconnect_by_data (stopping, NULL);
		g_clear_object (&stopping);
	}
	g_free (take_messages ());
}

static void
check_extract (void)
{
	g_autofree char *box = g_build_filename (scratch, "box.rar", NULL);
	g_autofree char *out = g_build_filename (scratch, "out", NULL);
	g_autoptr (GFile) archive = g_file_new_for_path (box);
	g_autoptr (GFile) dest = NULL;
	GList *archives;

	/* Not a rar libarchive can read, so it goes to the tool. */
	check (g_file_set_contents (box, "not an archive at all", -1, NULL));
	check (g_mkdir (out, 0755) == 0);
	dest = g_file_new_for_path (out);
	archives = g_list_append (NULL, archive);

	forget_report ("unrar");
	job_done = FALSE;
	nemo_extract_files (archives, dest, NEMO_EXTRACT_HERE, GTK_WINDOW (window), extract_done, NULL);
	wait_for_job ();
	g_list_free (archives);
	g_free (take_messages ());

	check (reported ("unrar", "window=0"));
	check (reported ("unrar", "bytes=0"));
	check (reported ("unrar", "arg=x"));
	check (ours ("unrar"));
}

static gboolean search_done;
static GList *found;

static void
hits_added (G_GNUC_UNUSED NemoSearchEngine *engine, GList *hits, G_GNUC_UNUSED gpointer data)
{
	for (GList *l = hits; l != NULL; l = l->next) {
		FileSearchResult *result = l->data;

		found = g_list_prepend (found, g_path_get_basename (result->uri));
		file_search_result_free (result);
	}
}

static void
search_finished (G_GNUC_UNUSED NemoSearchEngine *engine, G_GNUC_UNUSED gpointer data)
{
	search_done = TRUE;
}

/* The converter's output is what the search reads, so finding the word
   proves its stdout came back. */
static void
check_search (const char *ext, const char *tool)
{
	g_autofree char *docs = g_build_filename (scratch, ext, NULL);
	g_autofree char *base = g_strconcat ("t.", ext, NULL);
	g_autofree char *doc = g_build_filename (docs, base, NULL);
	g_autofree char *uri = g_filename_to_uri (docs, NULL, NULL);
	NemoSearchEngine *engine = nemo_search_engine_advanced_new ();
	NemoQuery *query = nemo_query_new ();
	int spins = 0;

	search_done = FALSE;
	check (g_mkdir (docs, 0755) == 0);
	/* Not text, or it would be read without the converter. A type no
	   bundled converter handles, so only ours is tried. */
	check (g_file_set_contents (doc, "\xd0\xcf\x11\xe0\0\0\0\0", 8, NULL));
	g_setenv ("NEMO_FAKE_TOOL_SAYS", "alpha november zulu", TRUE);

	g_signal_connect (engine, "hits-added", G_CALLBACK (hits_added), NULL);
	g_signal_connect (engine, "finished", G_CALLBACK (search_finished), NULL);
	nemo_query_set_location (query, uri);
	nemo_query_set_content_pattern (query, "november");
	nemo_search_engine_set_query (engine, query);
	g_object_unref (query);

	nemo_search_engine_start (engine);
	while (!search_done && spins++ < 2000) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (10000);
	}

	check (search_done);
	check (g_list_length (found) == 1 && g_strcmp0 (found->data, base) == 0);
	check (reported (tool, "window=0"));
	check (reported (tool, "bytes=0"));
	check (ours (tool));

	g_list_free_full (found, g_free);
	found = NULL;
	g_object_unref (engine);
	g_unsetenv ("NEMO_FAKE_TOOL_SAYS");
}

static void
check_thumbnailer (const char *mime, const char *tool)
{
	g_autofree char *name = g_strconcat (tool, ".fake", NULL);
	g_autofree char *path = g_build_filename (scratch, name, NULL);
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	g_autofree char *input = g_strdup_printf ("arg=%s", path);
	NemoDesktopThumbnailFactory *factory;
	GdkPixbuf *pixbuf;

	check (g_file_set_contents (path, "picture", -1, NULL));

	factory = nemo_desktop_thumbnail_factory_new (NEMO_DESKTOP_THUMBNAIL_SIZE_LARGE);
	pixbuf = nemo_desktop_thumbnail_factory_generate_thumbnail_at_size (factory, uri, mime, 128, NULL);
	check (pixbuf != NULL);
	if (pixbuf != NULL) {
		check (gdk_pixbuf_get_width (pixbuf) == 3 && gdk_pixbuf_get_height (pixbuf) == 2);
		g_object_unref (pixbuf);
	}
	check (reported (tool, "window=0"));
	check (reported (tool, input));
	check (ours (tool));
	g_object_unref (factory);
}

static void
count_failed (G_GNUC_UNUSED const gchar *program, G_GNUC_UNUSED const gchar *message)
{
	helper_failures++;
}

/* Said once per program, so a thumbnailer missing from a bundle is seen
 * without a box for every file. One that runs and says no isn't a failure. */
static void
check_failed_start (const char *tool)
{
	g_autofree char *missing = g_build_filename (scratch, "no such helper.exe", NULL);
	g_autofree char *other = g_build_filename (scratch, "no such helper 2.exe", NULL);
	const char *gone[] = { missing, "x", NULL };
	const char *gone2[] = { other, NULL };
	const char *says_no[] = { tool, NULL };

	nemo_launch_win32_set_failed_func (count_failed);
	check (!nemo_launch_win32_pipe (gone, NULL, 5, NULL, NULL, NULL));
	check (helper_failures == 1);
	check (!nemo_launch_win32_pipe (gone, NULL, 5, NULL, NULL, NULL));
	check (helper_failures == 1);
	check (!nemo_launch_win32_pipe (gone2, NULL, 5, NULL, NULL, NULL));
	check (helper_failures == 2);

	g_setenv ("NEMO_FAKE_TOOL_EXIT", "3", TRUE);
	check (!nemo_launch_win32_pipe (says_no, NULL, 5, NULL, NULL, NULL));
	g_unsetenv ("NEMO_FAKE_TOOL_EXIT");
	check (helper_failures == 2);
	nemo_launch_win32_set_failed_func (NULL);
}

static char *
place_tool (const char *fake, const char *bin, const char *name)
{
	g_autofree char *exe = g_strconcat (name, ".exe", NULL);
	char *path = g_build_filename (bin, exe, NULL);
	g_autoptr (GFile) from = g_file_new_for_path (fake);
	g_autoptr (GFile) to = g_file_new_for_path (path);

	check (g_file_copy (from, to, G_FILE_COPY_NONE, NULL, NULL, NULL, NULL));
	return path;
}

static void
write_text (const char *dir, const char *name, const char *text)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);

	check (g_mkdir_with_parents (dir, 0755) == 0);
	check (g_file_set_contents (path, text, -1, NULL));
}

int
main (int argc, char *argv[])
{
	g_autofree char *bin = NULL, *rar = NULL, *converter = NULL, *thumb = NULL;
	g_autofree char *converter2 = NULL, *thumb2 = NULL, *doubled = NULL;
	g_autofree char *path = NULL, *dir = NULL, *text = NULL, *files = NULL;
	g_auto (GStrv) parts = NULL;
	g_autofree char *self = NULL;
	NemoProgressInfoManager *manager;

	if (argc < 2) {
		g_printerr ("usage: %s <stand-in tool.exe>\n", argv[0]);
		return 1;
	}

	self = g_path_get_basename (argv[0]);
	started_here = g_str_has_suffix (self, ".exe")
		? g_strdup_printf ("parent=%s", self) : g_strdup_printf ("parent=%s.exe", self);

	/* Before anything caches the real data folders. */
	scratch = test_scratch_config_home ("nemo-tool-start-XXXXXX");
	if (scratch == NULL) {
		g_printerr ("FAIL: no scratch folder\n");
		return 1;
	}
	/* GLib's user data folder on Windows is the real Local AppData unless
	   this is set, and the helper and thumbnailer files go there. */
	g_setenv ("XDG_DATA_HOME", scratch, TRUE);
	g_setenv ("NEMO_FAKE_TOOL_DIR", scratch, TRUE);
	/* Unpacking clears its own staging folder, which the guard would ask about. */
	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);

	/* A space in the folder, so each program's path has to be quoted. */
	bin = g_build_filename (scratch, "tool bin", NULL);
	check (g_mkdir (bin, 0755) == 0);
	rar = place_tool (argv[1], bin, "rar");
	/* Unpacking looks for this one first, and a real one may be on PATH. */
	g_free (place_tool (argv[1], bin, "unrar"));
	converter = place_tool (argv[1], bin, "nemo-fake-to-txt");
	converter2 = place_tool (argv[1], bin, "nemo-fake2-to-txt");
	thumb = place_tool (argv[1], bin, "fake-thumb");
	thumb2 = place_tool (argv[1], bin, "fake-thumb2");
	path = g_strconcat (bin, ";", g_getenv ("PATH"), NULL);
	g_setenv ("PATH", path, TRUE);

	files = g_build_filename (scratch, "files", NULL);
	write_text (files, "a.txt", "some text");

	/* A Windows path as written there, in TryExec and in Exec. The folder has
	   a space, so Exec quotes it. */
	dir = g_build_filename (g_get_user_data_dir (), NEMO_APP_SLUG, "search-helpers", NULL);
	text = g_strdup_printf ("[Nemo Search Helper]\nTryExec=%s;\nExec=\"%s\" %%s\n"
				"MimeType=application/x-ext-nemofake;\nPriority=100\n", converter, converter);
	write_text (dir, "fake.nemo_search_helper", text);
	g_free (text);

	/* One already written with each backslash doubled, as GKeyFile wants. */
	parts = g_strsplit (converter2, "\\", -1);
	doubled = g_strjoinv ("\\\\", parts);
	text = g_strdup_printf ("[Nemo Search Helper]\nTryExec=%s;\nExec=\"%s\" %%s\n"
				"MimeType=application/x-ext-nemofake2;\nPriority=100\n", doubled, doubled);
	write_text (dir, "fake2.nemo_search_helper", text);
	g_free (text);
	g_free (dir);

	/* A bare name, as the bundled thumbnailers have, and a full path. */
	dir = g_build_filename (g_get_user_data_dir (), "thumbnailers", NULL);
	write_text (dir, "fake.thumbnailer",
		    "[Thumbnailer Entry]\nExec=fake-thumb %i %o\nMimeType=application/x-nemo-fake;\n");
	text = g_strdup_printf ("[Thumbnailer Entry]\nTryExec=%s\nExec=\"%s\" %%i %%o\n"
				"MimeType=application/x-nemo-fake2;\n", thumb2, thumb2);
	write_text (dir, "fake2.thumbnailer", text);

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	nemo_global_preferences_init ();
	manager = nemo_progress_info_manager_new ();
	window = gtk_window_new (GTK_WINDOW_TOPLEVEL);

	/* The app has no console of its own, which is when a tool got a window. */
	FreeConsole ();

	g_print ("compress\n");
	check_compress ();
	g_print ("compress stopped\n");
	check_compress_stop (manager);
	g_print ("unpack\n");
	check_extract ();
	g_print ("search\n");
	check_search ("nemofake", "nemo-fake-to-txt");
	g_print ("search, backslashes doubled\n");
	check_search ("nemofake2", "nemo-fake2-to-txt");
	g_print ("thumbnailer\n");
	check_thumbnailer ("application/x-nemo-fake", "fake-thumb");
	g_print ("thumbnailer by full path\n");
	check_thumbnailer ("application/x-nemo-fake2", "fake-thumb2");
	g_print ("a helper that will not start\n");
	check_failed_start (thumb);

	/* Only goes once nothing runs from it, so the stopped one has ended. */
	check (g_remove (rar) == 0);

	gtk_widget_destroy (window);
	g_object_unref (manager);

	return failures == 0 ? 0 : 1;
}
