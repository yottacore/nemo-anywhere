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
	char *text;

	text = nemo_extract_folder_name ("photos.zip");
	check (g_strcmp0 (text, "photos") == 0);
	g_free (text);

	/* A two-part suffix comes off whole, so it isn't left as "photos.tar". */
	text = nemo_extract_folder_name ("photos.tar.gz");
	check (g_strcmp0 (text, "photos") == 0);
	g_free (text);

	text = nemo_extract_folder_name ("Photos.TAR.XZ");
	check (g_strcmp0 (text, "Photos") == 0);
	g_free (text);

	/* Only the archive suffix goes; anything else in the name stays. */
	text = nemo_extract_folder_name ("backup.2026-01-01.tar");
	check (g_strcmp0 (text, "backup.2026-01-01") == 0);
	g_free (text);

	check (nemo_extract_folder_name ("photos.txt") == NULL);
	check (nemo_extract_folder_name (".zip") == NULL);

	text = nemo_extract_folder_name (".tar.gz");
	check (g_strcmp0 (text, ".tar") == 0);
	g_free (text);

	/* The volume number goes with the suffix, so every part of a split
	   archive names the same folder. */
	text = nemo_extract_folder_name ("photos.7z.001");
	check (g_strcmp0 (text, "photos") == 0);
	g_free (text);

	text = nemo_extract_folder_name ("photos.7z.014");
	check (g_strcmp0 (text, "photos") == 0);
	g_free (text);

	text = nemo_extract_folder_name ("photos.tar.gz.002");
	check (g_strcmp0 (text, "photos") == 0);
	g_free (text);

	/* "." and ".." would unpack into the folder picked, or the one above. */
	check (nemo_extract_folder_name ("..zip") == NULL);
	check (nemo_extract_folder_name ("...zip") == NULL);
	check (nemo_extract_folder_name ("...7z.001") == NULL);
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
	char *text;

	text = nemo_extract_unique_name ("notes.txt", 1);
	check (g_strcmp0 (text, "notes (1).txt") == 0);
	g_free (text);

	text = nemo_extract_unique_name ("notes.txt", 7);
	check (g_strcmp0 (text, "notes (7).txt") == 0);
	g_free (text);

	/* Nothing to keep on the end, so the number goes on the end. */
	text = nemo_extract_unique_name ("README", 2);
	check (g_strcmp0 (text, "README (2)") == 0);
	g_free (text);

	/* A leading dot starts a hidden name rather than an extension, so the
	   whole of ".bashrc" is the name. */
	text = nemo_extract_unique_name (".bashrc", 1);
	check (g_strcmp0 (text, ".bashrc (1)") == 0);
	g_free (text);

	text = nemo_extract_unique_name (".config.json", 1);
	check (g_strcmp0 (text, ".config (1).json") == 0);
	g_free (text);
}

static void
check_sanitize (void)
{
	char *text;

	text = nemo_extract_sanitize_path ("photos/holiday.jpg");
	check (g_strcmp0 (text, "photos/holiday.jpg") == 0);
	g_free (text);

	/* An absolute path in an archive is still unpacked inside the folder
	   the person picked, never at the root. */
	text = nemo_extract_sanitize_path ("/etc/passwd");
	check (g_strcmp0 (text, "etc/passwd") == 0);
	g_free (text);

	/* The classic escape: every ".." goes, so nothing climbs out. */
	text = nemo_extract_sanitize_path ("../../../etc/passwd");
	check (g_strcmp0 (text, "etc/passwd") == 0);
	g_free (text);

	text = nemo_extract_sanitize_path ("photos/../../secrets/key");
	check (g_strcmp0 (text, "photos/secrets/key") == 0);
	g_free (text);

	/* A drive letter would leave the folder altogether. */
	text = nemo_extract_sanitize_path ("C:/Windows/System32/evil.dll");
	check (g_strcmp0 (text, "Windows/System32/evil.dll") == 0);
	g_free (text);

	/* A backslash separates on every platform, so no file is made with one in its name (2026112815520076). */
	text = nemo_extract_sanitize_path ("photos\\holiday.jpg");
	check (g_strcmp0 (text, "photos/holiday.jpg") == 0);
	g_free (text);
	text = nemo_extract_sanitize_path ("C:\\Windows\\evil.dll");
	check (g_strcmp0 (text, "Windows/evil.dll") == 0);
	g_free (text);

	/* Doubled, trailing and single-dot components are noise. */
	text = nemo_extract_sanitize_path ("photos//./holiday.jpg");
	check (g_strcmp0 (text, "photos/holiday.jpg") == 0);
	g_free (text);

	text = nemo_extract_sanitize_path ("photos/");
	check (g_strcmp0 (text, "photos") == 0);
	g_free (text);

	/* Nothing usable is left, so there is nothing to unpack. */
	check (nemo_extract_sanitize_path ("..") == NULL);
	check (nemo_extract_sanitize_path ("/") == NULL);
	check (nemo_extract_sanitize_path ("../..") == NULL);
	check (nemo_extract_sanitize_path ("C:") == NULL);

	/* A name Windows won't take is fixed up there and left alone elsewhere. */
	text = nemo_extract_sanitize_path ("a:b/c*d?e.txt");
#ifdef G_OS_WIN32
	check (g_strcmp0 (text, "a_b/c_d_e.txt") == 0);
#else
	check (g_strcmp0 (text, "a:b/c*d?e.txt") == 0);
#endif
	g_free (text);

	/* A device name gets "_" in front and a trailing dot or space becomes "_",
	   as 7-Zip does. */
	text = nemo_extract_sanitize_path ("CON/nul.txt/a./b ./c");
#ifdef G_OS_WIN32
	check (g_strcmp0 (text, "_CON/_nul.txt/a_/b__/c") == 0);
#else
	check (g_strcmp0 (text, "CON/nul.txt/a./b ./c") == 0);
#endif
	g_free (text);

	/* The archive core keeps its own lists, so it has to fix a name the way
	   the app does. */
	{
		static const char * const names[] = { "CON", "nul.txt", "Aux .log", "com9", "LPT\xc2\xb3.txt", "NUL.",
						      "COM10", "console", "a.", "a ", "x?. ", "a.b", ".con", NULL };

		for (int i = 0; names[i] != NULL; i++) {
			g_autofree char *app = nemo_file_name_make_valid (names[i]);

			text = nemo_extract_sanitize_path (names[i]);
			if (g_strcmp0 (text, app) != 0) {
				g_printerr ("FAIL: \"%s\": the app makes \"%s\", the archive core \"%s\"\n", names[i], app != NULL ? app : "(null)", text != NULL ? text : "(null)");
				failures++;
			}
			g_free (text);
		}
	}

	/* And it has to agree with the app's on every character but the 2
	   separators. */
	for (int c = 1; c < 128; c++) {
		char name[] = { 'a', (char) c, 'b', '\0' };
		gboolean app_refuses = nemo_file_name_find_bad_char (name) != NULL;
		gboolean core_changes;

		if (c == '/' || c == '\\') {
			continue;
		}
		text = nemo_extract_sanitize_path (name);
		core_changes = g_strcmp0 (text, name) != 0;
		if (app_refuses != core_changes) {
			g_printerr ("FAIL: character %d: the app %s it, the archive core %s it\n", c,
				    app_refuses ? "refuses" : "takes", core_changes ? "changes" : "keeps");
			failures++;
		}
		g_free (text);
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
	check_commands ();
	check_first_volume ();

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
