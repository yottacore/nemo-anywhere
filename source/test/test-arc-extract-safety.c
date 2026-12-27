/* What an extract may and may not do to the folder it unpacks into: nothing written outside it through a link the archive put where one of its own folders was, and nothing lost when a replacing entry fails or is canceled. */
/* Runs the archive core with the app's host for programs and walks, and answers its questions from a script. */

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <archive.h>
#include <archive_entry.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#ifndef G_OS_WIN32
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#else
#include <windows.h>
#endif
#ifdef __linux__
#include <linux/capability.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif

#include "arc-entry.h"
#include "arc-extract.h"
#include "arc-tool.h"
#include "arc-writer.h"
#include <libnemo-private/nemo-archive.h>
#include <libnemo-private/nemo-link-copy.h>
#include <libnemo-private/nemo-archive-commands.h>
#include <libnemo-private/nemo-archive-host.h>
#include "test-archive-tools.h"
#include "test-check.h"
#include "test-read-only.h"
#include "test-scratch.h"

static char *root;

/* The host */

typedef struct {
	const char          *name;	/* entry name the answer is for, NULL for any */
	ArcConflictResponse  response;
	gboolean             apply_to_all;
	gboolean             cancel;	/* cancel the job as the answer goes back */
	const char          *new_name;	/* for Rename, which then answers only once */
} Answer;

