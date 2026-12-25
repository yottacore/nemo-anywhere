/* Content search over a temp dir. On win32 GIO calls the extension the content
 * type (".txt"), so the old is_a("text/plain") test said no for every file
 * and "Containing:" never found anything at all. Text with an extension GIO does
 * not know, and text with no extension, have to be found by their bytes.
 *
 * Off Windows, 2 binary types also get a pair of search helpers each. The
 * helper with the higher Priority runs first, and the next is only tried when
 * that one can't run at all: a helper that runs and finds nothing is the
 * result. */

#include <config.h>

#include <gtk/gtk.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-search-engine-advanced.h>
#include <libnemo-private/nemo-query.h>

#include <eel/eel-analyzer.h>

#include "test-check.h"
#include "test-scratch.h"
#include "test-search.h"

static void
write_file (const char *dir, const char *name, const char *contents, gssize len)
{
	char *path = g_build_filename (dir, name, NULL);

	if (!g_file_set_contents (path, contents, len, NULL)) {
		EEL_ANALYZER_SKIP ("infinite-loop") // g_error's for (;;) after a fatal g_log
		g_error ("could not write %s", path);
		EEL_ANALYZER_END
	}

	g_free (path);
}

/* Binary literals have NULs, so the length comes from the literal itself. */
#define WRITE_LITERAL(dir, name, lit) write_file ((dir), (name), (lit), sizeof (lit) - 1)

#ifndef G_OS_WIN32
static void
write_helper (const char *dir, const char *name, const char *mime,
	      int priority, const char *exec)
{
	char *text = g_strdup_printf ("[Nemo Search Helper]\n"
				      "TryExec=sh;\n"
				      "Exec=%s\n"
				      "MimeType=%s;\n"
				      "Priority=%d\n", exec, mime, priority);

	write_file (dir, name, text, -1);
	g_free (text);
}

/* The GIF's helper that ranks first names a program that isn't there; the
   BMP's runs, and finds nothing. */
static void
write_helpers (const char *data_home)
{
	char *dir = g_build_filename (data_home, NEMO_APP_SLUG, "search-helpers", NULL);

	g_mkdir_with_parents (dir, 0700);
	write_helper (dir, "gif-first.nemo_search_helper", "image/gif", 200,
		      "nemo-test-no-such-helper %s");
	write_helper (dir, "gif-second.nemo_search_helper", "image/gif", 100,
		      "sh -c 'echo the needle' %s");
	write_helper (dir, "bmp-first.nemo_search_helper", "image/bmp", 200,
		      "sh -c 'echo nothing here' %s");
	write_helper (dir, "bmp-second.nemo_search_helper", "image/bmp", 100,
		      "sh -c 'echo the needle' %s");
	g_free (dir);
}
#endif

/* One content search of dir. */
static char **
search (const char *dir, const char *pattern, gboolean regex, gboolean case_sensitive)
{
	NemoQuery *query = test_search_query (dir);

	nemo_query_set_content_pattern (query, pattern);
	nemo_query_set_use_content_regex (query, regex);
	nemo_query_set_content_case_sensitive (query, case_sensitive);

	return test_search_run (nemo_search_engine_advanced_new (), query, 20);
}

static void
check_plain_search (const char *dir)
{
	g_auto (GStrv) names = NULL;

	write_file (dir, "plain.txt", "the needle is here\n", -1);
	write_file (dir, "notes.md", "# heading\n\nthe needle is here too\n", -1);
	write_file (dir, "readme", "no extension, needle all the same\n", -1);
	write_file (dir, "other.txt", "nothing of interest\n", -1);
	/* A PNG header, then the word - binary, so it must not be read as text. */
	WRITE_LITERAL (dir, "image.png", "\x89PNG\r\n\x1a\n\x00\x00\x00\x0dneedle");
#ifndef G_OS_WIN32
	/* Neither has the word; only a helper's output can. */
	WRITE_LITERAL (dir, "picture.gif", "GIF89a\x01\x00\x01\x00\x00\x00\x00;");
	WRITE_LITERAL (dir, "picture.bmp", "BM\x3a\x00\x00\x00\x00\x00\x00\x00\x36\x00\x00\x00");
#endif

	names = search (dir, "needle", FALSE, FALSE);
	check (test_search_found (names, "plain.txt"));
	check (test_search_found (names, "notes.md"));
	check (test_search_found (names, "readme"));
	check (!test_search_found (names, "other.txt"));
	check (!test_search_found (names, "image.png"));
#ifndef G_OS_WIN32
	/* Through its second helper, and by one ranked below a helper that ran. */
	check (test_search_found (names, "picture.gif"));
	check (!test_search_found (names, "picture.bmp"));
#endif
}

/* Text in either Unicode spelling of an accent is found by a pattern in either (2026112815520017). */
static void
check_accents (void)
{
	/* "le cafe noir" with the e accented: precomposed, then e plus a combining accent. */
	static const char nfc[] = "le caf\xc3\xa9 noir\n";
	static const char nfd[] = "le cafe\xcc\x81 noir\n";
	static const char *patterns[] = { "caf\xc3\xa9", "cafe\xcc\x81", "CAF\xc3\x89" };
	g_autofree char *dir = test_scratch_dir ("nemo-search-accent-XXXXXX", NULL);

	write_file (dir, "nfc.txt", nfc, -1);
	write_file (dir, "nfd.txt", nfd, -1);
	write_file (dir, "plain.txt", "le cafe noir\n", -1);

	for (gsize i = 0; i < G_N_ELEMENTS (patterns); i++) {
		g_auto (GStrv) names = search (dir, patterns[i], FALSE, FALSE);
		int before = failures;

		check (test_search_found (names, "nfc.txt"));
		check (test_search_found (names, "nfd.txt"));
		check (!test_search_found (names, "plain.txt"));
		if (failures > before) {
			g_printerr ("  for pattern %" G_GSIZE_FORMAT "\n", i);
		}
	}
}

/* A regex that won't compile finds nothing, rather than every file (2026112815520112). */
static void
check_bad_regex (const char *dir)
{
	g_auto (GStrv) names = search (dir, "needle(", TRUE, FALSE);

	check (test_search_count (names) == 0);
}

int
main (int argc, char *argv[])
{
	char             *dir;

	char *scratch = test_scratch_config_home ("nemo-search-content-home-XXXXXX");
#ifndef G_OS_WIN32
	char *data_home = g_build_filename (scratch, "data", NULL);

	/* Read before anything asks GLib for it, which caches the path. */
	g_setenv ("XDG_DATA_HOME", data_home, TRUE);
	write_helpers (data_home);
	g_free (data_home);
#endif

	gtk_init_check (&argc, &argv);
	nemo_global_preferences_init ();

	dir = test_scratch_dir ("nemo-search-content-XXXXXX", NULL);
	check_plain_search (dir);
	check_accents ();
	check_bad_regex (dir);

	g_free (dir);
	g_free (scratch);

	if (failures > 0) {
		return 1;
	}

	g_print ("nemo-search-content: all checks passed\n");
	return 0;
}
