/* The parts of unpacking that can be decided without writing anything: which
 * names are offered an Extract menu at all, what folder an archive unpacks into
 * when each gets its own, how a name that is already taken is stepped along,
 * what a hostile entry path is reduced to, and what switches a command backend
 * is handed. The unpacking itself needs real archives and a real job queue, so
 * it isn't covered here. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>

#include <libnemo-private/nemo-extract.h>
#include <libnemo-private/nemo-file-utilities.h>
#include "test-check.h"
#include "test-argv.h"
#include "test-scratch.h"

/* Takes got, and says which name differed. */
static void
is_text (const char *name, char *got, const char *want)
{
	if (g_strcmp0 (got, want) != 0) {
		g_printerr ("FAIL: \"%s\" gives \"%s\", not \"%s\"\n", name, got != NULL ? got : "(null)", want != NULL ? want : "(null)");
		failures++;
	}
	g_free (got);
}

static void
check_recognition (void)
{
	check (nemo_extract_is_archive_name ("photos.zip"));
	check (nemo_extract_is_archive_name ("photos.tar.gz"));
	check (nemo_extract_is_archive_name ("photos.7z"));
	check (nemo_extract_is_archive_name ("photos.rar"));
	check (nemo_extract_is_archive_name ("notes.txt.gz"));

	/* Case doesn't matter, since archives arrive from every kind of
	   system, and Windows names them however it likes. */
	check (nemo_extract_is_archive_name ("PHOTOS.ZIP"));
	check (nemo_extract_is_archive_name ("Photos.Tar.Gz"));

	check (!nemo_extract_is_archive_name ("photos.txt"));
	check (!nemo_extract_is_archive_name ("photos"));

	/* A suffix and nothing else is a file called that, not an archive. */
	check (!nemo_extract_is_archive_name (".zip"));
	check (!nemo_extract_is_archive_name (".7z"));

	/* ".tar.gz" does have something in front of the suffix, though: it is a
	   hidden file named ".tar" that somebody gzipped. */
	check (nemo_extract_is_archive_name (".tar.gz"));

	/* A split archive: 7z numbers the volumes past the real extension, and
	   numbers the only one as well. */
	check (nemo_extract_is_archive_name ("photos.7z.001"));
	check (nemo_extract_is_archive_name ("photos.7z.017"));
	check (nemo_extract_is_archive_name ("photos.zip.001"));
	check (nemo_extract_is_archive_name ("photos.tar.gz.002"));

	/* Three digits after a dot, and an archive underneath them. Neither on
	   its own is enough. */
	check (!nemo_extract_is_archive_name ("photos.txt.001"));
	check (!nemo_extract_is_archive_name ("photos.7z.01"));
	check (!nemo_extract_is_archive_name ("photos.7z.0011"));
	check (!nemo_extract_is_archive_name ("photos.7z.abc"));
	check (!nemo_extract_is_archive_name (".7z.001"));
}

static void
check_folder_names (void)
{
	static const struct {
		const char *archive;
		const char *folder;
	} cases[] = {
		{ "photos.zip", "photos" },
		/* A two-part suffix comes off whole, so it isn't left as "photos.tar". */
		{ "photos.tar.gz", "photos" },
		{ "Photos.TAR.XZ", "Photos" },
		/* Only the archive suffix goes; anything else in the name stays. */
		{ "backup.2026-01-01.tar", "backup.2026-01-01" },
		{ "photos.txt", NULL },
		{ ".zip", NULL },
		{ ".tar.gz", ".tar" },
		/* The volume number goes with the suffix, so every part of a split
		   archive names the same folder. */
		{ "photos.7z.001", "photos" },
		{ "photos.7z.014", "photos" },
		{ "photos.tar.gz.002", "photos" },
		/* "." and ".." would unpack into the folder picked, or the one above. */
		{ "..zip", NULL },
		{ "...zip", NULL },
		{ "...7z.001", NULL },
	};

	for (guint i = 0; i < G_N_ELEMENTS (cases); i++) {
		is_text (cases[i].archive, nemo_extract_folder_name (cases[i].archive), cases[i].folder);
	}
}

static void
check_any_folder_names (void)
{
	static const struct {
		const char *archive;
		const char *folder;
	} cases[] = {
		{ "photos.zip", "photos" },
		{ "photos.tar.gz.002", "photos" },
		{ "photos.bin", "photos" },
		{ "photos.zip.bak", "photos.zip" },
		{ "photos", "photos (1)" },
		{ ".zip", ".zip (1)" },
		{ "..zip", "..zip (1)" },
		{ "...", "... (1)" },
		{ ".hidden", ".hidden (1)" },
		/* A name Windows won't take is fixed there the way an entry's is. */
#ifdef G_OS_WIN32
		{ "CON.zip", "_CON" },
		{ "nul.tar.gz", "_nul" },
		{ "Com1.7z.001", "_Com1" },
		{ "a..zip", "a_" },
		{ "aux.bin", "_aux" },
		{ "lpt2 .bin", "lpt2_" },
		{ "console.zip", "console" },
#else
		{ "CON.zip", "CON" },
		{ "nul.tar.gz", "nul" },
		{ "Com1.7z.001", "Com1" },
		{ "a..zip", "a." },
		{ "aux.bin", "aux" },
		{ "lpt2 .bin", "lpt2 " },
		{ "console.zip", "console" },
#endif
	};

	for (guint i = 0; i < G_N_ELEMENTS (cases); i++) {
		char *text = nemo_extract_any_folder_name (cases[i].archive);

		if (g_strcmp0 (text, cases[i].folder) != 0) {
			g_printerr ("FAIL: \"%s\" unpacks into \"%s\", not \"%s\"\n",
				    cases[i].archive, text != NULL ? text : "(null)", cases[i].folder);
			failures++;
		}
		g_free (text);
	}
}

