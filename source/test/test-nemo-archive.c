/* The parts of archive creation that can be decided without writing anything:
 * which program would be used for a format and a set of options, what
 * switches it would be handed, how the name and the extension move together,
 * and how a volume size is read. The writing itself needs real files and a real
 * job queue, so it isn't covered here. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-archive.h>
#include <libnemo-private/nemo-archive-commands.h>
#include <libnemo-private/nemo-command-template.h>
#include <libnemo-private/nemo-config.h>
#include <libnemo-private/nemo-extract.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-global-preferences.h>
#ifdef G_OS_WIN32
#include <libnemo-private/nemo-launch-win32.h>
#endif

#include "test-scratch.h"
#include "test-check.h"
#include "test-argv.h"

/* Frees got, and says what it was when it isn't want. NULL is a want too. */
static gboolean
is_text (char *got, const char *want)
{
	gboolean same = g_strcmp0 (got, want) == 0;

	if (!same) {
		g_printerr ("  got \"%s\", wanted \"%s\"\n", got != NULL ? got : "(none)", want != NULL ? want : "(none)");
	}
	g_free (got);
	return same;
}

static void
check_extensions (void)
{
	/* Changing the format swaps the extension rather than stacking one on
	   top of the other, and the two-part ones are read whole. */
	check (is_text (nemo_archive_apply_extension ("photos.tar.gz", NEMO_ARCHIVE_FORMAT_ZIP), "photos.zip"));

	check (is_text (nemo_archive_apply_extension ("photos.zip", NEMO_ARCHIVE_FORMAT_TAR_XZ), "photos.tar.xz"));

	/* A dot in the name that isn't an archive suffix stays put. */
	check (is_text (nemo_archive_apply_extension ("report.v2", NEMO_ARCHIVE_FORMAT_7Z), "report.v2.7z"));

	/* A file called only ".zip" has no base to strip. */
	check (is_text (nemo_archive_strip_extension (".zip"), ".zip"));

	/* Case doesn't matter on the way in, but the suffix we write is ours. */
	check (is_text (nemo_archive_apply_extension ("Notes.ZIP", NEMO_ARCHIVE_FORMAT_ZIP), "Notes.zip"));
}

/* Builds a list of GFile * from uris. */
static GList *
files_for_uris (const char * const *uris)
{
	GList *files = NULL;
	int i;

	for (i = 0; uris[i] != NULL; i++) {
		files = g_list_prepend (files, g_file_new_for_uri (uris[i]));
	}

	return g_list_reverse (files);
}

/* Whether want is the name offered for the uris. */
static gboolean
suggests (const char * const *uris, gboolean whole_folder, NemoArchiveFormat format, const char *want)
{
	GList *files = files_for_uris (uris);
	gboolean same = is_text (nemo_archive_suggest_name (files, whole_folder, format), want);

	g_list_free_full (files, g_object_unref);
	return same;
}

/* The name offered for a selection. One item is named after itself; several borrow the folder's name only when they are the whole folder. */
static void
check_names (void)
{
	static const char * const one[] = { "file:///tmp/photos/holiday.jpg", NULL };
	static const char * const one_folder[] = { "file:///tmp/photos", NULL };
	static const char * const several[] = {
		"file:///tmp/photos/one.jpg", "file:///tmp/photos/two.jpg", NULL
	};
	static const char * const root[] = { "file:///", NULL };
	static const char * const one_archive[] = { "file:///tmp/photos/x.7z", NULL };
	static const char * const one_tarball[] = { "file:///tmp/photos/x.tar.gz", NULL };
	static const char * const one_upper[] = { "file:///tmp/photos/Photos.ZIP", NULL };

	/* A single file, extension and all, keeps its whole name - "holiday.jpg" compresses to "holiday.jpg.zip", not "holiday.zip". */
	check (suggests (one, FALSE, NEMO_ARCHIVE_FORMAT_ZIP, "holiday.jpg.zip"));

	/* A single folder is named after itself, and the two-part suffix is kept whole. */
	check (suggests (one_folder, FALSE, NEMO_ARCHIVE_FORMAT_TAR_GZ, "photos.tar.gz"));

	/* An archive already in the format asked for keeps its whole name, or the name offered is the file being read. 2026112815520002 */
	check (suggests (one_archive, FALSE, NEMO_ARCHIVE_FORMAT_7Z, "x.7z.7z"));
	check (suggests (one_archive, FALSE, NEMO_ARCHIVE_FORMAT_ZIP, "x.zip"));
	check (suggests (one_tarball, FALSE, NEMO_ARCHIVE_FORMAT_TAR_GZ, "x.tar.gz.tar.gz"));
	/* Where a drive ignores case, "Photos.zip" is the file being read too. */
	check (suggests (one_upper, FALSE, NEMO_ARCHIVE_FORMAT_ZIP, "Photos.ZIP.zip"));

	/* Everything in the folder: the archive takes the folder's name. */
	check (suggests (several, TRUE, NEMO_ARCHIVE_FORMAT_ZIP, "photos.zip"));

	/* The same files as a part of the folder: no name, so the user picks one rather than getting the folder's by accident. */
	check (suggests (several, FALSE, NEMO_ARCHIVE_FORMAT_ZIP, NULL));

	/* A root has no name to borrow. */
	check (suggests (root, FALSE, NEMO_ARCHIVE_FORMAT_ZIP, NULL));

	/* Nothing selected can't be compressed, so there is nothing to call it. */
	check (is_text (nemo_archive_suggest_name (NULL, TRUE, NEMO_ARCHIVE_FORMAT_ZIP), NULL));
}

/* The name each archive gets when a selection is compressed separately. */
static void
check_each_names (void)
{
	/* Named after the item, extension and all, the same as a single
	   selection would be offered. */
	check (is_text (nemo_archive_each_name ("holiday.jpg", NEMO_ARCHIVE_FORMAT_ZIP), "holiday.jpg.zip"));

	check (is_text (nemo_archive_each_name ("photos", NEMO_ARCHIVE_FORMAT_TAR_GZ), "photos.tar.gz"));

	/* An archive suffix is kept rather than swapped. There is no name field
	   to correct here, so swapping it would put the new archive on top of
	   the file being read. */
	check (is_text (nemo_archive_each_name ("old.zip", NEMO_ARCHIVE_FORMAT_ZIP), "old.zip.zip"));

	check (is_text (nemo_archive_each_name ("notes.rar", NEMO_ARCHIVE_FORMAT_ZIP), "notes.rar.zip"));

	/* Nothing an archive could be named after or written to. */
	check (nemo_archive_each_name (NULL, NEMO_ARCHIVE_FORMAT_ZIP) == NULL);
	check (nemo_archive_each_name ("", NEMO_ARCHIVE_FORMAT_ZIP) == NULL);
	check (nemo_archive_each_name (".", NEMO_ARCHIVE_FORMAT_ZIP) == NULL);
	check (nemo_archive_each_name ("photos/holiday.jpg", NEMO_ARCHIVE_FORMAT_ZIP) == NULL);
}

/* The name each archive of one job is written under, for its source. */
static char *
each_destination (GPtrArray *destinations,
		  guint      index)
{
	GFile *file = g_ptr_array_index (destinations, index);

	return file != NULL ? g_file_get_basename (file) : NULL;
}

static gboolean
each_destination_is (GPtrArray  *destinations,
		     guint       index,
		     const char *wanted)
{
	char *name = each_destination (destinations, index);
	gboolean same = g_strcmp0 (name, wanted) == 0;

	if (!same) {
		g_printerr ("  archive %u is \"%s\", not \"%s\"\n", index, name != NULL ? name : "(none)", wanted != NULL ? wanted : "(none)");
	}
	g_free (name);
	return same;
}

