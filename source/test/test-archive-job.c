/* Compressing for real: a folder of items is handed to the job both ways -
 * everything into one archive, and one archive per item - and what's written
 * to disk is read back with libarchive. What goes in each archive is the point,
 * so the entry names are checked rather than only that the file is there.
 *
 * Also a run canceled partway, and one that fails on a source it can't read:
 * neither may leave a half-written archive, or a volume of one, behind. */

#include "test.h"

#include <libnemo-private/nemo-archive.h>
#include <libnemo-private/nemo-archive-commands.h>
#include <libnemo-private/nemo-archive-host.h>
#include <libnemo-private/nemo-config.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-dir-enum.h>
#include <libnemo-private/nemo-link-copy.h>
#include <libnemo-private/nemo-progress-info.h>
#include <libnemo-private/nemo-progress-info-manager.h>

#include <archive.h>
#include <archive_entry.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef G_OS_WIN32
#include <unistd.h>
#endif

#include "test-scratch.h"
#include "test-check.h"
#ifndef G_OS_WIN32
#include "test-archive-tools.h"
#include "test-root.h"
#endif
#include "test-gui.h"
#include "test-main-loop.h"
#include "nemo-progress-info-widget.h"

#define ARCHIVE_TIMEOUT_SECONDS 30

static gboolean job_finished;
static gboolean job_succeeded;

static void
archive_done (G_GNUC_UNUSED GFile    *result,
	      gboolean  success,
	      G_GNUC_UNUSED gpointer  data)
{
	job_succeeded = success;
	job_finished = TRUE;
	gtk_main_quit ();
}

static void
wait_for_end (void)
{
	test_main_until (ARCHIVE_TIMEOUT_SECONDS, "compressing");
	check (job_finished);
}

/* Runs one job, and says whether it worked. */
static gboolean
run_create (GList                    *sources,
	    GFile                    *destination,
	    const NemoArchiveOptions *options,
	    GtkWidget                *window)
{
	job_finished = FALSE;
	job_succeeded = FALSE;
	nemo_archive_create (sources, destination, options, GTK_WINDOW (window), archive_done, NULL);
	wait_for_end ();

	return job_succeeded;
}

/* The same, for an archive apiece in a folder. */
static gboolean
run_create_each (GList                    *sources,
		 GFile                    *folder,
		 const NemoArchiveOptions *options,
		 GtkWidget                *window)
{
	job_finished = FALSE;
	job_succeeded = FALSE;
	nemo_archive_create_each (sources, folder, options, GTK_WINDOW (window), archive_done, NULL);
	wait_for_end ();

	return job_succeeded;
}

static void
compress_to (GList                    *sources,
	     GFile                    *destination,
	     const NemoArchiveOptions *options,
	     GtkWidget                *window)
{
	check (run_create (sources, destination, options, window));
}

static void
write_file (const char *dir,
	    const char *name,
	    const char *contents)
{
	char *path = g_build_filename (dir, name, NULL);

	check (g_file_set_contents (path, contents, -1, NULL));

	g_free (path);
}

/* Every entry in the archive, '/'-separated, in the order libarchive hands
   them over. NULL when the file couldn't be opened as an archive at all. */
static char **
archive_entries (const char *path)
{
	struct archive *a = archive_read_new ();
	struct archive_entry *entry;
	GPtrArray *names;

	archive_read_support_format_all (a);
	archive_read_support_filter_all (a);

	if (archive_read_open_filename (a, path, 16384) != ARCHIVE_OK) {
		archive_read_free (a);
		return NULL;
	}

	names = g_ptr_array_new ();

	while (archive_read_next_header (a, &entry) == ARCHIVE_OK) {
		g_ptr_array_add (names, g_strdup (archive_entry_pathname (entry)));
	}

	g_ptr_array_add (names, NULL);
	archive_read_free (a);

	return (char **) g_ptr_array_free (names, FALSE);
}

static gboolean
holds_entry (char       **entries,
	     const char  *wanted)
{
	int i;

	for (i = 0; entries != NULL && entries[i] != NULL; i++) {
		if (g_strcmp0 (entries[i], wanted) == 0) {
			return TRUE;
		}
	}

	return FALSE;
}

static GList *
sources_in (const char *dir,
	    const char * const *names)
{
	GList *sources = NULL;
	int i;

	for (i = 0; names[i] != NULL; i++) {
		char *path = g_build_filename (dir, names[i], NULL);

		sources = g_list_append (sources, g_file_new_for_path (path));
		g_free (path);
	}

	return sources;
}

/* One archive containing the whole selection, which is what the dialog does with the box unticked. */
static void
check_one_archive (const char         *source_dir,
		   const char         *out_dir,
		   const char * const *names,
		   GtkWidget          *window)
{
	GList *sources = sources_in (source_dir, names);
	char *path = g_build_filename (out_dir, "everything.zip", NULL);
	GFile *destination = g_file_new_for_path (path);
	NemoArchiveOptions options;
	char **entries;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;

	compress_to (sources, destination, &options, window);

	entries = archive_entries (path);
	check (entries != NULL);
	check (holds_entry (entries, "one.txt"));
	check (holds_entry (entries, "two.txt"));
	check (holds_entry (entries, "sub/inner.txt"));
	g_strfreev (entries);

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (destination);
	g_free (path);
}

/* The same selection with the box ticked: an archive apiece, each named after its item and each containing only that item. */
static void
check_each_archive (const char         *source_dir,
		    const char         *out_dir,
		    const char * const *names,
		    GtkWidget          *window)
{
	GList *sources = sources_in (source_dir, names);
	GFile *out = g_file_new_for_path (out_dir);
	NemoArchiveOptions options;
	char *path;
	char **entries;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;

	check (run_create_each (sources, out, &options, window));

	/* The item's whole name is kept, so a file keeps its extension. */
	path = g_build_filename (out_dir, "one.txt.zip", NULL);
	entries = archive_entries (path);
	check (entries != NULL);
	check (holds_entry (entries, "one.txt"));
	check (!holds_entry (entries, "two.txt"));
	g_strfreev (entries);
	g_free (path);

	path = g_build_filename (out_dir, "two.txt.zip", NULL);
	entries = archive_entries (path);
	check (entries != NULL);
	check (holds_entry (entries, "two.txt"));
	check (!holds_entry (entries, "one.txt"));
	g_strfreev (entries);
	g_free (path);

	/* A folder brings what is inside it, and nothing from beside it. */
	path = g_build_filename (out_dir, "sub.zip", NULL);
	entries = archive_entries (path);
	check (entries != NULL);
	check (holds_entry (entries, "sub/inner.txt"));
	check (!holds_entry (entries, "one.txt"));
	g_strfreev (entries);
	g_free (path);

	/* Nothing was written under the name the whole selection would have used, so the 2 ways can't be confused for each other. */
	path = g_build_filename (out_dir, "everything.zip", NULL);
	check (!g_file_test (path, G_FILE_TEST_EXISTS));
	g_free (path);

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (out);
}

/* An archive in the selection keeps its suffix rather than swapping it, or the archive being written would overwrite the file being read. */
static void
check_archive_of_archive (const char *out_dir,
			  GtkWidget  *window)
{
	static const char * const names[] = { "one.txt.zip", NULL };
	GList *sources = sources_in (out_dir, names);
	GFile *out = g_file_new_for_path (out_dir);
	NemoArchiveOptions options;
	char *path;
	char **entries;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;

	check (run_create_each (sources, out, &options, window));

	path = g_build_filename (out_dir, "one.txt.zip.zip", NULL);
	entries = archive_entries (path);
	check (entries != NULL);
	check (holds_entry (entries, "one.txt.zip"));
	g_strfreev (entries);
	g_free (path);

	/* The file it was made from is still what it was. */
	path = g_build_filename (out_dir, "one.txt.zip", NULL);
	entries = archive_entries (path);
	check (entries != NULL);
	check (holds_entry (entries, "one.txt"));
	g_strfreev (entries);
	g_free (path);

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (out);
}

/* No loop to quit, since this is called before create_each returns. */
static void
nothing_done (G_GNUC_UNUSED GFile    *result,
	      gboolean  success,
	      G_GNUC_UNUSED gpointer  data)
{
	job_succeeded = success;
	job_finished = TRUE;
}

/* A selection with nothing to name an archive after, such as the root, doesn't write anything, and still calls back rather than leaving the caller waiting. */
static void
check_each_nothing_to_name (const char *out_dir,
			    GtkWidget  *window)
{
	GList *sources = g_list_prepend (NULL, g_file_new_for_path ("/"));
	GFile *out = g_file_new_for_path (out_dir);
	NemoArchiveOptions options;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;

	job_finished = FALSE;
	job_succeeded = TRUE;
	nemo_archive_create_each (sources, out, &options, GTK_WINDOW (window),
				  nothing_done, NULL);
	check (job_finished);
	check (!job_succeeded);

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (out);
}

static guint core_trashed;
static guint core_errors;
static char *core_details;
static guint core_warned;
static char *core_headline;
static char *core_warning;

static void
core_trash (G_GNUC_UNUSED gpointer data,
	    GList   *files)
{
	core_trashed += g_list_length (files);
}

static void
core_keep_error (G_GNUC_UNUSED gpointer data,
		 G_GNUC_UNUSED const char *primary,
		 const char *details)
{
	core_errors++;
	g_free (core_details);
	core_details = g_strdup (details);
}

static void
core_keep_warning (G_GNUC_UNUSED gpointer data,
		   const char *primary,
		   const char *details)
{
	core_warned++;
	g_free (core_headline);
	core_headline = g_strdup (primary);
	g_free (core_warning);
	core_warning = g_strdup (details);
}

/* Item 4, Code review 20261128: 2 archives of one job under one name, case aside, as a caller that doesn't number them would ask for. Neither is written, and no original goes, where the second would have replaced the first after its check passed. */
static void
check_same_destination_refused (const char *tmp)
{
	static const char * const archives[] = { "report.txt.zip", "REPORT.txt.zip" };
	char *dir = g_build_filename (tmp, "same-name", NULL);
	char *a = g_build_filename (dir, "a", NULL);
	char *b = g_build_filename (dir, "b", NULL);
	char *out = g_build_filename (dir, "out", NULL);
	ArcSettings settings = { { NULL }, 1 };
	ArcOptions options;
	ArcCompress *job;
	ArcHost host;
	GFile *out_file;
	guint i;

	g_mkdir_with_parents (a, 0700);
	g_mkdir_with_parents (b, 0700);
	g_mkdir_with_parents (out, 0700);
	write_file (a, "report.txt", "from folder a");
	write_file (b, "report.txt", "from folder b");
	out_file = g_file_new_for_path (out);

	for (i = 0; i < G_N_ELEMENTS (archives); i++) {
		GList *from_a = sources_in (a, (const char * const[]) { "report.txt", NULL });
		GList *from_b = sources_in (b, (const char * const[]) { "report.txt", NULL });
		GFile *first = g_file_get_child (out_file, "report.txt.zip");
		GFile *second = g_file_get_child (out_file, archives[i]);

		nemo_archive_host_init (&host);
		host.deletes.trash_by_user = core_trash;
		host.ask.error = core_keep_error;
		arc_options_init (&options);
		options.format = ARC_FORMAT_ZIP;
		options.delete_sources = TRUE;
		core_trashed = 0;
		core_errors = 0;

		job = arc_compress_new (&host, &settings, &options, NULL, out_file);
		arc_compress_add (job, from_a, first);
		arc_compress_add (job, from_b, second);
		check (arc_compress_can_start (job));
		arc_compress_run (job);
		check (!arc_compress_succeeded (job));
		arc_compress_finish (job);
		arc_compress_free (job);

		check (core_trashed == 0);
		check (core_errors == 1);
		/* Not even the first, nor a hidden name from either. */
		{
			GDir *listing = g_dir_open (out, 0, NULL);

			check (listing != NULL && g_dir_read_name (listing) == NULL);
			if (listing != NULL) {
				g_dir_close (listing);
			}
		}

		arc_options_clear (&options);
		g_object_unref (second);
		g_object_unref (first);
		g_list_free_full (from_b, g_object_unref);
		g_list_free_full (from_a, g_object_unref);
	}

	g_object_unref (out_file);
	g_free (out);
	g_free (b);
	g_free (a);
	g_free (dir);
}