static void
check_unique_names (void)
{
	static const struct {
		const char *name;
		int number;
		const char *unique;
	} cases[] = {
		{ "notes.txt", 1, "notes (1).txt" },
		{ "notes.txt", 7, "notes (7).txt" },
		/* Nothing to keep on the end, so the number goes on the end. */
		{ "README", 2, "README (2)" },
		/* A leading dot starts a hidden name rather than an extension, so the
		   whole of ".bashrc" is the name. */
		{ ".bashrc", 1, ".bashrc (1)" },
		{ ".config.json", 1, ".config (1).json" },
	};

	for (guint i = 0; i < G_N_ELEMENTS (cases); i++) {
		is_text (cases[i].name, nemo_extract_unique_name (cases[i].name, cases[i].number), cases[i].unique);
	}
}

static void
check_sanitize (void)
{
	static const struct {
		const char *path;
		const char *safe;
	} cases[] = {
		{ "photos/holiday.jpg", "photos/holiday.jpg" },
		/* An absolute path in an archive is still unpacked inside the folder
		   the person picked, never at the root. */
		{ "/etc/passwd", "etc/passwd" },
		/* The classic escape: every ".." goes, so nothing climbs out. */
		{ "../../../etc/passwd", "etc/passwd" },
		{ "photos/../../secrets/key", "photos/secrets/key" },
		/* A drive letter would leave the folder altogether. */
		{ "C:/Windows/System32/evil.dll", "Windows/System32/evil.dll" },
		/* A backslash separates on every platform, so no file is made with one in its name (2026112815520076). */
		{ "photos\\holiday.jpg", "photos/holiday.jpg" },
		{ "C:\\Windows\\evil.dll", "Windows/evil.dll" },
		/* Doubled, trailing and single-dot components are noise. */
		{ "photos//./holiday.jpg", "photos/holiday.jpg" },
		{ "photos/", "photos" },
		/* Nothing usable is left, so there is nothing to unpack. */
		{ "..", NULL },
		{ "/", NULL },
		{ "../..", NULL },
		{ "C:", NULL },
		/* A name Windows won't take is fixed up there and left alone elsewhere.
		   A device name gets "_" in front and a trailing dot or space becomes "_",
		   as 7-Zip does. */
#ifdef G_OS_WIN32
		{ "a:b/c*d?e.txt", "a_b/c_d_e.txt" },
		{ "CON/nul.txt/a./b ./c", "_CON/_nul.txt/a_/b__/c" },
#else
		{ "a:b/c*d?e.txt", "a:b/c*d?e.txt" },
		{ "CON/nul.txt/a./b ./c", "CON/nul.txt/a./b ./c" },
#endif
	};

	for (guint i = 0; i < G_N_ELEMENTS (cases); i++) {
		is_text (cases[i].path, nemo_extract_sanitize_path (cases[i].path), cases[i].safe);
	}
}

/* The archive core keeps its own lists, so it has to fix a name the way the app does. */
static void
check_agrees_with_app (void)
{
	static const char * const names[] = { "CON", "nul.txt", "Aux .log", "com9", "LPT\xc2\xb3.txt", "NUL.",
					      "COM10", "console", "a.", "a ", "x?. ", "a.b", ".con", NULL };

	for (int i = 0; names[i] != NULL; i++) {
		g_autofree char *app = nemo_file_name_make_valid (names[i]);
		g_autofree char *core = nemo_extract_sanitize_path (names[i]);

		if (g_strcmp0 (core, app) != 0) {
			g_printerr ("FAIL: \"%s\": the app makes \"%s\", the archive core \"%s\"\n", names[i], app != NULL ? app : "(null)", core != NULL ? core : "(null)");
			failures++;
		}
	}

	/* And on every character but the 2 separators. */
	for (int c = 1; c < 128; c++) {
		char name[] = { 'a', (char) c, 'b', '\0' };
		gboolean app_refuses = nemo_file_name_find_bad_char (name) != NULL;
		g_autofree char *core = NULL;
		gboolean core_changes;

		if (c == '/' || c == '\\') {
			continue;
		}
		core = nemo_extract_sanitize_path (name);
		core_changes = g_strcmp0 (core, name) != 0;
		if (app_refuses != core_changes) {
			g_printerr ("FAIL: character %d: the app %s it, the archive core %s it\n", c,
				    app_refuses ? "refuses" : "takes", core_changes ? "changes" : "keeps");
			failures++;
		}
	}
}