/* Item 4, Code review 20261128: 2 items of one name, from 2 folders or in 2 cases, get 2 archives, so neither is written over the other. A number never takes the name another item has of its own. */
static void
check_each_destinations (void)
{
	static const char * const paths[] = {
		"/a/report.txt", "/b/report.txt", "/c/report.txt (1)", "/d/Report.txt", "/", "/e/notes", NULL,
	};
	GFile *folder = g_file_new_for_path ("/out");
	GList *sources = NULL;
	GPtrArray *destinations;
	guint i;

	for (i = 0; paths[i] != NULL; i++) {
		sources = g_list_append (sources, g_file_new_for_path (paths[i]));
	}

	destinations = nemo_archive_each_destinations (sources, folder, NEMO_ARCHIVE_FORMAT_ZIP);
	check (destinations->len == 6);
	check (each_destination_is (destinations, 0, "report.txt.zip"));
	check (each_destination_is (destinations, 1, "report.txt (2).zip"));
	check (each_destination_is (destinations, 2, "report.txt (1).zip"));
	check (each_destination_is (destinations, 3, "Report.txt (3).zip"));
	check (each_destination_is (destinations, 4, NULL));
	check (each_destination_is (destinations, 5, "notes.zip"));
	for (i = 0; i < destinations->len; i++) {
		GFile *file = g_ptr_array_index (destinations, i);
		GFile *parent = file != NULL ? g_file_get_parent (file) : NULL;

		check (file == NULL || g_file_equal (parent, folder));
		g_clear_object (&parent);
	}
	g_ptr_array_unref (destinations);

	/* The number goes before the whole extension, which stays as the format has it. */
	destinations = nemo_archive_each_destinations (g_list_nth (sources, 5), folder, NEMO_ARCHIVE_FORMAT_TAR_GZ);
	check (each_destination_is (destinations, 0, "notes.tar.gz"));
	g_ptr_array_unref (destinations);
	sources = g_list_append (sources, g_file_new_for_path ("/f/notes"));
	destinations = nemo_archive_each_destinations (g_list_nth (sources, 5), folder, NEMO_ARCHIVE_FORMAT_TAR_GZ);
	check (destinations->len == 2);
	check (each_destination_is (destinations, 0, "notes.tar.gz"));
	check (each_destination_is (destinations, 1, "notes (1).tar.gz"));
	g_ptr_array_unref (destinations);

	/* What tells 2 names apart. */
	{
		char *upper = nemo_archive_name_fold ("REPORT.TXT.ZIP");
		char *lower = nemo_archive_name_fold ("report.txt.zip");

		check (g_strcmp0 (upper, lower) == 0);
		g_free (lower);
		g_free (upper);
	}

	g_list_free_full (sources, g_object_unref);
	g_object_unref (folder);
}

static void
check_sizes (void)
{
	guint64 bytes = 0;

	/* The suffixes an archiver uses, and the "B" that comes with them. */
	check (nemo_archive_parse_size ("700 MB", &bytes) && bytes == 700ULL * 1024 * 1024);
	check (nemo_archive_parse_size ("700m", &bytes) && bytes == 700ULL * 1024 * 1024);
	check (nemo_archive_parse_size ("1 GB", &bytes) && bytes == 1024ULL * 1024 * 1024);
	check (nemo_archive_parse_size ("1.5g", &bytes) && bytes == 1610612736ULL);

	/* A bare number is bytes, not the last unit used. */
	check (nemo_archive_parse_size ("4096", &bytes) && bytes == 4096);

	/* Nothing usable is a refusal, not a zero - a zero would silently mean
	   "one volume" and quietly drop the split. */
	check (!nemo_archive_parse_size ("", &bytes));
	check (!nemo_archive_parse_size ("lots", &bytes));
	check (!nemo_archive_parse_size ("100 quatloos", &bytes));
	check (!nemo_archive_parse_size ("0", &bytes));
	check (!nemo_archive_parse_size ("-5m", &bytes));

	/* MB and MiB have always meant the same binary unit here, so the "i"
	   spelling the dropdown offers has to be readable too. */
	check (nemo_archive_parse_size ("2 GiB", &bytes) && bytes == 2ULL * 1024 * 1024 * 1024);
	check (nemo_archive_parse_size ("4480 MiB", &bytes) && bytes == 4480ULL * 1024 * 1024);
	check (nemo_archive_parse_size ("100mib", &bytes) && bytes == 100ULL * 1024 * 1024);

	/* A size written out comes back the same way it went in, and says which
	   unit it means. */
	check (is_text (nemo_archive_format_size (700ULL * 1024 * 1024), "700 MiB"));
	check (is_text (nemo_archive_format_size (2ULL * 1024 * 1024 * 1024), "2 GiB"));
}

/* Each volume size says what it's for, and still reads as its size. */
static void
check_volume_presets (void)
{
	static const struct {
		const char *label;
		guint64     bytes;
	} wanted[] = {
		{ "25 MiB (email)",             25ULL * 1024 * 1024 },
		{ "100 MiB (upload limits)",    100ULL * 1024 * 1024 },
		{ "700 MiB (CD)",               700ULL * 1024 * 1024 },
		{ "2 GiB (old 32-bit tools)",   2ULL * 1024 * 1024 * 1024 },
		{ "4,095 MiB (max FAT32 size)", 4095ULL * 1024 * 1024 },
		{ "4,480 MiB (DVD)",            4480ULL * 1024 * 1024 },
		{ "8,140 MiB (dual-layer DVD)", 8140ULL * 1024 * 1024 },
		{ "23 GiB (Blu-ray)",           23ULL * 1024 * 1024 * 1024 },
	};
	const char *label;
	const char *size;
	guint64 bytes;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (wanted); i++) {
		label = nemo_archive_volume_preset (i, &size);
		check (g_strcmp0 (label, wanted[i].label) == 0);

		bytes = 0;
		check (nemo_archive_parse_size (label, &bytes) && bytes == wanted[i].bytes);
		bytes = 0;
		check (nemo_archive_parse_size (size, &bytes) && bytes == wanted[i].bytes);

		check (nemo_archive_volume_preset_find (label) == (int) i);
		check (nemo_archive_volume_preset_find (size) == (int) i);
	}
	check (nemo_archive_volume_preset (G_N_ELEMENTS (wanted), &size) == NULL);

	/* Spaces around a preset are no different. */
	check (nemo_archive_parse_size ("  4,095 MiB (max FAT32 size) ", &bytes) &&
	       bytes == 4095ULL * 1024 * 1024);
	check (nemo_archive_volume_preset_find ("2 GiB") == 3);

	/* Typed sizes read as they always have. */
	check (nemo_archive_volume_preset_find ("1 GiB") == -1);
	check (nemo_archive_volume_preset_find (NULL) == -1);
	check (nemo_archive_parse_size ("1 GiB", &bytes) && bytes == 1024ULL * 1024 * 1024);
	/* Commented out: a typed size takes the grouping comma the presets show
	   since 2026101308213019, checked in check_typed_sizes. */
	/* check (!nemo_archive_parse_size ("4,095 MiB", &bytes)); */
	check (!nemo_archive_parse_size ("4,095 MiB (max FAT32", &bytes));
	check (!nemo_archive_parse_size ("4095 MiB (CD)", &bytes));
}

/* A typed size that can't be read has to be refused, since the dialog can only
   keep Compress grayed for a size the parser turns down. One that comes out
   under a byte would mean no volumes at all. */
static void
check_typed_sizes (void)
{
	guint64 bytes;

	/* Grouped as the presets are written. */
	bytes = 0;
	check (nemo_archive_parse_size ("4,000 MiB", &bytes) && bytes == 4000ULL * 1024 * 1024);
	bytes = 0;
	check (nemo_archive_parse_size ("4,095 MiB", &bytes) && bytes == 4095ULL * 1024 * 1024);
	bytes = 0;
	check (nemo_archive_parse_size ("1,048,576", &bytes) && bytes == 1048576);
	bytes = 0;
	check (nemo_archive_parse_size ("1,000.5 KiB", &bytes) && bytes == 1024512);

	/* A comma anywhere else is no grouping, and "1,5" may mean 1.5. */
	check (!nemo_archive_parse_size ("1,5 GiB", &bytes));
	check (!nemo_archive_parse_size ("4,0000 MiB", &bytes));
	check (!nemo_archive_parse_size ("40,00 MiB", &bytes));
	check (!nemo_archive_parse_size (",400 MiB", &bytes));
	check (!nemo_archive_parse_size ("400, MiB", &bytes));
	check (!nemo_archive_parse_size ("1,,000 MiB", &bytes));
	check (!nemo_archive_parse_size ("1.000,5 MiB", &bytes));

	/* Numbers strtod takes that aren't sizes. */
	check (!nemo_archive_parse_size ("lots", &bytes));
	check (!nemo_archive_parse_size ("nan", &bytes));
	check (!nemo_archive_parse_size ("inf GiB", &bytes));
	check (!nemo_archive_parse_size ("0x10 MiB", &bytes));
	check (!nemo_archive_parse_size ("1e3 MiB", &bytes));
	check (!nemo_archive_parse_size ("+5 MiB", &bytes));
	check (!nemo_archive_parse_size ("0.0001 KiB", &bytes));
	check (!nemo_archive_parse_size ("99999999999 TiB", &bytes));
	bytes = 0;
	check (nemo_archive_parse_size (".5 KiB", &bytes) && bytes == 512);
}