/* What the Compress dialog asks before it offers to delete the originals. */
static void
check_predicate (void)
{
	NemoArchiveOptions options;

	nemo_archive_options_init (&options);
	check (nemo_archive_can_verify (&options));

	options.split_size = 1024;
	check (!nemo_archive_can_verify (&options));
	options.split_size = 0;

	options.encrypt_names = TRUE;
	check (nemo_archive_can_verify (&options));

	options.password = g_strdup ("secret");
	check (!nemo_archive_can_verify (&options));

	options.encrypt_names = FALSE;
	check (nemo_archive_can_verify (&options));

	/* The library lists a 7z or rar with a password, but can't unlock the data. */
	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	options.links.symlinks = ARC_LINK_STORE_SYMLINK;
	check (!nemo_archive_can_verify (&options));
	options.links.symlinks = ARC_LINK_FOLLOW;
	check (!nemo_archive_can_verify (&options));
	options.format = NEMO_ARCHIVE_FORMAT_RAR;
	check (!nemo_archive_can_verify (&options));
	options.links.symlinks = ARC_LINK_STORE_SYMLINK;
	g_clear_pointer (&options.password, g_free);
	check (nemo_archive_can_verify (&options));
	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	check (nemo_archive_can_verify (&options));
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;
	options.password = g_strdup ("secret");
	check (nemo_archive_can_verify (&options));

	nemo_archive_options_clear (&options);
}

/* The same archive rewritten with its folder entries left out, or with the
   one named left out. A writer is free to store only the files, and the
   verify has to read a folder as there when something inside it is. */
static gboolean
rewrite_without (const char *src,
		 const char *dst,
		 const char *name)
{
	struct archive *in  = archive_read_new ();
	struct archive *out = archive_write_new ();
	struct archive_entry *entry;
	gboolean ok = TRUE;

	archive_read_support_format_all (in);
	archive_read_support_filter_all (in);
	archive_write_set_format_zip (out);

	if (archive_read_open_filename (in, src, 16384) != ARCHIVE_OK ||
	    archive_write_open_filename (out, dst) != ARCHIVE_OK) {
		ok = FALSE;
	}

	while (ok && archive_read_next_header (in, &entry) == ARCHIVE_OK) {
		char buffer[8192];
		la_ssize_t got;

		if (name == NULL ? archive_entry_filetype (entry) == AE_IFDIR
		    : g_strcmp0 (archive_entry_pathname (entry), name) == 0) {
			continue;
		}

		if (archive_write_header (out, entry) != ARCHIVE_OK) {
			ok = FALSE;
			break;
		}

		while ((got = archive_read_data (in, buffer, sizeof buffer)) > 0) {
			if (archive_write_data (out, buffer, (size_t) got) < 0) {
				ok = FALSE;
				break;
			}
		}
	}

	archive_write_close (out);
	archive_write_free (out);
	archive_read_free (in);

	return ok;
}

/* The archive has all of the sources, and there's nothing to say about it. */
static gboolean
verifies (GFile                    *archive,
	  GList                    *sources,
	  const NemoArchiveOptions *options)
{
	char *reason = NULL;
	gboolean whole = nemo_archive_verify (archive, sources, options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, NULL, &reason);

	if (reason != NULL) {
		g_printerr ("the check said: %s\n", reason);
		whole = FALSE;
	}
	g_free (reason);
	return whole;
}

static void
check_refused (GFile                    *archive,
	       GList                    *sources,
	       const NemoArchiveOptions *options,
	       NemoArchiveBackend        backend,
	       const char               *what)
{
	char *reason = NULL;

	if (nemo_archive_verify (archive, sources, options, backend, NULL, &reason)) {
		g_printerr ("FAIL: the check passed with %s\n", what);
		failures++;
	}
	check (reason != NULL);
	g_free (reason);
}

/* With the folder entries dropped, "deep" is still in there because b.txt is, and "empty" can't be. */
static void
check_verify_flat (const char               *dir,
		   const char               *out,
		   const char               *path,
		   GList                    *sources,
		   const NemoArchiveOptions *options)
{
	static const char * const kept[] = { "a.txt", "deep", NULL };
	char  *flat_path = g_build_filename (out, "flat.zip", NULL);
	GFile *flat = g_file_new_for_path (flat_path);
	GList *flat_sources = sources_in (dir, kept);

	check (rewrite_without (path, flat_path, NULL));
	check (verifies (flat, flat_sources, options));
	check_refused (flat, sources, options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "an empty folder missing from the archive");

	g_list_free_full (flat_sources, g_object_unref);
	g_object_unref (flat);
	g_free (flat_path);
}

/* What the options rule out by themselves. The archive is the plain one that has just checked out, so a no can only come from them. */
static void
check_verify_options (GFile              *archive,
		      GList              *sources,
		      NemoArchiveOptions *options)
{
	/* One volume of a set isn't an archive on its own, so there is nothing to check and the answer is no whatever is on disk. */
	options->split_size = 1024;
	check_refused (archive, sources, options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "the archive in volumes");
	options->split_size = 0;

	/* With the names encrypted the reader won't open the archive at all, password or no password, so the answer is no before anything is read. */
	options->encrypt_names = TRUE;
	options->password = g_strdup ("secret");
	check_refused (archive, sources, options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "the names encrypted");

	/* The names box with no password behind it encrypts nothing. */
	g_clear_pointer (&options->password, g_free);
	check (verifies (archive, sources, options));
	options->encrypt_names = FALSE;

	/* The same 4 results straight from the predicate. The Compress dialog grays its delete box on this, so the rule is checked once here rather than through a window. */
	check_predicate ();
}

#ifndef G_OS_WIN32
/* Anything the walk had to pass over means the archive was never offered all of it, whether or not what did go in reads back cleanly. A link that leads nowhere is one of those under Ignore, and where the writer can't keep it as a link. */
static void
check_verify_dangling (const char         *deep,
		       const char         *out,
		       GList              *sources,
		       NemoArchiveOptions *options,
		       GtkWidget          *window)
{
	static const ArcLinkChoice keeping[] = { ARC_LINK_FOLLOW, ARC_LINK_STORE_SYMLINK };
	char *link_path = g_build_filename (deep, "dangling", NULL);
	GFile *link_file = g_file_new_for_path (link_path);
	char *link_archive = g_build_filename (out, "links.zip", NULL);
	GFile *link_destination = g_file_new_for_path (link_archive);
	gsize k;

	check (g_file_make_symbolic_link (link_file, "nowhere", NULL, NULL));
	options->links.symlinks = ARC_LINK_IGNORE;
	compress_to (sources, link_destination, options, window);

	/* Ignore leaves the link out, so the archive comes up short. */
	check_refused (link_destination, sources, options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "a link left out");

	/* Still a miss for a writer that couldn't take it as a link, as 7z on Windows can't. rar writes no zip, so it keeps no links here and stands in for that. */
	check_refused (link_destination, sources, options, NEMO_ARCHIVE_BACKEND_RAR, "a link its writer can't keep");

	/* Follow and Store put it in as a link, so the walk is whole. */
	for (k = 0; k < G_N_ELEMENTS (keeping); k++) {
		options->links.symlinks = keeping[k];
		compress_to (sources, link_destination, options, window);
		check (verifies (link_destination, sources, options));
	}

	g_remove (link_path);
	options->links.symlinks = ARC_LINK_IGNORE;

	g_object_unref (link_destination);
	g_object_unref (link_file);
	g_free (link_archive);
	g_free (link_path);
}
#endif

/* Whether the originals may go is decided by reading the archive back, so that decision is checked from both sides: an archive that does contain the lot, and each way one can come up short. The good case runs again between the others, so a later refusal can't come from something an earlier case left behind. */
static void
check_verify (const char *tmp,
	      GtkWidget  *window)
{
	static const char * const names[] = { "a.txt", "deep", "empty", NULL };
	char *dir = g_build_filename (tmp, "verify", NULL);
	char *deep = g_build_filename (dir, "deep", NULL);
	char *empty = g_build_filename (dir, "empty", NULL);
	char *out = g_build_filename (tmp, "verify-out", NULL);
	char *path = g_build_filename (out, "all.zip", NULL);
	char *plain_path = g_build_filename (out, "notes.txt", NULL);
	char *extra = g_build_filename (deep, "c.txt", NULL);
	GFile *archive = g_file_new_for_path (path);
	GFile *plain = g_file_new_for_path (plain_path);
	GList *sources;
	NemoArchiveOptions options;

	g_mkdir_with_parents (deep, 0700);
	g_mkdir_with_parents (empty, 0700);
	g_mkdir_with_parents (out, 0700);
	write_file (dir, "a.txt", "alpha");
	write_file (deep, "b.txt", "bravo");
	sources = sources_in (dir, names);

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;
	compress_to (sources, archive, &options, window);

	/* Everything went in, including the folder with nothing in it. */
	check (verifies (archive, sources, &options));

	check_verify_flat (dir, out, path, sources, &options);

	/* A source that changed after the archive was written. */
	write_file (dir, "a.txt", "alpha and then some");
	check_refused (archive, sources, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "a source that changed");

	write_file (dir, "a.txt", "alpha");
	check (verifies (archive, sources, &options));

	/* A file that appeared inside one of the sources after it was written. Beside them rather than inside would prove nothing: only what was selected is checked. */
	write_file (deep, "c.txt", "charlie");
	check_refused (archive, sources, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "a file added to a source");

	g_remove (extra);
	check (verifies (archive, sources, &options));

	check_verify_options (archive, sources, &options);

	/* Something that won't open as an archive at all. */
	write_file (out, "notes.txt", "this is not an archive");
	check_refused (plain, sources, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "a file that isn't an archive");

#ifndef G_OS_WIN32
	check_verify_dangling (deep, out, sources, &options, window);
#endif

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (plain);
	g_object_unref (archive);
	g_free (extra);
	g_free (plain_path);
	g_free (path);
	g_free (out);
	g_free (empty);
	g_free (deep);
	g_free (dir);
}

/* Where a followed link's folder is, made up as another filesystem. */
static char *other_fs;

/* Returns: (transfer full): free with arc_mount_table_free */
static ArcMountTable *
other_fs_mounts (void)
{
#ifdef G_OS_WIN32
	ArcMountEntry entries[] = { { other_fs, "\\\\?\\Volume{bbbb}\\", NULL } };
#else
	ArcMountEntry entries[] = { { other_fs, "/dev/sdz9", "ext4" } };
#endif

	return arc_mount_table_new (entries, G_N_ELEMENTS (entries),
#ifdef G_OS_WIN32
				    TRUE
#else
				    FALSE
#endif
				    );
}