static const Answer replace_data[] = {
	{ "data.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
	{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
};

static const Answer replace_in_txt[] = {
	{ "in.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
	{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
};

#ifndef G_OS_WIN32
/* Only the link cases use it. */
static const Answer replace_all[] = {
	{ NULL, ARC_CONFLICT_REPLACE, TRUE, FALSE, NULL },
	{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
};
#endif

static const Answer *answers;
static GCancellable *job_cancellable;
static const char *password_given;
static const char * const *password_list;	/* one per ask, ahead of password_given */
static guint passwords_asked;
static guint conflicts_asked;
static guint errors_shown;
static char *last_details;	/* of the last error shown */
static guint warnings_shown;
static char *last_warning;	/* its details */
static guint renames_used;	/* a bit per script row */
static gboolean removals_fail;
static const char *line_7z;	/* in place of the default one */
static guint programs_started;

static gboolean
host_remove_tree (G_GNUC_UNUSED gpointer data,
		  GFile        *file,
		  GCancellable *cancellable)
{
	GFileInfo *info;
	gboolean dir;
	gboolean ok;

	if (removals_fail) {
		return FALSE;
	}
	info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, NULL);
	dir = info != NULL && g_file_info_get_file_type (info) == G_FILE_TYPE_DIRECTORY;
	g_clear_object (&info);

	if (dir) {
		char *path = g_file_get_path (file);

		ok = test_scratch_remove_tree (path);
		g_free (path);
	} else {
		ok = g_file_delete (file, cancellable, NULL);
	}

	return ok;
}

static gboolean
host_remove_own (G_GNUC_UNUSED gpointer data,
		 GFile *file)
{
	return g_file_delete (file, NULL, NULL);
}

static void
host_conflict (G_GNUC_UNUSED gpointer data,
	       const ArcConflict *question,
	       ArcConflictAnswer *answer)
{
	const Answer *a;

	conflicts_asked++;

	for (a = answers; a != NULL && a->response != ARC_CONFLICT_CANCEL; a++) {
		if (a->new_name != NULL && (renames_used & (1u << (a - answers))) != 0) {
			continue;
		}
		if (a->name == NULL || strcmp (a->name, question->entry_name) == 0) {
			break;
		}
	}
	if (a == NULL || a->response == ARC_CONFLICT_CANCEL) {
		g_printerr ("unexpected question about %s\n", question->entry_name);
		failures++;
		answer->response = ARC_CONFLICT_SKIP;
		return;
	}

	answer->response = a->response;
	answer->apply_to_all = a->apply_to_all;
	if (a->new_name != NULL) {
		renames_used |= 1u << (a - answers);
		answer->new_name = g_strdup (a->new_name);
	}
	if (a->cancel) {
		g_cancellable_cancel (job_cancellable);
	}
}

static char *
host_password (G_GNUC_UNUSED gpointer data,
	       G_GNUC_UNUSED const char *name)
{
	if (password_list != NULL && password_list[passwords_asked] != NULL) {
		return g_strdup (password_list[passwords_asked++]);
	}
	passwords_asked++;
	return g_strdup (password_given);
}

static void
host_error (G_GNUC_UNUSED gpointer data,
	    G_GNUC_UNUSED const char *primary,
	    const char *details)
{
	g_free (last_details);
	last_details = g_strdup (details);
	errors_shown++;
}

static void
host_warning (G_GNUC_UNUSED gpointer data,
	      G_GNUC_UNUSED const char *primary,
	      const char *details)
{
	g_free (last_warning);
	last_warning = g_strdup (details);
	warnings_shown++;
}

static ArcRun *(*app_start) (gpointer, const char * const *, const char *, GSubprocessFlags, GError **);

static ArcRun *
host_start (gpointer            data,
	    const char * const *argv,
	    const char         *cwd,
	    GSubprocessFlags    flags,
	    GError            **error)
{
	programs_started++;
	return app_start (data, argv, cwd, flags, error);
}

static void
host_setup (ArcHost     *host,
	    ArcSettings *settings)
{
	nemo_archive_host_init (host);
	host->deletes.remove_tree = host_remove_tree;
	host->deletes.remove_own = host_remove_own;
	host->ask.conflict = host_conflict;
	host->ask.password = host_password;
	host->ask.error = host_error;
	host->ask.warning = host_warning;
	app_start = host->programs.start;
	host->programs.start = host_start;

	memset (settings, 0, sizeof *settings);
	settings->lines[ARC_LINE_EXTRACT_7Z] = (char *) (line_7z != NULL ? line_7z : NEMO_EXTRACT_COMMAND_7Z_DEFAULT);
	settings->lines[ARC_LINE_EXTRACT_RAR] = (char *) NEMO_EXTRACT_COMMAND_RAR_DEFAULT;
	settings->threads = 1;
}

static char *
at (const char *rel)
{
	return g_build_filename (root, rel, NULL);
}

/* Feeds an archive through a pipe from a thread of its own, so the job can be canceled while it reads or writes. */
typedef struct {
	GThreadFunc  thread;
	char        *fifo;
	char        *bytes;
	gsize        len;
	char        *watch_dir;
	gboolean     started;	/* the job had written something by the cancel */
	gboolean     cancelled;
} Feed;

/* feed is NULL for an archive that's a file. */
static gboolean
run_extract_file (const char       *archive_path,
		  const char       *dest_path,
		  const Answer     *script,
		  ArcExtractLayout  layout,
		  Feed             *feed)
{
	ArcHost host;
	ArcSettings settings;
	GList *list = g_list_prepend (NULL, g_file_new_for_path (archive_path));
	GFile *dest_file = g_file_new_for_path (dest_path);
	GThread *thread = NULL;
	ArcExtract *job;
	gboolean ok;

	host_setup (&host, &settings);

	answers = script;
	conflicts_asked = 0;
	errors_shown = 0;
	g_clear_pointer (&last_details, g_free);
	warnings_shown = 0;
	g_clear_pointer (&last_warning, g_free);
	renames_used = 0;
	job_cancellable = g_cancellable_new ();
	if (feed != NULL) {
		thread = g_thread_new ("feed", feed->thread, feed);
	}

	job = arc_extract_new (&host, &settings, list, dest_file, layout, job_cancellable);
	arc_extract_run (job);
	arc_extract_finish (job);
	ok = arc_extract_succeeded (job);
	arc_extract_free (job);
	if (thread != NULL) {
		g_thread_join (thread);
		feed->cancelled = g_cancellable_is_cancelled (job_cancellable);
	}

	g_clear_object (&job_cancellable);
	g_list_free_full (list, g_object_unref);
	g_object_unref (dest_file);

	return ok;
}

/* dest is relative to root. */
static gboolean
run_extract_as (const char       *archive,
		const char       *dest,
		const Answer     *script,
		ArcExtractLayout  layout)
{
	g_autofree char *dest_path = at (dest);

	return run_extract_file (archive, dest_path, script, layout, NULL);
}

static gboolean
run_extract (const char   *archive,
	     const char   *dest,
	     const Answer *script)
{
	return run_extract_as (archive, dest, script, ARC_EXTRACT_HERE);
}

/* Paths and files */

static void
make_dir (const char *rel)
{
	char *path = at (rel);

	check (g_mkdir_with_parents (path, 0700) == 0);
	g_free (path);
}

static void
put (const char *rel,
     const char *contents)
{
	char *path = at (rel);

	check (g_file_set_contents (path, contents, -1, NULL));
	g_free (path);
}

/* The same length, and not the same. A file of its own, so a hard link's other name keeps what it had. */
static void
put_changed (const char *rel,
	     const char *contents)
{
	char *changed = g_strdup (contents);

	changed[0] ^= 0x01;
	put (rel, changed);
	g_free (changed);
}

static gboolean
holds (const char *rel,
       const char *contents)
{
	char *path = at (rel);
	char *got = NULL;
	gboolean same = g_file_get_contents (path, &got, NULL, NULL) && strcmp (got, contents) == 0;

	g_free (got);
	g_free (path);
	return same;
}

#ifndef G_OS_WIN32
/* Only the link cases use it. */
static gboolean
is_real_dir (const char *rel)
{
	char *path = at (rel);
	gboolean dir = g_file_test (path, G_FILE_TEST_IS_DIR) && !g_file_test (path, G_FILE_TEST_IS_SYMLINK);

	g_free (path);
	return dir;
}
#endif

/* g_ptr_array_sort hands over pointers to the elements. */
static int
compare_names (gconstpointer a,
	       gconstpointer b)
{
	return g_strcmp0 (*(const char * const *) a, *(const char * const *) b);
}

/* What a folder has in it, sorted, joined by spaces. NULL when the folder is gone, so a removed folder never reads as empty. Caller frees. */
static char *
listing (const char *rel)
{
	char *path = at (rel);
	GDir *dir = g_dir_open (path, 0, NULL);
	GPtrArray *names;
	const char *name;
	char *joined;

	g_free (path);
	if (dir == NULL) {
		return NULL;
	}
	names = g_ptr_array_new_with_free_func (g_free);
	while ((name = g_dir_read_name (dir)) != NULL) {
		g_ptr_array_add (names, g_strdup (name));
	}
	g_dir_close (dir);
	g_ptr_array_sort (names, compare_names);
	g_ptr_array_add (names, NULL);
	joined = g_strjoinv (" ", (char **) names->pdata);

	g_ptr_array_unref (names);
	return joined;
}

static gboolean
lists (const char *rel,
       const char *expected)
{
	char *got = listing (rel);
	gboolean same = got != NULL && strcmp (got, expected) == 0;

	if (got == NULL) {
		g_printerr ("  %s is gone, expected \"%s\"\n", rel, expected);
	} else if (!same) {
		g_printerr ("  %s has \"%s\", expected \"%s\"\n", rel, got, expected);
	}
	g_free (got);
	return same;
}

/* Writing archives */

/* contents gives the size, NULL for an entry that has none. The caller sets the rest, then calls finish_entry. */
static struct archive_entry *
new_entry (const char   *path,
	   unsigned int  type,
	   guint         mode,
	   const char   *contents)
{
	struct archive_entry *e = archive_entry_new ();

	archive_entry_set_pathname (e, path);
	archive_entry_set_filetype (e, type);
	archive_entry_set_perm (e, mode);
	if (contents != NULL) {
		archive_entry_set_size (e, (la_int64_t) strlen (contents));
	}
	return e;
}

/* An entry that never got in would pass any check that nothing got out. */
static void
finish_entry (struct archive       *a,
	      struct archive_entry *e,
	      const char           *contents)
{
	gsize len = contents != NULL ? strlen (contents) : 0;

	check (archive_write_header (a, e) == ARCHIVE_OK);
	check (len == 0 || archive_write_data (a, contents, len) == (la_ssize_t) len);
	archive_entry_free (e);
}

static void
add_file (struct archive *a,
	  const char     *path,
	  const char     *contents)
{
	finish_entry (a, new_entry (path, AE_IFREG, 0644, contents), contents);
}

#ifndef G_OS_WIN32
static void
add_dir (struct archive *a,
	 const char     *path)
{
	finish_entry (a, new_entry (path, AE_IFDIR, 0755, NULL), NULL);
}

static void
add_link (struct archive *a,
	  const char     *path,
	  const char     *target)
{
	/* A cpio won't take one without a size. */
	struct archive_entry *e = new_entry (path, AE_IFLNK, 0777, "");

	archive_entry_set_symlink (e, target);
	finish_entry (a, e, NULL);
}

static void
add_hard_link (struct archive *a,
	       const char     *path,
	       const char     *target)
{
	struct archive_entry *e = new_entry (path, AE_IFREG, 0644, "");

	archive_entry_set_hardlink (e, target);
	finish_entry (a, e, "");
}
#endif

static struct archive *
tar_open (const char *path)
{
	struct archive *a = archive_write_new ();

	archive_write_set_format_pax_restricted (a);
	check (archive_write_open_filename (a, path) == ARCHIVE_OK);
	return a;
}

static void
archive_done (struct archive *a)
{
	archive_write_close (a);
	archive_write_free (a);
}

/* A one-entry zip. Returns FALSE when this libarchive can't write the options asked for, such as an encryption it was built without. */
static gboolean
write_zip (const char *path,
	   const char *options,
	   const char *passphrase,
	   const char *name,
	   const char *contents)
{
	struct archive *a = archive_write_new ();

	archive_write_set_format_zip (a);
	archive_write_set_bytes_per_block (a, 0);
	if (archive_write_set_options (a, options) != ARCHIVE_OK) {
		archive_write_free (a);
		return FALSE;
	}
	if (passphrase != NULL && archive_write_set_passphrase (a, passphrase) != ARCHIVE_OK) {
		archive_write_free (a);
		return FALSE;
	}
	check (archive_write_open_filename (a, path) == ARCHIVE_OK);
	add_file (a, name, contents);
	archive_done (a);
	return TRUE;
}

/* Flips a bit in the stored text, so the entry's CRC no longer matches. */
static void
damage (const char *path,
	const char *needle)
{
	char *buf = NULL;
	gsize len = 0;
	gsize i;
	gsize n = strlen (needle);
	gboolean done = FALSE;

	check (g_file_get_contents (path, &buf, &len, NULL));
	for (i = 0; buf != NULL && i + n <= len; i++) {
		if (memcmp (buf + i, needle, n) == 0) {
			buf[i + 3] ^= 0x01;
			done = TRUE;
			break;
		}
	}
	check (done);
	check (g_file_set_contents (path, buf, (gssize) len, NULL));
	g_free (buf);
}

/* Cuts the file off len bytes from its end. */
static void
truncate_by (const char *path,
	     gsize       len)
{
	char *buf = NULL;
	gsize size = 0;

	check (g_file_get_contents (path, &buf, &size, NULL));
	check (size > len);
	check (g_file_set_contents (path, buf, (gssize) (size - len), NULL));
	g_free (buf);
}

#ifndef G_OS_WIN32

/* Item 1, Code review 20261128: a folder the archive made, then a link of the same name in its place, then entries under the name. Each one ends up in the destination or nowhere, never in the folder the link points at. */
static void
check_link_over_made_folder (void)
{
	char *outside = at ("outside1");
	char *tar = at ("link-over-folder.tar");
	struct archive *a;

	make_dir ("dest1");
	make_dir ("outside1/b");

	a = tar_open (tar);
	add_file (a, "decoy.txt", "one");
	add_file (a, "decoy.txt", "two");	/* the conflict that sets Replace for all */
	add_dir (a, "a/");
	add_dir (a, "a/b/");
	add_link (a, "a", outside);
	add_file (a, "a/pwned.txt", "written through the link");
	add_file (a, "a/b/deep.txt", "written through the link, 2 down");
	archive_done (a);

	run_extract (tar, "dest1", replace_all);

	check (lists ("outside1", "b"));
	check (lists ("outside1/b", ""));
	/* What took the folder's place was asked about like anything else in the way, and Replace made it a folder again. */
	check (is_real_dir ("dest1/a"));
	check (holds ("dest1/a/pwned.txt", "written through the link"));
	check (holds ("dest1/a/b/deep.txt", "written through the link, 2 down"));
	check (holds ("dest1/decoy.txt", "two"));

	g_free (tar);
	g_free (outside);
}

/* The link under another case of the folder's name. On a file system that folds case it takes the folder's place; on one that doesn't it is a link of its own beside it. Neither writes outside. */
static void
check_link_over_folder_other_case (void)
{
	char *outside = at ("outside3");
	char *tar = at ("link-other-case.tar");
	struct archive *a;

	make_dir ("dest13");
	make_dir ("outside3");

	a = tar_open (tar);
	add_file (a, "decoy.txt", "one");
	add_file (a, "decoy.txt", "two");
	add_dir (a, "a/");
	add_link (a, "A", outside);
	add_file (a, "a/pwned.txt", "written through the link");
	archive_done (a);

	run_extract (tar, "dest13", replace_all);

	check (lists ("outside3", ""));
	check (is_real_dir ("dest13/a"));
	check (holds ("dest13/a/pwned.txt", "written through the link"));

	g_free (tar);
	g_free (outside);
}

/* The same through a hard link. Its source is found through the folders the archive made, and one of them is a link now. A renamed source is found the same way, through the name it went in under. */
static void
check_hard_link_through_replaced_folder (void)
{
	static const Answer script[] = {
		{ "f", ARC_CONFLICT_AUTO_RENAME, FALSE, FALSE, NULL },
		{ "a", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
	char *outside = at ("outside2");
	char *tar = at ("hard-link-through.tar");
	struct archive *a;

	make_dir ("dest2");
	make_dir ("outside2");
	put ("outside2/f", "secret outside data");
	put ("outside2/f (1)", "secret outside data");
	put ("outside2/g", "secret outside data");

	a = tar_open (tar);
	add_dir (a, "a/");
	add_file (a, "a/f", "first");
	add_file (a, "a/f", "second");	/* goes in as "f (1)" */
	add_file (a, "a/g", "third");
	add_link (a, "a", outside);
	add_hard_link (a, "h", "a/f");
	add_hard_link (a, "i", "a/g");
	archive_done (a);

	run_extract (tar, "dest2", script);

	check (!holds ("dest2/h", "secret outside data"));
	check (!holds ("dest2/i", "secret outside data"));
	check (holds ("outside2/f", "secret outside data"));
	check (holds ("outside2/g", "secret outside data"));
	check (is_real_dir ("dest2/a"));

	g_free (tar);
	g_free (outside);
}

#endif

/* Item 5, Code review 20261128: a typed "..", ".", or a name with a separator named the parent, the folder itself, or a folder under it, and Replace there removed it whole. Each is asked about again, then skipped. */
static void
check_rename_out_of_folder (void)
{
	static const Answer script[] = {
		{ "x.txt", ARC_CONFLICT_RENAME, FALSE, FALSE, ".." },
		{ "x.txt", ARC_CONFLICT_RENAME, FALSE, FALSE, "." },
		{ "x.txt", ARC_CONFLICT_RENAME, FALSE, FALSE, "../y.txt" },
		{ "x.txt", ARC_CONFLICT_RENAME, FALSE, FALSE, "sub/y.txt" },
		{ "x.txt", ARC_CONFLICT_SKIP, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
	char *tar = at ("rename-out.tar");
	struct archive *a;

	make_dir ("rename-out/dest/sub");
	put ("rename-out/keep.txt", "keep");
	put ("rename-out/dest/x.txt", "the old file");

	a = tar_open (tar);
	add_file (a, "x.txt", "from the archive");
	archive_done (a);

	run_extract (tar, "rename-out/dest", script);

	check (conflicts_asked == 5);
	check (holds ("rename-out/keep.txt", "keep"));
	check (holds ("rename-out/dest/x.txt", "the old file"));
	check (lists ("rename-out", "dest keep.txt"));
	check (lists ("rename-out/dest", "sub x.txt"));
	check (lists ("rename-out/dest/sub", ""));

	g_free (tar);
}

/* Item 23, Code review 20261128: an entry that fails after Replace was picked leaves the old file as it was, and one that fails with nothing in the way doesn't leave anything under its name. Neither leaves a part file. */
static void
check_failed_replace_keeps_old (void)
{
	static const Answer replace_then_cancel[] = {
		{ "data.txt", ARC_CONFLICT_REPLACE, FALSE, TRUE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
	const char *text = "IMPORTANT-RECORD-0123456789-this-must-arrive-intact";
	const char *old = "the only copy of the old file";
	char *zip = at ("damaged.zip");
	char *cut = at ("cut.tar");
	char *good = at ("good.zip");
	char *locked = at ("locked.zip");
	struct archive *a;
	gboolean ok;

	check (write_zip (zip, "zip:compression=store", NULL, "data.txt", text));
	damage (zip, "IMPORTANT");

	/* A bad CRC, found once all of the data is out. */
	make_dir ("dest3");
	put ("dest3/data.txt", old);
	ok = run_extract (zip, "dest3", replace_data);
	check (!ok);
	check (conflicts_asked == 1);
	check (holds ("dest3/data.txt", old));
	check (lists ("dest3", "data.txt"));

	make_dir ("dest4");
	ok = run_extract (zip, "dest4", replace_data);
	check (!ok);
	check (lists ("dest4", ""));

	/* Cut off partway through the data. */
	{
		char *big = g_strnfill (256 * 1024, 'x');

		a = tar_open (cut);
		add_file (a, "data.txt", big);
		archive_done (a);
		truncate_by (cut, 128 * 1024 + 2048);
		g_free (big);
	}
	make_dir ("dest5");
	put ("dest5/data.txt", old);
	ok = run_extract (cut, "dest5", replace_data);
	check (!ok);
	check (holds ("dest5/data.txt", old));
	check (lists ("dest5", "data.txt"));

	make_dir ("dest6");
	ok = run_extract (cut, "dest6", replace_data);
	check (!ok);
	check (lists ("dest6", ""));

	/* A wrong password. */
	if (write_zip (locked, "zip:encryption=zipcrypt", "right", "data.txt", text)) {
		make_dir ("dest7");
		put ("dest7/data.txt", old);
		password_given = "wrong";
		run_extract (locked, "dest7", replace_data);
		password_given = NULL;
		check (holds ("dest7/data.txt", old));
		check (lists ("dest7", "data.txt"));
	} else {
		g_print ("# no zipcrypt in this libarchive, wrong password case skipped\n");
	}

	/* Canceled as Replace was answered. */
	check (write_zip (good, "zip:compression=store", NULL, "data.txt", text));
	make_dir ("dest8");
	put ("dest8/data.txt", old);
	run_extract (good, "dest8", replace_then_cancel);
	check (holds ("dest8/data.txt", old));
	check (lists ("dest8", "data.txt"));

	/* And the control: Replace that works still replaces. */
	make_dir ("dest9");
	put ("dest9/data.txt", old);
	ok = run_extract (good, "dest9", replace_data);
	check (ok);
	check (holds ("dest9/data.txt", text));
	check (lists ("dest9", "data.txt"));

#ifdef G_OS_WIN32
	/* A read-only old file is replaced too (2026122611114357). */
	{
		g_autofree char *marked = at ("dest9r/data.txt");

		make_dir ("dest9r");
		put ("dest9r/data.txt", old);
		test_mark_read_only (marked);
		check (run_extract (good, "dest9r", replace_data));
		check (holds ("dest9r/data.txt", text));
		check (lists ("dest9r", "data.txt"));
		check (!test_is_read_only (marked));
		test_unmark_read_only (marked);
	}
#endif

	g_free (locked);
	g_free (good);
	g_free (cut);
	g_free (zip);
}

/* Item 24, Code review 20261128: libarchive reports a 7z's bad CRC as a warning, with the damaged data, and that's a failed entry like a zip's. */
static void
check_damaged_7z (void)
{
	const char *text = "IMPORTANT-RECORD-0123456789-this-must-arrive-intact";
	const char *old = "the only copy of the old file";
	char *sz = at ("damaged.7z");
	char *good = at ("good.7z");
	const char *paths[] = { good, sz };
	struct archive *a;
	gboolean ok;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (paths); i++) {
		a = archive_write_new ();
		archive_write_set_format_7zip (a);
		check (archive_write_set_options (a, "7zip:compression=copy") == ARCHIVE_OK);
		check (archive_write_open_filename (a, paths[i]) == ARCHIVE_OK);
		add_file (a, "data.txt", text);
		archive_done (a);
	}
	damage (sz, "IMPORTANT");

	make_dir ("dest14");
	ok = run_extract (sz, "dest14", replace_data);
	check (!ok);
	check (errors_shown == 1);
	check (lists ("dest14", ""));
	/* A 7z that isn't a rar is no news. */
	check (last_details != NULL && strstr (last_details, "not RAR archive") == NULL);

	/* Nor when rar is all there is, and then the library's words are left. */
	make_dir ("dest14b");
	arc_hide_backend (ARC_BACKEND_7Z, TRUE);
	programs_started = 0;
	check (!run_extract (sz, "dest14b", replace_data));
	arc_hide_backend (ARC_BACKEND_7Z, FALSE);
	check (programs_started == 0);
	check (errors_shown == 1);
	check (last_details != NULL && strstr (last_details, "not RAR archive") == NULL);
	check (lists ("dest14b", ""));

	make_dir ("dest15");
	put ("dest15/data.txt", old);
	ok = run_extract (sz, "dest15", replace_data);
	check (!ok);
	check (holds ("dest15/data.txt", old));
	check (lists ("dest15", "data.txt"));

	/* The same 7z undamaged still comes out. */
	make_dir ("dest16");
	ok = run_extract (good, "dest16", replace_data);
	check (ok);
	check (errors_shown == 0);
	check (holds ("dest16/data.txt", text));

	g_free (good);
	g_free (sz);
}

#ifndef G_OS_WIN32

static gboolean
written_yet (const Feed *feed)
{
	GDir *dir = g_dir_open (feed->watch_dir, 0, NULL);
	const char *name;
	gboolean seen = FALSE;

	/* Whatever name the entry is going in under, a file bigger than the old one means its data has started. */
	while (dir != NULL && !seen && (name = g_dir_read_name (dir)) != NULL) {
		char *path = g_build_filename (feed->watch_dir, name, NULL);
		GStatBuf st;

		seen = g_lstat (path, &st) == 0 && S_ISREG (st.st_mode) && st.st_size > 1024;
		g_free (path);
	}
	if (dir != NULL) {
		g_dir_close (dir);
	}
	return seen;
}

/* Writes first bytes, waits for the job to write some of them out, cancels it, and writes rest bytes more. */
static void
feed_until_written (Feed  *feed,
		    gsize  first,
		    gsize  rest,
		    gulong pause)
{
	FILE *out = fopen (feed->fifo, "wb");
	gint64 until = g_get_monotonic_time () + 20 * G_USEC_PER_SEC;

	if (out == NULL) {
		return;
	}
	setvbuf (out, NULL, _IONBF, 0);
	fwrite (feed->bytes, 1, first, out);

	while (!(feed->started = written_yet (feed)) && g_get_monotonic_time () < until) {
		g_usleep (10 * 1000);
	}
	g_usleep (pause);
	g_cancellable_cancel (job_cancellable);

	fwrite (feed->bytes + first, 1, rest, out);
	fclose (out);
}

/* The rest goes in too, so the job's next write is the one that sees the cancel. */
static gpointer
feed_thread (gpointer data)
{
	Feed *feed = data;
	gsize half = feed->len / 2;

	feed_until_written (feed, half, feed->len - half, 0);
	return NULL;
}

static void
check_cancel_midway (const char *dest_rel,
		     gboolean    with_old)
{
	const char *old = "the only copy of the old file";
	char *tar = at ("midway.tar");
	Feed feed = { .thread = feed_thread };
	char *data_rel = g_build_filename (dest_rel, "data.txt", NULL);
	struct archive *a;

	{
		char *big = g_strnfill (4 * 1024 * 1024, 'y');

		a = tar_open (tar);
		add_file (a, "data.txt", big);
		archive_done (a);
		g_free (big);
	}

	feed.fifo = at ("midway.fifo");
	check (mkfifo (feed.fifo, 0600) == 0);
	check (g_file_get_contents (tar, &feed.bytes, &feed.len, NULL));
	feed.watch_dir = at (dest_rel);

	make_dir (dest_rel);
	if (with_old) {
		put (data_rel, old);
	}

	check (!run_extract_file (feed.fifo, feed.watch_dir, replace_data, ARC_EXTRACT_HERE, &feed));
	/* else the cancel came after a stall, not midway */
	check (feed.started);
	check (feed.cancelled);
	check (errors_shown == 0);

	if (with_old) {
		check (holds (data_rel, old));
		check (lists (dest_rel, "data.txt"));
	} else {
		check (lists (dest_rel, ""));
	}

	g_unlink (feed.fifo);
	g_free (feed.fifo);
	g_free (feed.bytes);
	g_free (feed.watch_dir);
	g_free (data_rel);
	g_free (tar);
}

#endif

/* Text for a file that has to span volumes even when packed. Caller frees. */
static char *
noise_text (gsize len)
{
	GRand *rand = g_rand_new_with_seed (24);
	char *text = g_malloc (len + 1);
	gsize i;

	for (i = 0; i < len; i++) {
		text[i] = (char) ('a' + g_rand_int_range (rand, 0, 26));
	}
	text[len] = '\0';
	g_rand_free (rand);
	return text;
}

/* The staged move from a command's own folder: Replace over an old file still replaces, and leaves nothing of its own behind. libarchive can't read a split 7z, so 7z unpacks it. */
static void
check_staged_replace (void)
{
	char *seven = test_find_seven_zip ();
	char *src = at ("split-src");
	char *first = at ("split-src/split.7z.001");
	char *contents;
	gboolean ok;

	if (seven == NULL) {
		g_print ("# no 7z command here, the staged move isn't checked\n");
		g_free (first);
		g_free (src);
		return;
	}

	/* Noise, so stored it still spans 3 volumes. */
	contents = noise_text (120 * 1024);

	make_dir ("split-src");
	put ("split-src/data.txt", contents);
	{
		char *argv[] = { seven, (char *) "a", (char *) "-mx0", (char *) "-v50k", (char *) "split.7z", (char *) "data.txt", NULL };

		check (test_run_in (src, argv));
	}

	make_dir ("dest12");
	put ("dest12/data.txt", "the only copy of the old file");
	ok = run_extract (first, "dest12", replace_data);
	check (ok);
	check (conflicts_asked == 1);
	check (holds ("dest12/data.txt", contents));
	check (lists ("dest12", "data.txt"));

	g_free (contents);
	g_free (first);
	g_free (src);
	g_free (seven);
}

#ifndef G_OS_WIN32

static void
add_dir_stamped (struct archive *a,
		 const char     *path,
		 guint           mode,
		 time_t          mtime)
{
	struct archive_entry *e = new_entry (path, AE_IFDIR, mode, NULL);

	archive_entry_set_mtime (e, mtime, 0);
	finish_entry (a, e, NULL);
}

/* Item 74, Code review 20261128: a hard link to a symlink comes back as another link to the same place, as tar makes it, never as a copy of what it leads to. */
static void
check_hard_link_to_symlink (void)
{
	char *outside = at ("outside4/private.txt");
	char *tar = at ("hard-to-sym.tar");
	char *h = at ("dest20/h");
	char *got;
	struct archive *a;

	make_dir ("dest20");
	make_dir ("outside4");
	put ("outside4/private.txt", "secret outside data");

	a = tar_open (tar);
	add_link (a, "s", outside);
	add_hard_link (a, "h", "s");
	archive_done (a);

	run_extract (tar, "dest20", NULL);

	check (g_file_test (h, G_FILE_TEST_IS_SYMLINK));
	got = g_file_read_link (h, NULL);
	check (g_strcmp0 (got, outside) == 0);
	check (lists ("dest20", "h s"));

	g_free (got);
	g_free (h);
	g_free (tar);
	g_free (outside);
}

static gboolean
dir_is (const char *rel,
	guint       mode,
	time_t      mtime)
{
	char *path = at (rel);
	GStatBuf info = { 0 };
	gboolean same = g_stat (path, &info) == 0 && (info.st_mode & 07777) == mode && (mtime == 0 || info.st_mtime == mtime);

	if (!same) {
		g_printerr ("  %s is %o at %ld, expected %o at %ld\n", rel, (guint) (info.st_mode & 07777), (long) info.st_mtime, mode, (long) mtime);
	}
	g_free (path);
	return same;
}

/* Item 75, Code review 20261128: a folder the extract made gets its entry's mode and date, after what's in it went in. A folder that was there keeps its own. */
static void
check_folder_mode_and_date (void)
{
	char *tar = at ("folder-modes.tar");
	char *kept = at ("dest21/kept");
	struct archive *a;

	make_dir ("dest21/kept");
	check (g_chmod (kept, 0751) == 0);

	a = tar_open (tar);
	add_dir_stamped (a, "private/", 0700, 1000000000);
	add_dir_stamped (a, "private/inner/", 0750, 1100000000);
	add_file (a, "private/inner/f.txt", "inside");
	add_file (a, "private/g.txt", "inside too");
	add_dir_stamped (a, "kept/", 0700, 1000000000);
	add_file (a, "kept/h.txt", "in the old folder");
	archive_done (a);

	check (run_extract (tar, "dest21", NULL));

	check (dir_is ("dest21/private", 0700, 1000000000));
	check (dir_is ("dest21/private/inner", 0750, 1100000000));
	check (holds ("dest21/private/inner/f.txt", "inside"));
	check (dir_is ("dest21/kept", 0751, 0));
	check (holds ("dest21/kept/h.txt", "in the old folder"));

	g_free (kept);
	g_free (tar);
}

/* Item 76, Code review 20261128: a backslash in a tar name is a separator, so no file is made with one in its name. */
static void
check_backslash_in_name (void)
{
	char *tar = at ("backslash.tar");
	struct archive *a;

	make_dir ("dest22");
	a = tar_open (tar);
	add_file (a, "back\\slash.txt", "one file");
	archive_done (a);

	check (run_extract (tar, "dest22", NULL));
	check (lists ("dest22", "back"));
	check (lists ("dest22/back", "slash.txt"));
	check (holds ("dest22/back/slash.txt", "one file"));

	g_free (tar);
}

#endif

/* Item 77, Code review 20261128: a wrong password is asked about again, a few times, rather than handed to the reader until it gives up. */
static void
check_wrong_password_asked_again (void)
{
	static const char * const wrong_then_right[] = { "wrong", "right", NULL };
	const char *text = "IMPORTANT-RECORD-0123456789-this-must-arrive-intact";
	char *locked = at ("asked-again.zip");
	gint64 started;
	gint64 took;
	gboolean ok;

	if (!write_zip (locked, "zip:encryption=zipcrypt", "right", "data.txt", text)) {
		g_print ("# no zipcrypt in this libarchive, password retry case skipped\n");
		g_free (locked);
		return;
	}

	make_dir ("dest23");
	password_list = wrong_then_right;
	passwords_asked = 0;
	ok = run_extract (locked, "dest23", NULL);
	password_list = NULL;
	check (ok);
	check (passwords_asked == 2);
	check (holds ("dest23/data.txt", text));

	make_dir ("dest24");
	password_given = "wrong";
	passwords_asked = 0;
	started = g_get_monotonic_time ();
	ok = run_extract (locked, "dest24", NULL);
	took = g_get_monotonic_time () - started;
	password_given = NULL;
	check (!ok);
	check (passwords_asked == 3);
	check (errors_shown == 1);
	check (lists ("dest24", ""));
	/* What it says is about the password, whatever else had a go at the archive. */
	check (last_details != NULL && (strstr (last_details, "assphrase") != NULL || strstr (last_details, "assword") != NULL));
	check ((double) took < 2 * G_USEC_PER_SEC * test_slowness ());

	g_free (locked);
}

/* Runs a program in a folder under root. */
static gboolean
run_in (const char *rel,
	char      **argv)
{
	char *cwd = at (rel);
	gboolean ok = test_run_in (cwd, argv);

	g_free (cwd);
	return ok;
}

/* A folder, an empty file, and one with text, packed under a password with the names left readable. */
static char *
pack_locked (char       *program,
	     const char *name)
{
	char *rel = g_strconcat ("locked-src/", name, NULL);
	char *path = at (rel);
	char *argv[] = { program, (char *) "a", (char *) "-psecret", (char *) name, (char *) "d", (char *) "empty.txt", NULL };

	make_dir ("locked-src/d");
	put ("locked-src/d/in.txt", "locked text");
	put ("locked-src/empty.txt", "");
	check (run_in ("locked-src", argv));
	g_free (rel);
	return path;
}

static void
check_locked_one (char       *program,
		  const char *name)
{
	static const char * const wrong_then_right[] = { "wrong", "secret", NULL };
	char *locked = pack_locked (program, name);
	char *dest = g_strconcat ("locked-", name, NULL);
	char *in_txt = g_strconcat (dest, "/d/in.txt", NULL);
	char *again = g_strconcat ("again-", name, NULL);
	char *again_dir = g_strconcat (again, "/d", NULL);
	char *again_txt = g_strconcat (again_dir, "/in.txt", NULL);
	char *never = g_strconcat ("never-", name, NULL);

	make_dir (dest);
	password_given = "secret";
	passwords_asked = 0;
	check (run_extract (locked, dest, NULL));
	password_given = NULL;
	check (passwords_asked == 1);
	check (conflicts_asked == 0);
	check (errors_shown == 0);
	check (holds (in_txt, "locked text"));
	check (lists (dest, "d empty.txt"));

	/* Asked again after a wrong one, and about the old file only once. */
	make_dir (again_dir);
	put (again_txt, "the only copy of the old file");
	password_list = wrong_then_right;
	passwords_asked = 0;
	check (run_extract (locked, again, replace_in_txt));
	password_list = NULL;
	check (passwords_asked == 2);
	check (conflicts_asked == 1);
	check (holds (again_txt, "locked text"));
	check (lists (again, "d empty.txt"));

	/* 3 asks, then it gives up. */
	make_dir (never);
	password_given = "wrong";
	passwords_asked = 0;
	check (!run_extract (locked, never, NULL));
	password_given = NULL;
	check (passwords_asked == 3);
	check (errors_shown == 1);

	g_free (never);
	g_free (again_txt);
	g_free (again_dir);
	g_free (again);
	g_free (in_txt);
	g_free (dest);
	g_free (locked);
}

/* A 7z or rar whose names read fine but whose data the library can't, over a password or a volume that ends partway. A program takes over then. */
static void
check_data_needs_program (void)
{
	char *seven = test_find_seven_zip ();
	char *rar = g_find_program_in_path ("rar");

	if (seven != NULL) {
		char *locked;

		check_locked_one (seven, "l.7z");

		/* With no program to go to, the library's own words. */
		locked = at ("locked-src/l.7z");
		make_dir ("no-program");
		arc_hide_backend (ARC_BACKEND_7Z, TRUE);
		arc_hide_backend (ARC_BACKEND_RAR, TRUE);
		check (!run_extract (locked, "no-program", NULL));
		arc_hide_backend (ARC_BACKEND_RAR, FALSE);
		arc_hide_backend (ARC_BACKEND_7Z, FALSE);
		check (errors_shown == 1);
		check (last_details != NULL && strstr (last_details, "encrypted") != NULL);
		g_free (locked);
	} else {
		g_print ("# no 7z command here, a locked 7z isn't checked\n");
	}

	if (rar != NULL) {
		char *argv[] = { rar, (char *) "a", (char *) "-m0", (char *) "-v50k", (char *) "v.rar", (char *) "data.txt", NULL };
		char *text = noise_text (120 * 1024);
		char *first = at ("vol-src/v.part1.rar");
		char *alone = at ("alone.part1.rar");
		char *part = NULL;
		gsize part_len = 0;

		check_locked_one (rar, "l.rar");

		make_dir ("vol-src");
		make_dir ("vol-dest");
		put ("vol-src/data.txt", text);
		check (run_in ("vol-src", argv));
		check (run_extract (first, "vol-dest", NULL));
		check (errors_shown == 0);
		check (holds ("vol-dest/data.txt", text));
		check (lists ("vol-dest", "data.txt"));

		/* Alone, part 1 has no way to be whole. */
		make_dir ("vol-alone");
		check (g_file_get_contents (first, &part, &part_len, NULL));
		check (g_file_set_contents (alone, part, (gssize) part_len, NULL));
		check (!run_extract (alone, "vol-alone", NULL));
		check (errors_shown == 1);
		check (lists ("vol-alone", ""));
		g_free (part);
		g_free (alone);
		g_free (first);
		g_free (text);
	} else {
		g_print ("# no rar command here, a locked rar and one in volumes aren't checked\n");
	}

	g_free (rar);
	g_free (seven);
}

/* A folder that can't be made, or a file that can't be moved out of staging, fails the archive rather than passing as skipped. Both fail for root too, unlike a read-only folder. */
static void
check_folder_not_made (void)
{
	char *tar = at ("long-folder.tar");
	char *name = g_strnfill (300, 'n');	/* past what a file system takes */
	char *entry = g_strconcat (name, "/f.txt", NULL);
	char *seven = test_find_seven_zip ();
	struct archive *a;

	a = tar_open (tar);
	add_file (a, entry, "inside");
	archive_done (a);

	make_dir ("not-made");
	check (!run_extract (tar, "not-made", NULL));
	check (errors_shown == 1);
	check (lists ("not-made", ""));
	check (!run_extract_as (tar, "not-made", NULL, ARC_EXTRACT_TO_SUBFOLDER));
	check (errors_shown == 1);

	/* Names locked too, so 7z unpacks it, onto a folder that Replace can't clear. */
	if (seven != NULL) {
		char *argv[] = { seven, (char *) "a", (char *) "-psecret", (char *) "-mhe=on", (char *) "h.7z", (char *) "in.txt", NULL };
		char *locked = at ("hidden-src/h.7z");

		make_dir ("hidden-src");
		put ("hidden-src/in.txt", "locked text");
		check (run_in ("hidden-src", argv));

		make_dir ("not-moved/in.txt/kept");
		password_given = "secret";
		removals_fail = TRUE;
		check (!run_extract (locked, "not-moved", replace_in_txt));
		removals_fail = FALSE;
		password_given = NULL;
		check (conflicts_asked == 1);
		check (errors_shown == 1);
		check (lists ("not-moved/in.txt", "kept"));
		g_free (locked);
	} else {
		g_print ("# no 7z command here, a failed move out of staging isn't checked\n");
	}

	g_free (seven);
	g_free (entry);
	g_free (name);
	g_free (tar);
}

#ifndef G_OS_WIN32

static void
check_read_only_folder (void)
{
	char *tar = at ("one-folder.tar");
	char *ro = at ("read-only");
	struct archive *a;

	if (geteuid () == 0) {
		g_print ("# root writes anywhere, a read-only folder isn't checked\n");
		g_free (ro);
		g_free (tar);
		return;
	}

	a = tar_open (tar);
	add_dir (a, "sub/");
	archive_done (a);

	make_dir ("read-only");
	check (g_chmod (ro, 0555) == 0);
	check (!run_extract (tar, "read-only", NULL));
	check (errors_shown == 1);
	check (!run_extract_as (tar, "read-only", NULL, ARC_EXTRACT_TO_SUBFOLDER));
	check (errors_shown == 1);
	check (lists ("read-only", ""));
	check (g_chmod (ro, 0755) == 0);

	g_free (ro);
	g_free (tar);
}

#endif

/* A sparse file whose last part is a hole comes out at its full length. */
static void
check_hole_at_end (void)
{
	const gsize full = 1024 * 1024;
	char *tar = at ("hole-at-end.tar");
	char *path = at ("hole-dest/disk.img");
	char *bytes = g_malloc0 (full);
	char *got = NULL;
	gsize len = 0;
	struct archive *a;
	struct archive_entry *e = archive_entry_new ();

	memset (bytes, 'd', 4096);
	a = tar_open (tar);
	archive_entry_set_pathname (e, "disk.img");
	archive_entry_set_size (e, (la_int64_t) full);
	archive_entry_set_filetype (e, AE_IFREG);
	archive_entry_set_perm (e, 0644);
	archive_entry_sparse_add_entry (e, 0, 4096);
	check (archive_write_header (a, e) == ARCHIVE_OK);
	check (archive_write_data (a, bytes, full) >= 0);
	archive_entry_free (e);
	archive_done (a);

	make_dir ("hole-dest");
	check (run_extract (tar, "hole-dest", NULL));
	check (g_file_get_contents (path, &got, &len, NULL));
	check (len == full);
	check (len == full && memcmp (got, bytes, full) == 0);

	g_free (got);
	g_free (bytes);
	g_free (path);
	g_free (tar);
}

/* Some readers give an offset past the data at the end of a file: a warc's counts its separator, and a xar's every file so far. That isn't a hole. */
static void
check_no_hole_at_end (int       (*set_format) (struct archive *),
		      const char *name)
{
	const char *files[] = { "first.txt", "second.txt" };
	char *path = at (name);
	char *dest = g_strconcat (name, "-dest", NULL);
	struct archive *a = archive_write_new ();
	guint i;

	if (set_format (a) != ARCHIVE_OK) {
		g_print ("# this libarchive can't write a %s, its case skipped\n", name);
		archive_write_free (a);
		g_free (dest);
		g_free (path);
		return;
	}
	check (archive_write_open_filename (a, path) == ARCHIVE_OK);
	for (i = 0; i < G_N_ELEMENTS (files); i++) {
		struct archive_entry *e = archive_entry_new ();

		archive_entry_set_pathname (e, files[i]);
		archive_entry_set_size (e, (la_int64_t) strlen (files[i]));
		archive_entry_set_filetype (e, AE_IFREG);
		archive_entry_set_perm (e, 0644);
		check (archive_write_header (a, e) == ARCHIVE_OK);
		check (archive_write_data (a, files[i], strlen (files[i])) == (la_ssize_t) strlen (files[i]));
		archive_entry_free (e);
	}
	archive_done (a);

	make_dir (dest);
	check (run_extract (path, dest, NULL));
	for (i = 0; i < G_N_ELEMENTS (files); i++) {
		char *rel = g_build_filename (dest, files[i], NULL);
		char *out = at (rel);
		char *got = NULL;
		gsize len = 0;

		check (g_file_get_contents (out, &got, &len, NULL));
		check (len == strlen (files[i]) && memcmp (got, files[i], len) == 0);
		g_free (got);
		g_free (out);
		g_free (rel);
	}

	g_free (dest);
	g_free (path);
}

#ifndef G_OS_WIN32

/* Canceled between 2 entries, with part of the next header still to come, so a read is what finds out. The pause is long enough for the job to get back to waiting. */
static gpointer
feed_header_thread (gpointer data)
{
	feed_until_written (data, 512 + 4096, 100, 200 * 1000);
	return NULL;
}

static void
check_cancel_in_a_read (void)
{
	char *tar = at ("in-a-read.tar");
	char *text = g_strnfill (4096, 'z');
	Feed feed = { .thread = feed_header_thread };
	struct archive *a = archive_write_new ();

	archive_write_set_format_ustar (a);
	check (archive_write_open_filename (a, tar) == ARCHIVE_OK);
	add_file (a, "one.txt", text);
	add_file (a, "two.txt", text);
	archive_done (a);

	make_dir ("in-a-read");
	feed.fifo = at ("in-a-read.fifo");
	feed.watch_dir = at ("in-a-read");
	check (mkfifo (feed.fifo, 0600) == 0);
	check (g_file_get_contents (tar, &feed.bytes, &feed.len, NULL));

	check (!run_extract_file (feed.fifo, feed.watch_dir, NULL, ARC_EXTRACT_HERE, &feed));
	check (feed.started);
	check (errors_shown == 0);

	g_unlink (feed.fifo);
	g_free (feed.fifo);
	g_free (feed.bytes);
	g_free (feed.watch_dir);
	g_free (text);
	g_free (tar);
}

#endif

static void
add_linked (struct archive *a,
	    const char     *path,
	    const char     *contents)
{
	struct archive_entry *e = new_entry (path, AE_IFREG, 0644, contents);

	archive_entry_set_mtime (e, 1000000000, 0);
	archive_entry_set_nlink (e, 3);
	archive_entry_set_dev (e, 1);
	archive_entry_set_ino (e, 42);
	finish_entry (a, e, contents);
}

#ifndef G_OS_WIN32

/* The data that comes late goes to the names before it by their path, so a link put where their folder was doesn't lead it outside. */
static void
check_cpio_through_replaced_folder (void)
{
	static const Answer script[] = {
		{ "a", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
	char *outside = at ("outside5");
	char *path = at ("through.cpio");
	struct archive *a = archive_write_new ();

	make_dir ("outside5");
	make_dir ("newc-through");
	put ("outside5/x", "secret outside data");

	archive_write_set_format_cpio_newc (a);
	check (archive_write_open_filename (a, path) == ARCHIVE_OK);
	add_linked (a, "a/x", "");
	add_link (a, "a", outside);
	add_linked (a, "y", "hello");
	archive_done (a);

	run_extract (path, "newc-through", script);

	check (holds ("outside5/x", "secret outside data"));
	check (lists ("outside5", "x"));
	check (holds ("newc-through/y", "hello"));
	check (is_real_dir ("newc-through/a"));

	g_free (path);
	g_free (outside);
}

#endif

/* 3 names for one file in a cpio. newc has the data with the last name only, odc with each. */
static void
check_cpio_hard_links (void)
{
	static const Answer skip_first[] = {
		{ "a.txt", ARC_CONFLICT_SKIP, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
	guint i;

	for (i = 0; i < 2; i++) {
		char *path = at (i == 0 ? "newc.cpio" : "odc.cpio");
		const char *early = i == 0 ? "" : "hello";
		const char *dest = i == 0 ? "newc-dest" : "odc-dest";
		char *names[3] = { g_strconcat (dest, "/a.txt", NULL), g_strconcat (dest, "/b.txt", NULL), g_strconcat (dest, "/c.txt", NULL) };
		struct archive *a = archive_write_new ();
		guint n;

		if (i == 0) {
			archive_write_set_format_cpio_newc (a);
		} else {
			archive_write_set_format_cpio_odc (a);
		}
		check (archive_write_open_filename (a, path) == ARCHIVE_OK);
		add_linked (a, "a.txt", early);
		add_linked (a, "b.txt", early);
		add_linked (a, "c.txt", "hello");
		archive_done (a);

		make_dir (dest);
		check (run_extract (path, dest, NULL));
		for (n = 0; n < 3; n++) {
			check (holds (names[n], "hello"));
		}
		check (lists (dest, "a.txt b.txt c.txt"));

		/* A name that was skipped stays as it was, empty or not. */
		if (i == 0) {
			make_dir ("newc-skip");
			put ("newc-skip/a.txt", "");
			check (run_extract (path, "newc-skip", skip_first));
			check (holds ("newc-skip/a.txt", ""));
			check (holds ("newc-skip/b.txt", "hello"));
			check (holds ("newc-skip/c.txt", "hello"));
		}
		for (n = 0; n < 3; n++) {
			g_free (names[n]);
		}
		g_free (path);
	}
}

/* What 7z drew its progress with isn't in the error, and neither is half a character where the text was cut. */
static void
check_program_error_reads (void)
{
	char *seven = test_find_seven_zip ();
	char *locked;

	if (seven == NULL) {
		g_print ("# no 7z command here, what its error reads as isn't checked\n");
		return;
	}

	locked = pack_locked (seven, "said.7z");
	make_dir ("said");
	arc_hide_backend (ARC_BACKEND_RAR, TRUE);
	password_given = "wrong";
	check (!run_extract (locked, "said", NULL));
	password_given = NULL;
	arc_hide_backend (ARC_BACKEND_RAR, FALSE);
	check (errors_shown == 1);
	check (last_details != NULL && strstr (last_details, "Wrong password") != NULL);
	check (last_details != NULL && strchr (last_details, '\b') == NULL);
	check (last_details != NULL && g_utf8_validate (last_details, -1, NULL));

	g_free (locked);
	g_free (seven);
}

#ifndef G_OS_WIN32

/* Of more than what's kept, the end is what stays, and it's known that some is gone. */
static void
check_program_says_a_lot (void)
{
	static const struct {
		const char *script;
		gboolean    cut;
		const char *end;
	} cases[] = {
		{ "head -c 3000000 /dev/zero | tr '\\0' 'x'; echo; echo the end", TRUE, "the end" },
		{ "printf ' 12%%\\b\\b\\b\\b    \\b\\b\\b\\bdone\\n'; echo said >&2", FALSE, "done\nsaid" },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++) {
		char *argv[] = { (char *) "/bin/sh", (char *) "-c", (char *) cases[i].script, NULL };
		ArcToolOutput output = { NULL, FALSE };
		ArcHost host;
		ArcRun *run;
		char *tail;

		nemo_archive_host_init (&host);
		run = arc_tool_run (&host, argv, root, G_SUBPROCESS_FLAGS_NONE, FALSE, NULL, &output, NULL);
		check (run != NULL && arc_run_wait_check (&host, run, NULL));
		if (run != NULL) {
			arc_run_free (&host, run);
		}
		tail = arc_tool_tail (&output);
		check (output.cut == cases[i].cut);
		check (strlen (tail) <= 4096);
		check (cases[i].cut ? g_str_has_suffix (tail, cases[i].end) : strcmp (tail, cases[i].end) == 0);
		g_free (tail);
		arc_tool_output_clear (&output);
		check (output.text == NULL);
	}
}

#endif

/* An extract line from the settings that can't be run is said to be the trouble, and nothing is started. */
static void
check_line_that_cannot_run (void)
{
	char *path = at ("not-an-archive.7z");

	/* Never started, so it needn't be there. */
	arc_set_extract_program (ARC_BACKEND_7Z, "7z");
	arc_hide_backend (ARC_BACKEND_RAR, TRUE);
	put ("not-an-archive.7z", "no archive at all");

	make_dir ("bad-line");
	line_7z = "{{PROGRAM}} x \"-o{{TARGET_FOLDER}} {{SOURCE_ARCHIVE}}";	/* no closing quote */
	programs_started = 0;
	check (!run_extract (path, "bad-line", NULL));
	line_7z = NULL;
	check (programs_started == 0);
	check (errors_shown == 1);
	check (last_details != NULL && strstr (last_details, ARC_LINE_NAME_EXTRACT_7Z) != NULL);
	check (lists ("bad-line", ""));

	arc_hide_backend (ARC_BACKEND_RAR, FALSE);
	arc_set_extract_program (ARC_BACKEND_7Z, NULL);
	g_free (path);
}

#ifdef G_OS_WIN32

/* Stands in for 7z, which the job runs on the file it was given. That file names a folder, and a junction to it goes in the staging folder the way a tool that restores links leaves one, with a plain file beside it. */
static int
stand_in_7z (int    argc,
	     char **argv)
{
	const char *staging = NULL;
	char *victim = NULL;
	char *link;
	char *kept;
	int i;
	gboolean ok;

	for (i = 2; i < argc; i++) {
		if (g_str_has_prefix (argv[i], "-o")) {
			staging = argv[i] + 2;
		}
	}
	if (staging == NULL || !g_file_get_contents (argv[argc - 1], &victim, NULL, NULL)) {
		g_free (victim);
		return 2;
	}
	link = g_build_filename (staging, "j", NULL);
	kept = g_build_filename (staging, "kept.txt", NULL);
	ok = nemo_link_create (victim, link, NULL, NEMO_LINK_JUNCTION, NULL) &&
	     g_file_set_contents (kept, "kept", -1, NULL);
	g_free (kept);
	g_free (link);
	g_free (victim);
	return ok ? 0 : 2;
}

/* A junction a tool restored in its staging folder is moved as itself, and nothing is moved out of the folder it points at (2026112815520032). */
static void
check_staged_junction (void)
{
	static const Answer none[] = { { NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL } };
	char *victim = at ("victim");
	char *probe = at ("probe-junction");
	char *archive = at ("junction.7z");
	char *placed = at ("dest25/j");
	char *target = NULL;
	wchar_t self[MAX_PATH];
	char *self8;
	ArcEntry entry;
	gboolean ok;

	make_dir ("victim");
	put ("victim/precious.txt", "the only copy");
	if (!nemo_link_create (victim, probe, NULL, NEMO_LINK_JUNCTION, NULL) ||
	    arc_entry_read (probe, &target) != ARC_ENTRY_JUNCTION) {
		g_print ("# no junctions here, the staged junction isn't checked\n");
		g_free (target);
		g_free (placed);
		g_free (archive);
		g_free (probe);
		g_free (victim);
		return;
	}
	g_clear_pointer (&target, g_free);
	check (g_rmdir (probe) == 0);

	check (GetModuleFileNameW (NULL, self, MAX_PATH) > 0);
	self8 = g_utf16_to_utf8 ((const gunichar2 *) self, -1, NULL, NULL, NULL);
	/* Not an archive to the library, so the command has it. */
	check (g_file_set_contents (archive, victim, -1, NULL));
	arc_set_extract_program (ARC_BACKEND_7Z, self8);
	arc_hide_backend (ARC_BACKEND_RAR, TRUE);

	make_dir ("dest25");
	ok = run_extract (archive, "dest25", none);

	arc_hide_backend (ARC_BACKEND_RAR, FALSE);
	arc_set_extract_program (ARC_BACKEND_7Z, NULL);

	check (ok);
	check (holds ("victim/precious.txt", "the only copy"));
	check (lists ("victim", "precious.txt"));
	check (holds ("dest25/kept.txt", "kept"));
	entry = arc_entry_read (placed, &target);
	check (entry == ARC_ENTRY_JUNCTION || entry == ARC_ENTRY_MISSING);
	if (entry == ARC_ENTRY_JUNCTION) {
		check (g_rmdir (placed) == 0);
	}

	g_free (target);
	g_free (self8);
	g_free (placed);
	g_free (archive);
	g_free (probe);
	g_free (victim);
}

#endif

#ifdef __linux__

/* Root here, and in what it starts, is held to folder modes from now on, like anyone else. */
static gboolean
drop_root_overrides (void)
{
	const guint32 drop = (1u << CAP_DAC_OVERRIDE) | (1u << CAP_DAC_READ_SEARCH);
	struct __user_cap_header_struct header = { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct data[_LINUX_CAPABILITY_U32S_3] = { { 0 } };

	if (prctl (PR_CAPBSET_DROP, CAP_DAC_OVERRIDE, 0, 0, 0) != 0 || prctl (PR_CAPBSET_DROP, CAP_DAC_READ_SEARCH, 0, 0, 0) != 0 ||
	    syscall (SYS_capget, &header, data) != 0) {
		return FALSE;
	}
	data[0].effective &= ~drop;
	data[0].permitted &= ~drop;
	data[0].inheritable &= ~drop;
	return syscall (SYS_capset, &header, data) == 0;
}

#endif

#ifndef G_OS_WIN32

static void
set_mode (const char *rel,
	  int         mode)
{
	char *path = at (rel);

	check (g_chmod (path, mode) == 0);
	g_free (path);
}

/* A program sets a folder's mode in staging too, and a read-only one kept its files from being moved out, and a second try from writing in it (2026122418395504). Names readable and data locked, so rar takes over. Last, since it gives up root's way past modes. */
static void
check_staged_read_only_folder (void)
{
	static const char * const wrong_then_right[] = { "wrong", "secret", NULL };
	char *rar = g_find_program_in_path ("rar");
	char *argv[] = { rar, (char *) "a", (char *) "-psecret", (char *) "-r", (char *) "ro.rar", (char *) "d", NULL };
	char *archive = at ("ro-src/ro.rar");

	if (rar == NULL) {
		g_print ("# no rar command here, a read-only folder in a rar isn't checked\n");
		g_free (archive);
		return;
	}
#ifdef __linux__
	if (geteuid () == 0) {
		check (drop_root_overrides ());
	}
#endif

	make_dir ("ro-src/d/deep");
	put ("ro-src/d/in.txt", "locked text");
	put ("ro-src/d/deep/er.txt", "further in");
	set_mode ("ro-src/d/deep", 0500);
	set_mode ("ro-src/d", 0555);
	check (run_in ("ro-src", argv));

	make_dir ("ro-right");
	password_given = "secret";
	passwords_asked = 0;
	check (run_extract (archive, "ro-right", NULL));
	check (passwords_asked == 1);
	check (errors_shown == 0);
	check (holds ("ro-right/d/in.txt", "locked text"));
	check (holds ("ro-right/d/deep/er.txt", "further in"));
	check (dir_is ("ro-right/d", 0555, 0));
	check (dir_is ("ro-right/d/deep", 0500, 0));
	check (lists ("ro-right", "d"));

	make_dir ("ro-again");
	password_list = wrong_then_right;
	passwords_asked = 0;
	check (run_extract (archive, "ro-again", NULL));
	password_list = NULL;
	check (passwords_asked == 2);
	check (holds ("ro-again/d/in.txt", "locked text"));
	check (dir_is ("ro-again/d", 0555, 0));
	check (lists ("ro-again", "d"));

	/* Giving up leaves no staging behind. */
	make_dir ("ro-never");
	password_given = "wrong";
	passwords_asked = 0;
	check (!run_extract (archive, "ro-never", NULL));
	password_given = NULL;
	check (errors_shown == 1);
	check (lists ("ro-never", ""));

	/* So the scratch folder can go. */
	set_mode ("ro-src/d", 0755);
	set_mode ("ro-src/d/deep", 0755);
	if (is_real_dir ("ro-right/d/deep")) {
		set_mode ("ro-right/d", 0755);
		set_mode ("ro-right/d/deep", 0755);
	}
	if (is_real_dir ("ro-again/d")) {
		set_mode ("ro-again/d", 0755);
	}
	if (is_real_dir ("ro-again/d/deep")) {
		set_mode ("ro-again/d/deep", 0755);
	}

	g_free (archive);
	g_free (rar);
}

#endif

/* rar a -oi:1 -m0 of a.txt, b.txt and d/c.txt, all with the same text, then empty.txt and z.txt. b.txt and d/c.txt are kept as a.txt's name. Kept here so it needs no rar. */
static const guint8 copies_rar[] = {
	0x52, 0x61, 0x72, 0x21, 0x1a, 0x07, 0x01, 0x00, 0xc1, 0xdf, 0x5f, 0x56, 0x03, 0x01, 0x04, 0x00,
	0xdf, 0x0e, 0xde, 0x98, 0x1b, 0x02, 0x02, 0x93, 0x00, 0x06, 0x93, 0x00, 0xa4, 0x83, 0x02, 0xa5,
	0x35, 0x57, 0x69, 0x69, 0x2a, 0xdd, 0x15, 0x80, 0x00, 0x01, 0x05, 0x61, 0x2e, 0x74, 0x78, 0x74,
	0x74, 0x68, 0x65, 0x20, 0x73, 0x61, 0x6d, 0x65, 0x20, 0x74, 0x65, 0x78, 0x74, 0x20, 0x74, 0x77,
	0x69, 0x63, 0x65, 0x03, 0x4e, 0xf4, 0xe3, 0x24, 0x02, 0x03, 0x0a, 0x00, 0x06, 0x13, 0x80, 0x83,
	0x02, 0xa6, 0xf3, 0x43, 0x68, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x01, 0x05, 0x62, 0x2e, 0x74,
	0x78, 0x74, 0x09, 0x05, 0x05, 0x00, 0x05, 0x61, 0x2e, 0x74, 0x78, 0x74, 0x21, 0x00, 0xb8, 0x36,
	0x26, 0x02, 0x03, 0x0a, 0x00, 0x06, 0x13, 0xa0, 0x83, 0x02, 0xa6, 0xf3, 0x43, 0x68, 0x00, 0x00,
	0x00, 0x00, 0x80, 0x00, 0x01, 0x07, 0x64, 0x2f, 0x63, 0x2e, 0x74, 0x78, 0x74, 0x09, 0x05, 0x05,
	0x00, 0x05, 0x61, 0x2e, 0x74, 0x78, 0x74, 0x9c, 0x8a, 0x7c, 0x4d, 0x1f, 0x02, 0x02, 0x80, 0x00,
	0x06, 0x80, 0x00, 0xa4, 0x83, 0x02, 0x00, 0xb9, 0x55, 0x69, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00,
	0x01, 0x09, 0x65, 0x6d, 0x70, 0x74, 0x79, 0x2e, 0x74, 0x78, 0x74, 0x39, 0xd0, 0x75, 0xdd, 0x1b,
	0x02, 0x02, 0x88, 0x00, 0x06, 0x88, 0x00, 0xa4, 0x83, 0x02, 0x00, 0xb9, 0x55, 0x69, 0x71, 0xe4,
	0x5c, 0x6b, 0x80, 0x00, 0x01, 0x05, 0x7a, 0x2e, 0x74, 0x78, 0x74, 0x6c, 0x61, 0x73, 0x74, 0x20,
	0x6f, 0x6e, 0x65, 0xc6, 0x94, 0xa3, 0x2a, 0x11, 0x02, 0x02, 0x00, 0x03, 0x00, 0xed, 0x83, 0x01,
	0x00, 0xb9, 0x55, 0x69, 0x80, 0x00, 0x01, 0x01, 0x64, 0x1d, 0x77, 0x56, 0x51, 0x03, 0x05, 0x04,
	0x00,
};

/* Runs the check before a delete on archive, against what came out of it into dir. names are the ones selected. says is the reason it should give, or NULL for a pass. */
static void
check_reads_back (const char *archive,
		  const char *dir,
		  const char *names,
		  const char *says)
{
	char **picked = g_strsplit (names, " ", -1);
	GFile *file = g_file_new_for_path (archive);
	GList *sources = NULL;
	ArcOptions options;
	char *reason = NULL;
	guint i;

	for (i = 0; picked[i] != NULL; i++) {
		char *path = g_build_filename (root, dir, picked[i], NULL);

		sources = g_list_prepend (sources, g_file_new_for_path (path));
		g_free (path);
	}
	arc_options_init (&options);
	options.format = ARC_FORMAT_RAR;
	options.links.symlinks = ARC_LINK_STORE_SYMLINK;

	check (nemo_archive_verify (file, sources, &options, ARC_BACKEND_RAR, NULL, &reason) == (says == NULL));
	if (g_strcmp0 (reason, says) != 0) {
		g_printerr ("FAIL: the check of %s said \"%s\"\n", dir, reason != NULL ? reason : "(nothing)");
		failures++;
	}

	g_free (reason);
	arc_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (file);
	g_strfreev (picked);
}

/* a.txt and b.txt again, with rar's -tsa and times that aren't whole seconds. libarchive 3.7.4 reads that wrong, and gives b.txt a size and no data. */
static const guint8 copy_with_times_rar[] = {
	0x52, 0x61, 0x72, 0x21, 0x1a, 0x07, 0x01, 0x00, 0xc1, 0xdf, 0x5f, 0x56, 0x03, 0x01, 0x04, 0x00,
	0x17, 0xdd, 0xe8, 0x92, 0x2b, 0x02, 0x03, 0x13, 0x93, 0x00, 0x04, 0x93, 0x00, 0xa4, 0x83, 0x02,
	0x69, 0x2a, 0xdd, 0x15, 0x80, 0x00, 0x01, 0x05, 0x61, 0x2e, 0x74, 0x78, 0x74, 0x12, 0x03, 0x1b,
	0xa5, 0x35, 0x57, 0x69, 0xa5, 0x35, 0x57, 0x69, 0x15, 0xcd, 0x5b, 0x07, 0x15, 0xcd, 0x5b, 0x07,
	0x74, 0x68, 0x65, 0x20, 0x73, 0x61, 0x6d, 0x65, 0x20, 0x74, 0x65, 0x78, 0x74, 0x20, 0x74, 0x77,
	0x69, 0x63, 0x65, 0xc2, 0x5a, 0xda, 0x65, 0x33, 0x02, 0x03, 0x1d, 0x00, 0x04, 0x13, 0x80, 0x83,
	0x02, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x01, 0x05, 0x62, 0x2e, 0x74, 0x78, 0x74, 0x12, 0x03,
	0x1b, 0xa6, 0xf3, 0x43, 0x68, 0xa6, 0xf3, 0x43, 0x68, 0x00, 0x65, 0xcd, 0x1d, 0x00, 0x65, 0xcd,
	0x1d, 0x09, 0x05, 0x05, 0x00, 0x05, 0x61, 0x2e, 0x74, 0x78, 0x74, 0x1d, 0x77, 0x56, 0x51, 0x03,
	0x05, 0x04, 0x00,
};

/* Where b.txt's block has its checksum, and the first letter of the name it's a copy of. */
#define COPY_CHECKSUM_AT 0x43
#define COPY_NAME_AT 0x67

#define COPIED_TEXT "the same text twice"

static gboolean
dated (const char *rel,
       time_t      mtime)
{
	char *path = at (rel);
	GStatBuf info = { 0 };
	gboolean same = g_stat (path, &info) == 0 && info.st_mtime == mtime;

	g_free (path);
	return same;
}

/* A file rar keeps as a copy of an earlier one came out empty, without a warning (2026122418312995). */
static void
check_rar_copies (void)
{
	static const Answer skip_a[] = { { "a.txt", ARC_CONFLICT_SKIP, FALSE, FALSE, NULL }, { NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL } };
	static const Answer rename_a[] = { { "a.txt", ARC_CONFLICT_AUTO_RENAME, FALSE, FALSE, NULL }, { NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL } };
	static const Answer replace_b[] = { { "b.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL }, { NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL } };
	static const guint8 lost_checksum[] = { 0x81, 0xd9, 0x14, 0x83 };
	const time_t b_date = 1749283750;	/* 2025-06-07 08:09:10 UTC */
	guint8 lost[sizeof copies_rar];
	char *archive = at ("copies.rar");
	char *lost_archive = at ("lost.rar");
	char *times_archive = at ("times.rar");
	guint programs = programs_started;

	check (g_file_set_contents (archive, (const char *) copies_rar, sizeof copies_rar, NULL));

	arc_hide_backend (ARC_BACKEND_7Z, TRUE);
	arc_hide_backend (ARC_BACKEND_RAR, TRUE);

	make_dir ("copies");
	check (run_extract (archive, "copies", NULL));
	check (errors_shown == 0);
	check (holds ("copies/a.txt", COPIED_TEXT));
	check (holds ("copies/b.txt", COPIED_TEXT));
	check (holds ("copies/d/c.txt", COPIED_TEXT));
	check (holds ("copies/empty.txt", ""));
	check (holds ("copies/z.txt", "last one"));
	check (dated ("copies/b.txt", b_date));
	check (dated ("copies/d/c.txt", b_date));
#ifndef G_OS_WIN32
	check (dir_is ("copies/b.txt", 0600, b_date));
	check (dir_is ("copies/d/c.txt", 0640, b_date));
#endif
	check (lists ("copies", "a.txt b.txt d empty.txt z.txt"));

	/* A copy doesn't have any data to compare, so the check goes by the file it's a copy of. */
	check_reads_back (archive, "copies", "a.txt b.txt d empty.txt z.txt", NULL);
	put_changed ("copies/b.txt", COPIED_TEXT);
	check_reads_back (archive, "copies", "a.txt b.txt d empty.txt z.txt", "\"b.txt\" in the archive isn't the same as the original.");
	put ("copies/b.txt", COPIED_TEXT);

	/* With a.txt skipped, the copies are still the archive's, not the old file's. */
	make_dir ("copies-skip");
	put ("copies-skip/a.txt", "my own words");
	check (run_extract (archive, "copies-skip", skip_a));
	check (conflicts_asked == 1);
	check (errors_shown == 0);
	check (holds ("copies-skip/a.txt", "my own words"));
	check (holds ("copies-skip/b.txt", COPIED_TEXT));
	check (holds ("copies-skip/d/c.txt", COPIED_TEXT));
	check (holds ("copies-skip/empty.txt", ""));
	check (dated ("copies-skip/b.txt", b_date));
	check (lists ("copies-skip", "a.txt b.txt d empty.txt z.txt"));

	check (g_file_set_contents (times_archive, (const char *) copy_with_times_rar, sizeof copy_with_times_rar, NULL));
	make_dir ("copies-times");
	check (run_extract (times_archive, "copies-times", NULL));
	check (errors_shown == 0);
	check (holds ("copies-times/b.txt", COPIED_TEXT));
	check (dated ("copies-times/b.txt", b_date));
	check_reads_back (times_archive, "copies-times", "a.txt b.txt", NULL);
	put_changed ("copies-times/b.txt", COPIED_TEXT);
	check_reads_back (times_archive, "copies-times", "a.txt b.txt", "\"b.txt\" in the archive isn't the same as the original.");
	make_dir ("copies-times-skip");
	put ("copies-times-skip/a.txt", "my own words");
	check (run_extract (times_archive, "copies-times-skip", skip_a));
	check (holds ("copies-times-skip/b.txt", COPIED_TEXT));
	check (lists ("copies-times-skip", "a.txt b.txt"));

	make_dir ("copies-rename");
	put ("copies-rename/a.txt", "my own words");
	check (run_extract (archive, "copies-rename", rename_a));
	check (holds ("copies-rename/a.txt", "my own words"));
	check (holds ("copies-rename/a (1).txt", COPIED_TEXT));
	check (holds ("copies-rename/b.txt", COPIED_TEXT));

	make_dir ("copies-replace");
	put ("copies-replace/b.txt", "my own words");
	check (run_extract (archive, "copies-replace", replace_b));
	check (conflicts_asked == 1);
	check (holds ("copies-replace/b.txt", COPIED_TEXT));
	check (lists ("copies-replace", "a.txt b.txt d empty.txt z.txt"));

	/* A copy of q.txt, which isn't in the archive but is on disk. */
	memcpy (lost, copies_rar, sizeof lost);
	memcpy (lost + COPY_CHECKSUM_AT, lost_checksum, sizeof lost_checksum);
	lost[COPY_NAME_AT] = 'q';
	check (g_file_set_contents (lost_archive, (const char *) lost, sizeof lost, NULL));
	make_dir ("copies-lost");
	put ("copies-lost/q.txt", "my own words");
	check (!run_extract (lost_archive, "copies-lost", NULL));
	check (errors_shown == 1);
	check (last_details != NULL && strstr (last_details, "\"b.txt\" is stored as a copy") != NULL);
	check (lists ("copies-lost", "a.txt q.txt"));
	check_reads_back (lost_archive, "copies", "a.txt b.txt d empty.txt z.txt", "\"b.txt\" is stored as a copy of another file in the archive, and that one couldn't be found.");
	check (programs_started == programs);

	arc_hide_backend (ARC_BACKEND_RAR, FALSE);
	arc_hide_backend (ARC_BACKEND_7Z, FALSE);

	g_free (times_archive);
	g_free (lost_archive);
	g_free (archive);
}

/* rar a -ol -oh -tsa -m0 of f.txt, the symlink sym to it, and the hard link hard, with times that aren't whole seconds. */
static const guint8 links_with_times_rar[] = {
	0x52, 0x61, 0x72, 0x21, 0x1a, 0x07, 0x01, 0x00, 0x33, 0x92, 0xb5, 0xe5, 0x0a, 0x01, 0x05, 0x06,
	0x00, 0x05, 0x01, 0x01, 0x80, 0x80, 0x00, 0x31, 0x5e, 0x15, 0xba, 0x2b, 0x02, 0x03, 0x13, 0x89,
	0x00, 0x04, 0x89, 0x00, 0xb4, 0x83, 0x02, 0x1d, 0x0b, 0xc5, 0x61, 0x80, 0x00, 0x01, 0x05, 0x66,
	0x2e, 0x74, 0x78, 0x74, 0x12, 0x03, 0x1b, 0xa6, 0xf3, 0x43, 0x68, 0xa6, 0xf3, 0x43, 0x68, 0x15,
	0xcd, 0x5b, 0x07, 0x15, 0xcd, 0x5b, 0x07, 0x6c, 0x69, 0x6e, 0x6b, 0x65, 0x64, 0x20, 0x74, 0x6f,
	0xb9, 0x07, 0x4e, 0x2d, 0x31, 0x02, 0x03, 0x1d, 0x00, 0x04, 0x00, 0xff, 0xc3, 0x02, 0x00, 0x00,
	0x00, 0x00, 0x80, 0x00, 0x01, 0x03, 0x73, 0x79, 0x6d, 0x12, 0x03, 0x1b, 0xa6, 0xf3, 0x43, 0x68,
	0xa6, 0xf3, 0x43, 0x68, 0x00, 0x65, 0xcd, 0x1d, 0x00, 0x65, 0xcd, 0x1d, 0x09, 0x05, 0x01, 0x00,
	0x05, 0x66, 0x2e, 0x74, 0x78, 0x74, 0x12, 0x41, 0xae, 0x69, 0x32, 0x02, 0x03, 0x1d, 0x00, 0x04,
	0x09, 0xb4, 0x83, 0x02, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x01, 0x04, 0x68, 0x61, 0x72, 0x64,
	0x12, 0x03, 0x1b, 0xa6, 0xf3, 0x43, 0x68, 0xa6, 0xf3, 0x43, 0x68, 0x15, 0xcd, 0x5b, 0x07, 0x15,
	0xcd, 0x5b, 0x07, 0x09, 0x05, 0x04, 0x00, 0x05, 0x66, 0x2e, 0x74, 0x78, 0x74, 0x1d, 0x77, 0x56,
	0x51, 0x03, 0x05, 0x04, 0x00,
};

/* Where sym's block has its checksum, and what kind of link it is. */
#define LINK_CHECKSUM_AT 0x50
#define LINK_KIND_AT 0x7e

/* 1 for a symlink made, and 0 where the platform makes none. */
#ifndef G_OS_WIN32
#define LINKS_MADE 1
#else
#define LINKS_MADE 0
#endif

static gboolean
leads_to (const char *rel,
	  const char *target)
{
	char *path = at (rel);
	char *got = g_file_read_link (path, NULL);
	gboolean same = g_strcmp0 (got, target) == 0;

	g_free (got);
	g_free (path);
	return same;
}

static gboolean
warned_of (const char *text)
{
	return last_warning != NULL && strstr (last_warning, text) != NULL;
}

/* The library loses where a rar's links go when it keeps access times too. The symlink was left out without a warning, and the hard link failed the rest (2026122610413302). */
static void
check_rar_links_with_times (void)
{
	static const guint8 junction_checksum[] = { 0xc4, 0x00, 0x6b, 0x6f };
	guint8 junction[sizeof links_with_times_rar];
	char *archive = at ("links.rar");
	guint programs = programs_started;

	arc_hide_backend (ARC_BACKEND_7Z, TRUE);
	arc_hide_backend (ARC_BACKEND_RAR, TRUE);

	check (g_file_set_contents (archive, (const char *) links_with_times_rar, sizeof links_with_times_rar, NULL));
	make_dir ("links");
	check (run_extract (archive, "links", NULL));
	check (errors_shown == 0);
	check (holds ("links/f.txt", "linked to"));
	check (holds ("links/hard", "linked to"));
#ifndef G_OS_WIN32
	/* A hard link gets the time of the extract there, from any archive. */
	check (dated ("links/hard", 1749283750));
#endif
	check (warnings_shown == 1 - LINKS_MADE);
	check (leads_to ("links/sym", "f.txt") == LINKS_MADE);
	check (lists ("links", LINKS_MADE ? "f.txt hard sym" : "f.txt hard"));
	check_reads_back (archive, "links", LINKS_MADE ? "f.txt hard sym" : "f.txt hard", NULL);
	put_changed ("links/hard", "linked to");
	check_reads_back (archive, "links", LINKS_MADE ? "f.txt hard sym" : "f.txt hard", "\"hard\" in the archive isn't the same as the original.");

	/* A kind of link the library doesn't read either, so there's no telling where it goes. */
	memcpy (junction, links_with_times_rar, sizeof junction);
	memcpy (junction + LINK_CHECKSUM_AT, junction_checksum, sizeof junction_checksum);
	junction[LINK_KIND_AT] = 3;
	check (g_file_set_contents (archive, (const char *) junction, sizeof junction, NULL));
	make_dir ("links-unread");
	check (run_extract (archive, "links-unread", NULL));
	check (errors_shown == 0);
	check (warnings_shown == 1);
	check (warned_of ("\nsym"));
	check (lists ("links-unread", "f.txt hard"));
	check (programs_started == programs);

	arc_hide_backend (ARC_BACKEND_RAR, FALSE);
	arc_hide_backend (ARC_BACKEND_7Z, FALSE);
	g_free (archive);
}

/* Files with access times too, named for what libarchive 3.7.4 makes of theirs: an error, the end of the archive with no error, and another name. three.txt has a creation time as well, and long is a symlink to 130 t's. rar takes all of it. */
static const guint8 bad_times_rar[] = {
	0x52, 0x61, 0x72, 0x21, 0x1a, 0x07, 0x01, 0x00, 0xc5, 0x1a, 0x33, 0x32, 0x03, 0x01, 0x00, 0x00,
	0x9f, 0x0a, 0x73, 0xbc, 0x18, 0x02, 0x02, 0x0d, 0x04, 0x0d, 0xa4, 0x83, 0x02, 0xbe, 0xed, 0x15,
	0xba, 0x00, 0x01, 0x09, 0x66, 0x69, 0x72, 0x73, 0x74, 0x2e, 0x74, 0x78, 0x74, 0x6e, 0x6f, 0x20,
	0x73, 0x75, 0x63, 0x68, 0x20, 0x74, 0x69, 0x6d, 0x65, 0x73, 0xf2, 0x89, 0x45, 0xa4, 0x2c, 0x02,
	0x03, 0x13, 0x10, 0x04, 0x10, 0xa4, 0x83, 0x02, 0x7b, 0xd1, 0x92, 0x11, 0x00, 0x01, 0x09, 0x73,
	0x74, 0x6f, 0x70, 0x73, 0x2e, 0x74, 0x78, 0x74, 0x12, 0x03, 0x1b, 0xa6, 0xf3, 0x43, 0x68, 0xa6,
	0xf3, 0x43, 0x68, 0x7f, 0x43, 0xc8, 0x35, 0xf6, 0xc2, 0xcc, 0x1d, 0x73, 0x74, 0x6f, 0x70, 0x73,
	0x20, 0x74, 0x68, 0x65, 0x20, 0x72, 0x65, 0x61, 0x64, 0x65, 0x72, 0x43, 0x7a, 0x2a, 0x4b, 0x2b,
	0x02, 0x03, 0x13, 0x10, 0x04, 0x10, 0xa4, 0x83, 0x02, 0x78, 0xcc, 0x49, 0xa1, 0x00, 0x01, 0x08,
	0x65, 0x6e, 0x64, 0x73, 0x2e, 0x74, 0x78, 0x74, 0x12, 0x03, 0x1b, 0xa6, 0xf3, 0x43, 0x68, 0xa6,
	0xf3, 0x43, 0x68, 0xe4, 0xd4, 0x8d, 0x1a, 0x20, 0x06, 0x9f, 0x0a, 0x65, 0x6e, 0x64, 0x73, 0x20,
	0x74, 0x68, 0x65, 0x20, 0x61, 0x72, 0x63, 0x68, 0x69, 0x76, 0x65, 0xba, 0x10, 0x52, 0x2e, 0x2c,
	0x02, 0x03, 0x13, 0x11, 0x04, 0x11, 0xa4, 0x83, 0x02, 0x28, 0x42, 0xea, 0x6e, 0x00, 0x01, 0x09,
	0x6e, 0x61, 0x6d, 0x65, 0x64, 0x2e, 0x74, 0x78, 0x74, 0x12, 0x03, 0x1b, 0xa6, 0xf3, 0x43, 0x68,
	0xa6, 0xf3, 0x43, 0x68, 0x74, 0x1a, 0x1d, 0x07, 0x7c, 0x04, 0x79, 0x28, 0x67, 0x65, 0x74, 0x73,
	0x20, 0x61, 0x6e, 0x6f, 0x74, 0x68, 0x65, 0x72, 0x20, 0x6e, 0x61, 0x6d, 0x65, 0x2f, 0xcb, 0xe0,
	0xa2, 0x34, 0x02, 0x03, 0x1b, 0x0f, 0x04, 0x0f, 0xa4, 0x83, 0x02, 0xf2, 0x70, 0xfb, 0x9b, 0x00,
	0x01, 0x09, 0x74, 0x68, 0x72, 0x65, 0x65, 0x2e, 0x74, 0x78, 0x74, 0x1a, 0x03, 0x1f, 0xa6, 0xf3,
	0x43, 0x68, 0xa6, 0xf3, 0x43, 0x68, 0xa6, 0xf3, 0x43, 0x68, 0xe1, 0x14, 0x06, 0x28, 0xe3, 0xa1,
	0x7f, 0x05, 0xec, 0x46, 0x9f, 0x15, 0x68, 0x61, 0x73, 0x20, 0x74, 0x68, 0x72, 0x65, 0x65, 0x20,
	0x74, 0x69, 0x6d, 0x65, 0x73, 0xbe, 0x21, 0x00, 0x22, 0xb1, 0x01, 0x02, 0x03, 0x9c, 0x01, 0x00,
	0x04, 0x00, 0xff, 0xc3, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x04, 0x6c, 0x6f, 0x6e, 0x67,
	0x12, 0x03, 0x1b, 0xa6, 0xf3, 0x43, 0x68, 0xa6, 0xf3, 0x43, 0x68, 0x7f, 0x43, 0xc8, 0x35, 0xf6,
	0xc2, 0xcc, 0x1d, 0x87, 0x01, 0x05, 0x01, 0x00, 0x82, 0x01, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74,
	0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74,
	0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74,
	0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74,
	0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74,
	0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74,
	0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74,
	0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74,
	0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x74, 0x09, 0x4e, 0xa5, 0x63,
	0x17, 0x02, 0x02, 0x04, 0x04, 0x04, 0xa4, 0x83, 0x02, 0xa0, 0xa9, 0xdb, 0x4a, 0x00, 0x01, 0x08,
	0x6c, 0x61, 0x73, 0x74, 0x2e, 0x74, 0x78, 0x74, 0x6c, 0x61, 0x73, 0x74, 0x1d, 0x77, 0x56, 0x51,
	0x03, 0x05, 0x04, 0x00,
};

/* Some of these stopped the extract with an error, and others ended it early or gave wrong names without a warning (2026122613101982). */
static void
check_rar_unreadable_times (void)
{
	const time_t date = 1749283750;	/* 2025-06-07 08:09:10 UTC */
	char *archive = at ("bad-times.rar");
	char *target = g_strnfill (130, 't');
	guint programs = programs_started;

	arc_hide_backend (ARC_BACKEND_7Z, TRUE);
	arc_hide_backend (ARC_BACKEND_RAR, TRUE);

	check (g_file_set_contents (archive, (const char *) bad_times_rar, sizeof bad_times_rar, NULL));
	make_dir ("bad-times");
	check (run_extract (archive, "bad-times", NULL));
	check (errors_shown == 0);
	check (holds ("bad-times/first.txt", "no such times"));
	check (holds ("bad-times/stops.txt", "stops the reader"));
	check (holds ("bad-times/ends.txt", "ends the archive"));
	check (holds ("bad-times/named.txt", "gets another name"));
	check (holds ("bad-times/three.txt", "has three times"));
	check (holds ("bad-times/last.txt", "last"));
	check (dated ("bad-times/stops.txt", date));
	check (dated ("bad-times/ends.txt", date));
	check (dated ("bad-times/named.txt", date));
	check (dated ("bad-times/three.txt", date));
	/* The check before a delete missed files here, so the originals of a whole rar stayed (2026122613480763). */
	check_reads_back (archive, "bad-times", "ends.txt first.txt last.txt named.txt stops.txt three.txt", NULL);
	check (leads_to ("bad-times/long", target) == LINKS_MADE);
	check (lists ("bad-times", LINKS_MADE ? "ends.txt first.txt last.txt long named.txt stops.txt three.txt" : "ends.txt first.txt last.txt named.txt stops.txt three.txt"));
	check (programs_started == programs);

	arc_hide_backend (ARC_BACKEND_RAR, FALSE);
	arc_hide_backend (ARC_BACKEND_7Z, FALSE);
	g_free (target);
	g_free (archive);
}

/* A symlink no drive takes, since its target is longer than any path. */
static void
add_bad_link (struct archive *a,
	      const char     *path)
{
	char *target = g_strnfill (9000, 'x');
	struct archive_entry *e = new_entry (path, AE_IFLNK, 0777, "");

	archive_entry_set_symlink (e, target);
	finish_entry (a, e, NULL);
	g_free (target);
}

/* A hard link to something the archive doesn't have. */
static void
add_lost_hard_link (struct archive *a,
		    const char     *path)
{
	struct archive_entry *e = new_entry (path, AE_IFREG, 0644, "");

	archive_entry_set_hardlink (e, "nowhere.txt");
	finish_entry (a, e, "");
}

static const Answer replace_x[] = {
	{ "x", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
	{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
};

/* What Replace was picked for stays until the entry is whole, a folder too (2026122613041722). */
static void
check_folder_stays_until_whole (void)
{
	char *zip = at ("over-folder.zip");

	check (write_zip (zip, "zip:compression=store", NULL, "x", "IMPORTANT-RECORD"));
	make_dir ("over-folder/x/deep");
	put ("over-folder/x/deep/old.txt", "old");
	check (run_extract (zip, "over-folder", replace_x));
	check (conflicts_asked == 1);
	check (holds ("over-folder/x", "IMPORTANT-RECORD"));
	check (lists ("over-folder", "x"));

	damage (zip, "IMPORTANT");
	make_dir ("under-folder/x/deep");
	put ("under-folder/x/deep/old.txt", "old");
	check (!run_extract (zip, "under-folder", replace_x));
	check (conflicts_asked == 1);
	check (holds ("under-folder/x/deep/old.txt", "old"));
	check (lists ("under-folder", "x"));

	g_free (zip);
}

#ifndef G_OS_WIN32

/* The same for a symlink, over each thing that can be there. Windows makes none. */
static void
check_old_stays_until_linked (void)
{
	static const char *const olds[] = { "file", "folder", "link" };
	char *good = at ("good-link.tar");
	char *bad = at ("bad-link.tar");
	char *old_link = at ("link/x");
	struct archive *a = tar_open (good);
	guint i;

	add_link (a, "x", "elsewhere");
	archive_done (a);
	a = tar_open (bad);
	add_bad_link (a, "x");
	archive_done (a);

	make_dir ("file");
	put ("file/x", "mine");
	make_dir ("folder/x");
	put ("folder/x/in.txt", "mine");
	make_dir ("link");
	check (symlink ("mine", old_link) == 0);

	for (i = 0; i < G_N_ELEMENTS (olds); i++) {
		check (run_extract (bad, olds[i], replace_x));
		check (conflicts_asked == 1);
		check (errors_shown == 0);
		check (warnings_shown == 1);
		check (warned_of ("\nx"));
		check (lists (olds[i], "x"));
	}
	check (holds ("file/x", "mine"));
	check (holds ("folder/x/in.txt", "mine"));
	check (leads_to ("link/x", "mine"));

	for (i = 0; i < G_N_ELEMENTS (olds); i++) {
		char *linked = g_build_filename (olds[i], "x", NULL);

		check (run_extract (good, olds[i], replace_x));
		check (warnings_shown == 0);
		check (leads_to (linked, "elsewhere"));
		check (lists (olds[i], "x"));
		g_free (linked);
	}

	g_free (old_link);
	g_free (bad);
	g_free (good);
}

#endif

/* A link that couldn't be made was left out without a warning (2026122417192689). */
static void
check_links_left_out (void)
{
	static const Answer skip_links[] = { { "bad", ARC_CONFLICT_SKIP, FALSE, FALSE, NULL }, { "lost", ARC_CONFLICT_SKIP, FALSE, FALSE, NULL }, { NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL } };
	static const Answer cancel_at_last[] = { { "last.txt", ARC_CONFLICT_SKIP, FALSE, TRUE, NULL }, { NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL } };
	char *tar = at ("left-out.tar");
	char *big = g_strnfill (40000, 'b');
	struct archive *a = tar_open (tar);
	guint i;

	add_file (a, "first.txt", "first");
	add_bad_link (a, "bad");
	add_lost_hard_link (a, "lost");
	add_file (a, "last.txt", "last");
	archive_done (a);

	make_dir ("left-out");
	check (run_extract (tar, "left-out", NULL));
	check (errors_shown == 0);
	check (warnings_shown == 1);
	check (warned_of ("\nbad\nlost"));
	check (lists ("left-out", "first.txt last.txt"));

#ifndef G_OS_WIN32
	/* One that was skipped isn't news. Windows never asks about a symlink. */
	make_dir ("left-skip");
	put ("left-skip/bad", "mine");
	put ("left-skip/lost", "mine too");
	check (run_extract (tar, "left-skip", skip_links));
	check (conflicts_asked == 2);
	check (warnings_shown == 0);
	check (holds ("left-skip/bad", "mine"));
	check (holds ("left-skip/lost", "mine too"));
#else
	(void) skip_links;
#endif

	make_dir ("left-cancel");
	put ("left-cancel/last.txt", "mine");
	check (!run_extract (tar, "left-cancel", cancel_at_last));
	check (warnings_shown == 0);
	check (errors_shown == 0);

	/* Said with the error when there is one, in one dialog. */
	a = tar_open (tar);
	add_lost_hard_link (a, "lost");
	add_file (a, "big.txt", big);
	archive_done (a);
	truncate_by (tar, 30000);
	make_dir ("left-error");
	check (!run_extract (tar, "left-error", NULL));
	check (errors_shown == 1);
	check (warnings_shown == 0);
	check (last_details != NULL && strstr (last_details, "\nlost") != NULL);

	a = tar_open (tar);
	for (i = 0; i < 12; i++) {
		char *name = g_strdup_printf ("lost%02u", i);

		add_lost_hard_link (a, name);
		g_free (name);
	}
	archive_done (a);
	make_dir ("left-many");
	check (run_extract (tar, "left-many", NULL));
	check (warnings_shown == 1);
	check (warned_of ("\nlost00\n"));
	check (warned_of ("\nlost09\nand 2 more"));
	check (!warned_of ("lost10"));

	g_free (big);
	g_free (tar);
}

#ifndef G_OS_WIN32

/* An archive could hand out setuid, and a mode past the umask (2026122418312860). main sets the umask to 022. */
static void
check_modes_are_trimmed (void)
{
	static const char stand_in[] =
		"#!/bin/sh\n"
		"for a in \"$@\"; do case \"$a\" in -o*) cd \"${a#-o}\" || exit 2 ;; esac; done\n"
		"mkdir d && echo in > d/in.txt && echo run > run.sh && echo own > own.txt || exit 2\n"
		"ln -s own.txt sym && chmod 6777 run.sh && chmod 0600 own.txt && chmod 0666 d/in.txt && chmod 3777 d\n";
	char *tar = at ("modes.tar");
	char *fake = at ("fake7z.sh");
	char *archive = at ("modes.7z");
	struct archive *a = tar_open (tar);

	finish_entry (a, new_entry ("d/", AE_IFDIR, 03777, NULL), NULL);
	finish_entry (a, new_entry ("d/in.txt", AE_IFREG, 0666, "in"), "in");
	finish_entry (a, new_entry ("run.sh", AE_IFREG, 06777, "run"), "run");
	finish_entry (a, new_entry ("own.txt", AE_IFREG, 0600, "own"), "own");
	add_hard_link (a, "run2.sh", "run.sh");
	archive_done (a);

	make_dir ("modes");
	check (run_extract (tar, "modes", NULL));
	check (dir_is ("modes/d", 0755, 0));
	check (dir_is ("modes/d/in.txt", 0644, 0));
	check (dir_is ("modes/run.sh", 0755, 0));
	check (dir_is ("modes/run2.sh", 0755, 0));
	check (dir_is ("modes/own.txt", 0600, 0));

	/* The same from a program, which this script stands in for. */
	check (g_file_set_contents (fake, stand_in, -1, NULL));
	check (g_chmod (fake, 0755) == 0);
	put ("modes.7z", "no archive at all");
	arc_set_extract_program (ARC_BACKEND_7Z, fake);
	arc_hide_backend (ARC_BACKEND_RAR, TRUE);
	make_dir ("modes-staged");
	check (run_extract (archive, "modes-staged", NULL));
	arc_hide_backend (ARC_BACKEND_RAR, FALSE);
	arc_set_extract_program (ARC_BACKEND_7Z, NULL);
	check (dir_is ("modes-staged/d", 0755, 0));
	check (dir_is ("modes-staged/d/in.txt", 0644, 0));
	check (dir_is ("modes-staged/run.sh", 0755, 0));
	check (dir_is ("modes-staged/own.txt", 0600, 0));
	check (leads_to ("modes-staged/sym", "own.txt"));

	g_free (archive);
	g_free (fake);
	g_free (tar);
}

#endif

int
main (G_GNUC_UNUSED int argc,
      G_GNUC_UNUSED char **argv)
{
	GError *error = NULL;
	char *made;

#ifdef G_OS_WIN32
	if (argc > 1 && strcmp (argv[1], "x") == 0) {
		return stand_in_7z (argc, argv);
	}
#endif

	made = test_scratch_dir ("arc-extract-safety-XXXXXX", &error);
	if (made == NULL) {
		g_printerr ("no scratch folder: %s\n", error->message);
		return EXIT_FAILURE;
	}
	root = made;
#ifndef G_OS_WIN32
	/* The feed's writes after the job has closed the pipe. */
	signal (SIGPIPE, SIG_IGN);
	umask (022);
#endif

#ifndef G_OS_WIN32
	check_link_over_made_folder ();
	check_link_over_folder_other_case ();
	check_hard_link_through_replaced_folder ();
#endif
	check_rename_out_of_folder ();
	check_failed_replace_keeps_old ();
	check_damaged_7z ();
	check_staged_replace ();
#ifdef G_OS_WIN32
	check_staged_junction ();
#else
	check_cancel_midway ("dest10", FALSE);
	check_cancel_midway ("dest11", TRUE);
	check_hard_link_to_symlink ();
	check_folder_mode_and_date ();
	check_backslash_in_name ();
#endif
	check_wrong_password_asked_again ();
	check_data_needs_program ();
	check_folder_not_made ();
#ifndef G_OS_WIN32
	check_read_only_folder ();
#endif
	check_hole_at_end ();
	check_no_hole_at_end (archive_write_set_format_xar, "sizes.xar");
	check_no_hole_at_end (archive_write_set_format_warc, "sizes.warc");
#ifndef G_OS_WIN32
	check_cancel_in_a_read ();
#endif
	check_cpio_hard_links ();
#ifndef G_OS_WIN32
	check_cpio_through_replaced_folder ();
#endif
	check_line_that_cannot_run ();
	check_program_error_reads ();
#ifndef G_OS_WIN32
	check_program_says_a_lot ();
#endif
	check_rar_copies ();
	check_rar_links_with_times ();
	check_rar_unreadable_times ();
	check_links_left_out ();
	check_folder_stays_until_whole ();
#ifndef G_OS_WIN32
	check_old_stays_until_linked ();
	check_modes_are_trimmed ();
#endif
#ifndef G_OS_WIN32
	check_staged_read_only_folder ();
#endif

	g_free (last_warning);
	g_free (last_details);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d failed\n", failures);
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