/* The store choices the Compress dialog offers: what the writers that can do
   the password and volumes asked for can keep. */
static void
check_link_stores (void)
{
	NemoArchiveOptions options;
	gboolean seven = nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z);
	gboolean rar = nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_RAR);
	guint library = ARC_STORES_SYMLINKS | ARC_STORES_JUNCTIONS_AS_SYMLINKS;

	if (!seven || !rar) {
		g_printerr ("note: 7z %s, rar %s here\n", seven ? "found" : "missing",
			    rar ? "found" : "missing");
	}

	nemo_archive_options_init (&options);
	check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_TAR, &options) == library);
	check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_ZIP, &options) == library);
	check (!nemo_archive_links_cost_threads (NEMO_ARCHIVE_FORMAT_ZIP, &options));

	/* 7-Zip as it is on Windows, where it keeps no links. */
	nemo_archive_set_7z_keeps_links (FALSE);
	check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_7Z, &options) == library);
	check (nemo_archive_links_cost_threads (NEMO_ARCHIVE_FORMAT_7Z, &options) == seven);

	/* A password or volumes need 7-Zip, so nothing is left to store with. */
	options.password = g_strdup ("secret");
	check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_7Z, &options) == 0);
	check (!nemo_archive_links_cost_threads (NEMO_ARCHIVE_FORMAT_7Z, &options));
	/* A zip with one is the library's own, which keeps them. */
	check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_ZIP, &options) == library);
	g_clear_pointer (&options.password, g_free);
	options.split_size = 100ULL * 1024 * 1024;
	check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_7Z, &options) == 0);
	check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_ZIP, &options) == 0);
	if (rar) {
		check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_RAR, &options) ==
		       (ARC_STORES_SYMLINKS | ARC_STORES_JUNCTIONS));
	}

	/* 7-Zip elsewhere keeps them, and does it on every thread. */
	nemo_archive_set_7z_keeps_links (TRUE);
	check (nemo_archive_options_link_stores (NEMO_ARCHIVE_FORMAT_7Z, &options) ==
	       (seven ? ARC_STORES_SYMLINKS : 0));
	options.split_size = 0;
	check (!nemo_archive_links_cost_threads (NEMO_ARCHIVE_FORMAT_7Z, &options));

	/* With 7-Zip hidden the library writes the 7z either way. */
	nemo_archive_set_7z_keeps_links (FALSE);
	nemo_archive_hide_backend (NEMO_ARCHIVE_BACKEND_7Z, TRUE);
	check (!nemo_archive_links_cost_threads (NEMO_ARCHIVE_FORMAT_7Z, &options));
	nemo_archive_hide_backend (NEMO_ARCHIVE_BACKEND_7Z, FALSE);

#ifdef G_OS_WIN32
	nemo_archive_set_7z_keeps_links (FALSE);
#else
	nemo_archive_set_7z_keeps_links (TRUE);
#endif
	nemo_archive_options_clear (&options);
}

static void
check_volume_names (void)
{
	/* 7z hangs the number off the end of the whole name. */
	check (is_text (nemo_archive_volume_name ("photos.7z", NEMO_ARCHIVE_BACKEND_7Z, 1, 3), "photos.7z.001"));

	check (is_text (nemo_archive_volume_name ("photos.zip", NEMO_ARCHIVE_BACKEND_7Z, 12, 3), "photos.zip.012"));

	/* rar puts it in front of the extension instead. */
	check (is_text (nemo_archive_volume_name ("photos.rar", NEMO_ARCHIVE_BACKEND_RAR, 1, 1), "photos.part1.rar"));

	check (is_text (nemo_archive_volume_name ("photos.rar", NEMO_ARCHIVE_BACKEND_RAR, 3, 2), "photos.part03.rar"));

	/* Only the last dot is the extension, and a name with none still works. */
	check (is_text (nemo_archive_volume_name ("backup.2026.rar", NEMO_ARCHIVE_BACKEND_RAR, 1, 1), "backup.2026.part1.rar"));

	check (is_text (nemo_archive_volume_name ("photos", NEMO_ARCHIVE_BACKEND_RAR, 1, 1), "photos.part1"));
}

/* The bug this covers: a split that fits in one volume still came out numbered,
   so an archive that wasn't split at all came out as "name.7z.001". */
static void
check_volume_collapse (const char *scratch)
{
	struct {
		NemoArchiveBackend backend;
		const char *archive;
		const char *first;
		const char *second;
	} cases[] = {
		{ NEMO_ARCHIVE_BACKEND_7Z,  "one.7z",  "one.7z.001",     NULL },
		{ NEMO_ARCHIVE_BACKEND_7Z,  "many.7z", "many.7z.001",    "many.7z.002" },
		{ NEMO_ARCHIVE_BACKEND_RAR, "one.rar", "one.part1.rar",  NULL },
		{ NEMO_ARCHIVE_BACKEND_RAR, "many.rar", "many.part1.rar", "many.part2.rar" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++) {
		GFile *dir = g_file_new_for_path (scratch);
		GFile *destination = g_file_get_child (dir, cases[i].archive);
		GFile *first = g_file_get_child (dir, cases[i].first);
		GFile *written;
		char *name;

		check (g_file_replace_contents (first, "x", 1, NULL, FALSE, G_FILE_CREATE_NONE, NULL, NULL, NULL));

		if (cases[i].second != NULL) {
			GFile *second = g_file_get_child (dir, cases[i].second);

			check (g_file_replace_contents (second, "x", 1, NULL, FALSE, G_FILE_CREATE_NONE, NULL, NULL, NULL));
			g_object_unref (second);
		}

		written = nemo_archive_collapse_volume (destination, cases[i].backend);
		name = g_file_get_basename (written);

		if (cases[i].second == NULL) {
			/* The only volume takes the name that was asked for. */
			check (g_strcmp0 (name, cases[i].archive) == 0);
			check (g_file_query_exists (destination, NULL));
			check (!g_file_query_exists (first, NULL));
		} else {
			/* A real split keeps its numbering, and the name is the
			   volume unpacking has to start from. */
			check (g_strcmp0 (name, cases[i].first) == 0);
			check (!g_file_query_exists (destination, NULL));
			check (g_file_query_exists (first, NULL));
		}

		g_free (name);
		g_object_unref (written);
		g_object_unref (first);
		g_object_unref (destination);
		g_object_unref (dir);
	}
}

/* 7-Zip first for 7z, since the library's writer runs on one thread. The
   library still gets it where 7-Zip is missing, and on Windows for a job
   that keeps links, which 7-Zip leaves out there. */
static void
check_7z_writer (void)
{
	NemoArchiveOptions options;
	gboolean seven = nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z);
	NemoArchiveBackend plain = seven ? NEMO_ARCHIVE_BACKEND_7Z : NEMO_ARCHIVE_BACKEND_LIBARCHIVE;

	if (!seven) {
		g_printerr ("note: no 7z command here, 7-Zip first not checked\n");
	}

	nemo_archive_options_init (&options);
	options.links.symlinks = ARC_LINK_IGNORE;
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_7Z, &options) == plain);

	/* Solid as well, which only 7-Zip has, so links win over it. */
	options.links.symlinks = ARC_LINK_STORE_SYMLINK;
	options.solid = TRUE;
#ifdef G_OS_WIN32
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_7Z, &options) ==
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
#else
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_7Z, &options) == plain);
#endif

	/* A password still needs 7-Zip, links or not. */
	options.password = g_strdup ("secret");
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_7Z, &options) ==
	       (seven ? NEMO_ARCHIVE_BACKEND_7Z : NEMO_ARCHIVE_BACKEND_NONE));
	nemo_archive_options_clear (&options);

	/* Other formats keep the library first. */
	nemo_archive_options_init (&options);
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_ZIP, &options) ==
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);

	nemo_archive_hide_backend (NEMO_ARCHIVE_BACKEND_7Z, TRUE);
	check (!nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z));
	options.links.symlinks = ARC_LINK_IGNORE;
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_7Z, &options) ==
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	nemo_archive_hide_backend (NEMO_ARCHIVE_BACKEND_7Z, FALSE);
	check (nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z) == seven);
	nemo_archive_options_clear (&options);
}