/* The followed folder on another filesystem. */
static void
check_verify_crossing (const char         *outside,
		       const char         *path,
		       GFile              *archive,
		       GList              *sources,
		       NemoArchiveOptions *options,
		       GtkWidget          *window)
{
	char **entries;

#ifndef G_OS_WIN32
	{
		char *real = realpath (outside, NULL);

		other_fs = g_strdup (real);
		free (real);
	}
#else
	other_fs = g_strdup (outside);
#endif
	nemo_archive_set_mounts_for_test (other_fs_mounts);
	options->links.follow_other = FALSE;
	compress_to (sources, archive, options, window);
	entries = archive_entries (path);
	check (entries != NULL && !holds_entry (entries, "sel/out/f.txt") && !holds_entry (entries, "sel/f"));
	g_strfreev (entries);
	check_refused (archive, sources, options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "a followed folder on a filesystem not followed");

	options->links.follow_other = TRUE;
	compress_to (sources, archive, options, window);
	check (verifies (archive, sources, options));
	nemo_archive_set_mounts_for_test (NULL);
	g_clear_pointer (&other_fs, g_free);
}

/* With links followed, the delete check compares the archive to what they led to as well, under the links' own names: a followed file that changed, one that's missing from the archive, and one added since all refuse. A link back into the selection adds nothing, and is no miss. Ignore refuses the same archive, since the links were never in. A followed link onto another filesystem with that option off was left out, so it refuses too, without reading what's there; with it on, it passes. */
static void
check_verify_followed (const char *tmp,
		       GtkWidget  *window)
{
	char *dir = g_build_filename (tmp, "verify-follow", NULL);
	char *sel = g_build_filename (dir, "sel", NULL);
	char *outside = g_build_filename (dir, "outside", NULL);
	char *out_link = g_build_filename (sel, "out", NULL);
	char *file_link = g_build_filename (sel, "f", NULL);
	/* Never read.
	char *target = g_build_filename (outside, "f.txt", NULL); */
	char *path = g_build_filename (dir, "sel.zip", NULL);
	char *dropped_path = g_build_filename (dir, "dropped.zip", NULL);
	GFile *archive = g_file_new_for_path (path);
	GFile *dropped = g_file_new_for_path (dropped_path);
	GList *sources;
	NemoArchiveOptions options;
	char **entries;

	g_mkdir_with_parents (sel, 0700);
	g_mkdir_with_parents (outside, 0700);
	if ((nemo_link_kinds_supported (dir) & NEMO_LINK_DIR_SYMLINK) == 0 ||
	    (nemo_link_kinds_supported (dir) & NEMO_LINK_FILE_SYMLINK) == 0) {
		g_printerr ("note: no symlinks here, followed content not checked\n");
		goto out;
	}
	write_file (sel, "a.txt", "alpha");
	write_file (outside, "f.txt", "foxtrot");
	write_file (outside, "g.txt", "golf");
	check (nemo_link_create (".." G_DIR_SEPARATOR_S "outside", out_link, NULL, NEMO_LINK_DIR_SYMLINK, NULL));
	check (nemo_link_create (".." G_DIR_SEPARATOR_S "outside" G_DIR_SEPARATOR_S "f.txt", file_link, NULL,
				 NEMO_LINK_FILE_SYMLINK, NULL));
	{
		char *again = g_build_filename (sel, "again", NULL);

		check (nemo_link_create (".." G_DIR_SEPARATOR_S "sel", again, NULL, NEMO_LINK_DIR_SYMLINK, NULL));
		g_free (again);
	}

	sources = g_list_append (NULL, g_file_new_for_path (sel));
	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;
	options.links.symlinks = ARC_LINK_FOLLOW;
	compress_to (sources, archive, &options, window);

	entries = archive_entries (path);
	check (entries != NULL && holds_entry (entries, "sel/out/f.txt") && holds_entry (entries, "sel/out/g.txt") &&
	       holds_entry (entries, "sel/f") && holds_entry (entries, "sel/a.txt"));
	check (entries != NULL && !holds_entry (entries, "sel/again/a.txt"));
	g_strfreev (entries);
	check (verifies (archive, sources, &options));

	/* Changed after it went in, through either link. */
	write_file (outside, "f.txt", "foxtrot, longer");
	check_refused (archive, sources, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "a followed file changed");
	write_file (outside, "f.txt", "foxtrot");

	/* Added under the followed folder. */
	write_file (outside, "h.txt", "hotel");
	check_refused (archive, sources, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "a file added under a followed folder");
	{
		char *added = g_build_filename (outside, "h.txt", NULL);

		g_remove (added);
		g_free (added);
	}
	check (verifies (archive, sources, &options));

	/* Missing from the archive. */
	check (rewrite_without (path, dropped_path, "sel/out/g.txt"));
	check_refused (dropped, sources, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "a followed file missing from the archive");

	/* The same archive, as if the links had been ignored. */
	options.links.symlinks = ARC_LINK_IGNORE;
	check_refused (archive, sources, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, "links ignored");
	options.links.symlinks = ARC_LINK_FOLLOW;

	check_verify_crossing (outside, path, archive, sources, &options, window);

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
 out:
	g_object_unref (dropped);
	g_object_unref (archive);
	g_free (dropped_path);
	g_free (path);
	/* g_free (target); */
	g_free (file_link);
	g_free (out_link);
	g_free (outside);
	g_free (sel);
	g_free (dir);
}

static guint
count_entries (const char *path)
{
	GFile *dir = g_file_new_for_path (path);
	GFileEnumerator *children;
	GFileInfo *info;
	guint n = 0;

	children = nemo_enumerate_children (dir, G_FILE_ATTRIBUTE_STANDARD_NAME,
					    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	if (children != NULL) {
		while ((info = g_file_enumerator_next_file (children, NULL, NULL)) != NULL) {
			g_printerr ("left behind: %s\n", g_file_info_get_name (info));
			n++;
			g_object_unref (info);
		}
		g_object_unref (children);
	}
	g_object_unref (dir);

	return n;
}

/* What a folder has, by the start of the name. */
static guint
count_named (const char *dir,
	     const char *prefix)
{
	GDir *listing = g_dir_open (dir, 0, NULL);
	const char *name;
	guint n = 0;

	while (listing != NULL && (name = g_dir_read_name (listing)) != NULL) {
		if (g_str_has_prefix (name, prefix)) {
			n++;
		}
	}
	if (listing != NULL) {
		g_dir_close (listing);
	}
	return n;
}

static gboolean
holds_text (const char *path,
	    const char *text)
{
	char *contents = NULL;
	gboolean same = g_file_get_contents (path, &contents, NULL, NULL) && g_strcmp0 (contents, text) == 0;

	g_free (contents);
	return same;
}

/* An error the job reports is a dialog left open, which nobody here reads. */
static void
close_dialogs (void)
{
	GList *windows, *l;

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		if (GTK_IS_DIALOG (l->data)) {
			gtk_widget_destroy (l->data);
		}
	}
	g_list_free (windows);
}

typedef struct {
	NemoProgressInfoManager *manager;
	const char *out_dir;
	guint files;
	gboolean cancelled;
} CancelWatch;

/* Cancels once that many files of the archive have something in them. */
static gboolean
cancel_once_written (gpointer data)
{
	CancelWatch *watch = data;
	GFile *dir = g_file_new_for_path (watch->out_dir);
	GFileEnumerator *children;
	GFileInfo *info;
	guint written = 0;
	GList *l;

	children = nemo_enumerate_children (dir, G_FILE_ATTRIBUTE_STANDARD_SIZE,
					    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	if (children != NULL) {
		while ((info = g_file_enumerator_next_file (children, NULL, NULL)) != NULL) {
			if (g_file_info_get_size (info) > 0) {
				written++;
			}
			g_object_unref (info);
		}
		g_object_unref (children);
	}
	g_object_unref (dir);

	if (written < watch->files) {
		return G_SOURCE_CONTINUE;
	}

	for (l = nemo_progress_info_manager_get_all_infos (watch->manager); l != NULL; l = l->next) {
		nemo_progress_info_cancel (l->data);
		watch->cancelled = TRUE;
	}

	return watch->cancelled ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
}

/* Bytes that don't compress, so writing them takes long enough to stop. */
static void
write_noise (const char *dir,
	     const char *name,
	     gsize       len)
{
	char *path = g_build_filename (dir, name, NULL);
	GRand *rand = g_rand_new_with_seed (7);
	gsize n = len / sizeof (guint32);
	guint32 *words = g_malloc (n * sizeof (guint32));
	gsize i;

	for (i = 0; i < n; i++) {
		words[i] = g_rand_int (rand);
	}
	check (g_file_set_contents (path, (const char *) words, (gssize) len, NULL));

	g_free (words);
	g_rand_free (rand);
	g_free (path);
}

#define NOISE_BYTES (48 * 1024 * 1024)

static gint glib_warnings;

/* A stopped writer used to set one GError over another, which GLib only warns
   about. */
static void
count_glib_warning (const char     *domain,
		    GLogLevelFlags  level,
		    const char     *message,
		    gpointer        data)
{
	g_atomic_int_inc (&glib_warnings);
	g_log_default_handler (domain, level, message, data);
}

/* Runs one job and stops it once that many files in out_dir have something in them. What was there before is all that's left. */
static void
run_and_stop (GList                    *sources,
	      GFile                    *destination,
	      const NemoArchiveOptions *options,
	      const char               *out_dir,
	      guint                     files,
	      GtkWidget                *window)
{
	guint before = count_named (out_dir, "");
	CancelWatch watch = { nemo_progress_info_manager_new (), out_dir, files, FALSE };
	guint watch_id = g_timeout_add (2, cancel_once_written, &watch);

	check (!run_create (sources, destination, options, window));
	if (!watch.cancelled) {
		g_source_remove (watch_id);
	}

	/* Stopped while writing, or this proves nothing about what is left. */
	check (watch.cancelled);
	check (count_entries (out_dir) == before);
	close_dialogs ();
	g_object_unref (watch.manager);
}

/* With old, an archive is already under the name and Replace was picked. A stop leaves it as it was. */
static void
check_cancel (const char        *tmp,
	      NemoArchiveFormat  format,
	      guint64            split_size,
	      const char        *old,
	      GtkWidget         *window)
{
	static const char * const names[] = { "noise.bin", NULL };
	char *source_dir = g_build_filename (tmp, "big", NULL);
	char *out_dir = g_strdup_printf ("%s/cancel-%s%s%s", tmp, nemo_archive_format_id (format),
					 split_size > 0 ? "-split" : "", old != NULL ? "-old" : "");
	char *name = g_strdup_printf ("big%s", nemo_archive_format_extension (format));
	char *path = g_build_filename (out_dir, name, NULL);
	GFile *destination = g_file_new_for_path (path);
	GList *sources;
	NemoArchiveOptions options;
	guint files = 1;

	nemo_archive_options_init (&options);
	options.format = format;
	options.split_size = split_size;

	if (nemo_archive_pick_backend (format, &options) == NEMO_ARCHIVE_BACKEND_NONE) {
		g_printerr ("note: nothing here writes %s%s, its cancel not checked\n",
			    nemo_archive_format_id (format), split_size > 0 ? " in volumes" : "");
		nemo_archive_options_clear (&options);
		goto out;
	}

	if (!g_file_test (source_dir, G_FILE_TEST_IS_DIR)) {
		g_mkdir_with_parents (source_dir, 0700);
		write_noise (source_dir, "noise.bin", NOISE_BYTES);
	}
	g_mkdir_with_parents (out_dir, 0700);
	sources = sources_in (source_dir, names);

	/* Split, it stops a few volumes in, so the cleanup has more than the first volume to find. */
	if (split_size > 0) {
		files = 4;
	}
	if (old != NULL) {
		check (g_file_set_contents (path, old, -1, NULL));
		files++;
	}

	run_and_stop (sources, destination, &options, out_dir, files, window);
	if (old != NULL) {
		check (count_named (out_dir, "") == 1);
		check (holds_text (path, old));
	}

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
 out:
	g_object_unref (destination);
	g_free (path);
	g_free (name);
	g_free (out_dir);
	g_free (source_dir);
}

static gboolean
error_says (const char *words)
{
	GList *windows, *l;
	gboolean found = FALSE;

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		char *text = NULL;

		if (!GTK_IS_MESSAGE_DIALOG (l->data)) {
			continue;
		}
		g_object_get (l->data, "secondary-text", &text, NULL);
		if (text != NULL && strstr (text, words) != NULL) {
			found = TRUE;
		}
		g_free (text);
	}
	g_list_free (windows);

	return found;
}

