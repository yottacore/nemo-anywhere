/* What the 2 office tests share: a home where a thumbnailer and a search helper for their types are installed, both the test itself run with --ran, which leaves a mark, and the questions asked of each file. */

#ifndef TEST_OFFICE_H
#define TEST_OFFICE_H

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-desktop-thumbnail.h>
#include <libnemo-private/nemo-office.h>
#include <libnemo-private/nemo-query.h>
#include <libnemo-private/nemo-search-engine-advanced.h>

#include "test-check.h"
#include "test-pixbuf.h"
#include "test-scratch.h"

#define TEST_OFFICE_MARK_ENV "NEMO_OFFICE_TEST_MARK"

/* Where the samples go, in the home test_office_home made. */
static char *files_dir;

static gboolean test_office_searched;
static GList *test_office_hits;

/* The stand-in thumbnailer and search helper. FALSE when this is the test, or TRUE with what main returns. */
static inline gboolean
test_office_stand_in (int argc, char *argv[], int *status)
{
	const char *at = g_getenv (TEST_OFFICE_MARK_ENV);

	if (argc < 2 || g_strcmp0 (argv[1], "--ran") != 0) {
		return FALSE;
	}
	*status = at != NULL && !g_file_set_contents (at, "ran\n", -1, NULL) ? 1 : 0;

	return TRUE;
}

/* Typing by name needs the shared mime database, which is hidden along with the box's own thumbnailers. probe_xml is a file it has for one of the types. */
static inline void
test_office_link_mime_database (G_GNUC_UNUSED const char *home, G_GNUC_UNUSED const char *probe_xml)
{
#ifndef G_OS_WIN32
	const char *const dirs[] = { "/usr/local/share", "/usr/share" };
	g_autoptr (GFile) link = g_file_new_build_filename (home, "mime", NULL);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (dirs); i++) {
		g_autofree char *probe = g_build_filename (dirs[i], "mime", "application", probe_xml, NULL);
		g_autofree char *from = g_build_filename (dirs[i], "mime", NULL);

		if (g_file_test (probe, G_FILE_TEST_EXISTS) && g_file_make_symbolic_link (link, from, NULL, NULL)) {
			return;
		}
	}

	g_printerr ("no shared mime database found\n");
#endif
}

static inline char *
test_office_mark_path (void)
{
	return g_build_filename (files_dir, "..", "helper-ran", NULL);
}

/* Returns: (transfer full): free with g_free */
static inline char *
test_office_home (const char *tmpl, const char *probe_xml)
{
	char *home = test_scratch_config_home (tmpl);
	g_autofree char *mark = NULL;

	test_office_link_mime_database (home, probe_xml);
	g_setenv ("XDG_DATA_DIRS", home, TRUE);

	files_dir = g_build_filename (home, "files", NULL);
	check (g_mkdir_with_parents (files_dir, 0755) == 0);
	mark = test_office_mark_path ();
	g_setenv (TEST_OFFICE_MARK_ENV, mark, TRUE);

	return home;
}

/* For every type in mimes, ahead of anything else, and both only leave the mark. self is argv[0]. */
static inline void
test_office_install_helpers (const char *home, const char *self, const char *mimes)
{
	g_autofree char *thumbs = g_build_filename (home, "thumbnailers", NULL);
	g_autofree char *helpers = g_build_filename (home, NEMO_APP_SLUG, "search-helpers", NULL);
	g_autofree char *exe = g_canonicalize_filename (self, NULL);
	g_autofree char *thumb_entry = NULL;
	g_autofree char *helper_entry = NULL;
	g_autofree char *thumb_path = NULL;
	g_autofree char *helper_path = NULL;

#ifdef G_OS_WIN32
	if (!g_str_has_suffix (exe, ".exe")) {
		char *full = g_strconcat (exe, ".exe", NULL);

		g_free (exe);
		exe = full;
	}
#endif

	check (g_mkdir_with_parents (thumbs, 0755) == 0);
	check (g_mkdir_with_parents (helpers, 0755) == 0);

	thumb_entry = g_strdup_printf ("[Thumbnailer Entry]\nTryExec=%s\nExec=\"%s\" --ran %%i %%o\nMimeType=%s\n", exe, exe, mimes);
	helper_entry = g_strdup_printf ("[Nemo Search Helper]\nTryExec=%s;\nExec=\"%s\" --ran %%s\nMimeType=%s\nPriority=500\n", exe, exe, mimes);
	thumb_path = g_build_filename (thumbs, "fake.thumbnailer", NULL);
	helper_path = g_build_filename (helpers, "fake.nemo_search_helper", NULL);
	check (g_file_set_contents (thumb_path, thumb_entry, -1, NULL));
	check (g_file_set_contents (helper_path, helper_entry, -1, NULL));
}

static inline gboolean
test_office_helper_ran (void)
{
	g_autofree char *mark = test_office_mark_path ();

	return g_file_test (mark, G_FILE_TEST_EXISTS);
}

static inline void
test_office_forget_mark (void)
{
	g_autofree char *mark = test_office_mark_path ();

	g_unlink (mark);
}