static void
check_backends (void)
{
	NemoArchiveOptions options;

	/* The tar family and a plain zip are libarchive's, and it is always
	   linked in - none of them can depend on an installed program. */
	nemo_archive_options_init (&options);
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_TAR, &options) ==
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_TAR_GZ, &options) ==
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_ZIP, &options) ==
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	check (nemo_archive_format_available (NEMO_ARCHIVE_FORMAT_TAR));

	/* An encrypted zip is still libarchive's - it writes AES itself. */
	options.password = g_strdup ("secret");
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_ZIP, &options) ==
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);

	/* An encrypted 7z isn't: libarchive has no write-side encryption for
	   it at all, so an encrypted one has to go to 7z or come back as
	   nothing. Stated against the capability rather than against the
	   choice, because on a box that has 7z the choice would come out right
	   for the wrong reason. */
	check ((nemo_archive_backend_caps (NEMO_ARCHIVE_FORMAT_7Z,
					   NEMO_ARCHIVE_BACKEND_LIBARCHIVE) &
		NEMO_ARCHIVE_CAP_PASSWORD) == 0);
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_7Z, &options) !=
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	nemo_archive_options_clear (&options);

	/* Same for splitting, which libarchive can't write in any format. */
	nemo_archive_options_init (&options);
	options.split_size = 700ULL * 1024 * 1024;
	check ((nemo_archive_backend_caps (NEMO_ARCHIVE_FORMAT_ZIP,
					   NEMO_ARCHIVE_BACKEND_LIBARCHIVE) &
		NEMO_ARCHIVE_CAP_SPLIT) == 0);
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_ZIP, &options) !=
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	nemo_archive_options_clear (&options);

	/* rar is never libarchive's to write, whatever the options. */
	nemo_archive_options_init (&options);
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_RAR, &options) !=
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	check (nemo_archive_backend_caps (NEMO_ARCHIVE_FORMAT_RAR,
					  NEMO_ARCHIVE_BACKEND_LIBARCHIVE) == 0);

	/* Storing links, a solid archive and a recovery record are preferences,
	   not requirements: a plain tar still gets written even with all 3
	   asked for, and by libarchive, which can honor none of them. */
	options.links.symlinks = ARC_LINK_STORE_SYMLINK;
	options.solid = TRUE;
	options.recovery_record = TRUE;
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_TAR, &options) ==
	       NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	/* Same for a 7z - which writer gets it depends on what is installed,
	   but it does get written. */
	check (nemo_archive_pick_backend (NEMO_ARCHIVE_FORMAT_7Z, &options) !=
	       NEMO_ARCHIVE_BACKEND_NONE);
	nemo_archive_options_clear (&options);

	/* A link 7z keeps on Windows comes back as junk anywhere but 7-Zip
	   there, so it doesn't offer to keep them. */
#ifdef G_OS_WIN32
	check ((nemo_archive_backend_caps (NEMO_ARCHIVE_FORMAT_7Z, NEMO_ARCHIVE_BACKEND_7Z) &
		NEMO_ARCHIVE_CAP_STORE_LINKS) == 0);
	check ((nemo_archive_backend_caps (NEMO_ARCHIVE_FORMAT_ZIP, NEMO_ARCHIVE_BACKEND_7Z) &
		NEMO_ARCHIVE_CAP_STORE_LINKS) == 0);
#else
	check ((nemo_archive_backend_caps (NEMO_ARCHIVE_FORMAT_7Z, NEMO_ARCHIVE_BACKEND_7Z) &
		NEMO_ARCHIVE_CAP_STORE_LINKS) != 0);
#endif
	/* The library's 7z writer keeps links, which is what it is still used
	   for on Windows. */
	check ((nemo_archive_backend_caps (NEMO_ARCHIVE_FORMAT_7Z, NEMO_ARCHIVE_BACKEND_LIBARCHIVE) &
		NEMO_ARCHIVE_CAP_STORE_LINKS) != 0);

	check_7z_writer ();
}

static int
arg_index (char **argv, const char *arg)
{
	int i;

	for (i = 0; argv != NULL && argv[i] != NULL; i++) {
		if (strcmp (argv[i], arg) == 0) {
			return i;
		}
	}
	return -1;
}

/* The line for a job on /tmp/out, with the format's own extension. Returns: (transfer full): free with g_strfreev */
static char **
command_by (const char *program, NemoArchiveBackend backend, const NemoArchiveOptions *options, GList *names, GList *skip)
{
	g_autofree char *archive = g_strconcat ("/tmp/out", nemo_archive_format_extension (options->format), NULL);

	return nemo_archive_build_command (backend, options->format, options, program, archive, names, skip);
}

/* The same for the run ahead of it. Returns: (transfer full): free with g_strfreev */
static char **
links_command_by (const char *program, NemoArchiveBackend backend, const NemoArchiveOptions *options, GList *names)
{
	g_autofree char *archive = g_strconcat ("/tmp/out", nemo_archive_format_extension (options->format), NULL);

	return nemo_archive_build_links_command (backend, options->format, options, program, archive, names);
}

static const char *
program_of (NemoArchiveBackend backend)
{
	return backend == NEMO_ARCHIVE_BACKEND_RAR ? "rar" : "7z";
}

/* Returns: (transfer full): free with g_strfreev */
static char **
command_for (NemoArchiveBackend backend, const NemoArchiveOptions *options, GList *names, GList *skip)
{
	return command_by (program_of (backend), backend, options, names, skip);
}

/* Returns: (transfer full): free with g_strfreev */
static char **
links_command_for (NemoArchiveBackend backend, const NemoArchiveOptions *options, GList *names)
{
	return links_command_by (program_of (backend), backend, options, names);
}

/* The run ahead of the real one, which puts in the links that lead nowhere as links while links are otherwise followed. It keeps links whatever the box says, and leaves to the real run what would stop it adding to the archive. */
static void
check_links_command (void)
{
	NemoArchiveOptions options;
	GList *names = g_list_append (NULL, (gpointer) "held/gone");
	char **argv;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_RAR;
	options.links.symlinks = ARC_LINK_IGNORE;
	options.password = g_strdup ("secret");
	options.encrypt_names = TRUE;
	options.recovery_record = TRUE;
	options.lock = TRUE;

	argv = links_command_for (NEMO_ARCHIVE_BACKEND_RAR, &options, names);
	check (argv != NULL);
	check (!has_unexpanded (argv));
	check (has_arg (argv, "-ol"));
	/* -r, on a line edited in the settings, would take every "gone" under held; the last one said wins. */
	check (arg_index (argv, "-r-") > arg_index (argv, "-r"));
	check (has_arg (argv, "-hpsecret"));
	check (!has_arg (argv, "-k"));
	check (!has_prefix_arg (argv, "-rr"));
	check (has_arg (argv, "held/gone"));
	g_strfreev (argv);

	/* A selected link that leads nowhere named @gone: rar would load a list file called gone. 7z takes the name as it is. */
	{
		GList *at = g_list_append (NULL, (gpointer) "@gone");

		argv = links_command_for (NEMO_ARCHIVE_BACKEND_RAR, &options, at);
		check (has_arg (argv, "./@gone"));
		check (!has_arg (argv, "@gone"));
		g_strfreev (argv);
		options.format = NEMO_ARCHIVE_FORMAT_7Z;
		argv = command_for (NEMO_ARCHIVE_BACKEND_7Z, &options, at, NULL);
		check (has_arg (argv, "@gone"));
		g_strfreev (argv);
		options.format = NEMO_ARCHIVE_FORMAT_RAR;
		g_list_free (at);
	}

	/* The real run still follows. */
	argv = command_for (NEMO_ARCHIVE_BACKEND_RAR, &options, names, NULL);
	check (!has_arg (argv, "-ol"));
	check (!has_arg (argv, "-r-"));
	/* A named folder goes in whole without -r, and with it a picked a.txt brings every a.txt below. */
	check (!has_arg (argv, "-r"));
	check (has_arg (argv, "-k"));
	/* The names it prints have to match ours. */
	check (has_arg (argv, "-scfr"));
	g_strfreev (argv);
	nemo_archive_options_clear (&options);

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	options.links.symlinks = ARC_LINK_IGNORE;
	options.password = g_strdup ("secret");
	options.encrypt_names = TRUE;

	argv = links_command_for (NEMO_ARCHIVE_BACKEND_7Z, &options, names);
	check (argv != NULL);
	check (!has_unexpanded (argv));
#ifdef G_OS_WIN32
	/* No -snl on Windows, so the run is never made there. */
	check (!has_arg (argv, "-snl"));
#else
	check (has_arg (argv, "-snl"));
#endif
	check (has_arg (argv, "-spd"));
	check (has_arg (argv, "-mhe=on"));
	check (has_arg (argv, "held/gone"));
	g_strfreev (argv);

	argv = command_for (NEMO_ARCHIVE_BACKEND_7Z, &options, names, NULL);
	check (!has_arg (argv, "-snl"));
	g_strfreev (argv);
	nemo_archive_options_clear (&options);

	g_list_free (names);
}