/* A password is a requirement, so a 7-Zip line edited past {{PASSWORD}} fails the job and says why, rather than writing an archive anyone can open. */
static void
check_edited_line (const char *tmp,
		   const char *old,
		   GtkWidget  *window)
{
	static const char * const names[] = { "one.txt", NULL };
	char *source_dir = g_build_filename (tmp, "items", NULL);
	char *out_dir = g_build_filename (tmp, old != NULL ? "edited-old" : "edited", NULL);
	char *path = g_build_filename (out_dir, "locked.7z", NULL);
	GFile *destination = g_file_new_for_path (path);
	GList *sources = sources_in (source_dir, names);
	NemoArchiveOptions options;
	char **parts;
	char *line;

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_7Z;
	options.password = g_strdup ("secret");

	if (nemo_archive_pick_backend (options.format, &options) != NEMO_ARCHIVE_BACKEND_7Z) {
		g_printerr ("note: no 7z command here, an edited line not checked\n");
		goto out;
	}

	parts = g_strsplit (NEMO_ARCHIVE_COMMAND_7Z_DEFAULT, "{{PASSWORD}}", -1);
	line = g_strjoinv ("", parts);
	nemo_config_set_string (nemo_config_get_group (NEMO_ARCHIVE_COMMANDS_GROUP),
				NEMO_ARCHIVE_COMMAND_KEY_7Z, line);
	g_mkdir_with_parents (out_dir, 0700);
	if (old != NULL) {
		check (g_file_set_contents (path, old, -1, NULL));
	}

	check (!run_create (sources, destination, &options, window));
	check (count_entries (out_dir) == (old != NULL ? 1u : 0u));
	if (old != NULL) {
		check (holds_text (path, old));
	}
	check (error_says ("{{PASSWORD}}"));
	close_dialogs ();

	nemo_config_reset (nemo_config_get_group (NEMO_ARCHIVE_COMMANDS_GROUP),
			   NEMO_ARCHIVE_COMMAND_KEY_7Z);
	g_strfreev (parts);
	g_free (line);
 out:
	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (destination);
	g_free (path);
	g_free (out_dir);
	g_free (source_dir);
}


/* The one archive selected, compressed under its own name, is refused before anything is touched, whichever writer has it. 2026112815520002 */
static void
check_over_itself (const char        *tmp,
		   NemoArchiveFormat  format,
		   GtkWidget         *window)
{
	char *out_dir = g_strdup_printf ("%s/self-%s", tmp, nemo_archive_format_id (format));
	char *name = g_strdup_printf ("x%s", nemo_archive_format_extension (format));
	char *path = g_build_filename (out_dir, name, NULL);
	const char *names_here[] = { name, NULL };
	GFile *destination = g_file_new_for_path (path);
	GList *sources;
	NemoArchiveOptions options;

	nemo_archive_options_init (&options);
	options.format = format;
	if (nemo_archive_pick_backend (format, &options) == NEMO_ARCHIVE_BACKEND_NONE) {
		g_printerr ("note: nothing here writes %s, compressing it over itself not checked\n",
			    nemo_archive_format_id (format));
		goto out;
	}

	g_mkdir_with_parents (out_dir, 0700);
	check (g_file_set_contents (path, "the only copy of an older archive", -1, NULL));
	sources = sources_in (out_dir, names_here);

	check (!run_create (sources, destination, &options, window));
	check (count_entries (out_dir) == 1);
	check (holds_text (path, "the only copy of an older archive"));
	check (error_says ("is being compressed"));
	close_dialogs ();

	g_list_free_full (sources, g_object_unref);
 out:
	nemo_archive_options_clear (&options);
	g_object_unref (destination);
	g_free (path);
	g_free (name);
	g_free (out_dir);
}

/* Replace still replaces, split or not, and leaves nothing of its own beside the result. */
static void
check_replaced (const char        *tmp,
		NemoArchiveFormat  format,
		guint64            split_size,
		GtkWidget         *window)
{
	static const char * const names[] = { "one.txt", NULL };
	char *source_dir = g_build_filename (tmp, "items", NULL);
	char *out_dir = g_strdup_printf ("%s/replace-%s%s", tmp, nemo_archive_format_id (format),
					 split_size > 0 ? "-split" : "");
	char *name = g_strdup_printf ("old%s", nemo_archive_format_extension (format));
	char *path = g_build_filename (out_dir, name, NULL);
	GFile *destination = g_file_new_for_path (path);
	GList *sources = sources_in (source_dir, names);
	NemoArchiveOptions options;
	char **entries;

	nemo_archive_options_init (&options);
	options.format = format;
	options.split_size = split_size;
	if (nemo_archive_pick_backend (format, &options) == NEMO_ARCHIVE_BACKEND_NONE) {
		g_printerr ("note: nothing here writes %s%s, its replace not checked\n",
			    nemo_archive_format_id (format), split_size > 0 ? " in volumes" : "");
		goto out;
	}

	g_mkdir_with_parents (out_dir, 0700);
	check (g_file_set_contents (path, "not an archive", -1, NULL));
	compress_to (sources, destination, &options, window);

	entries = archive_entries (path);
	check (entries != NULL);
	check (holds_entry (entries, "one.txt"));
	g_strfreev (entries);
	check (count_entries (out_dir) == 1);

 out:
	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (destination);
	g_free (path);
	g_free (name);
	g_free (out_dir);
	g_free (source_dir);
}

/* Volumes from an earlier split under the same name were never asked about, so the job is refused and they stay. 2026112815520003 */
static void
check_older_volumes (const char        *tmp,
		     NemoArchiveFormat  format,
		     GtkWidget         *window)
{
	static const char * const names[] = { "one.txt", NULL };
	char *source_dir = g_build_filename (tmp, "items", NULL);
	char *out_dir = g_strdup_printf ("%s/volumes-%s", tmp, nemo_archive_format_id (format));
	char *name = g_strdup_printf ("backup%s", nemo_archive_format_extension (format));
	char *path = g_build_filename (out_dir, name, NULL);
	GFile *destination = g_file_new_for_path (path);
	GList *sources = sources_in (source_dir, names);
	NemoArchiveOptions options;
	NemoArchiveBackend backend;
	char *volumes[3] = { NULL, NULL, NULL };
	guint v;

	nemo_archive_options_init (&options);
	options.format = format;
	options.split_size = 1024;
	backend = nemo_archive_pick_backend (format, &options);
	if (backend == NEMO_ARCHIVE_BACKEND_NONE) {
		g_printerr ("note: nothing here writes %s in volumes, older volumes not checked\n",
			    nemo_archive_format_id (format));
		goto out;
	}

	g_mkdir_with_parents (out_dir, 0700);
	for (v = 0; v < 3; v++) {
		char *volume = nemo_archive_volume_name (name, backend, v + 1,
							 backend == NEMO_ARCHIVE_BACKEND_RAR ? 1 : 3);

		volumes[v] = g_build_filename (out_dir, volume, NULL);
		check (g_file_set_contents (volumes[v], volume, -1, NULL));
		g_free (volume);
	}

	check (!run_create (sources, destination, &options, window));
	check (count_entries (out_dir) == 3);
	for (v = 0; v < 3; v++) {
		char *base = g_path_get_basename (volumes[v]);

		check (holds_text (volumes[v], base));
		g_free (base);
	}
	check (error_says ("from an earlier split"));
	close_dialogs ();

 out:
	for (v = 0; v < 3; v++) {
		g_free (volumes[v]);
	}
	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (destination);
	g_free (path);
	g_free (name);
	g_free (out_dir);
	g_free (source_dir);
}

#ifndef G_OS_WIN32
/* A source that can't be read fails the job, and the failure takes what was written so far with it. */
static void
check_unreadable (const char *label,
		  GList      *sources,
		  const char *tmp,
		  GtkWidget  *window)
{
	char *out_dir = g_strdup_printf ("%s/unreadable-%s", tmp, label);
	char *path = g_build_filename (out_dir, "broken.zip", NULL);
	GFile *destination = g_file_new_for_path (path);
	NemoArchiveOptions options;

	g_mkdir_with_parents (out_dir, 0700);
	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;

	check (!run_create (sources, destination, &options, window));
	check (count_entries (out_dir) == 0);
	close_dialogs ();

	nemo_archive_options_clear (&options);
	g_object_unref (destination);
	g_free (path);
	g_free (out_dir);
}

static void
check_unreadable_sources (const char *tmp,
			  GtkWidget  *window)
{
	static const char * const names[] = { "fine.txt", "locked.txt", NULL };
	char *dir = g_build_filename (tmp, "unreadable", NULL);
	char *locked = g_build_filename (dir, "locked.txt", NULL);
	GList *sources;

	/* Root reads a file whatever its mode says. */
	if (geteuid () != 0) {
		g_mkdir_with_parents (dir, 0700);
		write_file (dir, "fine.txt", "fine");
		write_file (dir, "locked.txt", "locked");
		check (g_chmod (locked, 0) == 0);

		sources = sources_in (dir, names);
		check_unreadable ("mode", sources, tmp, window);
		g_list_free_full (sources, g_object_unref);

		g_chmod (locked, 0600);
	} else {
		g_printerr ("note: running as root, the unreadable file not checked\n");
	}

	/* A file that opens and then fails on the first read, for anyone:
	   this process's own memory at address zero. */
	if (g_file_test ("/proc/self/mem", G_FILE_TEST_EXISTS)) {
		sources = g_list_prepend (NULL, g_file_new_for_path ("/proc/self/mem"));
		check_unreadable ("read", sources, tmp, window);
		g_list_free_full (sources, g_object_unref);
	}

	g_free (locked);
	g_free (dir);
}
#endif

/* The check refuses with reason, and says why. */
static void
check_says (GFile                    *archive,
	    GList                    *sources,
	    const NemoArchiveOptions *options,
	    const char               *words)
{
	char *reason = NULL;

	check (!nemo_archive_verify (archive, sources, options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE,
				     NULL, &reason));
	if (g_strcmp0 (reason, words) != 0) {
		g_printerr ("FAIL: the check said \"%s\", not \"%s\"\n",
			    reason != NULL ? reason : "(nothing)", words);
		failures++;
	}
	g_free (reason);
}

