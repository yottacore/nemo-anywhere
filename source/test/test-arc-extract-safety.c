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

#include "arc-entry.h"
#include "arc-extract.h"
#include "arc-tool.h"
#include "arc-writer.h"
#include <libnemo-private/nemo-link-copy.h>
#include <libnemo-private/nemo-archive-commands.h>
#include <libnemo-private/nemo-archive-host.h>
#include "test-check.h"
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

static const Answer *answers;
static GCancellable *job_cancellable;
static const char *password_given;
static const char * const *password_list;	/* one per ask, ahead of password_given */
static guint passwords_asked;
static guint conflicts_asked;
static guint errors_shown;
static char *last_details;	/* of the last error shown */
static guint renames_used;	/* a bit per script row */
static gboolean removals_fail;
static const char *line_7z;	/* in place of the default one */
static guint programs_started;

static gboolean
host_remove_tree (gpointer      data,
		  GFile        *file,
		  GCancellable *cancellable)
{
	GFileInfo *info;
	gboolean dir;
	gboolean ok;

	(void) data;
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
host_remove_own (gpointer data,
		 GFile   *file)
{
	(void) data;
	return g_file_delete (file, NULL, NULL);
}

static void
host_conflict (gpointer           data,
	       const ArcConflict *question,
	       ArcConflictAnswer *answer)
{
	const Answer *a;

	(void) data;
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
host_password (gpointer    data,
	       const char *name)
{
	(void) data;
	(void) name;
	if (password_list != NULL && password_list[passwords_asked] != NULL) {
		return g_strdup (password_list[passwords_asked++]);
	}
	passwords_asked++;
	return g_strdup (password_given);
}

static void
host_error (gpointer    data,
	    const char *primary,
	    const char *details)
{
	(void) data;
	(void) primary;
	g_free (last_details);
	last_details = g_strdup (details);
	errors_shown++;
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

/* dest is relative to root. */
static gboolean
run_extract_as (const char       *archive,
		const char       *dest,
		const Answer     *script,
		ArcExtractLayout  layout)
{
	ArcHost host;
	ArcSettings settings;
	GList *list = g_list_prepend (NULL, g_file_new_for_path (archive));
	g_autofree char *dest_path = at (dest);
	GFile *dest_file = g_file_new_for_path (dest_path);
	ArcExtract *job;
	gboolean ok;

	host_setup (&host, &settings);

	answers = script;
	conflicts_asked = 0;
	errors_shown = 0;
	g_clear_pointer (&last_details, g_free);
	renames_used = 0;
	job_cancellable = g_cancellable_new ();

	job = arc_extract_new (&host, &settings, list, dest_file, layout, job_cancellable);
	arc_extract_run (job);
	arc_extract_finish (job);
	ok = arc_extract_succeeded (job);
	arc_extract_free (job);

	g_clear_object (&job_cancellable);
	g_list_free_full (list, g_object_unref);
	g_object_unref (dest_file);

	return ok;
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

static void
add_file (struct archive *a,
	  const char     *path,
	  const char     *contents)
{
	struct archive_entry *e = archive_entry_new ();

	archive_entry_set_pathname (e, path);
	archive_entry_set_size (e, (la_int64_t) strlen (contents));
	archive_entry_set_filetype (e, AE_IFREG);
	archive_entry_set_perm (e, 0644);
	archive_write_header (a, e);
	archive_write_data (a, contents, strlen (contents));
	archive_entry_free (e);
}

#ifndef G_OS_WIN32
static void
add_dir (struct archive *a,
	 const char     *path)
{
	struct archive_entry *e = archive_entry_new ();

	archive_entry_set_pathname (e, path);
	archive_entry_set_filetype (e, AE_IFDIR);
	archive_entry_set_perm (e, 0755);
	archive_write_header (a, e);
	archive_entry_free (e);
}

static void
add_link (struct archive *a,
	  const char     *path,
	  const char     *target)
{
	struct archive_entry *e = archive_entry_new ();

	archive_entry_set_pathname (e, path);
	archive_entry_set_filetype (e, AE_IFLNK);
	archive_entry_set_symlink (e, target);
	archive_entry_set_perm (e, 0777);
	archive_write_header (a, e);
	archive_entry_free (e);
}

static void
add_hard_link (struct archive *a,
	       const char     *path,
	       const char     *target)
{
	struct archive_entry *e = archive_entry_new ();

	archive_entry_set_pathname (e, path);
	archive_entry_set_hardlink (e, target);
	archive_entry_set_filetype (e, AE_IFREG);
	archive_entry_set_perm (e, 0644);
	archive_entry_set_size (e, 0);
	archive_write_header (a, e);
	archive_entry_free (e);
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
	static const Answer replace_all[] = {
		{ NULL, ARC_CONFLICT_REPLACE, TRUE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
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
	static const Answer replace_all[] = {
		{ NULL, ARC_CONFLICT_REPLACE, TRUE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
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
	static const Answer replace[] = {
		{ "data.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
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
	ok = run_extract (zip, "dest3", replace);
	check (!ok);
	check (conflicts_asked == 1);
	check (holds ("dest3/data.txt", old));
	check (lists ("dest3", "data.txt"));

	make_dir ("dest4");
	ok = run_extract (zip, "dest4", replace);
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
	ok = run_extract (cut, "dest5", replace);
	check (!ok);
	check (holds ("dest5/data.txt", old));
	check (lists ("dest5", "data.txt"));

	make_dir ("dest6");
	ok = run_extract (cut, "dest6", replace);
	check (!ok);
	check (lists ("dest6", ""));

	/* A wrong password. */
	if (write_zip (locked, "zip:encryption=zipcrypt", "right", "data.txt", text)) {
		make_dir ("dest7");
		put ("dest7/data.txt", old);
		password_given = "wrong";
		run_extract (locked, "dest7", replace);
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
	ok = run_extract (good, "dest9", replace);
	check (ok);
	check (holds ("dest9/data.txt", text));
	check (lists ("dest9", "data.txt"));

	g_free (locked);
	g_free (good);
	g_free (cut);
	g_free (zip);
}

/* Item 24, Code review 20261128: libarchive reports a 7z's bad CRC as a warning, with the damaged data, and that's a failed entry like a zip's. */
static void
check_damaged_7z (void)
{
	static const Answer replace[] = {
		{ "data.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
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
	ok = run_extract (sz, "dest14", replace);
	check (!ok);
	check (errors_shown == 1);
	check (lists ("dest14", ""));
	/* A 7z that isn't a rar is no news. */
	check (last_details != NULL && strstr (last_details, "not RAR archive") == NULL);

	/* Nor when rar is all there is, and then the library's words are left. */
	make_dir ("dest14b");
	arc_hide_backend (ARC_BACKEND_7Z, TRUE);
	programs_started = 0;
	check (!run_extract (sz, "dest14b", replace));
	arc_hide_backend (ARC_BACKEND_7Z, FALSE);
	check (programs_started == 0);
	check (errors_shown == 1);
	check (last_details != NULL && strstr (last_details, "not RAR archive") == NULL);
	check (lists ("dest14b", ""));

	make_dir ("dest15");
	put ("dest15/data.txt", old);
	ok = run_extract (sz, "dest15", replace);
	check (!ok);
	check (holds ("dest15/data.txt", old));
	check (lists ("dest15", "data.txt"));

	/* The same 7z undamaged still comes out. */
	make_dir ("dest16");
	ok = run_extract (good, "dest16", replace);
	check (ok);
	check (errors_shown == 0);
	check (holds ("dest16/data.txt", text));

	g_free (good);
	g_free (sz);
}

#ifndef G_OS_WIN32

/* Feeds a tar through a pipe, so the job can be canceled while an entry is half written. */
typedef struct {
	char   *fifo;
	char   *bytes;
	gsize   len;
	char   *watch_dir;
	gboolean started;
} Feed;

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

static gpointer
feed_thread (gpointer data)
{
	Feed *feed = data;
	FILE *out = fopen (feed->fifo, "wb");
	gsize half = feed->len / 2;
	gint64 until = g_get_monotonic_time () + 20 * G_USEC_PER_SEC;

	if (out == NULL) {
		return NULL;
	}
	setvbuf (out, NULL, _IONBF, 0);
	fwrite (feed->bytes, 1, half, out);

	while (!(feed->started = written_yet (feed)) && g_get_monotonic_time () < until) {
		g_usleep (10 * 1000);
	}
	g_cancellable_cancel (job_cancellable);

	/* The rest, so the job's next write is the one that sees the cancel. */
	fwrite (feed->bytes + half, 1, feed->len - half, out);
	fclose (out);
	return NULL;
}

static void
check_cancel_midway (const char *dest_rel,
		     gboolean    with_old)
{
	static const Answer replace[] = {
		{ "data.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
	const char *old = "the only copy of the old file";
	char *tar = at ("midway.tar");
	Feed feed = { 0 };
	GThread *thread;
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

	job_cancellable = NULL;
	{
		ArcHost host;
		ArcSettings settings;
		GList *list = g_list_prepend (NULL, g_file_new_for_path (feed.fifo));
		GFile *dest_file = g_file_new_for_path (feed.watch_dir);
		ArcExtract *job;

		host_setup (&host, &settings);
		answers = replace;
		errors_shown = 0;
		job_cancellable = g_cancellable_new ();

		thread = g_thread_new ("feed", feed_thread, &feed);
		job = arc_extract_new (&host, &settings, list, dest_file, ARC_EXTRACT_HERE, job_cancellable);
		arc_extract_run (job);
		arc_extract_finish (job);
		check (!arc_extract_succeeded (job));
		arc_extract_free (job);
		g_thread_join (thread);

		/* else the cancel came after a stall, not midway */
		check (feed.started);
		check (g_cancellable_is_cancelled (job_cancellable));
		check (errors_shown == 0);
		g_clear_object (&job_cancellable);
		g_list_free_full (list, g_object_unref);
		g_object_unref (dest_file);
	}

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

static char *
find_seven_zip (void)
{
	static const char *const names[] = { "7z", "7zz", "7za", NULL };
	guint i;

	for (i = 0; names[i] != NULL; i++) {
		char *found = g_find_program_in_path (names[i]);

		if (found != NULL) {
			return found;
		}
	}
	return NULL;
}

/* The staged move from a command's own folder: Replace over an old file still replaces, and leaves nothing of its own behind. libarchive can't read a split 7z, so 7z unpacks it. */
static void
check_staged_replace (void)
{
	static const Answer replace[] = {
		{ "data.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
	char *seven = find_seven_zip ();
	char *src = at ("split-src");
	char *first = at ("split-src/split.7z.001");
	char *contents;
	GRand *rand;
	gsize i;
	gboolean ok;

	if (seven == NULL) {
		g_print ("# no 7z command here, the staged move isn't checked\n");
		g_free (first);
		g_free (src);
		return;
	}

	/* Noise, so stored it still spans 3 volumes. */
	rand = g_rand_new_with_seed (23);
	contents = g_malloc (120 * 1024 + 1);
	for (i = 0; i < 120 * 1024; i++) {
		contents[i] = (char) ('a' + g_rand_int_range (rand, 0, 26));
	}
	contents[120 * 1024] = '\0';
	g_rand_free (rand);

	make_dir ("split-src");
	put ("split-src/data.txt", contents);
	{
		char *argv[] = { seven, (char *) "a", (char *) "-mx0", (char *) "-v50k", (char *) "split.7z", (char *) "data.txt", NULL };
		int status = -1;

		check (g_spawn_sync (src, argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, &status, NULL));
		check (status == 0);
	}

	make_dir ("dest12");
	put ("dest12/data.txt", "the only copy of the old file");
	ok = run_extract (first, "dest12", replace);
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
	struct archive_entry *e = archive_entry_new ();

	archive_entry_set_pathname (e, path);
	archive_entry_set_filetype (e, AE_IFDIR);
	archive_entry_set_perm (e, mode);
	archive_entry_set_mtime (e, mtime, 0);
	archive_write_header (a, e);
	archive_entry_free (e);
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
	int status = -1;
	gboolean ok = g_spawn_sync (cwd, argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, &status, NULL) && status == 0;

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
	static const Answer replace[] = {
		{ "in.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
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
	check (run_extract (locked, again, replace));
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

/* A 7z or rar whose names read fine but whose data the library can't, over a password or a volume that ends partway. A program takes over then. */
static void
check_data_needs_program (void)
{
	char *seven = find_seven_zip ();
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
	static const Answer replace[] = {
		{ "in.txt", ARC_CONFLICT_REPLACE, FALSE, FALSE, NULL },
		{ NULL, ARC_CONFLICT_CANCEL, FALSE, FALSE, NULL },
	};
	char *tar = at ("long-folder.tar");
	char *name = g_strnfill (300, 'n');	/* past what a file system takes */
	char *entry = g_strconcat (name, "/f.txt", NULL);
	char *seven = find_seven_zip ();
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
		check (!run_extract (locked, "not-moved", replace));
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

/* Canceled between 2 entries, with part of the next header still to come, so a read is what finds out. */
static gpointer
feed_header_thread (gpointer data)
{
	Feed *feed = data;
	FILE *out = fopen (feed->fifo, "wb");
	const gsize first = 512 + 4096;
	gint64 until = g_get_monotonic_time () + 20 * G_USEC_PER_SEC;

	if (out == NULL) {
		return NULL;
	}
	setvbuf (out, NULL, _IONBF, 0);
	fwrite (feed->bytes, 1, first, out);
	while (!(feed->started = written_yet (feed)) && g_get_monotonic_time () < until) {
		g_usleep (10 * 1000);
	}
	/* Long enough for the job to get back to waiting. */
	g_usleep (200 * 1000);
	g_cancellable_cancel (job_cancellable);
	fwrite (feed->bytes + first, 1, 100, out);
	fclose (out);
	return NULL;
}

static void
check_cancel_in_a_read (void)
{
	char *tar = at ("in-a-read.tar");
	char *text = g_strnfill (4096, 'z');
	Feed feed = { 0 };
	ArcHost host;
	ArcSettings settings;
	GList *list;
	GFile *dest_file;
	GThread *thread;
	ArcExtract *job;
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

	host_setup (&host, &settings);
	answers = NULL;
	errors_shown = 0;
	job_cancellable = g_cancellable_new ();
	list = g_list_prepend (NULL, g_file_new_for_path (feed.fifo));
	dest_file = g_file_new_for_path (feed.watch_dir);

	thread = g_thread_new ("feed", feed_header_thread, &feed);
	job = arc_extract_new (&host, &settings, list, dest_file, ARC_EXTRACT_HERE, job_cancellable);
	arc_extract_run (job);
	arc_extract_finish (job);
	check (!arc_extract_succeeded (job));
	arc_extract_free (job);
	g_thread_join (thread);

	check (feed.started);
	check (errors_shown == 0);

	g_clear_object (&job_cancellable);
	g_list_free_full (list, g_object_unref);
	g_object_unref (dest_file);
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
	struct archive_entry *e = archive_entry_new ();

	archive_entry_set_pathname (e, path);
	archive_entry_set_size (e, (la_int64_t) strlen (contents));
	archive_entry_set_filetype (e, AE_IFREG);
	archive_entry_set_perm (e, 0644);
	archive_entry_set_mtime (e, 1000000000, 0);
	archive_entry_set_nlink (e, 3);
	archive_entry_set_dev (e, 1);
	archive_entry_set_ino (e, 42);
	check (archive_write_header (a, e) == ARCHIVE_OK);
	archive_write_data (a, contents, strlen (contents));
	archive_entry_free (e);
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
	char *seven = find_seven_zip ();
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

int
main (int    argc,
      char **argv)
{
	GError *error = NULL;
	char *made;

#ifdef G_OS_WIN32
	if (argc > 1 && strcmp (argv[1], "x") == 0) {
		return stand_in_7z (argc, argv);
	}
#else
	(void) argc;
	(void) argv;
#endif

	made = test_scratch_dir ("arc-extract-safety-XXXXXX", &error);
	if (made == NULL) {
		g_printerr ("no scratch folder: %s\n", error->message);
		return 77;
	}
	root = made;
#ifndef G_OS_WIN32
	/* The feed's writes after the job has closed the pipe. */
	signal (SIGPIPE, SIG_IGN);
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

	g_free (last_details);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d failed\n", failures);
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