/* rar: every option the user asked for has to be on the command line, or it is silently not honored. */
static void
check_rar_command (GList *names)
{
	NemoArchiveOptions options;
	char **argv;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_RAR;
	options.level = NEMO_ARCHIVE_LEVEL_MAX;
	options.password = g_strdup ("secret");
	options.encrypt_names = TRUE;
	options.split_size = 100ULL * 1024 * 1024;
	options.solid = TRUE;
	options.dedupe = TRUE;
	options.recovery_record = TRUE;
	options.lock = TRUE;

	argv = command_for (NEMO_ARCHIVE_BACKEND_RAR, &options, names, NULL);
	nemo_archive_options_clear (&options);
	if (argv == NULL) {
		g_printerr ("FAIL %s:%d: no rar command line built\n", __FILE__, __LINE__);
		failures++;
		return;
	}

	check (g_strcmp0 (argv[0], "rar") == 0);
	check (g_strcmp0 (argv[1], "a") == 0);
	check (!has_unexpanded (argv));
	check (has_arg (argv, "-m5"));
	check (has_prefix_arg (argv, "-mt"));
	/* Encrypted names means -hp, and -p would leave the list readable. */
	check (has_arg (argv, "-hpsecret"));
	check (!has_arg (argv, "-psecret"));
	check (has_arg (argv, "-v104857600b"));
	check (has_arg (argv, "-s"));
	check (has_arg (argv, "-oi"));
	check (has_prefix_arg (argv, "-rr"));
	check (has_arg (argv, "-k"));
	/* The archive and the names come after the end-of-switches marker, so a file whose name starts with a dash is a file. */
	check (has_arg (argv, "--"));
	check (has_arg (argv, "/tmp/out.rar"));
	check (has_arg (argv, "a folder"));
	g_strfreev (argv);
}

/* The options left off have to be absent, not defaulted on by the tool: rar makes solid archives by default, so -s- has to be explicit. */
static void
check_rar_defaults (GList *names)
{
	NemoArchiveOptions options;
	char **argv;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_RAR;
	options.solid = FALSE;
	options.recovery_record = FALSE;

	argv = command_for (NEMO_ARCHIVE_BACKEND_RAR, &options, names, NULL);
	check (has_arg (argv, "-s-"));
	check (!has_prefix_arg (argv, "-rr"));
	check (!has_arg (argv, "-k"));
	check (!has_prefix_arg (argv, "-p"));
	check (!has_prefix_arg (argv, "-hp"));
	g_strfreev (argv);
	nemo_archive_options_clear (&options);
}

/* Links: -ol keeps them. Not keeping them means following, which is what rar does with no switch; -ola and -ol- would keep or drop them. A linked folder that isn't followed is named as left out. */
static void
check_link_switches (GList *names)
{
	NemoArchiveOptions options;
	GList *skip = g_list_append (NULL, (gpointer) "a folder/linked");
	char **argv;

	/* rar would read -x@x as a list file named x. */
	skip = g_list_append (skip, (gpointer) "@x");

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_RAR;
	options.links.symlinks = ARC_LINK_STORE_SYMLINK;
	argv = command_for (NEMO_ARCHIVE_BACKEND_RAR, &options, names, NULL);
	check (has_arg (argv, "-ol"));
	check (!has_arg (argv, "-ola") && !has_arg (argv, "-ol-"));
	g_strfreev (argv);

	options.links.symlinks = ARC_LINK_FOLLOW;
	argv = command_for (NEMO_ARCHIVE_BACKEND_RAR, &options, names, NULL);
	check (!has_prefix_arg (argv, "-ol"));
	g_strfreev (argv);

	options.links.symlinks = ARC_LINK_IGNORE;
	argv = command_for (NEMO_ARCHIVE_BACKEND_RAR, &options, names, skip);
	check (!has_prefix_arg (argv, "-ol"));
	check (has_arg (argv, "-xa folder/linked"));
	check (has_arg (argv, "-x./@x"));
	check (!has_arg (argv, "-x@x"));
	g_strfreev (argv);

	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	argv = command_for (NEMO_ARCHIVE_BACKEND_7Z, &options, names, skip);
	check (has_arg (argv, "-x!a folder/linked"));
	check (has_arg (argv, "-x!@x"));
	check (!has_arg (argv, "-snl"));
	g_strfreev (argv);

	/* Kept only where 7z claims it can keep them, which it doesn't on Windows. */
	options.links.symlinks = ARC_LINK_STORE_SYMLINK;
	argv = command_for (NEMO_ARCHIVE_BACKEND_7Z, &options, names, NULL);
#ifdef G_OS_WIN32
	check (!has_arg (argv, "-snl"));
#else
	check (has_arg (argv, "-snl"));
#endif
	g_strfreev (argv);

	nemo_archive_options_clear (&options);
	g_list_free (skip);
}

/* 7z: the level is on its own scale, and encrypted headers are -mhe. */
static void
check_7z_command (GList *names)
{
	NemoArchiveOptions options;
	char **argv;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	options.level = NEMO_ARCHIVE_LEVEL_MAX;
	options.password = g_strdup ("secret");
	options.encrypt_names = TRUE;
	options.solid = TRUE;

	argv = command_for (NEMO_ARCHIVE_BACKEND_7Z, &options, names, NULL);
	check (!has_unexpanded (argv));
	check (has_arg (argv, "-t7z"));
	check (has_arg (argv, "-mx=9"));
	check (has_prefix_arg (argv, "-mmt="));
	check (has_arg (argv, "-psecret"));
	check (has_arg (argv, "-mhe=on"));
	check (has_arg (argv, "-ms=on"));
	/* Names are names. Without -spd a left-out "a*" also leaves out "abc". */
	check (has_arg (argv, "-spd"));
	check (has_arg (argv, "-sccUTF-8"));
	g_strfreev (argv);
	nemo_archive_options_clear (&options);
}

/* 7-Zip only storing, and writing a zip. */
static void
check_7z_other (GList *names)
{
	NemoArchiveOptions options;
	char **argv;

	/* Store means store all the way down: level 0 is -mx=0, not the default. */
	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	options.level = NEMO_ARCHIVE_LEVEL_STORE;

	argv = command_for (NEMO_ARCHIVE_BACKEND_7Z, &options, names, NULL);
	check (has_arg (argv, "-mx=0"));
	check (has_arg (argv, "-ms=off"));
	g_strfreev (argv);
	nemo_archive_options_clear (&options);

	/* A zip written by 7z is -tzip; the format isn't read off the name. */
	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;
	options.split_size = 1024;

	argv = command_for (NEMO_ARCHIVE_BACKEND_7Z, &options, names, NULL);
	check (!has_unexpanded (argv));
	check (has_arg (argv, "-tzip"));
	check (has_arg (argv, "-v1024b"));
	g_strfreev (argv);
	nemo_archive_options_clear (&options);
}