static void
remove_file (const char *dir,
	     const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	check (g_remove (path) == 0);
	g_free (path);
}

/* A failed delete check says what didn't match: how many selected folders and files aren't in the archive, how many in it weren't selected, and when those match, the sizes. */
static void
check_reasons (const char *tmp,
	       GtkWidget  *window)
{
	static const char * const names[] = { "a.txt", "deep", "empty", NULL };
	char *dir = g_build_filename (tmp, "reasons", NULL);
	char *deep = g_build_filename (dir, "deep", NULL);
	char *empty = g_build_filename (dir, "empty", NULL);
	char *newer = g_build_filename (deep, "newer", NULL);
	char *inner = g_build_filename (deep, "inner", NULL);
	char *path = g_build_filename (tmp, "reasons.zip", NULL);
	char *flat_path = g_build_filename (tmp, "reasons-flat.zip", NULL);
	char *dropped_path = g_build_filename (tmp, "reasons-dropped.zip", NULL);
	GFile *archive = g_file_new_for_path (path);
	GFile *flat = g_file_new_for_path (flat_path);
	GFile *dropped = g_file_new_for_path (dropped_path);
	GList *sources;
	NemoArchiveOptions options;
	char *selected, *archived, *words;

	g_mkdir_with_parents (inner, 0700);
	g_mkdir_with_parents (empty, 0700);
	write_file (dir, "a.txt", "alpha");
	write_file (deep, "b.txt", "bravo");
	write_file (inner, "d.txt", "delta");

	sources = sources_in (dir, names);
	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;
	compress_to (sources, archive, &options, window);
	check (verifies (archive, sources, &options));

	/* Not in the archive: a file, a folder, and both. */
	check (rewrite_without (path, dropped_path, "a.txt"));
	check_says (dropped, sources, &options, "1 file that was selected isn't in the archive.");
	check (rewrite_without (path, flat_path, NULL));
	check_says (flat, sources, &options, "1 folder that was selected isn't in the archive.");
	g_mkdir_with_parents (newer, 0700);
	write_file (newer, "x.txt", "xray");
	write_file (deep, "c.txt", "charlie");
	check_says (archive, sources, &options,
		    "1 folder and 2 files that were selected aren't in the archive.");

	/* In the archive and not selected. */
	remove_file (newer, "x.txt");
	check (g_rmdir (newer) == 0);
	remove_file (deep, "c.txt");
	remove_file (deep, "b.txt");
	check_says (archive, sources, &options, "1 file in the archive wasn't selected.");
	write_file (deep, "b.txt", "bravo");
	remove_file (inner, "d.txt");
	check (g_rmdir (inner) == 0);
	check_says (archive, sources, &options, "1 folder and 1 file in the archive weren't selected.");
	g_mkdir_with_parents (inner, 0700);
	write_file (inner, "d.txt", "delta");

	/* Both ways at once. */
	remove_file (deep, "b.txt");
	write_file (deep, "c.txt", "charlie");
	check_says (archive, sources, &options,
		    "1 file that was selected isn't in the archive. "
		    "1 file in the archive wasn't selected.");
	remove_file (deep, "c.txt");
	write_file (deep, "b.txt", "bravo");
	check (verifies (archive, sources, &options));

	/* Counts that match, and sizes that don't. */
	write_file (dir, "a.txt", "alpha and then some");
	selected = g_format_size_full (29, G_FORMAT_SIZE_LONG_FORMAT);
	archived = g_format_size_full (15, G_FORMAT_SIZE_LONG_FORMAT);
	words = g_strdup_printf ("The selection is %s, but the archive holds %s.", selected, archived);
	check_says (archive, sources, &options, words);
	g_free (words);
	g_free (archived);
	g_free (selected);

	/* The size is left out when a count is off. */
	write_file (deep, "c.txt", "charlie");
	check_says (archive, sources, &options, "1 file that was selected isn't in the archive.");
	remove_file (deep, "c.txt");

	/* The same total from 2 sizes that differ. */
	write_file (dir, "a.txt", "alph");
	write_file (deep, "b.txt", "bravo!");
	check_says (archive, sources, &options,
		    "2 files in the archive aren't the size of the ones selected.");
	write_file (dir, "a.txt", "alpha");
	write_file (deep, "b.txt", "bravo");

#ifndef G_OS_WIN32
	/* A link the options leave out is a selected file not in the archive. */
	{
		char *link_path = g_build_filename (deep, "dangling", NULL);
		GFile *link_file = g_file_new_for_path (link_path);

		check (g_file_make_symbolic_link (link_file, "nowhere", NULL, NULL));
		options.links.symlinks = ARC_LINK_IGNORE;
		compress_to (sources, archive, &options, window);
		check_says (archive, sources, &options, "1 file that was selected isn't in the archive.");
		g_remove (link_path);
		g_object_unref (link_file);
		g_free (link_path);
	}
#endif

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (dropped);
	g_object_unref (flat);
	g_object_unref (archive);
	g_free (dropped_path);
	g_free (flat_path);
	g_free (path);
	g_free (inner);
	g_free (newer);
	g_free (empty);
	g_free (deep);
	g_free (dir);
}

/* What the job's pre-scan has told the progress info, seen on the job's
   thread each time it does. */
static struct {
	char             *destination;
	NemoProgressInfo *info;
	guint             reports;
	guint             not_running;
	guint             written_first;
	guint             midway;	/* some found, not all yet */
	guint             all_files;
	guint             files;
	guint64           bytes;
} prescan_seen;

static void
watch_prescan (NemoProgressInfo *info)
{
	guint files = 0;
	guint64 bytes = 0;

	if (prescan_seen.info == NULL) {
		prescan_seen.info = g_object_ref (info);
	}
	prescan_seen.reports++;
	if (!nemo_progress_info_get_prescan (info, NULL, &files, &bytes)) {
		prescan_seen.not_running++;
	}
	if (g_file_test (prescan_seen.destination, G_FILE_TEST_EXISTS)) {
		prescan_seen.written_first++;
	}
	if (files > 0 && files < prescan_seen.all_files) {
		prescan_seen.midway++;
	}
	prescan_seen.files = files;
	prescan_seen.bytes = bytes;
}

/* The pre-scan reports what it has found, through the core's walk, before the first file is written, and is over once the job is. Enough files that the walk reports midway too. */
static void
check_prescan_reports (const char        *tmp,
		       NemoArchiveFormat  format,
		       const char        *name,
		       GtkWidget         *window)
{
	char *dir = g_build_filename (tmp, "prescan", NULL);
	char *many = g_build_filename (dir, "many", NULL);
	char *path = g_build_filename (tmp, name, NULL);
	GFile *destination = g_file_new_for_path (path);
	GList *sources;
	NemoArchiveOptions options;
	guint64 bytes = 0;
	guint i;

	g_mkdir_with_parents (many, 0700);
	for (i = 0; i < 150; i++) {
		char *file_name = g_strdup_printf ("f%03u.txt", i);
		char *text = g_strnfill (i % 7 + 1, 'x');

		write_file (many, file_name, text);
		bytes += i % 7 + 1;
		g_free (text);
		g_free (file_name);
	}
	sources = g_list_append (NULL, g_file_new_for_path (many));

	memset (&prescan_seen, 0, sizeof prescan_seen);
	prescan_seen.destination = path;
	prescan_seen.all_files = 150;
	nemo_archive_set_prescan_watch_for_test (watch_prescan);

	nemo_archive_options_init (&options);
	options.format = format;
	compress_to (sources, destination, &options, window);
	nemo_archive_set_prescan_watch_for_test (NULL);

	check (g_file_test (path, G_FILE_TEST_EXISTS));
	check (prescan_seen.reports >= 3);
	check (prescan_seen.not_running == 0);
	check (prescan_seen.written_first == 0);
	check (prescan_seen.midway > 0);
	check (prescan_seen.files == 150);
	check (prescan_seen.bytes == bytes);
	check (prescan_seen.info != NULL &&
	       !nemo_progress_info_get_prescan (prescan_seen.info, NULL, NULL, NULL));
	g_clear_object (&prescan_seen.info);

	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (destination);
	g_remove (path);
	g_free (path);
	g_free (many);
	g_free (dir);
}

static gboolean
time_up (gpointer data)
{
	*(gboolean *) data = TRUE;
	return G_SOURCE_REMOVE;
}

static void
run_for (guint msec)
{
	gboolean done = FALSE;

	g_timeout_add (msec, time_up, &done);
	while (!done) {
		g_main_context_iteration (NULL, TRUE);
	}
}

/* Runs the main loop until the bar is shown or hidden as wanted, or cap_ms pass. With since, says whether the bar ever showed sooner than half a second after it. */
static gboolean
wait_bar (GtkWidget *bar,
	  gboolean   want,
	  guint      cap_ms,
	  gint64     since)
{
	gboolean done = FALSE;
	gboolean early = FALSE;
	guint cap = g_timeout_add ((guint) (cap_ms * test_slowness ()), time_up, &done);

	while (!done && gtk_widget_get_visible (bar) != want) {
		g_main_context_iteration (NULL, TRUE);
		if (since != 0 && gtk_widget_get_visible (bar) &&
		    g_get_monotonic_time () - since < G_USEC_PER_SEC / 2) {
			early = TRUE;
		}
	}
	if (!done) {
		g_source_remove (cap);
	}
	return early;
}

/* The second bar shows only once the pre-scan has run half a second, so one that's over sooner never flashes it, and it goes when the walk ends. */
static void
check_prescan_bar (void)
{
	NemoProgressInfo *info = nemo_progress_info_new ();
	GtkWidget *window = gtk_offscreen_window_new ();
	GtkWidget *widget = nemo_progress_info_widget_new (info);
	GtkWidget *bar = test_find_named (widget, "prescan");
	GtkWidget *found = test_find_named (widget, "prescan-found");
	gint64 since = 0;
	char *size, *words;

	gtk_container_add (GTK_CONTAINER (window), widget);
	gtk_widget_show_all (window);
	check (bar != NULL && found != NULL);
	if (bar == NULL || found == NULL) {
		goto out;
	}
	nemo_progress_info_start (info);
	check (!gtk_widget_get_visible (bar));

	/* Over quickly. */
	nemo_progress_info_start_prescan (info);
	nemo_progress_info_set_prescan_found (info, 2, 10);
	nemo_progress_info_end_prescan (info);
	run_for (800);
	check (!gtk_widget_get_visible (bar));

	/* Still going after half a second. */
	nemo_progress_info_start_prescan (info);
	nemo_progress_info_get_prescan (info, &since, NULL, NULL);
	nemo_progress_info_set_prescan_found (info, 3, 1234);
	check (!wait_bar (bar, TRUE, 5000, since));
	check (gtk_widget_get_visible (bar));
	size = g_format_size (1234);
	words = g_strdup_printf ("Found 3 files, %s", size);
	check (g_strcmp0 (gtk_label_get_text (GTK_LABEL (found)), words) == 0);
	g_free (words);
	g_free (size);

	nemo_progress_info_end_prescan (info);
	wait_bar (bar, FALSE, 5000, 0);
	check (!gtk_widget_get_visible (bar));

 out:
	nemo_progress_info_finish (info);
	run_for (200);
	gtk_widget_destroy (window);
	g_object_unref (info);
}