static void
check_commands (void)
{
	char **argv;

	argv = nemo_extract_build_command (NEMO_EXTRACT_BACKEND_7Z, "7z",
					   "/tmp/photos.7z", "/tmp/out", NULL);
	g_assert_nonnull (argv);
	check (!has_unexpanded (argv));
	check (g_strcmp0 (argv[0], "7z") == 0);
	/* "x" and not "e": the paths stored in the archive are the point. */
	check (g_strcmp0 (argv[1], "x") == 0);
	check (has_arg (argv, "-y"));
	check (has_arg (argv, "-o/tmp/out"));
	/* An archive named "a?.7z" is that one archive, not a pattern. */
	check (has_arg (argv, "-spd"));
	/* Given rather than asked for, or an encrypted archive stops for a
	   password on a console that isn't there. */
	check (has_arg (argv, "-p"));
	check (has_arg (argv, "--"));
	check (has_arg (argv, "/tmp/photos.7z"));
	g_strfreev (argv);

	argv = nemo_extract_build_command (NEMO_EXTRACT_BACKEND_7Z, "7z",
					   "/tmp/photos.7z", "/tmp/out", "hunter2");
	check (has_arg (argv, "-phunter2"));
	g_strfreev (argv);

	argv = nemo_extract_build_command (NEMO_EXTRACT_BACKEND_RAR, "unrar",
					   "/tmp/photos.rar", "/tmp/out", NULL);
	g_assert_nonnull (argv);
	check (!has_unexpanded (argv));
	check (g_strcmp0 (argv[1], "x") == 0);
	check (has_arg (argv, "-y"));
	check (has_arg (argv, "-p-"));
	/* rar reads the last argument as a destination only when it ends in a
	   separator; without one it would be taken for a file to extract. */
	check (has_prefix_arg (argv, "/tmp/out" G_DIR_SEPARATOR_S));
	g_strfreev (argv);

	argv = nemo_extract_build_command (NEMO_EXTRACT_BACKEND_RAR, "unrar",
					   "/tmp/photos.rar", "/tmp/out", "hunter2");
	check (has_arg (argv, "-phunter2"));
	check (!has_arg (argv, "-p-"));
	g_strfreev (argv);

	/* libarchive isn't a command, so there is no command line to build. */
	check (nemo_extract_build_command (NEMO_EXTRACT_BACKEND_LIBARCHIVE, "x",
					   "/tmp/photos.zip", "/tmp/out", NULL) == NULL);
	check (nemo_extract_build_command (NEMO_EXTRACT_BACKEND_NONE, "x",
					   "/tmp/photos.zip", "/tmp/out", NULL) == NULL);
}

/* Any volume stands for the first one, when that's there. */
static void
check_first_volume (void)
{
	static const char * const there[] = { "x.part01.rar", "x.part10.rar", "Y.PART1.RAR", "Y.PART3.RAR", "z.7z.001", "z.7z.002", NULL };
	static const struct {
		const char *name;
		const char *first;
	} cases[] = {
		{ "x.part10.rar", "x.part01.rar" },
		{ "x.part01.rar", "x.part01.rar" },
		{ "x.part2.rar",  "x.part2.rar" },	/* no part 1 that wide */
		{ "Y.PART3.RAR",  "Y.PART1.RAR" },
		{ "z.7z.002",     "z.7z.001" },
		{ "x.part.rar",   "x.part.rar" },
		{ ".part2.rar",   ".part2.rar" },
		{ "part2.rar",    "part2.rar" },
	};
	char *dir = test_scratch_dir ("nemo-extract-names-XXXXXX", NULL);
	guint i;

	for (i = 0; there[i] != NULL; i++) {
		char *path = g_build_filename (dir, there[i], NULL);

		check (g_file_set_contents (path, "x", 1, NULL));
		g_free (path);
	}
	for (i = 0; i < G_N_ELEMENTS (cases); i++) {
		char *path = g_build_filename (dir, cases[i].name, NULL);
		GFile *file = g_file_new_for_path (path);
		GFile *first = arc_extract_first_volume (file);
		char *name = g_file_get_basename (first);

		if (g_strcmp0 (name, cases[i].first) != 0) {
			g_printerr ("FAIL: %s starts at %s, not %s\n", cases[i].name, name, cases[i].first);
			failures++;
		}
		g_free (name);
		g_object_unref (first);
		g_object_unref (file);
		g_free (path);
	}
	g_free (dir);
}

int
main (void)
{
	check_recognition ();
	check_folder_names ();
	check_any_folder_names ();
	check_unique_names ();
	check_sanitize ();
	check_agrees_with_app ();
	check_commands ();
	check_first_volume ();

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