static void
check_commands (void)
{
	NemoArchiveOptions options;
	GList *names = NULL;

	names = g_list_append (names, (gpointer) "one.txt");
	names = g_list_append (names, (gpointer) "a folder");

	check_rar_command (names);
	check_rar_defaults (names);
	check_link_switches (names);
	check_7z_command (names);
	check_7z_other (names);

	/* libarchive isn't a command, so there is no command line to build. */
	nemo_archive_options_init (&options);
	check (command_by ("x", NEMO_ARCHIVE_BACKEND_LIBARCHIVE, &options, names, NULL) == NULL);
	nemo_archive_options_clear (&options);

	g_list_free (names);

	check_links_command ();
}

/* Split on spaces, for lines with none inside an argument. */
static char **
words (const char *line)
{
	return g_strsplit (line, " ", -1);
}

/* Returns: (transfer full): free with g_strfreev */
static char **
with_switches (const char *line, gboolean compress)
{
	return nemo_archive_add_run_switches (words (line), compress);
}

/* What a line from the settings gets at run time, whatever was typed. */
static void
check_run_switches (void)
{
	char **argv;

	/* 7-Zip by any of its names, before the "--". */
	argv = with_switches ("7z a -y -- o.7z a*", TRUE);
	check (arg_index (argv, "-spd") == 3);
	check (arg_index (argv, "--") == 4);
	check (g_strv_length (argv) == 7);
	g_strfreev (argv);

	argv = with_switches ("/opt/7zip/7zz x -- a?.7z", FALSE);
	check (arg_index (argv, "-spd") == 2);
	g_strfreev (argv);

	argv = with_switches ("7Za.EXE a o.7z a*", TRUE);
	check (arg_index (argv, "-spd") == 4);
	g_strfreev (argv);

	/* Once is enough, however it was typed. */
	argv = with_switches ("7z a -SPD -- o.7z -spd", TRUE);
	check (!has_arg (argv, "-spd") || arg_index (argv, "-spd") == 5);
	check (g_strv_length (argv) == 6);
	g_strfreev (argv);

	/* rar: -r0 last, so an -r typed into the line is undone. Compress only,
	   since the unpack lines never had -r. */
	argv = with_switches ("rar a -r -y -- o.rar a.txt", TRUE);
	check (arg_index (argv, "-r0") == 4);
	check (arg_index (argv, "--") == 5);
	check (!has_arg (argv, "-spd"));
	g_strfreev (argv);

	argv = with_switches ("/usr/bin/rar x -y -- o.rar dest/", FALSE);
	check (!has_arg (argv, "-r0"));
	check (g_strv_length (argv) == 6);
	g_strfreev (argv);

#ifdef G_OS_WIN32
	/* PATH finds a wrapper like rar.cmd ahead of the exe, and it runs the
	   same program. */
	argv = with_switches ("C:\\Tools\\rar.cmd a -r -y -- o.rar a.txt", TRUE);
	check (arg_index (argv, "-r0") == 4);
	g_strfreev (argv);

	argv = with_switches ("7Z.Bat a -- o.7z a*", TRUE);
	check (arg_index (argv, "-spd") == 2);
	g_strfreev (argv);

	argv = with_switches ("rar.txt a -r -- o.rar a.txt", TRUE);
	check (!has_arg (argv, "-r0"));
	g_strfreev (argv);
#endif

	/* Another program is left alone, even one that runs 7-Zip itself. */
	argv = with_switches ("nice 7z a -- o.7z a*", TRUE);
	check (!has_arg (argv, "-spd"));
	check (g_strv_length (argv) == 6);
	g_strfreev (argv);

	argv = with_switches ("unrar x -- o.rar", TRUE);
	check (!has_arg (argv, "-r0"));
	g_strfreev (argv);

	check (nemo_archive_add_run_switches (NULL, TRUE) == NULL);
}

/* The same through the 4 lines in the settings, edited the way that once
   let a wildcard or a recursion through. The saved lines stay as typed. */
static void
check_edited_lines (void)
{
	NemoConfigGroup *group = nemo_config_get_group (NEMO_ARCHIVE_COMMANDS_GROUP);
	const char *no_spd =
		"{{PROGRAM}} a {{FORMAT}} {{LEVEL}} {{THREADS}} -y -bsp1 -sccUTF-8 "
		"{{PASSWORD}} {{SPLIT}} {{SOLID}} {{LINKS}} -- {{TARGET_ARCHIVE}} {{SOURCE_ITEMS}}";
	const char *with_r =
		"{{PROGRAM}} a -r {{LEVEL}} {{THREADS}} -y -scfr {{PASSWORD}} {{SPLIT}} {{SOLID}} "
		"{{DEDUPE}} {{RECOVERY}} {{LOCK}} {{LINKS}} -- {{TARGET_ARCHIVE}} {{SOURCE_ITEMS}}";
	const char *unpack_no_spd = "{{PROGRAM}} x -y -bsp1 {{PASSWORD}} -o{{TARGET_FOLDER}} -- {{SOURCE_ARCHIVE}}";
	NemoArchiveOptions options;
	GList *names = g_list_append (NULL, (gpointer) "a*");
	char **argv;

	nemo_config_set_string (group, NEMO_ARCHIVE_COMMAND_KEY_7Z, no_spd);
	nemo_config_set_string (group, NEMO_ARCHIVE_COMMAND_KEY_RAR, with_r);
	nemo_config_set_string (group, NEMO_EXTRACT_COMMAND_KEY_7Z, unpack_no_spd);

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	argv = command_by ("/usr/bin/7z", NEMO_ARCHIVE_BACKEND_7Z, &options, names, names);
	check (argv != NULL);
	check (has_arg (argv, "-spd"));
	check (arg_index (argv, "-spd") < arg_index (argv, "--"));
	check (has_arg (argv, "-x!a*"));
	g_strfreev (argv);

	argv = links_command_by ("/usr/bin/7z", NEMO_ARCHIVE_BACKEND_7Z, &options, names);
	check (has_arg (argv, "-spd"));
	g_strfreev (argv);
	nemo_archive_options_clear (&options);

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_RAR;
	argv = command_by ("/usr/bin/rar", NEMO_ARCHIVE_BACKEND_RAR, &options, names, NULL);
	check (argv != NULL);
	check (arg_index (argv, "-r0") > arg_index (argv, "-r"));
	check (arg_index (argv, "-r0") < arg_index (argv, "--"));
	g_strfreev (argv);
	nemo_archive_options_clear (&options);

	argv = nemo_extract_build_command (NEMO_EXTRACT_BACKEND_7Z, "/usr/bin/7z", "/tmp/a?.7z",
					   "/tmp/out", NULL);
	check (argv != NULL);
	check (arg_index (argv, "-spd") >= 0 && arg_index (argv, "-spd") < arg_index (argv, "--"));
	g_strfreev (argv);

	/* The rar unpack line never had -r, and rar's -spd is no such thing. */
	argv = nemo_extract_build_command (NEMO_EXTRACT_BACKEND_RAR, "/usr/bin/unrar", "/tmp/a.rar",
					   "/tmp/out", NULL);
	check (!has_arg (argv, "-r0"));
	check (!has_arg (argv, "-spd"));
	g_strfreev (argv);

	check (is_text (nemo_command_template_from_config (NEMO_ARCHIVE_COMMANDS_GROUP, NEMO_ARCHIVE_COMMAND_KEY_7Z, NEMO_ARCHIVE_COMMAND_7Z_DEFAULT), no_spd));
	check (is_text (nemo_command_template_from_config (NEMO_ARCHIVE_COMMANDS_GROUP, NEMO_ARCHIVE_COMMAND_KEY_RAR, NEMO_ARCHIVE_COMMAND_RAR_DEFAULT), with_r));
	check (is_text (nemo_command_template_from_config (NEMO_ARCHIVE_COMMANDS_GROUP, NEMO_EXTRACT_COMMAND_KEY_7Z, NEMO_EXTRACT_COMMAND_7Z_DEFAULT), unpack_no_spd));

	/* The built-in lines already have -spd, and get it only once. */
	nemo_config_reset (group, NEMO_ARCHIVE_COMMAND_KEY_7Z);
	nemo_config_reset (group, NEMO_ARCHIVE_COMMAND_KEY_RAR);
	nemo_config_reset (group, NEMO_EXTRACT_COMMAND_KEY_7Z);

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	argv = command_by ("/usr/bin/7z", NEMO_ARCHIVE_BACKEND_7Z, &options, names, NULL);
	{
		int seen = 0;
		int i;

		for (i = 0; argv != NULL && argv[i] != NULL; i++) {
			seen += g_strcmp0 (argv[i], "-spd") == 0;
		}
		check (seen == 1);
	}
	g_strfreev (argv);
	nemo_archive_options_clear (&options);

	g_list_free (names);
}