/* Past 999, 7-Zip's numbers get a fourth digit and rar's all have 4 from the start. Every volume gets its name, and a stop takes them all away. */
static void
check_many_volumes (const char        *tmp,
		    NemoArchiveFormat  format,
		    GtkWidget         *window)
{
	static const char * const names[] = { "noise.bin", NULL };
	const char *id = nemo_archive_format_id (format);
	const char *start = format == NEMO_ARCHIVE_FORMAT_RAR ? "many.part" : "many.7z.";
	char *source_dir = g_build_filename (tmp, "noisy", NULL);
	char *long_dir = g_build_filename (tmp, "noisier", NULL);
	char *out_dir = g_strdup_printf ("%s/many-%s", tmp, id);
	char *stop_dir = g_strdup_printf ("%s/many-stop-%s", tmp, id);
	char *name = g_strdup_printf ("many%s", nemo_archive_format_extension (format));
	char *path = g_build_filename (out_dir, name, NULL);
	char *stop_path = g_build_filename (stop_dir, name, NULL);
	GFile *destination = g_file_new_for_path (path);
	GFile *stopped = g_file_new_for_path (stop_path);
	GList *sources = sources_in (source_dir, names);
	GList *more = sources_in (long_dir, names);
	NemoArchiveOptions options;

	nemo_archive_options_init (&options);
	options.format = format;
	options.level = 0;
	options.split_size = 1024;
	if (nemo_archive_pick_backend (format, &options) == NEMO_ARCHIVE_BACKEND_NONE) {
		g_printerr ("note: nothing here writes %s in volumes, 1,000 of them not checked\n", id);
		goto out;
	}

	g_mkdir_with_parents (source_dir, 0700);
	g_mkdir_with_parents (long_dir, 0700);
	g_mkdir_with_parents (out_dir, 0700);
	g_mkdir_with_parents (stop_dir, 0700);
	write_noise (source_dir, "noise.bin", 1100 * 1024);
	write_noise (long_dir, "noise.bin", 12 * 1024 * 1024);

	compress_to (sources, destination, &options, window);
	close_dialogs ();
	check (count_named (out_dir, start) > 1000);
	check (count_named (out_dir, ".") == 0);
	check (count_named (out_dir, "") == count_named (out_dir, start));
	if (format == NEMO_ARCHIVE_FORMAT_7Z) {
		char *first = g_strconcat (path, ".001", NULL);
		char *argv[] = { (char *) arc_backend_program (ARC_BACKEND_7Z), (char *) "t", first, NULL };
		int status = -1;

		check (g_spawn_sync (NULL, argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, &status, NULL));
		check (status == 0);
		g_free (first);
	}

	run_and_stop (more, stopped, &options, stop_dir, 1050, window);

 out:
	nemo_archive_options_clear (&options);
	g_list_free_full (more, g_object_unref);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (stopped);
	g_object_unref (destination);
	g_free (stop_path);
	g_free (path);
	g_free (name);
	g_free (stop_dir);
	g_free (out_dir);
	g_free (long_dir);
	g_free (source_dir);
}

#ifndef G_OS_WIN32

/* The hidden name an archive is written under is longer than the one asked for, and still has to fit. */
static void
check_long_names (const char *tmp,
		  GtkWidget  *window)
{
	static const char * const names[] = { "one.txt", NULL };
	char *source_dir = g_build_filename (tmp, "items", NULL);
	char *out_dir = g_build_filename (tmp, "long-names", NULL);
	GString *stems[2] = { g_string_new (NULL), g_string_new (NULL) };
	NemoArchiveOptions options;
	guint i;

	for (i = 0; i < 241; i++) {
		g_string_append_c (stems[0], 'n');
	}
	/* Of 2 bytes each, starting on an odd one, so a cut at an even length would split a letter. */
	g_string_append_c (stems[1], 'n');
	for (i = 0; i < 120; i++) {
		g_string_append (stems[1], "\xc3\xa9");
	}

	nemo_archive_options_init (&options);
	options.format = NEMO_ARCHIVE_FORMAT_ZIP;
	g_mkdir_with_parents (out_dir, 0700);
	for (i = 0; i < G_N_ELEMENTS (stems); i++) {
		GList *sources = sources_in (source_dir, names);
		char *name = g_strconcat (stems[i]->str, ".zip", NULL);
		char *path = g_build_filename (out_dir, name, NULL);
		GFile *destination = g_file_new_for_path (path);
		char **entries;

		check (strlen (name) == 245);
		compress_to (sources, destination, &options, window);
		close_dialogs ();
		entries = archive_entries (path);
		check (holds_entry (entries, "one.txt"));
		g_strfreev (entries);
		check (count_entries (out_dir) == i + 1);

		g_object_unref (destination);
		g_free (path);
		g_free (name);
		g_list_free_full (sources, g_object_unref);
		g_string_free (stems[i], TRUE);
	}
	nemo_archive_options_clear (&options);
	g_free (out_dir);
	g_free (source_dir);
}

#endif

/* One archive through the core, with no window. TRUE when it worked. */
/* Told each name right before it's read. */
static void (*core_visits) (gpointer data, const char *name);

static gboolean
core_compress (GList            *sources,
	       GFile            *destination,
	       const ArcOptions *options)
{
	ArcSettings settings = { { NULL }, 1 };
	ArcHost host;
	GFile *folder = g_file_get_parent (destination);
	ArcCompress *job;
	gboolean ok;

	nemo_archive_host_init (&host);
	host.deletes.trash_by_user = core_trash;
	host.ask.error = core_keep_error;
	host.ask.warning = core_keep_warning;
	if (core_visits != NULL) {
		host.progress.details = core_visits;
	}
	core_trashed = 0;
	core_errors = 0;
	core_warned = 0;
	g_clear_pointer (&core_details, g_free);
	g_clear_pointer (&core_headline, g_free);
	g_clear_pointer (&core_warning, g_free);

	job = arc_compress_new (&host, &settings, options, NULL, folder);
	arc_compress_add (job, sources, destination);
	check (arc_compress_can_start (job));
	arc_compress_run (job);
	ok = arc_compress_succeeded (job);
	arc_compress_finish (job);
	arc_compress_free (job);
	g_object_unref (folder);

	return ok;
}

#define DATA_TEXT  "MARKER of a file that goes in whole"
#define OTHER_TEXT "MARKED of a file that goes in whole"

static char *swapped_path;

/* The same length, once it's been read. */
static void
swap_once_read (G_GNUC_UNUSED gpointer data,
		const char *name)
{
	if (g_strcmp0 (name, "b-after.txt") == 0) {
		check (g_file_set_contents (swapped_path, OTHER_TEXT, -1, NULL));
	}
}

/* Changes one byte of the data in place. */
static void
flip_byte (const char *path,
	   const char *text)
{
	char *bytes = NULL;
	gsize length = 0;
	gsize want = strlen (text);
	gsize i;

	check (g_file_get_contents (path, &bytes, &length, NULL));
	for (i = 0; i + want <= length && memcmp (bytes + i, text, want) != 0; i++) {
	}
	check (i + want <= length);
	if (i + want <= length) {
		bytes[i + 3] ^= 0x01;
		check (g_file_set_contents (path, bytes, (gssize) length, NULL));
	}
	g_free (bytes);
}

/* The names and sizes all match in these, and only the data is wrong. It passed as whole, and the originals went (2026112815520122). A tar has no checksum on its data, and a 7z's bad one is only a warning. */
static void
check_data_read (const char *tmp)
{
	static const ArcFormat formats[] = { ARC_FORMAT_TAR, ARC_FORMAT_TAR_GZ, ARC_FORMAT_ZIP, ARC_FORMAT_7Z };
	static const char * const names[] = { "a-data.txt", "b-after.txt", NULL };
	static const char * const after[] = { "b-after.txt", NULL };
	const char *differs = "\"a-data.txt\" in the archive isn't the same as the original.";
	char *dir = g_build_filename (tmp, "data-read", NULL);
	GList *sources, *rest;
	GCancellable *stopped = g_cancellable_new ();
	char *reason = NULL;
	guint i;

	g_mkdir_with_parents (dir, 0700);
	write_file (dir, "b-after.txt", "after");
	swapped_path = g_build_filename (dir, "a-data.txt", NULL);
	sources = sources_in (dir, names);
	rest = sources_in (dir, after);
	g_cancellable_cancel (stopped);
	arc_hide_backend (ARC_BACKEND_7Z, TRUE);

	for (i = 0; i < G_N_ELEMENTS (formats); i++) {
		char *name = g_strconcat ("data-read", arc_format_extension (formats[i]), NULL);
		char *path = g_build_filename (tmp, name, NULL);
		GFile *destination = g_file_new_for_path (path);
		ArcOptions options;

		check (g_file_set_contents (swapped_path, DATA_TEXT, -1, NULL));
		arc_options_init (&options);
		options.format = formats[i];
		options.level = formats[i] == ARC_FORMAT_TAR_GZ ? ARC_LEVEL_DEFAULT : ARC_LEVEL_STORE;
		options.delete_sources = TRUE;

		/* Another file by the time it's checked, so the archive hasn't got what would go. */
		core_visits = swap_once_read;
		check (core_compress (sources, destination, &options));
		core_visits = NULL;
		check (core_errors == 0);
		check (core_trashed == 0);
		check (core_warned == 1);
		check (g_strcmp0 (core_warning, differs) == 0);

		check (g_file_set_contents (swapped_path, DATA_TEXT, -1, NULL));
		check (core_compress (sources, destination, &options));
		check (core_warned == 0);
		check (core_trashed == 2);

		check (!nemo_archive_verify (destination, sources, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, stopped, &reason));
		check (g_strcmp0 (reason, "Checking the archive was stopped.") == 0);
		g_clear_pointer (&reason, g_free);

		if (formats[i] != ARC_FORMAT_TAR_GZ) {
			flip_byte (path, DATA_TEXT);
		}
		if (formats[i] == ARC_FORMAT_TAR || formats[i] == ARC_FORMAT_ZIP) {
			check_says (destination, sources, &options, differs);
		} else if (formats[i] == ARC_FORMAT_7Z) {
			/* Its bad checksum comes with the only block there is. */
			check (!verifies (destination, sources, &options));
		}
		/* A file that wasn't selected has no original to compare with, only its checksum. */
		if (formats[i] == ARC_FORMAT_ZIP || formats[i] == ARC_FORMAT_7Z) {
			check (!nemo_archive_verify (destination, rest, &options, NEMO_ARCHIVE_BACKEND_LIBARCHIVE, NULL, &reason));
			check (reason != NULL && g_str_has_prefix (reason, "\"a-data.txt\" can't be read back from the archive: "));
			g_clear_pointer (&reason, g_free);
		}
		if (formats[i] == ARC_FORMAT_ZIP) {
			options.password = g_strdup ("secret");
			check (core_compress (sources, destination, &options));
			check (core_trashed == 2);
			g_free (options.password);
			options.password = g_strdup ("not that");
			check (!verifies (destination, sources, &options));
		}

		arc_options_clear (&options);
		g_object_unref (destination);
		g_free (path);
		g_free (name);
	}

	arc_hide_backend (ARC_BACKEND_7Z, FALSE);
	g_object_unref (stopped);
	g_list_free_full (rest, g_object_unref);
	g_list_free_full (sources, g_object_unref);
	g_clear_pointer (&swapped_path, g_free);
	g_free (dir);
}