/* Returns: (transfer full) (nullable): free with g_free */
static inline char *
test_content_type_of (const char *path)
{
	g_autoptr (GFile) file = g_file_new_for_path (path);
	g_autoptr (GFileInfo) info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE, G_FILE_QUERY_INFO_NONE, NULL, NULL);

	return info != NULL ? g_strdup (g_file_info_get_content_type (info)) : NULL;
}

static inline void
test_office_hits_added (G_GNUC_UNUSED NemoSearchEngine *engine, GList *hits, G_GNUC_UNUSED gpointer data)
{
	GList *l;

	for (l = hits; l != NULL; l = l->next) {
		FileSearchResult *result = l->data;

		test_office_hits = g_list_prepend (test_office_hits, g_path_get_basename (result->uri));
		file_search_result_free (result);
	}
}

static inline void
test_office_finished (G_GNUC_UNUSED NemoSearchEngine *engine, G_GNUC_UNUSED gpointer data)
{
	test_office_searched = TRUE;
}

/* A content search of files_dir for word, which has to find want files, and file when that's any. */
static inline void
test_office_search (const char *word, const char *file, guint want, gboolean helper_runs)
{
	NemoSearchEngine *engine = nemo_search_engine_advanced_new ();
	NemoQuery *query = nemo_query_new ();
	g_autofree char *uri = g_filename_to_uri (files_dir, NULL, NULL);
	gint64 end = test_deadline (30);

	g_signal_connect (engine, "hits-added", G_CALLBACK (test_office_hits_added), NULL);
	g_signal_connect (engine, "finished", G_CALLBACK (test_office_finished), NULL);

	nemo_query_set_location (query, uri);
	nemo_query_set_content_pattern (query, word);
	nemo_search_engine_set_query (engine, query);
	g_object_unref (query);

	test_office_searched = FALSE;
	test_office_hits = NULL;
	nemo_search_engine_start (engine);
	while (!test_office_searched && g_get_monotonic_time () < end) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (10000);
	}

	g_print ("search for %s: %u found\n", word, g_list_length (test_office_hits));
	check (test_office_searched);
	check (g_list_length (test_office_hits) == want && (want == 0 || g_strcmp0 (test_office_hits->data, file) == 0));

	g_list_free_full (test_office_hits, g_free);
	test_office_hits = NULL;
	g_object_unref (engine);

	check (test_office_helper_ran () == helper_runs);
}

/* A picture that was width by height, all of it rgb, now fitted to 128, up as well as down, as the gsf-office thumbnailer did. */
static inline gboolean
test_office_picture_is (GdkPixbuf *pixbuf, int width, int height, guint32 rgb, int slack)
{
	int longer = MAX (width, height);
	int want_w = MAX ((int) (width * 128.0 / longer + 0.5), 1);
	int want_h = MAX ((int) (height * 128.0 / longer + 0.5), 1);

	if (!test_center_is (pixbuf, (int) ((rgb >> 16) & 0xff), (int) ((rgb >> 8) & 0xff), (int) (rgb & 0xff), slack)) {
		return FALSE;
	}
	if (gdk_pixbuf_get_width (pixbuf) != want_w || gdk_pixbuf_get_height (pixbuf) != want_h) {
		g_printerr ("  it's %dx%d, not %dx%d\n", gdk_pixbuf_get_width (pixbuf), gdk_pixbuf_get_height (pixbuf), want_w, want_h);
		return FALSE;
	}

	return TRUE;
}

/* The reader is asked first and gives nothing. Then the stand-in thumbnailer gets its turn, which draws nothing either. */
static inline void
test_office_no_picture (NemoDesktopThumbnailFactory *factory, const char *path)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	g_autofree char *type = test_content_type_of (path);
	GdkPixbuf *pixbuf;

	check (nemo_office_type_ok (type));
	pixbuf = nemo_office_thumbnail_uri (uri, 128, NULL);
	check (pixbuf == NULL);
	g_clear_object (&pixbuf);

	test_office_forget_mark ();
	pixbuf = nemo_desktop_thumbnail_factory_generate_thumbnail_at_size (factory, uri, type, 128, NULL);
	check (pixbuf == NULL);
	g_clear_object (&pixbuf);
	check (test_office_helper_ran ());
	test_office_forget_mark ();
}

/* No office file at all, with the name of one, so both stand-ins get their turn. Neither gives anything. */
static inline void
test_office_junk (NemoDesktopThumbnailFactory *factory, const char *file)
{
	/* Not text either, which Windows would search as text when nothing there has registered the extension. */
	static const char junk[] = "\001\002\377\000 nothingreadsme \000\376\375";
	g_autofree char *path = g_build_filename (files_dir, file, NULL);
	g_autofree char *type = NULL;

	check (g_file_set_contents (path, junk, sizeof junk - 1, NULL));
	type = test_content_type_of (path);
	g_print ("%s (%s), not an office file\n", file, type != NULL ? type : "no type");
	test_office_no_picture (factory, path);
	test_office_search ("nothingreadsme", file, 0, TRUE);
	test_office_forget_mark ();
	check (g_unlink (path) == 0);
}

#endif /* TEST_OFFICE_H */