/* What the 2 tools print when they pass over a link that leads nowhere,
   taken from 7-Zip 25.01 and RAR 7.20. Only that, and only for links the
   scan found, is a warning to live with; anything else fails the archive. */
static void
check_skipped_links (void)
{
	static const char seven_dangling[] =
		"\n7-Zip 25.01 (x64) : Copyright (c) 1999-2025 Igor Pavlov : 2025-08-03\n"
		"Scanning the drive:\n"
		"\nWARNING: errno=2 : No such file or directory\nsel/dang\n\n"
		"\nWARNING: errno=2 : No such file or directory\nsel/sub/dang2\n\n"
		"2 folders, 2 files, 16 bytes (1 KiB)\n\nCreating archive: x.7z\n\n"
		"Files read from disk: 2\nArchive size: 203 bytes (1 KiB)\n\n"
		"Scan WARNINGS for files and folders:\n\n"
		"sel/dang : errno=2 : No such file or directory\n"
		"sel/sub/dang2 : errno=2 : No such file or directory\n"
		"----------------\nScan WARNINGS: 2\n";
	/* A folder it couldn't list and a file it couldn't read, beside the
	   dangling link. */
	static const char seven_more[] =
		"Scanning the drive:\n"
		"\nWARNING: errno=2 : No such file or directory\nsel/dang\n\n"
		"\nWARNING: errno=13 : Permission denied\nsel/lock/\n\n"
		"Creating archive: x.7z\n\n"
		"WARNING: errno=13 : Permission denied\nsel/secret\n\n"
		"Scan WARNINGS for files and folders:\n\n"
		"sel/dang : errno=2 : No such file or directory\n"
		"sel/lock/ : errno=13 : Permission denied\n"
		"----------------\nScan WARNINGS: 2\n\n"
		"WARNINGS for files:\n\n"
		"sel/secret : errno=13 : Permission denied\n"
		"----------------\nWARNING: Cannot open 1 file\n";
	static const char rar_dangling[] =
		"\nRAR 7.20   Copyright (c) 1993-2026 Alexander Roshal   1 Feb 2026\n"
		"Cannot open sel/sub/dang2\nNo such file or directory\n"
		"Cannot open sel/dang\nNo such file or directory\n"
		"Creating archive x.rar\n\n"
		"Adding    sel/f                                                           18%  OK \n"
		"Adding    sel                                                              OK \nDone\n";
	static const char rar_more[] =
		"Cannot read contents of /tmp/x/sel/lock\nPermission denied\n"
		"Cannot open sel/dang\nNo such file or directory\n"
		"Creating archive x.rar\n\n"
		"Cannot open sel/secret\nPermission denied\n"
		"WARNING: Cannot open 1 file\nDone\n";
	GList *both = NULL;
	GList *one = NULL;

	both = g_list_append (both, (gpointer) "sel/dang");
	both = g_list_append (both, (gpointer) "sel/sub/dang2");
	one = g_list_append (one, (gpointer) "sel/dang");

	check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1, seven_dangling, NULL, both));
	check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_dangling, NULL, both));

	/* A warning about a link the scan didn't find isn't ours to excuse. */
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1, seven_dangling, NULL, one));
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_dangling, NULL, one));
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1, seven_dangling, NULL, NULL));

	/* A real read error beside the link still fails. */
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1, seven_more, NULL, one));
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_more, NULL, one));

	/* Only the warning status; an error status is never excused. */
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 2, seven_dangling, NULL, both));
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 1, rar_dangling, NULL, both));
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, seven_dangling, NULL, both));

	/* Warning status with nothing named at all. */
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1, "Everything is Ok\n", NULL, both));
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, "Done\n", NULL, both));
	/* A count with no name after it. */
	check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1,
						 "sel/dang\nWARNING: Cannot open 1 file\n", NULL, both));

	/* A picked folder that can't be opened. 7-Zip ends its name on a slash, and rar gives the whole path. */
	{
		static const char seven_locked[] =
			"Scanning the drive:\n"
			"\nWARNING: errno=13 : Permission denied\nlocked/\n\n"
			"3 folders, 1 file, 2 bytes (1 KiB)\n\nCreating archive: x.7z\n\n"
			"Scan WARNINGS for files and folders:\n\n"
			"locked/ : errno=13 : Permission denied\n"
			"----------------\nScan WARNINGS: 1\n";
		static const char rar_locked[] =
			"Cannot read contents of /tmp/x/locked\nPermission denied\n"
			"Cannot read contents of /tmp/x/./@locked\nPermission denied\n"
			"Creating archive x.rar\n\nAdding    locked   OK \nDone\n";
		GList *locked = g_list_append (NULL, (gpointer) "locked");

		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1, seven_locked, "/tmp/x", locked));
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1, seven_locked, "/tmp/x", both));
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_locked, "/tmp/x", locked));
		locked = g_list_append (locked, (gpointer) "@locked");
		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_locked, "/tmp/x", locked));
		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_locked, "/tmp/x/", locked));
		/* The same name somewhere else isn't it. */
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_locked, "/tmp", locked));
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_locked, "/tmp/x/lock", locked));
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_locked, NULL, locked));
		g_list_free (locked);
	}

	/* A name with the separator in it. */
	{
		GList *colon = g_list_append (NULL, (gpointer) "sel/a : b");

		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1,
							"WARNING: errno=2 : No such file or directory\nsel/a : b\n\n"
							"Scan WARNINGS for files and folders:\n\n"
							"sel/a : b : errno=2 : No such file or directory\n"
							"----------------\nScan WARNINGS: 1\n", NULL, colon));
		g_list_free (colon);
	}

	/* rar says a name starting with @ as it was handed over, with ./ in
	   front, and again without it for what -r finds on an edited line. */
	{
		GList *at = g_list_append (NULL, (gpointer) "@gone");

		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6,
							"Cannot open @gone\nNo such file or directory\n"
							"Cannot open ./@gone\nNo such file or directory\n"
							"Adding    a.txt     OK \nDone\n", NULL, at));
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6,
							 "Cannot open ./@gone\nNo such file or directory\n"
							 "Cannot open ./@other\nNo such file or directory\n", NULL, at));
		g_list_free (at);
	}

	/* On Windows both end on a count, 7-Zip names each one twice, and what
	   rar names comes after the rest. */
	{
		static const char seven_counted[] =
			"Scan WARNINGS for files and folders:\n\n"
			"sel/dang : The system cannot find the file specified.\n"
			"----------------\nScan WARNINGS: 1\n\n"
			"WARNINGS for files:\n\n"
			"sel/dang : The system cannot find the file specified.\n"
			"----------------\nWARNING: Cannot open 1 file\n\n"
			"WARNING: The system cannot find the file specified.\nsel/dang\n";
		static const char rar_counted[] =
			"Creating archive x.rar\n\n"
			"Adding    sel/f                                                  OK \n"
			"WARNING: Cannot open 2 files\nDone\n"
			"Cannot open sel/dang\nThe system cannot find the file specified.\n"
			"Cannot open sel/sub/dang2\nThe system cannot find the file specified.\n";
		static const char rar_short[] =
			"WARNING: Cannot open 3 files\nDone\n"
			"Cannot open sel/dang\nThe system cannot find the file specified.\n"
			"Cannot open sel/sub/dang2\nThe system cannot find the file specified.\n";

		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1, seven_counted, NULL, one));
		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_counted, NULL, both));
		/* One it couldn't open went unnamed. */
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_short, NULL, both));
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6, rar_counted, NULL, one));
		/* A count is only a count. */
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6,
							 "WARNING: Cannot open 1 file\nDone\n", NULL, both));
		check (!nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6,
							 "WARNING: Cannot open some files\nCannot open sel/dang\n", NULL, both));
	}