#ifndef G_OS_WIN32

static gboolean
file_has_bytes (const char *path,
		const char *bytes)
{
	char *contents = NULL;
	gsize length = 0;
	gsize want = strlen (bytes);
	gsize i;
	gboolean found = FALSE;

	check (g_file_get_contents (path, &contents, &length, NULL));
	for (i = 0; !found && i + want <= length; i++) {
		found = memcmp (contents + i, bytes, want) == 0;
	}
	g_free (contents);
	return found;
}

static char *core_refuses;

static GFileEnumerator *
core_children (G_GNUC_UNUSED gpointer data,
	       GFile               *dir,
	       const char          *attributes,
	       GFileQueryInfoFlags  flags,
	       GCancellable        *cancellable,
	       GError             **error)
{
	if (g_strcmp0 (g_file_peek_path (dir), core_refuses) == 0) {
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED, "locked");
		return NULL;
	}
	return g_file_enumerate_children (dir, attributes, flags, cancellable, error);
}

/* The app's plain host has none, and 7-Zip's lists of names stayed. */
static gboolean
core_remove (G_GNUC_UNUSED gpointer data,
	     GFile *file)
{
	return g_file_delete (file, NULL, NULL);
}

/* 7-Zip is told to leave a locked folder out, so it says nothing either (2026122417192554). Beside a followed link, a split set can't take the one that leads nowhere, and that's in the same dialog. */
static void
check_locked_folder_7z (const char *tmp)
{
	char *dir = g_build_filename (tmp, "locked-7z", NULL);
	char *locked = g_build_filename (dir, "sel", "locked", NULL);
	char *link_path = g_build_filename (dir, "sel", "link", NULL);
	char *good_path = g_build_filename (dir, "sel", "good", NULL);
	char *archive_path = g_build_filename (dir, "out.7z", NULL);
	GFile *top = g_file_new_for_path (dir);
	GFile *archive = g_file_new_for_path (archive_path);
	GList *sources = g_list_prepend (NULL, g_file_get_child (top, "sel"));
	ArcSettings settings = { { NULL }, 0 };
	ArcOptions options;
	ArcCompress *job;
	ArcHost host;

	if (!nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z)) {
		g_printerr ("note: no 7z here, a locked folder in one not checked\n");
		goto out;
	}
	g_mkdir_with_parents (locked, 0700);
	write_file (locked, "in.txt", "in");
	check (symlink ("gone", link_path) == 0);
	check (symlink ("locked/in.txt", good_path) == 0);
	core_refuses = g_strdup (locked);

	nemo_archive_host_init (&host);
	nemo_archive_settings_load (&settings);
	host.walk.children = core_children;
	host.deletes.remove_own = core_remove;
	host.ask.error = core_keep_error;
	host.ask.warning = core_keep_warning;
	arc_options_init (&options);
	options.format = ARC_FORMAT_7Z;
	options.split_size = 1024 * 1024;
	options.links.symlinks = ARC_LINK_FOLLOW;
	core_errors = core_warned = 0;

	job = arc_compress_new (&host, &settings, &options, NULL, top);
	arc_compress_add (job, sources, archive);
	check (arc_compress_can_start (job));
	arc_compress_run (job);
	check (arc_compress_succeeded (job));
	arc_compress_finish (job);
	arc_compress_free (job);

	check (core_errors == 0);
	check (core_warned == 1);
	check (core_warning != NULL && strstr (core_warning, "\nsel/locked") != NULL);
	check (core_warning != NULL && strstr (core_warning, "\nsel/link") != NULL);

	arc_options_clear (&options);
	arc_settings_clear (&settings);
	g_clear_pointer (&core_refuses, g_free);
 out:
	g_list_free_full (sources, g_object_unref);
	g_object_unref (archive);
	g_object_unref (top);
	g_free (archive_path);
	g_free (good_path);
	g_free (link_path);
	g_free (locked);
	g_free (dir);
}

/* A name that isn't UTF-8 goes into a tar and a zip as the bytes it is. A 7z can't have one, so there it's changed, with a warning that names it, and the originals stay. 2 of them, as the library says nothing about the first and fails the second (2026122418313128). */
static void
check_name_not_utf8 (const char *tmp)
{
	static const char bad[] = "bad\xff.txt";
	static const ArcFormat formats[] = { ARC_FORMAT_TAR, ARC_FORMAT_TAR_GZ, ARC_FORMAT_ZIP, ARC_FORMAT_7Z };
	char *dir = g_build_filename (tmp, "not-utf8", NULL);
	char *out = g_build_filename (tmp, "not-utf8-out", NULL);
	char *file = g_build_filename (dir, bad, NULL);
	char *second = g_build_filename (dir, "worse\xfe.txt", NULL);
	guint i;

	g_mkdir_with_parents (dir, 0700);
	g_mkdir_with_parents (out, 0700);
	if (!g_file_set_contents (file, "text", -1, NULL) || !g_file_set_contents (second, "more", -1, NULL)) {
		g_printerr ("note: no names but UTF-8 here, one that isn't not checked\n");
		goto out;
	}

	for (i = 0; i < G_N_ELEMENTS (formats); i++) {
		GList *sources = g_list_prepend (NULL, g_file_new_for_path (dir));
		char *name = g_strconcat ("x", arc_format_extension (formats[i]), NULL);
		char *path = g_build_filename (out, name, NULL);
		GFile *destination = g_file_new_for_path (path);
		ArcOptions options;
		char **entries;

		arc_options_init (&options);
		options.format = formats[i];
		options.delete_sources = TRUE;
		if (formats[i] == ARC_FORMAT_7Z) {
			arc_hide_backend (ARC_BACKEND_7Z, TRUE);
			check (core_compress (sources, destination, &options));
			check (core_errors == 0);
			check (core_trashed == 0);
			check (core_warned == 1);
			check (core_warning != NULL && strstr (core_warning, "\nnot-utf8/bad%FF.txt") != NULL);
			check (core_warning != NULL && strstr (core_warning, "\nnot-utf8/worse%FE.txt") != NULL);
			entries = archive_entries (path);
			check (holds_entry (entries, "not-utf8/bad%FF.txt"));
			check (holds_entry (entries, "not-utf8/worse%FE.txt"));
			g_strfreev (entries);

			options.delete_sources = FALSE;
			check (core_compress (sources, destination, &options));
			check (core_warned == 1);
			check (core_headline != NULL && strstr (core_headline, "names") != NULL);
			arc_hide_backend (ARC_BACKEND_7Z, FALSE);
		} else if (formats[i] == ARC_FORMAT_ZIP) {
			/* The library won't list these from a zip, so it's down to the bytes. */
			check (core_compress (sources, destination, &options));
			check (core_errors == 0);
			check (file_has_bytes (path, "not-utf8/bad\xff.txt"));
			check (file_has_bytes (path, "not-utf8/worse\xfe.txt"));
		} else {
			check (core_compress (sources, destination, &options));
			check (core_errors == 0);
			check (core_trashed == 1);
			entries = archive_entries (path);
			check (holds_entry (entries, "not-utf8/bad\xff.txt"));
			check (holds_entry (entries, "not-utf8/worse\xfe.txt"));
			g_strfreev (entries);
		}

		arc_options_clear (&options);
		g_object_unref (destination);
		g_free (path);
		g_free (name);
		g_list_free_full (sources, g_object_unref);
	}
 out:
	g_free (second);
	g_free (file);
	g_free (out);
	g_free (dir);
}

/* Only the folder is named, not what's in it, and one bad name is enough. */
static void
check_folder_not_utf8 (const char *tmp)
{
	char *folder = g_build_filename (tmp, "folder\xfd", NULL);
	char *path = g_build_filename (tmp, "folder-not-utf8.7z", NULL);
	GFile *destination = g_file_new_for_path (path);
	GList *sources = g_list_prepend (NULL, g_file_new_for_path (folder));
	ArcOptions options;
	char **entries;

	if (g_mkdir_with_parents (folder, 0700) != 0) {
		g_printerr ("note: no names but UTF-8 here, a folder with one not checked\n");
		goto out;
	}
	write_file (folder, "inner.txt", "inner");

	arc_options_init (&options);
	options.format = ARC_FORMAT_7Z;
	arc_hide_backend (ARC_BACKEND_7Z, TRUE);
	check (core_compress (sources, destination, &options));
	arc_hide_backend (ARC_BACKEND_7Z, FALSE);
	check (core_warned == 1);
	check (core_warning != NULL && g_str_has_suffix (core_warning, "\nfolder%FD"));
	entries = archive_entries (path);
	check (holds_entry (entries, "folder%FD/inner.txt"));
	g_strfreev (entries);
	arc_options_clear (&options);
 out:
	g_list_free_full (sources, g_object_unref);
	g_object_unref (destination);
	g_free (path);
	g_free (folder);
}

#define SHRINKS_FROM 100000

static char *shrinks_path;

/* Cut short once the pre-scan has its size, and its old size again by the time the archive is checked. */
static void
shrink_and_grow (G_GNUC_UNUSED gpointer data,
		 const char *name)
{
	if (g_strcmp0 (name, "a-log.txt") == 0) {
		check (truncate (shrinks_path, 10) == 0);
	} else if (g_strcmp0 (name, "b-after.txt") == 0) {
		check (truncate (shrinks_path, SHRINKS_FROM) == 0);
	}
}

/* A tar and a 7z fill what a file lost with zeros. It's named, and the originals stay even when the sizes match (2026122417192949). A zip has the file as it was read. */
static void
check_shrinks (const char *tmp)
{
	static const ArcFormat formats[] = { ARC_FORMAT_TAR, ARC_FORMAT_TAR_GZ, ARC_FORMAT_TAR_XZ, ARC_FORMAT_7Z, ARC_FORMAT_ZIP };
	static const char * const names[] = { "a-log.txt", "b-after.txt", NULL };
	char *dir = g_build_filename (tmp, "shrinks", NULL);
	char *noise = test_noise (SHRINKS_FROM, 7);
	GList *sources;
	guint i;

	g_mkdir_with_parents (dir, 0700);
	write_file (dir, "b-after.txt", "after");
	shrinks_path = g_build_filename (dir, "a-log.txt", NULL);
	sources = sources_in (dir, names);
	core_visits = shrink_and_grow;
	arc_hide_backend (ARC_BACKEND_7Z, TRUE);

	for (i = 0; i < G_N_ELEMENTS (formats) * 2; i++) {
		ArcFormat format = formats[i / 2];
		char *name = g_strconcat ("shrinks", arc_format_extension (format), NULL);
		char *path = g_build_filename (tmp, name, NULL);
		GFile *destination = g_file_new_for_path (path);
		gboolean named;
		ArcOptions options;

		check (g_file_set_contents (shrinks_path, noise, SHRINKS_FROM, NULL));
		arc_options_init (&options);
		options.format = format;
		options.delete_sources = i % 2 == 1;
		check (core_compress (sources, destination, &options));
		check (core_errors == 0);
		check (core_trashed == 0);

		named = core_warning != NULL && strstr (core_warning, "\na-log.txt") != NULL;
		check (named == (format != ARC_FORMAT_ZIP));
		check (core_warned == (format != ARC_FORMAT_ZIP || options.delete_sources ? 1u : 0u));

		arc_options_clear (&options);
		g_object_unref (destination);
		g_free (path);
		g_free (name);
	}

	arc_hide_backend (ARC_BACKEND_7Z, FALSE);
	core_visits = NULL;
	g_list_free_full (sources, g_object_unref);
	g_clear_pointer (&shrinks_path, g_free);
	g_free (noise);
	g_free (dir);
}