#ifdef G_OS_WIN32
	/* The same, with the separators Windows prints. */
	check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1,
						"Scan WARNINGS for files and folders:\r\n\r\n"
						"sel\\dang : The system cannot find the file specified.\r\n"
						"----------------\r\nScan WARNINGS: 1\r\n", NULL, one));
	check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6,
						"Cannot open sel\\dang\r\nThe system cannot find the file specified.\r\nDone\r\n",
						NULL, one));
	{
		GList *locked = g_list_append (NULL, (gpointer) "locked");

		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_7Z, 1,
							"WARNING: Access is denied.\r\nlocked\\\r\n\r\n"
							"Scan WARNINGS for files and folders:\r\n\r\n"
							"locked\\ : Access is denied.\r\n"
							"----------------\r\nScan WARNINGS: 1\r\n", "C:\\x", locked));
		check (nemo_archive_only_skipped_links (NEMO_ARCHIVE_BACKEND_RAR, 6,
							"Cannot read contents of C:\\x\\locked\r\nAccess is denied.\r\nDone\r\n",
							"C:\\x", locked));
		g_list_free (locked);
	}
#endif

	g_list_free (one);
	g_list_free (both);
}

/* The share of the machine any compression is allowed. Nothing has read the
 * settings file here, so this is the default 50% - and the point of the check
 * is the arithmetic around it: never zero on a single-core box, never more
 * cores than the machine has, and rounded up rather than down. */
static void
check_cpu_share (void)
{
	int cores = (int) g_get_num_processors ();
	int threads = nemo_global_preferences_get_cpu_thread_count ();

	check (threads >= 1);
	check (threads <= cores);
	check (threads == MAX (1, (cores * 50 + 99) / 100));
}

#ifdef G_OS_WIN32
static void
touch (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	g_mkdir_with_parents (dir, 0700);
	check (g_file_set_contents (path, "", 0, NULL));
	g_free (path);
}

/* Frees found. */
static gboolean
found_as (char *found, const char *want)
{
	gboolean same = found != NULL && g_ascii_strcasecmp (found, want) == 0;

	if (!same) {
		g_printerr ("found %s, wanted %s\n", found != NULL ? found : "nothing", want);
	}
	g_free (found);
	return same;
}

static gboolean
found_in (const char *dir, const char *name)
{
	static const char * const names[] = { "rar", NULL };
	g_autofree char *want = g_build_filename (dir, name, NULL);

	return found_as (nemo_archive_find_command (names, "WinRAR"), want);
}

static const char * const program_roots[] = { "ProgramW6432", "ProgramFiles", "ProgramFiles(x86)" };

/* PATH and where Windows keeps programs, as they were. */
typedef struct {
	char *path;
	char *roots[G_N_ELEMENTS (program_roots)];
} Programs;

/* Takes the program folders away. PATH is the caller's to set after. */
static void
hide_programs (Programs *saved)
{
	guint i;

	saved->path = g_strdup (g_getenv ("PATH"));
	for (i = 0; i < G_N_ELEMENTS (program_roots); i++) {
		saved->roots[i] = g_strdup (g_getenv (program_roots[i]));
		g_unsetenv (program_roots[i]);
	}
}

static void
restore_programs (Programs *saved)
{
	guint i;

	g_setenv ("PATH", saved->path, TRUE);
	g_free (saved->path);
	for (i = 0; i < G_N_ELEMENTS (program_roots); i++) {
		if (saved->roots[i] != NULL) {
			g_setenv (program_roots[i], saved->roots[i], TRUE);
		} else {
			g_unsetenv (program_roots[i]);
		}
		g_free (saved->roots[i]);
	}
}

/* The program itself before a script of the same name, since cmd ends a .cmd on its own last line's status, which loses rar's: on PATH, then where its installer puts it, then a script on PATH. */
static void
check_find_command (const char *scratch)
{
	char *scripts = g_build_filename (scratch, "scripts", NULL);
	char *exes = g_build_filename (scratch, "exes", NULL);
	char *programs = g_build_filename (scratch, "programs", NULL);
	char *installed = g_build_filename (programs, "WinRAR", NULL);
	Programs saved;
	char *path, *gone;

	touch (scripts, "rar.cmd");
	touch (exes, "rar.exe");
	touch (installed, "rar.exe");
	hide_programs (&saved);
	g_setenv ("ProgramW6432", programs, TRUE);

	path = g_strconcat (scripts, ";", exes, NULL);
	g_setenv ("PATH", path, TRUE);
	check (found_in (exes, "rar.exe"));
	g_free (path);

	g_setenv ("PATH", scripts, TRUE);
	check (found_in (installed, "rar.exe"));

	gone = g_build_filename (installed, "rar.exe", NULL);
	check (g_unlink (gone) == 0);
	check (found_in (scripts, "rar.cmd"));
	g_free (gone);

	restore_programs (&saved);
	g_free (installed);
	g_free (programs);
	g_free (exes);
	g_free (scripts);
}

static void
check_not_found (const char *name, char *found)
{
	if (found != NULL) {
		g_printerr ("%s found in the current folder: %s\n", name, found);
	}
	check (found == NULL);
	g_free (found);
}

/* A program in the current folder, such as one dropped in Downloads while it's being browsed, is never the one found or run: not an archive tool, a search helper, an action's condition, or any other name looked up. GLib's lookup on Windows checks there right after the exe's own folder. */
static void
check_no_current_folder (const char *scratch)
{
	static const char * const rar_names[] = { "rar", NULL };
	static const char * const seven_names[] = { "7z", NULL };
	const char * const condition[] = { "nemo-planted-cond", NULL };
	char *planted = g_build_filename (scratch, "planted", NULL);
	char *empty = g_build_filename (scratch, "empty", NULL);
	char *bat = g_build_filename (planted, "nemo-planted-cond.bat", NULL);
	char *helper = g_build_filename (planted, "nemo-planted-to-txt.bat", NULL);
	Programs saved;
	char *cwd = g_get_current_dir ();

	touch (planted, "rar.exe");
	touch (planted, "7z.exe");
	touch (planted, "nemo-planted-to-txt.bat");
	check (g_file_set_contents (bat, "@exit /b 0\r\n", -1, NULL));
	g_mkdir_with_parents (empty, 0700);
	hide_programs (&saved);
	g_setenv ("PATH", empty, TRUE);
	check (g_chdir (planted) == 0);

	check_not_found ("rar", nemo_archive_find_command (rar_names, "WinRAR"));
	check_not_found ("7z", nemo_archive_find_command (seven_names, "7-Zip"));
	check_not_found ("nemo-planted-to-txt", nemo_find_program ("nemo-planted-to-txt"));
	check_not_found ("nemo-planted-to-txt.bat", nemo_find_program ("nemo-planted-to-txt.bat"));
	check_not_found (".\\rar.exe", nemo_find_program (".\\rar.exe"));
	check (!nemo_launch_win32_pipe (condition, NULL, 30, NULL, NULL, NULL));

	/* "." and an empty entry on PATH name the current folder too. */
	g_setenv ("PATH", ".;;", TRUE);
	check_not_found ("rar on .", nemo_archive_find_command (rar_names, "WinRAR"));
	check_not_found ("nemo-planted-to-txt on .", nemo_find_program ("nemo-planted-to-txt"));

	/* The same folder put on PATH by its absolute name is found and runs, so the cases above aren't passing on a lookup that finds nothing. */
	g_setenv ("PATH", planted, TRUE);
	check (found_as (nemo_find_program ("nemo-planted-to-txt"), helper));
	check (nemo_launch_win32_pipe (condition, NULL, 30, NULL, NULL, NULL));

	check (g_chdir (cwd) == 0);
	restore_programs (&saved);
	g_free (cwd);
	g_free (helper);
	g_free (bat);
	g_free (empty);
	g_free (planted);
}
#endif

int
main (void)
{
	/* first, before anything can cache the real config dir */
	char *config_home = test_scratch_config_home ("nemo-archive-config-XXXXXX");
	char *scratch = test_scratch_dir ("nemo-archive-XXXXXX", NULL);

	check_extensions ();
	check_names ();
	check_each_names ();
	check_each_destinations ();
	check_sizes ();
	check_volume_presets ();
	check_typed_sizes ();
	check_volume_names ();
	check_volume_collapse (scratch);
	check_backends ();
	check_link_stores ();
	check_commands ();
	check_skipped_links ();
	check_cpu_share ();
	check_run_switches ();
#ifdef G_OS_WIN32
	check_find_command (scratch);
	check_no_current_folder (scratch);
#endif

	nemo_config_init ();
	check_edited_lines ();
	nemo_config_shutdown ();

	g_free (config_home);
	g_free (scratch);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