/* Both programs open a picked folder themselves, and end on a warning status when they can't. The archive stays, with the folder named. A file they can't read still fails it. The folder all this is in is a link, which rar gives resolved (2026122613301512). */
static void
check_locked_pick (const char *tmp,
		   ArcFormat   format,
		   ArcBackend  backend)
{
	static const char * const names[] = { "open", "locked", "@locked", NULL };
	char *top = g_strconcat (tmp, "/pick", arc_format_extension (format), NULL);
	char *real = g_build_filename (top, "real", NULL);
	char *dir = g_build_filename (top, "link", NULL);
	char *open_dir = g_build_filename (real, "open", NULL);
	char *secret = g_build_filename (open_dir, "secret.txt", NULL);
	char *name = g_strconcat ("out", arc_format_extension (format), NULL);
	char *path = g_build_filename (top, name, NULL);
	GFile *destination = g_file_new_for_path (path);
	GFile *folder = g_file_new_for_path (top);
	GList *sources;
	ArcSettings settings = { { NULL }, 0 };
	ArcOptions options;
	ArcHost host;
	guint pass, i;

	if (!nemo_archive_backend_present (backend)) {
		g_printerr ("note: no program here for %s, a locked folder picked for one not checked\n", name);
		goto out;
	}
	g_mkdir_with_parents (open_dir, 0700);
	check (symlink ("real", dir) == 0);
	write_file (open_dir, "in.txt", "in");
	for (i = 1; names[i] != NULL; i++) {
		char *locked = g_build_filename (real, names[i], NULL);

		g_mkdir_with_parents (locked, 0700);
		write_file (locked, "in.txt", "in");
		check (g_chmod (locked, 0) == 0);
		g_free (locked);
	}
	sources = sources_in (dir, names);

	nemo_archive_host_init (&host);
	nemo_archive_settings_load (&settings);
	host.deletes.remove_own = core_remove;
	host.ask.error = core_keep_error;
	host.ask.warning = core_keep_warning;
	arc_options_init (&options);
	options.format = format;

	for (pass = 0; pass < 2; pass++) {
		ArcCompress *job = arc_compress_new (&host, &settings, &options, NULL, folder);
		gboolean ok;

		core_errors = core_warned = 0;
		g_clear_pointer (&core_warning, g_free);
		arc_compress_add (job, sources, destination);
		check (arc_compress_can_start (job));
		arc_compress_run (job);
		ok = arc_compress_succeeded (job);
		arc_compress_finish (job);
		arc_compress_free (job);

		if (pass == 0) {
			char **entries = archive_entries (path);

			check (ok);
			check (core_errors == 0);
			check (core_warned == 1);
			check (core_warning != NULL && strstr (core_warning, "\nlocked") != NULL);
			check (core_warning != NULL && strstr (core_warning, "\n@locked") != NULL);
			check (holds_entry (entries, "open/in.txt"));
			g_strfreev (entries);

			check (g_remove (path) == 0);
			write_file (open_dir, "secret.txt", "secret");
			check (g_chmod (secret, 0) == 0);
		} else {
			check (!ok);
			check (core_errors == 1);
			check (!g_file_test (path, G_FILE_TEST_EXISTS));
		}
	}

	/* So the scratch folder can go. */
	for (i = 1; names[i] != NULL; i++) {
		char *locked = g_build_filename (real, names[i], NULL);

		g_chmod (locked, 0700);
		g_free (locked);
	}
	arc_options_clear (&options);
	arc_settings_clear (&settings);
	g_list_free_full (sources, g_object_unref);
 out:
	g_object_unref (folder);
	g_object_unref (destination);
	g_free (path);
	g_free (name);
	g_free (secret);
	g_free (open_dir);
	g_free (dir);
	g_free (real);
	g_free (top);
}

#endif

/* On a drive that ignores case, Photos.zip is Photos.ZIP. Where it doesn't, a hard link stands in for that, since both names then lead to one file. */
static void
check_over_itself_other_case (const char *tmp)
{
	const char *old = "the only copy of an older archive";
	char *dir = g_build_filename (tmp, "other-case", NULL);
	char *upper = g_build_filename (dir, "Photos.ZIP", NULL);
	char *lower = g_build_filename (dir, "Photos.zip", NULL);
	GList *sources = g_list_prepend (NULL, g_file_new_for_path (upper));
	GFile *destination = g_file_new_for_path (lower);
	ArcOptions options;
	gboolean apart;

	arc_options_init (&options);
	options.format = ARC_FORMAT_ZIP;
	options.delete_sources = TRUE;
	g_mkdir_with_parents (dir, 0700);
	check (g_file_set_contents (upper, old, -1, NULL));
	apart = !g_file_test (lower, G_FILE_TEST_EXISTS);
#ifndef G_OS_WIN32
	check (!apart || link (upper, lower) == 0);
#endif

	check (!core_compress (sources, destination, &options));
	check (core_errors == 1);
	check (core_trashed == 0);
	check (holds_text (upper, old));
	check (holds_text (lower, old));
	check (count_entries (dir) == (apart ? 2u : 1u));

	/* 2 files, on a drive that keeps them apart. */
	if (apart) {
		char **entries;

		check (g_unlink (lower) == 0);
		check (g_file_set_contents (lower, "another file", -1, NULL));
		options.delete_sources = FALSE;
		check (core_compress (sources, destination, &options));
		check (holds_text (upper, old));
		entries = archive_entries (lower);
		check (holds_entry (entries, "Photos.ZIP"));
		g_strfreev (entries);
	}

	arc_options_clear (&options);
	g_object_unref (destination);
	g_list_free_full (sources, g_object_unref);
	g_free (lower);
	g_free (upper);
	g_free (dir);
}

int
main (int argc, char *argv[])
{
	static const char * const names[] = { "one.txt", "two.txt", "sub", NULL };
	GtkWidget *window;
	char *tmp;
	char *source_dir;
	char *sub_dir;
	char *one_dir;
	char *each_dir;
	char *config_home;
	guint handler;

	/* Before anything reads the config root, which GLib caches on first
	   read. Made later, it was the real one that got written. */
	config_home = test_scratch_config_home ("nemo-archive-test-config-XXXXXX");
	test_init (&argc, &argv);
	/* Before the first job, since the job queue watches nemo_preferences
	   from when it's made (2026101416534029). */
	nemo_global_preferences_init ();

	tmp = test_scratch_dir ("nemo-archive-test-XXXXXX", NULL);
	g_assert_nonnull (tmp);
	source_dir = g_build_filename (tmp, "items", NULL);
	sub_dir = g_build_filename (source_dir, "sub", NULL);
	one_dir = g_build_filename (tmp, "one", NULL);
	each_dir = g_build_filename (tmp, "each", NULL);

	g_mkdir_with_parents (sub_dir, 0700);
	g_mkdir_with_parents (one_dir, 0700);
	g_mkdir_with_parents (each_dir, 0700);

	write_file (source_dir, "one.txt", "first");
	write_file (source_dir, "two.txt", "second");
	write_file (sub_dir, "inner.txt", "inner");

	window = test_window_new ("archive test", 5);
	gtk_widget_show (window);

	check_one_archive (source_dir, one_dir, names, window);
	check_each_archive (source_dir, each_dir, names, window);
	check_archive_of_archive (each_dir, window);
	check_each_nothing_to_name (each_dir, window);
	check_same_destination_refused (tmp);
	check_verify (tmp, window);
	check_verify_followed (tmp, window);
	check_reasons (tmp, window);
	check_data_read (tmp);
	check_prescan_reports (tmp, NEMO_ARCHIVE_FORMAT_ZIP, "prescan.zip", window);
	if (nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_RAR)) {
		check_prescan_reports (tmp, NEMO_ARCHIVE_FORMAT_RAR, "prescan.rar", window);
	}
	check_prescan_bar ();
	handler = g_log_set_handler ("GLib", G_LOG_LEVEL_WARNING, count_glib_warning, NULL);
	check_cancel (tmp, NEMO_ARCHIVE_FORMAT_ZIP, 0, NULL, window);
	check_cancel (tmp, NEMO_ARCHIVE_FORMAT_7Z, 1024 * 1024, NULL, window);
	check_cancel (tmp, NEMO_ARCHIVE_FORMAT_ZIP, 0, "an older archive", window);
	check_cancel (tmp, NEMO_ARCHIVE_FORMAT_7Z, 1024 * 1024, "an older archive", window);
	g_log_remove_handler ("GLib", handler);
	check (g_atomic_int_get (&glib_warnings) == 0);
#ifndef G_OS_WIN32
	check_unreadable_sources (tmp, window);
#endif
	check_edited_line (tmp, NULL, window);
	check_edited_line (tmp, "an older archive", window);
	check_over_itself (tmp, NEMO_ARCHIVE_FORMAT_ZIP, window);
	check_over_itself (tmp, NEMO_ARCHIVE_FORMAT_7Z, window);
	check_over_itself (tmp, NEMO_ARCHIVE_FORMAT_RAR, window);
	check_replaced (tmp, NEMO_ARCHIVE_FORMAT_ZIP, 0, window);
	check_replaced (tmp, NEMO_ARCHIVE_FORMAT_7Z, 0, window);
	check_replaced (tmp, NEMO_ARCHIVE_FORMAT_7Z, 1024 * 1024, window);
	check_replaced (tmp, NEMO_ARCHIVE_FORMAT_RAR, 0, window);
	check_older_volumes (tmp, NEMO_ARCHIVE_FORMAT_7Z, window);
	check_older_volumes (tmp, NEMO_ARCHIVE_FORMAT_RAR, window);
	check_many_volumes (tmp, NEMO_ARCHIVE_FORMAT_7Z, window);
	check_many_volumes (tmp, NEMO_ARCHIVE_FORMAT_RAR, window);
#ifndef G_OS_WIN32
	/* With the folder's path, it's past MAX_PATH there. */
	check_long_names (tmp, window);
	check_name_not_utf8 (tmp);
	check_folder_not_utf8 (tmp);
	check_shrinks (tmp);
	check_locked_folder_7z (tmp);
#endif
	check_over_itself_other_case (tmp);
#ifndef G_OS_WIN32
	/* Last, since root can't take the overrides back. */
	if (geteuid () != 0 || test_drop_root_overrides (TRUE)) {
		check_locked_pick (tmp, ARC_FORMAT_7Z, ARC_BACKEND_7Z);
		check_locked_pick (tmp, ARC_FORMAT_RAR, ARC_BACKEND_RAR);
	} else {
		g_printerr ("note: root here can't give up skipping permission checks, a locked folder picked not checked\n");
	}
#endif

	nemo_config_shutdown ();
	g_free (core_details);
	g_free (core_headline);
	g_free (core_warning);
	g_free (each_dir);
	g_free (one_dir);
	g_free (sub_dir);
	g_free (source_dir);
	g_free (tmp);
	g_free (config_home);

	if (failures == 0) {
		g_print ("archive: all checks passed\n");
	}

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
