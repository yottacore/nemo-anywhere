/* Compress with the options crossed, for every format this box can write.
 * Every option a format offers is paired with every other at least once.
 * The ones that decide whether the originals may be deleted - delete itself,
 * one archive or one per item, splitting, the password, and hidden names - are
 * crossed in full on top of that.
 *
 * Each run is read back: what went in and in what form, that a password
 * keeps the contents or the names out, that a split made volumes, and that
 * the originals went only where the archive checked out, with a warning
 * where they were kept.
 *
 * The link choices and the 2 filesystem options are crossed too. Made-up
 * mounts put sub on a nested filesystem and the linked folder on another
 * one. Every writer goes by them, so on Windows a rar row can follow
 * symlinks while it keeps junctions.
 *
 * After the crossed rows, per format: a link that leads nowhere, each link
 * choice in the library's formats, and names with * or ? that 7z or rar
 * could read as patterns. Last, some of those again with the 7-Zip and rar
 * lines edited in the settings.
 */

#include "test.h"

#include <libnemo-private/nemo-archive.h>
#include <libnemo-private/nemo-archive-commands.h>
#include <libnemo-private/nemo-config.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-link-copy.h>
#include <libnemo-private/nemo-progress-info-manager.h>
#include <libnemo-private/nemo-trash-win32.h>

#include <archive.h>
#include <archive_entry.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>

#include "test-archive-tools.h"
#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"

/* Times how slow the box is. One xz case at the top level takes half a minute on an emulated arm64 box with nothing beside it. */
#define JOB_TIMEOUT_SECONDS 60
#define SPLIT_BYTES         65536
#define PASSWORD            "secret"

typedef enum {
	P_LEVEL,
	P_PASSWORD,
	P_NAMES,
	P_SPLIT,
	P_SOLID,
	P_DEDUPE,
	P_SYMLINKS,
	P_RECOVERY,
	P_LOCK,
	P_NESTED,
	P_OTHER,
	P_JUNCTIONS,
	P_DELETE,
	P_EACH,
	N_PARAMS
} Param;

#define MAX_VALUES 3

static const char * const param_names[N_PARAMS] = {
	"level", "password", "names", "split", "solid", "dedupe", "symlinks",
	"recovery", "lock", "nested", "other", "junctions", "delete", "each"
};

/* Store is last, so a format that can't store has the first 2. */
static const ArcLinkChoice link_choices[MAX_VALUES] = {
	ARC_LINK_IGNORE, ARC_LINK_FOLLOW, ARC_LINK_STORE_SYMLINK
};

/* rar keeps a junction a junction, the library as a symlink. */
static ArcLinkChoice
junction_choice (NemoArchiveFormat format, int value)
{
	if (value == 2) {
		return format == NEMO_ARCHIVE_FORMAT_RAR ? ARC_LINK_STORE_JUNCTION : ARC_LINK_STORE_SYMLINK;
	}
	return link_choices[value];
}

static const int levels[MAX_VALUES] = {
	NEMO_ARCHIVE_LEVEL_STORE, NEMO_ARCHIVE_LEVEL_DEFAULT, NEMO_ARCHIVE_LEVEL_MAX
};

typedef struct {
	int v[N_PARAMS];
} Row;

static gboolean job_succeeded;
static guint runs;	/* jobs started */
static gboolean with_links;
static gboolean with_junctions;

/* Where the made-up mounts are: the scratch folder in a pool, the linked
   folder on a disk of its own, and in a crossed row its sub nested in the
   pool. Windows has no nested kind, so there sub is a volume of its own. */
static char *mount_scratch;
static char *mount_linked;
static char *mount_sub;

/* What every job here is run from, and the folder the links in a selection lead to. */
static GtkWidget *window;
static NemoProgressInfoManager *manager;
static char *outside;
static GHashTable *contents;	/* archive path -> GBytes, what's in each file */

static void
archive_done (G_GNUC_UNUSED GFile *result, gboolean success, G_GNUC_UNUSED gpointer data)
{
	job_succeeded = success;
	gtk_main_quit ();
}

/* How many values each option takes for this format. One means it isn't
   offered, and it stays off. */
static void
value_counts (NemoArchiveFormat format, int counts[N_PARAMS])
{
	NemoArchiveCaps caps = nemo_archive_format_caps (format);

	counts[P_LEVEL] = (caps & NEMO_ARCHIVE_CAP_LEVEL) ? 3 : 1;
	counts[P_PASSWORD] = (caps & NEMO_ARCHIVE_CAP_PASSWORD) ? 2 : 1;
	counts[P_NAMES] = (caps & NEMO_ARCHIVE_CAP_ENCRYPT_NAMES) ? 2 : 1;
	counts[P_SPLIT] = (caps & NEMO_ARCHIVE_CAP_SPLIT) ? 2 : 1;
	counts[P_SOLID] = (caps & NEMO_ARCHIVE_CAP_SOLID) ? 2 : 1;
	counts[P_DEDUPE] = (caps & NEMO_ARCHIVE_CAP_DEDUPE) ? 2 : 1;
	counts[P_SYMLINKS] = !with_links ? 1 : (caps & NEMO_ARCHIVE_CAP_STORE_LINKS) ? 3 : 2;
	counts[P_RECOVERY] = (caps & NEMO_ARCHIVE_CAP_RECOVERY) ? 2 : 1;
	counts[P_LOCK] = (caps & NEMO_ARCHIVE_CAP_LOCK) ? 2 : 1;
#ifdef G_OS_WIN32
	counts[P_NESTED] = 1;
#else
	counts[P_NESTED] = 2;
#endif
	counts[P_OTHER] = 2;
	counts[P_JUNCTIONS] = !with_junctions ? 1
		: (nemo_archive_format_link_stores (format) &
		   (ARC_STORES_JUNCTIONS | ARC_STORES_JUNCTIONS_AS_SYMLINKS)) ? 3 : 2;
	counts[P_DELETE] = 2;
	counts[P_EACH] = 2;
}

/* Greedy all-pairs: each new row starts from a pair nothing has covered yet
   and fills the rest with whatever covers the most new pairs. Small and the
   same every run. */
static GArray *
pairwise_rows (const int counts[N_PARAMS])
{
	static gboolean covered[N_PARAMS][MAX_VALUES][N_PARAMS][MAX_VALUES];
	GArray *rows = g_array_new (FALSE, TRUE, sizeof (Row));
	int i, a, j, b;

	memset (covered, 0, sizeof covered);
	for (i = 0; i < N_PARAMS; i++) {
		for (a = counts[i]; a < MAX_VALUES; a++) {
			for (j = 0; j < N_PARAMS; j++) {
				for (b = 0; b < MAX_VALUES; b++) {
					covered[i][a][j][b] = covered[j][b][i][a] = TRUE;
				}
			}
		}
	}

	for (;;) {
		Row row;
		gboolean set[N_PARAMS] = { FALSE };
		gboolean found = FALSE;

		for (i = 0; i < N_PARAMS && !found; i++) {
			for (j = i + 1; j < N_PARAMS && !found; j++) {
				for (a = 0; a < counts[i] && !found; a++) {
					for (b = 0; b < counts[j] && !found; b++) {
						if (!covered[i][a][j][b]) {
							row.v[i] = a;
							row.v[j] = b;
							set[i] = set[j] = TRUE;
							found = TRUE;
						}
					}
				}
			}
		}
		if (!found) {
			break;
		}

		for (i = 0; i < N_PARAMS; i++) {
			int best = 0, best_gain = -1;

			if (set[i]) {
				continue;
			}
			for (a = 0; a < counts[i]; a++) {
				int gain = 0;

				for (j = 0; j < N_PARAMS; j++) {
					if (set[j] && !covered[i][a][j][row.v[j]]) {
						gain++;
					}
				}
				if (gain > best_gain) {
					best = a;
					best_gain = gain;
				}
			}
			row.v[i] = best;
			set[i] = TRUE;
		}

		for (i = 0; i < N_PARAMS; i++) {
			for (j = 0; j < N_PARAMS; j++) {
				covered[i][row.v[i]][j][row.v[j]] = TRUE;
			}
		}
		g_array_append_val (rows, row);
	}

	return rows;
}

static gboolean
has_row (GArray *rows, const Row *row)
{
	guint i;

	for (i = 0; i < rows->len; i++) {
		if (memcmp (&g_array_index (rows, Row, i), row, sizeof (Row)) == 0) {
			return TRUE;
		}
	}
	return FALSE;
}

/* The pairs, then every mix of the options that decide the delete, each
   filled out from a pair row in turn. */
static GArray *
plan_rows (const int counts[N_PARAMS])
{
	static const Param full[] = { P_DELETE, P_EACH, P_SPLIT, P_PASSWORD, P_NAMES };
	GArray *pairs = pairwise_rows (counts);
	GArray *rows = g_array_new (FALSE, TRUE, sizeof (Row));
	int cells = 1;
	int cell;
	guint k;

	for (k = 0; k < pairs->len; k++) {
		g_array_append_val (rows, g_array_index (pairs, Row, k));
	}

	for (k = 0; k < G_N_ELEMENTS (full); k++) {
		cells *= counts[full[k]];
	}
	for (cell = 0; cell < cells; cell++) {
		Row row = g_array_index (pairs, Row, cell % pairs->len);
		int rest = cell;

		for (k = 0; k < G_N_ELEMENTS (full); k++) {
			row.v[full[k]] = rest % counts[full[k]];
			rest /= counts[full[k]];
		}
		if (!has_row (rows, &row)) {
			g_array_append_val (rows, row);
		}
	}

	g_array_free (pairs, TRUE);
	return rows;
}

static void
options_from_row (NemoArchiveFormat format, const Row *row, NemoArchiveOptions *options)
{
	nemo_archive_options_init (options);
	options->format = format;
	options->level = levels[row->v[P_LEVEL]];
	options->password = row->v[P_PASSWORD] ? g_strdup (PASSWORD) : NULL;
	options->encrypt_names = row->v[P_NAMES];
	options->split_size = row->v[P_SPLIT] ? SPLIT_BYTES : 0;
	options->solid = row->v[P_SOLID];
	options->dedupe = row->v[P_DEDUPE];
	options->links.symlinks = link_choices[row->v[P_SYMLINKS]];
	if (with_junctions) {
		arc_link_options_set_junctions (&options->links, junction_choice (format, row->v[P_JUNCTIONS]));
	}
	options->links.follow_nested = row->v[P_NESTED];
	options->links.follow_other = row->v[P_OTHER];
	options->recovery_record = row->v[P_RECOVERY];
	options->lock = row->v[P_LOCK];
	options->delete_sources = row->v[P_DELETE];
}

static void
write_bytes (const char *dir, const char *name, const char *bytes, gsize length)
{
	char *path = g_build_filename (dir, name, NULL);

	check (g_file_set_contents (path, bytes, (gssize) length, NULL));
	g_free (path);
}

static const char * const item_names[] = {
	"a.txt", "sub", "twin1.bin", "twin2.bin", "big.bin", "file-link", "dir-link", "jlink", NULL
};

static void
know (const char *name, const char *bytes, gsize length)
{
	g_hash_table_insert (contents, (gpointer) name, g_bytes_new (bytes, length));
}

/* The twins are over rar's 64 KiB floor for storing a copy once. The noise is random so no format can squeeze it below a volume, and the same bytes every run. */
static void
make_contents (void)
{
	char *twin = test_noise (80 * 1024, 7);
	char *big = test_noise (200 * 1024, 11);

	contents = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, (GDestroyNotify) g_bytes_unref);
	know ("a.txt", "alpha", 5);
	know ("sub/b.txt", "bravo", 5);
	know ("twin1.bin", twin, 80 * 1024);
	know ("twin2.bin", twin, 80 * 1024);
	know ("big.bin", big, 200 * 1024);
	know ("file-link", "target", 6);
	know ("dir-link/c.txt", "charlie", 7);
	know ("jlink/d.txt", "delta", 5);
	g_free (big);
	g_free (twin);
}

/* The known contents of name, in dir under its last part. */
static void
write_known (const char *dir, const char *name)
{
	GBytes *known = g_hash_table_lookup (contents, name);
	char *base = g_path_get_basename (name);

	write_bytes (dir, base, g_bytes_get_data (known, NULL), g_bytes_get_size (known));
	g_free (base);
}

static GList *
make_items (const char *items)
{
	char *sub = g_build_filename (items, "sub", NULL);
	GList *sources = NULL;
	int i;

	g_mkdir_with_parents (sub, 0700);
	write_known (items, "a.txt");
	write_known (sub, "sub/b.txt");
	write_known (items, "twin1.bin");
	write_known (items, "twin2.bin");
	write_known (items, "big.bin");

	if (with_links) {
		/* Relative, so a long temp folder makes no long target. rar keeps
		   a target in the entry's header, and libarchive 3.8.9 and older
		   misreads one of 128 bytes or more, see check_long_target. */
		char *target = g_build_filename ("..", "..", "outside", "target.txt", NULL);
		char *linked = g_build_filename ("..", "..", "outside", "linked", NULL);
		char *file_link = g_build_filename (items, "file-link", NULL);
		char *dir_link = g_build_filename (items, "dir-link", NULL);

		check (nemo_link_create (target, file_link, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
		check (nemo_link_create (linked, dir_link, NULL, NEMO_LINK_DIR_SYMLINK, NULL));
		g_free (dir_link);
		g_free (file_link);
		g_free (linked);
		g_free (target);
	}
	if (with_junctions) {
		char *jdir = g_build_filename (outside, "jdir", NULL);
		char *jlink = g_build_filename (items, "jlink", NULL);

		check (nemo_link_create (jdir, jlink, NULL, NEMO_LINK_JUNCTION, NULL));
		g_free (jlink);
		g_free (jdir);
	}

	for (i = 0; item_names[i] != NULL; i++) {
		char *path = g_build_filename (items, item_names[i], NULL);

		if (g_file_test (path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK)) {
			sources = g_list_append (sources, g_file_new_for_path (path));
		}
		g_free (path);
	}

	g_free (sub);
	return sources;
}

/* What the writer does with the options. */
typedef struct {
	gboolean      library;
	gboolean      keeps;	/* the writer can keep links at all */
	gboolean      split;
	ArcLinkChoice symlinks;
	ArcLinkChoice junctions;
	gboolean      nested;
	gboolean      other;
	/* libarchive reads a 7z link's target from its data, so where that's
	   locked by a password the listing ends at the first link, and the
	   delete check can't see the rest. */
	gboolean      links_unlisted;
	/* rar kept jlink, and libarchive can't list it, see check_long_target. */
	gboolean      jlink_unlisted;

	/* The rest is for one row, see expect_row. */
	gboolean      each;		/* one archive per item */
	gboolean      walk_whole;	/* every item goes in and checks out */
	gboolean      lost;		/* a split set leaves links out */
	gboolean      hidden_names;
	gboolean      locked_data;	/* no reader but its own program gets at it */
	gboolean      verifiable;	/* the job can check it, so the originals may go */
} Rules;

/* libarchive 3.8.9 and older reads a rar link's target length as one byte,
   so it lists nothing from a target of 128 bytes on. Fixed upstream after
   3.8.9. */
static gboolean
long_targets_unlisted (void)
{
	return archive_version_number () < 3008010;
}

static void
rules_for (NemoArchiveFormat format, NemoArchiveBackend backend,
	   const NemoArchiveOptions *options, Rules *rules)
{
	guint stores = nemo_archive_backend_link_stores (format, backend);

	rules->library = backend == NEMO_ARCHIVE_BACKEND_LIBARCHIVE;
	rules->keeps = (nemo_archive_backend_caps (format, backend) & NEMO_ARCHIVE_CAP_STORE_LINKS) != 0;
	rules->split = options->split_size > 0;
	rules->symlinks = arc_link_options_symlinks (&options->links, stores);
	rules->junctions = arc_link_options_junctions (&options->links, stores);
	rules->nested = options->links.follow_nested;
	rules->other = options->links.follow_other;
	rules->links_unlisted = format == NEMO_ARCHIVE_FORMAT_7Z && options->password != NULL &&
				rules->symlinks == ARC_LINK_STORE_SYMLINK;
	rules->jlink_unlisted = FALSE;
}

static gboolean
sub_goes_in (const Rules *rules)
{
#ifdef G_OS_WIN32
	return rules->other;
#else
	return rules->nested;
#endif
}

static gboolean
in_archive (const char *only, const char *item)
{
	return only == NULL || strcmp (only, item) == 0;
}

/* 7z and rar keep links all or none, so links kept beside links followed take
   a run of their own first, which a split set can't be added to. There the
   kept ones are left out. only is the one item in the archive, or NULL. */
static gboolean
links_lost (const Rules *rules, const char *only)
{
	gboolean stored, followed;

	if (rules->library || !rules->split) {
		return FALSE;
	}
	stored = with_links && rules->symlinks == ARC_LINK_STORE_SYMLINK &&
		 (in_archive (only, "file-link") || in_archive (only, "dir-link"));
	stored = stored || (with_junctions && in_archive (only, "jlink") &&
			    (rules->junctions == ARC_LINK_STORE_SYMLINK ||
			     rules->junctions == ARC_LINK_STORE_JUNCTION));
	followed = with_links && rules->symlinks == ARC_LINK_FOLLOW &&
		   (in_archive (only, "file-link") || (in_archive (only, "dir-link") && rules->other));
	followed = followed || (with_junctions && in_archive (only, "jlink") &&
				rules->junctions == ARC_LINK_FOLLOW);
	return stored && followed;
}

/* Whether all of a selected item goes in and checks out, so it may be
   deleted. each is one archive per item. */
static gboolean
item_whole (const Rules *rules, const char *item, gboolean each)
{
	gboolean lost = links_lost (rules, each ? item : NULL);

	if (strcmp (item, "sub") == 0) {
		return sub_goes_in (rules);
	}
	if (strcmp (item, "file-link") == 0) {
		return rules->symlinks == ARC_LINK_FOLLOW ||
		       (rules->symlinks == ARC_LINK_STORE_SYMLINK && !rules->links_unlisted && !lost);
	}
	if (strcmp (item, "dir-link") == 0) {
		return (rules->symlinks == ARC_LINK_STORE_SYMLINK && !rules->links_unlisted && !lost) ||
		       (rules->symlinks == ARC_LINK_FOLLOW && rules->other);
	}
	if (strcmp (item, "jlink") == 0) {
		return rules->junctions == ARC_LINK_FOLLOW ||
		       (rules->junctions != ARC_LINK_IGNORE && !lost && !rules->jlink_unlisted);
	}
	return TRUE;
}

/* Every file and link a reader should find, and whether each is a link.
   Folders are left out, since some writers store them and some don't, and
   libarchive reads a junction rar kept as an empty folder. */
static GHashTable *
expected_entries (const Rules *rules, const char *only)
{
	GHashTable *want = g_hash_table_new (g_str_hash, g_str_equal);
	gboolean lost = links_lost (rules, only);
	gboolean stored = rules->symlinks == ARC_LINK_STORE_SYMLINK;
	gboolean follow = rules->symlinks == ARC_LINK_FOLLOW;

#define WANT(item, name, is_link) \
	if (only == NULL || g_strcmp0 (only, item) == 0) \
		g_hash_table_insert (want, (gpointer) (name), GINT_TO_POINTER (is_link))

	WANT ("a.txt", "a.txt", FALSE);
	if (sub_goes_in (rules)) {
		WANT ("sub", "sub/b.txt", FALSE);
	}
	WANT ("twin1.bin", "twin1.bin", FALSE);
	WANT ("twin2.bin", "twin2.bin", FALSE);
	WANT ("big.bin", "big.bin", FALSE);
	if (with_links) {
		if (stored && !lost) {
			WANT ("file-link", "file-link", TRUE);
			WANT ("dir-link", "dir-link", TRUE);
		} else if (follow) {
			WANT ("file-link", "file-link", FALSE);
			/* The linked folder is on another filesystem. */
			if (rules->other) {
				WANT ("dir-link", "dir-link/c.txt", FALSE);
			}
		}
	}
	if (with_junctions) {
		if (rules->junctions == ARC_LINK_STORE_SYMLINK && !lost) {
			WANT ("jlink", "jlink", TRUE);
		} else if (rules->junctions == ARC_LINK_FOLLOW) {
			WANT ("jlink", "jlink/d.txt", FALSE);
		}
	}
#undef WANT

	return want;
}

typedef enum {
	READ_OK,
	READ_NO_NAMES,		/* not even the list could be read */
	READ_NO_DATA		/* the list, but not what is in the files */
} ReadResult;

/* Reads the archive back with no password. Entries that aren't folders go
   into found, as link or not. */
static ReadResult
read_back (const char *path, GHashTable *found)
{
	struct archive *a = archive_read_new ();
	struct archive_entry *entry;
	ReadResult result = READ_OK;
	gboolean any = FALSE;
	int status;

	archive_read_support_format_all (a);
	archive_read_support_filter_all (a);

	if (archive_read_open_filename (a, path, 16384) != ARCHIVE_OK) {
		archive_read_free (a);
		return READ_NO_NAMES;
	}

	/* libarchive 3.8 can't decrypt a 7z, and returns FAILED for the header
	   after an entry whose data it couldn't read. The rest is still there
	   to list, so only FATAL ends the walk early. */
	while ((status = archive_read_next_header (a, &entry)) != ARCHIVE_EOF &&
	       status != ARCHIVE_FATAL) {
		char *name;
		gsize length;
		char buffer[8192];
		la_ssize_t got;

		any = TRUE;
		if (archive_entry_filetype (entry) == AE_IFDIR) {
			continue;
		}

		/* The plain name is in the locale's code page, which on Windows
		   isn't UTF-8. */
		name = g_strdup (archive_entry_pathname_utf8 (entry) != NULL
				 ? archive_entry_pathname_utf8 (entry)
				 : archive_entry_pathname (entry));
		check (name != NULL);
		if (name == NULL) {
			continue;
		}
		length = strlen (name);
		if (length > 0 && name[length - 1] == '/') {
			name[length - 1] = '\0';
		}
		g_hash_table_insert (found, name,
				     GINT_TO_POINTER (archive_entry_filetype (entry) == AE_IFLNK));

		/* A stored entry under a password comes back from some readers
		   as its scrambled bytes with no error, so every file is checked
		   against what's in it. */
		if (archive_entry_filetype (entry) == AE_IFREG && archive_entry_size (entry) > 0 &&
		    archive_entry_hardlink (entry) == NULL) {
			GBytes *known = g_hash_table_lookup (contents, name);
			GByteArray *read = g_byte_array_new ();

			while ((got = archive_read_data (a, buffer, sizeof buffer)) > 0) {
				g_byte_array_append (read, (const guint8 *) buffer, (guint) got);
			}
			if (got < 0 || known == NULL ||
			    g_bytes_get_size (known) != read->len ||
			    memcmp (g_bytes_get_data (known, NULL), read->data, read->len) != 0) {
				result = READ_NO_DATA;
			}
			g_byte_array_unref (read);
		}
	}

	if (status != ARCHIVE_EOF && !any) {
		result = READ_NO_NAMES;
	}

	archive_read_free (a);
	return result;
}

/* Whether anything wanted is a file with something in it, which a password
   would lock. A link has nothing to lock. */
static gboolean
holds_data (GHashTable *want)
{
	GHashTableIter iter;
	gpointer key, value;

	g_hash_table_iter_init (&iter, want);
	while (g_hash_table_iter_next (&iter, &key, &value)) {
		if (!GPOINTER_TO_INT (value)) {
			return TRUE;
		}
	}
	return FALSE;
}

static gboolean
same_entries (GHashTable *want, GHashTable *found)
{
	GHashTableIter iter;
	gpointer key, value;

	if (g_hash_table_size (want) != g_hash_table_size (found)) {
		return FALSE;
	}
	g_hash_table_iter_init (&iter, want);
	while (g_hash_table_iter_next (&iter, &key, &value)) {
		gpointer seen;

		if (!g_hash_table_lookup_extended (found, key, NULL, &seen) || seen != value) {
			return FALSE;
		}
	}
	return TRUE;
}

static void
dump_entries (const char *label, GHashTable *entries)
{
	GHashTableIter iter;
	gpointer key, value;

	g_printerr ("  %s:", label);
	g_hash_table_iter_init (&iter, entries);
	while (g_hash_table_iter_next (&iter, &key, &value)) {
		g_printerr (" %s%s", (char *) key, GPOINTER_TO_INT (value) ? "@" : "");
	}
	g_printerr ("\n");
}

static int questions_answered;

/* A job waiting on a question has it up modal, in a loop of its own, so this
   runs from a timeout. The only one expected is the trash asking to go
   ahead, answered yes with the last button. */
static gboolean
answer_questions (G_GNUC_UNUSED gpointer data)
{
	GList *windows = gtk_window_list_toplevels ();
	GList *l;

	for (l = windows; l != NULL; l = l->next) {
		GtkWidget *area;
		GList *buttons;
		char *text = NULL;

		if (!GTK_IS_MESSAGE_DIALOG (l->data) || !gtk_widget_get_mapped (l->data) ||
		    !gtk_window_get_modal (GTK_WINDOW (l->data))) {
			continue;
		}

		g_object_get (l->data, "text", &text, NULL);
		if (text == NULL || !g_str_has_prefix (text, "Are you sure you want to move")) {
			g_printerr ("FAIL: not expecting \"%s\"\n", text != NULL ? text : "");
			failures++;
		}
		g_free (text);

		area = gtk_dialog_get_action_area (GTK_DIALOG (l->data));
		buttons = gtk_container_get_children (GTK_CONTAINER (area));
		if (buttons != NULL) {
			gtk_button_clicked (GTK_BUTTON (g_list_last (buttons)->data));
		}
		g_list_free (buttons);
		questions_answered++;
	}
	g_list_free (windows);

	return G_SOURCE_CONTINUE;
}

/* Runs the main loop until every job has said it finished, so a delete
   started from the archive job is over before anything is looked at.
   Returns how many times the trash asked. */
static int
wait_for_jobs (void)
{
	guint limit = (guint) (JOB_TIMEOUT_SECONDS * test_slowness ());
	gint64 give_up_at = g_get_monotonic_time () + (gint64) limit * G_USEC_PER_SEC;
	guint answer_id = g_timeout_add (20, answer_questions, NULL);

	questions_answered = 0;
	while (nemo_progress_info_manager_get_all_infos (manager) != NULL) {
		if (g_get_monotonic_time () > give_up_at) {
			g_printerr ("FAIL: a job did not finish within %u seconds\n", limit);
			failures++;
			break;
		}
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (2000);
		}
	}
	g_source_remove (answer_id);

	return questions_answered;
}

/* What a job put up: how many of each message, how many times the trash asked, and the text of them all, for when a check fails. */
typedef struct {
	int      warnings;
	int      errors;
	int      asked;
	GString *text;
} Told;

static void
told_clear (Told *told)
{
	if (told->text != NULL) {
		g_string_free (told->text, TRUE);
		told->text = NULL;
	}
}

static gboolean
told_says (const Told *told, const char *words)
{
	return strstr (told->text->str, words) != NULL;
}

/* The message dialogs the job left up, closed as they are read. */
static void
take_dialogs (Told *told)
{
	GList *windows = gtk_window_list_toplevels ();
	GList *l;

	for (l = windows; l != NULL; l = l->next) {
		GtkMessageType type;

		if (!GTK_IS_MESSAGE_DIALOG (l->data)) {
			continue;
		}
		{
			char *text = NULL, *secondary = NULL;

			g_object_get (l->data, "message-type", &type, "text", &text,
				      "secondary-text", &secondary, NULL);
			g_string_append_printf (told->text, "  said: %s / %s\n", text, secondary);
			g_free (secondary);
			g_free (text);
		}
		if (type == GTK_MESSAGE_WARNING) {
			told->warnings++;
		} else if (type == GTK_MESSAGE_ERROR) {
			told->errors++;
		}
		gtk_widget_destroy (GTK_WIDGET (l->data));
	}
	g_list_free (windows);
}

/* Compresses sources and waits until all of it is over. dest_path is the archive, or with each the folder one per item goes in. told is what it put up, cleared first. Returns whether the job said it succeeded. */
static gboolean
run_job (GList *sources, const char *dest_path, const NemoArchiveOptions *options, gboolean each, Told *told)
{
	GFile *dest = g_file_new_for_path (dest_path);

	runs++;
	told_clear (told);
	*told = (Told) { .text = g_string_new (NULL) };
	job_succeeded = FALSE;
	if (each) {
		nemo_archive_create_each (sources, dest, options, GTK_WINDOW (window), archive_done, NULL);
	} else {
		nemo_archive_create (sources, dest, options, GTK_WINDOW (window), archive_done, NULL);
	}
	g_object_unref (dest);

	test_main_until (JOB_TIMEOUT_SECONDS, "compressing");
	told->asked = wait_for_jobs ();
	take_dialogs (told);

	return job_succeeded;
}

static gboolean
exists (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);
	gboolean there = g_file_test (path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK);

	g_free (path);
	return there;
}

/* What rar itself finds in an archive the library listed short, so a miss
   says which of the 2 is wrong (2026101913111713). */
static void
rar_lists (const char *archive_path, const char *password)
{
	char *rar = g_find_program_in_path ("rar");
	char *pass = g_strconcat ("-p", password != NULL ? password : "-", NULL);
	const char *argv[] = { rar, "lb", pass, "--", archive_path, NULL };
	char *out = NULL;
	int status = -1;

	if (rar != NULL &&
	    g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL,
			  &out, NULL, &status, NULL)) {
		g_strdelimit (out, "\n", ' ');
		g_printerr ("  rar lists (status %d): %s\n", status, out);
	}
	g_free (out);
	g_free (pass);
	g_free (rar);
}

static void
describe (NemoArchiveFormat format, const Row *row)
{
	int i;

	g_printerr ("  with %s:", nemo_archive_format_id (format));
	for (i = 0; i < N_PARAMS; i++) {
		g_printerr (" %s=%d", param_names[i], row->v[i]);
	}
	g_printerr ("\n");
}

/* What should come out of a row, worked out the way the dialog's promise reads: each link by its choice where the writer can, what's on a filesystem not followed left out, and a delete only where the archive checks out. */
static void
expect_row (NemoArchiveFormat format, NemoArchiveBackend backend, const NemoArchiveOptions *options, gboolean each, GList *sources, Rules *rules)
{
	GList *l;

	rules_for (format, backend, options, rules);
	rules->each = each;
	rules->links_unlisted = rules->links_unlisted && with_links;
	if (with_junctions && format == NEMO_ARCHIVE_FORMAT_RAR &&
	    (rules->junctions == ARC_LINK_STORE_JUNCTION || rules->junctions == ARC_LINK_STORE_SYMLINK)) {
		char *jdir = g_build_filename (outside, "jdir", NULL);

		/* rar keeps a junction's target as \??\C:\... */
		rules->jlink_unlisted = long_targets_unlisted () && strlen (jdir) + 4 >= 128;
		g_free (jdir);
	}
	rules->walk_whole = TRUE;
	rules->lost = !each && links_lost (rules, NULL);
	for (l = sources; l != NULL; l = l->next) {
		char *item = g_file_get_basename (G_FILE (l->data));

		rules->walk_whole = rules->walk_whole && item_whole (rules, item, each);
		rules->lost = rules->lost || (each && links_lost (rules, item));
		g_free (item);
	}
	rules->hidden_names = options->password != NULL && options->encrypt_names;
	/* The job reads each archive's data. The library can't unlock a 7z's or a rar's, and the dialog grays the box for those up front. */
	rules->locked_data = options->password != NULL && (format == NEMO_ARCHIVE_FORMAT_7Z || format == NEMO_ARCHIVE_FORMAT_RAR);
	rules->verifiable = !options->split_size && !rules->hidden_names && !rules->locked_data;
}

/* One archive in out, against what should be in it. only is the one item it was made from, or NULL. */
static void
check_archive (const char *out, const char *archive_name, const char *only, NemoArchiveBackend backend, const NemoArchiveOptions *options, const Rules *rules)
{
	char *path = g_build_filename (out, archive_name, NULL);
	GHashTable *want = expected_entries (rules, only);
	GHashTable *found = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	ReadResult result = read_back (path, found);

	if (g_hash_table_size (want) == 0) {
		/* A link or a mounted folder alone, left out: nothing went in, and the archive may or may not have been written. */
	} else if (rules->hidden_names) {
		check (result == READ_NO_NAMES);
	} else if (rules->links_unlisted) {
		check (result != READ_OK);
	} else {
		check (same_entries (want, found));
		check (result == (options->password != NULL && holds_data (want) ? READ_NO_DATA : READ_OK));
		if (!same_entries (want, found)) {
			g_printerr ("  in %s\n", archive_name);
			dump_entries ("wanted", want);
			dump_entries ("found", found);
			if (backend == NEMO_ARCHIVE_BACKEND_RAR) {
				rar_lists (path, options->password);
			}
		}
	}

	g_hash_table_destroy (found);
	g_hash_table_destroy (want);
	g_free (path);
}

/* Reads back what can be read without the tools that wrote it. */
static void
check_contents (const char *out, GList *sources, NemoArchiveBackend backend, const NemoArchiveOptions *options, const Rules *rules)
{
	GList *l;

	if (options->split_size) {
		/* Nothing squeezes the noise below a volume, so its archive has more than one piece, and every item has its own at least. */
		check (test_count_entries (out) > (rules->each ? g_list_length (sources) - 1 : 1));
		return;
	}
	if (!rules->each) {
		char *name = g_strconcat ("all", nemo_archive_format_extension (options->format), NULL);

		check_archive (out, name, NULL, backend, options, rules);
		if (rules->walk_whole) {
			check (test_count_entries (out) == 1);
		}
		g_free (name);
		return;
	}
	for (l = sources; l != NULL; l = l->next) {
		char *item = g_file_get_basename (G_FILE (l->data));
		char *name = nemo_archive_each_name (item, options->format);

		check_archive (out, name, item, backend, options, rules);
		g_free (name);
		g_free (item);
	}
}

/* The originals go only where every one of them checked out, and the warning says so where they stay. */
static void
check_originals (const char *items, GList *sources, const NemoArchiveOptions *options, const Rules *rules, const Told *told)
{
	GList *l;

	if (!options->delete_sources) {
		/* Links a split set couldn't keep are named. */
		check (exists (items, "a.txt"));
		check (told->warnings == (rules->lost ? 1 : 0));
		check (told->asked == 0);
	} else if (!rules->verifiable) {
		check (exists (items, "a.txt") && exists (items, "sub"));
		check (told->warnings == 1);
		check (told->asked == 0);
		/* Said up front, not as something missing. */
		check (options->split_size || rules->hidden_names || told_says (told, "with a password can't be checked"));
	} else if (rules->each) {
		/* Each item that went in whole goes, and the rest stay with one warning. */
		check (told->asked == 1);
		for (l = sources; l != NULL; l = l->next) {
			char *item = g_file_get_basename (G_FILE (l->data));

			if (exists (items, item) == item_whole (rules, item, TRUE)) {
				g_printerr ("FAIL: %s %s\n", item, item_whole (rules, item, TRUE) ? "kept" : "deleted");
				failures++;
			}
			g_free (item);
		}
		check (told->warnings == (rules->walk_whole ? 0 : 1));
		/* Only the first reason is shown. */
		for (l = sources; l != NULL; l = l->next) {
			char *item = g_file_get_basename (G_FILE (l->data));
			gboolean kept = !item_whole (rules, item, TRUE);

			if (kept && rules->jlink_unlisted && strcmp (item, "jlink") == 0) {
				check (told_says (told, "too long to read back"));
			}
			g_free (item);
			if (kept) {
				break;
			}
		}
	} else {
		check (!rules->jlink_unlisted || told_says (told, "too long to read back"));
		check (exists (items, "a.txt") == !rules->walk_whole);
		check (exists (items, "sub") == !rules->walk_whole);
		check (told->warnings == (rules->walk_whole ? 0 : 1));
		check (told->asked == (rules->walk_whole ? 1 : 0));
	}
}

/* A delete takes the links, never what they point at. */
static void
check_outside (void)
{
	char *linked = g_build_filename (outside, "linked", NULL);
	char *jdir = g_build_filename (outside, "jdir", NULL);

	check (exists (outside, "target.txt"));
	check (exists (linked, "c.txt"));
	check (exists (jdir, "d.txt"));
	g_free (jdir);
	g_free (linked);
}

static void
run_row (const char *tmp, NemoArchiveFormat format, const Row *row)
{
	static int number = 0;
	char *name = g_strdup_printf ("case-%03d", number++);
	char *root = g_build_filename (tmp, name, NULL);
	char *items = g_build_filename (root, "items", NULL);
	char *out = g_build_filename (root, "out", NULL);
	char *base = g_strconcat ("all", nemo_archive_format_extension (format), NULL);
	char *whole = g_build_filename (out, base, NULL);
	gboolean each = row->v[P_EACH];
	NemoArchiveOptions options;
	NemoArchiveBackend backend;
	Rules rules;
	Told told = { 0 };
	GList *sources;
	int before = failures;

	g_mkdir_with_parents (items, 0700);
	g_mkdir_with_parents (out, 0700);
	options_from_row (format, row, &options);
	backend = nemo_archive_pick_backend (format, &options);
	check (backend != NEMO_ARCHIVE_BACKEND_NONE);
	sources = make_items (items);
	g_free (mount_sub);
	mount_sub = g_build_filename (items, "sub", NULL);
	expect_row (format, backend, &options, each, sources, &rules);

	check (run_job (sources, each ? out : whole, &options, each, &told));
	check (told.errors == 0);
	check_contents (out, sources, backend, &options, &rules);
	check_originals (items, sources, &options, &rules, &told);
	check_outside ();
	g_clear_pointer (&mount_sub, g_free);

	if (failures > before) {
		describe (format, row);
		g_printerr ("%s", told.text->str);
	}

	told_clear (&told);
	nemo_archive_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_free (whole);
	g_free (base);
	g_free (out);
	g_free (items);
	g_free (root);
	g_free (name);
}

/* One made-up selection and what came of compressing it, for the rows below the crossed ones. */
typedef struct {
	char              *label;
	char              *root;
	NemoArchiveOptions options;
	NemoArchiveBackend backend;	/* what wrote it, once run */
	GList             *sources;
	Told               told;
	char              *archive;
	GHashTable        *found;	/* what's in the archive, as read_back has it. Empty when there's none */
	ReadResult         read;
	int                before;
} Scene;

/* Some writers claim 7z for themselves only with an option libarchive lacks. */
static void
options_for (NemoArchiveFormat format, NemoArchiveOptions *options)
{
	nemo_archive_options_init (options);
	options->format = format;
	options->recovery_record = FALSE;
	options->solid = format == NEMO_ARCHIVE_FORMAT_7Z;
}

/* Takes label, which names the scene's folder too. */
static void
scene_begin (Scene *scene, const char *tmp, NemoArchiveFormat format, char *label)
{
	char *base = g_strconcat ("out", nemo_archive_format_extension (format), NULL);

	*scene = (Scene) { .label = label, .before = failures };
	scene->root = g_build_filename (tmp, label, NULL);
	scene->archive = g_build_filename (scene->root, base, NULL);
	scene->found = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	options_for (format, &scene->options);
	check (g_mkdir_with_parents (scene->root, 0700) == 0);
	g_free (base);
}

/* path is from the scene's folder, with /. Returns: (transfer full): free with g_free */
static char *
scene_path (const Scene *scene, const char *path)
{
	char *whole = g_build_filename (scene->root, path, NULL);

	return g_strdelimit (whole, "/", G_DIR_SEPARATOR);
}

/* A file, and the folders it's in. */
static void
scene_file (const Scene *scene, const char *path, const char *text)
{
	char *whole = scene_path (scene, path);
	char *dir = g_path_get_dirname (whole);

	check (g_mkdir_with_parents (dir, 0700) == 0);
	check (g_file_set_contents (whole, text, -1, NULL));
	g_free (dir);
	g_free (whole);
}

static void
scene_link (const Scene *scene, const char *path, const char *target, NemoLinkKind kind)
{
	char *whole = scene_path (scene, path);

	check (nemo_link_create (target, whole, NULL, kind, NULL));
	g_free (whole);
}

static gboolean
scene_has (const Scene *scene, const char *path)
{
	char *whole = scene_path (scene, path);
	gboolean there = g_file_test (whole, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK);

	g_free (whole);
	return there;
}

static void
scene_pick (Scene *scene, const char *path)
{
	char *whole = scene_path (scene, path);

	scene->sources = g_list_append (scene->sources, g_file_new_for_path (whole));
	g_free (whole);
}

/* Says what went on since the last call, when a check failed in it. */
static void
scene_report (Scene *scene)
{
	if (failures > scene->before) {
		dump_entries (scene->label, scene->found);
		g_printerr ("  in %s (backend %d)\n%s", scene->label, scene->backend, scene->told.text != NULL ? scene->told.text->str : "");
	}
	scene->before = failures;
}

/* Compresses what was picked, and reads the archive back when there is one. Run again, the last archive goes first. Returns whether the job said it succeeded. */
static gboolean
scene_run (Scene *scene)
{
	gboolean ok;

	scene_report (scene);
	g_hash_table_remove_all (scene->found);
	if (g_file_test (scene->archive, G_FILE_TEST_EXISTS)) {
		check (g_unlink (scene->archive) == 0);
	}
	scene->backend = nemo_archive_pick_backend (scene->options.format, &scene->options);
	ok = run_job (scene->sources, scene->archive, &scene->options, FALSE, &scene->told);
	scene->read = g_file_test (scene->archive, G_FILE_TEST_EXISTS) ? read_back (scene->archive, scene->found) : READ_NO_NAMES;

	return ok;
}

static void
scene_end (Scene *scene)
{
	scene_report (scene);
	told_clear (&scene->told);
	g_hash_table_destroy (scene->found);
	nemo_archive_options_clear (&scene->options);
	g_list_free_full (scene->sources, g_object_unref);
	g_free (scene->archive);
	g_free (scene->root);
	g_free (scene->label);
}

/* Whether the writer of the scene can keep links at all. */
static gboolean
scene_keeps_links (const Scene *scene)
{
	return (nemo_archive_backend_caps (scene->options.format, scene->backend) & NEMO_ARCHIVE_CAP_STORE_LINKS) != 0;
}

typedef enum {
	ENTRY_ABSENT,
	ENTRY_FILE,
	ENTRY_LINK
} EntryKind;

static gboolean
entry_is (GHashTable *found, const char *name, EntryKind kind)
{
	static const char *const kinds[] = { "absent", "a file", "a link" };
	gpointer is_link = NULL;
	EntryKind got = ENTRY_ABSENT;

	if (g_hash_table_lookup_extended (found, name, NULL, &is_link)) {
		got = GPOINTER_TO_INT (is_link) ? ENTRY_LINK : ENTRY_FILE;
	}
	if (got != kind) {
		g_printerr ("  %s is %s, wanted %s\n", name, kinds[got], kinds[kind]);
	}

	return got == kind;
}

/* "g", o with diaeresis, "n", a with macron. */
#define WIDE_NAME "g\xc3\xb6n\xc4\x81"

/* Whether a link that leads nowhere goes in as a link under Follow, beside links followed. The library writes one in every format it has. 7z and rar keep links only all or none, so theirs go in by a run of their own, which a split set can't be added to. There 7-Zip won't go through a linked folder, and rar has no way to take * or ? in a name literally. Ignore leaves it out everywhere, see check_link_choice. */
static gboolean
dangling_kept (const Scene *scene, const char *name, gboolean through_link)
{
	if (scene->backend == NEMO_ARCHIVE_BACKEND_LIBARCHIVE) {
		return TRUE;
	}
	if (!scene_keeps_links (scene) || scene->options.split_size > 0) {
		return FALSE;
	}
	if (scene->backend == NEMO_ARCHIVE_BACKEND_7Z) {
		return !through_link;
	}
	return strpbrk (name, "*?") == NULL;
}

/* A link that leads nowhere goes in as a link wherever the writer can, under Follow or a store, and under Follow the good link beside it is followed. Where it can't, it is passed over with a warning that names it, and the rest of the archive stands. 7z and rar end such a run with a warning status, which isn't a failed archive. library picks the library's 7z writer, with 7-Zip hidden. */
static void
check_dangling (const char *tmp, NemoArchiveFormat format, gboolean store, gboolean delete_sources, gboolean split, gboolean library)
{
	Scene scene;
	gboolean stored, kept, odd_kept = TRUE;

	scene_begin (&scene, tmp, format, g_strdup_printf ("dangling-%s-%d%d%d%d", nemo_archive_format_id (format), store, delete_sources, split, library));
	scene_file (&scene, "held/a.txt", "alpha");
	scene_file (&scene, "target.txt", "target");
	scene_link (&scene, "held/gone", "nowhere", NEMO_LINK_FILE_SYMLINK);
	/* Windows doesn't follow a link spelled with / at all. */
	scene_link (&scene, "held/good", ".." G_DIR_SEPARATOR_S "target.txt", NEMO_LINK_FILE_SYMLINK);
	/* On Windows a folder link reads as a folder, wherever it leads. */
	scene_link (&scene, "held/gonedir", "nowhere", NEMO_LINK_DIR_SYMLINK);
#ifndef G_OS_WIN32
	/* rar would read this name as a pattern, so it stays out there. */
	scene_link (&scene, "held/g?ne", "nowhere", NEMO_LINK_FILE_SYMLINK);
#else
	/* Both tools print names in the console code page unless told otherwise, and that one has no a with a macron. */
	scene_link (&scene, "held/" WIDE_NAME, "nowhere", NEMO_LINK_FILE_SYMLINK);
#endif
	scene_pick (&scene, "held");

	scene.options.links.symlinks = store ? ARC_LINK_STORE_SYMLINK : ARC_LINK_FOLLOW;
	scene.options.delete_sources = delete_sources;
	if (library) {
		scene.options.solid = FALSE;
		nemo_archive_hide_backend (NEMO_ARCHIVE_BACKEND_7Z, TRUE);
	}
	/* One volume, renamed back to the name asked for, so it reads back. */
	scene.options.split_size = split ? SPLIT_BYTES : 0;
	check (scene_run (&scene));
	nemo_archive_hide_backend (NEMO_ARCHIVE_BACKEND_7Z, FALSE);
	check (scene.told.errors == 0);
	if (library) {
		check (scene.backend == NEMO_ARCHIVE_BACKEND_LIBARCHIVE);
	}
	stored = store && scene_keeps_links (&scene);
	kept = stored || (!store && dangling_kept (&scene, "held/gone", FALSE));

	check (entry_is (scene.found, "held/a.txt", ENTRY_FILE));
	check (entry_is (scene.found, "held/good", stored ? ENTRY_LINK : ENTRY_FILE));
	check (entry_is (scene.found, "held/gone", kept ? ENTRY_LINK : ENTRY_ABSENT));
	check (entry_is (scene.found, "held/gonedir", kept ? ENTRY_LINK : ENTRY_ABSENT));
#ifndef G_OS_WIN32
	odd_kept = stored || (!store && dangling_kept (&scene, "held/g?ne", FALSE));
	check (entry_is (scene.found, "held/g?ne", odd_kept ? ENTRY_LINK : ENTRY_ABSENT));
#else
	check (entry_is (scene.found, "held/" WIDE_NAME, kept ? ENTRY_LINK : ENTRY_ABSENT));
#endif

	if (kept && odd_kept) {
		/* In as links, so nothing was left out. */
		check (scene.told.warnings == 0);
		check (scene.told.asked == (delete_sources ? 1 : 0));
	} else {
		/* One warning either way, and the originals stay. */
		check (scene.told.warnings == 1);
		check (kept || told_says (&scene.told, "gone"));
		check (kept || told_says (&scene.told, "gonedir"));
		check (odd_kept || told_says (&scene.told, "g?ne"));
#ifdef G_OS_WIN32
		check (kept || told_says (&scene.told, WIDE_NAME));
#endif
		check (scene.told.asked == 0);
		check (scene_has (&scene, "held/a.txt"));
	}

	scene_end (&scene);
}

/* Each Symlinks choice, for every writer: a link to a file, one to a folder, and 2 that lead nowhere. Ignore leaves every link out, and so the originals stay. Follow puts in what the first 2 lead to, under their own names, and the 2 that lead nowhere as links where the writer can keep one. Store puts all 4 in as links, and falls back to Ignore where the writer can't. A delete takes the selection, never what a followed link led to. alone picks only a link that leads nowhere, which under Ignore leaves nothing to write. */
static void
check_link_choice (const char *tmp, NemoArchiveFormat format, ArcLinkChoice choice, gboolean delete_sources, gboolean alone)
{
	Scene scene;
	ArcLinkChoice choice_done;
	gboolean ok, stored, followed, whole;

	/* The second go at 7z, with 7-Zip hidden, has labels of its own. */
	scene_begin (&scene, tmp, format, g_strdup_printf ("choice-%s%s-%d%d%d", nemo_archive_format_id (format), nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z) ? "" : "-lib", choice, delete_sources, alone));
	scene_file (&scene, "held/a.txt", "alpha");
	scene_file (&scene, "target.txt", "target");
	scene_file (&scene, "outer/c.txt", "charlie");
	scene_link (&scene, "held/good", ".." G_DIR_SEPARATOR_S "target.txt", NEMO_LINK_FILE_SYMLINK);
	scene_link (&scene, "held/gone", "nowhere", NEMO_LINK_FILE_SYMLINK);
	scene_link (&scene, "held/gonedir", "nowhere", NEMO_LINK_DIR_SYMLINK);
	scene_link (&scene, "held/linkdir", ".." G_DIR_SEPARATOR_S "outer", NEMO_LINK_DIR_SYMLINK);
	know ("held/a.txt", "alpha", 5);
	know ("held/good", "target", 6);
	know ("held/linkdir/c.txt", "charlie", 7);
	scene_pick (&scene, alone ? "held/gone" : "held");

	scene.options.solid = FALSE;
	scene.options.links.symlinks = choice;
	scene.options.delete_sources = delete_sources;
	ok = scene_run (&scene);

	choice_done = arc_link_options_symlinks (&scene.options.links, nemo_archive_backend_link_stores (format, scene.backend));
	stored = choice_done == ARC_LINK_STORE_SYMLINK;
	followed = choice_done == ARC_LINK_FOLLOW;
	whole = stored || (followed && scene_keeps_links (&scene));
	if (alone) {
		check (ok == whole);
		check (scene.told.errors == (ok ? 0 : 1));
		check (scene.told.warnings == 0);
		if (ok) {
			check (scene.read == READ_OK);
			check (g_hash_table_size (scene.found) == 1);
			check (entry_is (scene.found, "gone", ENTRY_LINK));
		} else {
			check (!g_file_test (scene.archive, G_FILE_TEST_EXISTS));
		}
		check (scene.told.asked == (ok && delete_sources ? 1 : 0));
		check (scene_has (&scene, "held/gone") == !(ok && delete_sources));
		check (scene_has (&scene, "held/a.txt"));
	} else {
		check (ok);
		check (scene.told.errors == 0);
		check (scene.read == READ_OK);
		check (entry_is (scene.found, "held/a.txt", ENTRY_FILE));
		if (choice_done == ARC_LINK_IGNORE) {
			check (g_hash_table_size (scene.found) == 1);
		} else {
			check (entry_is (scene.found, "held/good", stored ? ENTRY_LINK : ENTRY_FILE));
			check (entry_is (scene.found, "held/gone", whole ? ENTRY_LINK : ENTRY_ABSENT));
			check (entry_is (scene.found, "held/gonedir", whole ? ENTRY_LINK : ENTRY_ABSENT));
			check (g_hash_table_contains (scene.found, "held/linkdir") == stored);
			check (g_hash_table_contains (scene.found, "held/linkdir/c.txt") == followed);
			check (g_hash_table_size (scene.found) == (whole ? 5 : 3));
		}
		/* Links left out by choice are no warning; the originals kept for them are, and so are links a writer couldn't keep. */
		check (scene.told.warnings == ((delete_sources && !whole) || (!delete_sources && followed && !whole) ? 1 : 0));
		check (scene.told.asked == (delete_sources && whole ? 1 : 0));
		check (scene_has (&scene, "held") == !(delete_sources && whole));
	}
	/* What a followed link led to was never selected. */
	check (scene_has (&scene, "target.txt"));
	check (scene_has (&scene, "outer/c.txt"));

	scene_end (&scene);
}

static void
check_link_choices (const char *tmp, NemoArchiveFormat format)
{
	int choice, del;

	for (choice = ARC_LINK_IGNORE; choice <= ARC_LINK_STORE_SYMLINK; choice++) {
		for (del = 0; del < 2; del++) {
			check_link_choice (tmp, format, (ArcLinkChoice) choice, del, FALSE);
			check_link_choice (tmp, format, (ArcLinkChoice) choice, del, TRUE);
		}
	}
}

/* The whole selection is one link that leads nowhere. Where it can go in as a link that is the archive; where it can't there is nothing to write. */
static void
check_dangling_alone (const char *tmp, NemoArchiveFormat format)
{
	Scene scene;
	gboolean kept, ok;

	scene_begin (&scene, tmp, format, g_strdup_printf ("dangling-alone-%s", nemo_archive_format_id (format)));
	scene_link (&scene, "gone", "nowhere", NEMO_LINK_FILE_SYMLINK);
	scene_pick (&scene, "gone");
	scene.options.links.symlinks = ARC_LINK_FOLLOW;

	ok = scene_run (&scene);
	kept = dangling_kept (&scene, "gone", FALSE);
	check (ok == kept);
	if (kept) {
		check (scene.told.errors == 0);
		check (scene.told.warnings == 0);
		check (g_hash_table_size (scene.found) == 1);
		check (entry_is (scene.found, "gone", ENTRY_LINK));
	} else {
		check (scene.told.errors == 1);
		check (!g_file_test (scene.archive, G_FILE_TEST_EXISTS));
	}

	scene_end (&scene);
}

/* A 7z with a password and Store chosen, of plain files and a folder with no link in it. The library lists it all and can't unlock any of it, so the originals stay (2026112815520122). */
static void
check_locked_plain (const char *tmp)
{
	Scene scene;

	scene_begin (&scene, tmp, NEMO_ARCHIVE_FORMAT_7Z, g_strdup ("locked-plain"));
	scene_file (&scene, "a.txt", "alpha");
	scene_file (&scene, "held/b.txt", "bravo");
	scene_pick (&scene, "a.txt");
	scene_pick (&scene, "held");
	scene.options.password = g_strdup (PASSWORD);
	scene.options.links.symlinks = ARC_LINK_STORE_SYMLINK;
	scene.options.delete_sources = TRUE;

	check (scene_run (&scene));
	check (scene.backend == NEMO_ARCHIVE_BACKEND_7Z);
	check (scene.told.errors == 0);
	check (scene.told.warnings == 1);
	check (told_says (&scene.told, "with a password can't be checked"));
	check (scene.told.asked == 0);
	check (scene_has (&scene, "a.txt"));
	check (scene_has (&scene, "held"));

	scene_end (&scene);
}

/* A followed link back up to a folder already in. The job's list stops there, and a program walking for itself is told to leave it out, or it would walk the loop. The check counts it as no miss. */
static void
check_loop (const char *tmp, NemoArchiveFormat format)
{
	Scene scene;

	scene_begin (&scene, tmp, format, g_strdup_printf ("loop-%s%s", nemo_archive_format_id (format), nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z) ? "" : "-lib"));
	scene_file (&scene, "held/a.txt", "alpha");
	scene_file (&scene, "held/sub/b.txt", "bravo");
	scene_link (&scene, "held/sub/back", "..", NEMO_LINK_DIR_SYMLINK);
	scene_pick (&scene, "held");
	scene.options.links.symlinks = ARC_LINK_FOLLOW;
	scene.options.delete_sources = TRUE;

	check (scene_run (&scene));
	check (scene.told.errors == 0);
	check (scene.told.warnings == 0);
	check (entry_is (scene.found, "held/a.txt", ENTRY_FILE));
	check (entry_is (scene.found, "held/sub/b.txt", ENTRY_FILE));
	check (g_hash_table_size (scene.found) == 2);
	check (scene.told.asked == 1);
	check (!scene_has (&scene, "held"));

	scene_end (&scene);
}

/* rar keeps a link's target in the entry's header, and libarchive 3.8.9 and older misreads one of 128 bytes or more and ends the listing there. What the check can't list is a miss, so the originals stay, and the warning says why. With junction, the link is a junction to a folder with a long path, which rar keeps as \??\ and the whole path. */
static void
check_long_target (const char *tmp, gboolean junction)
{
	Scene scene;
	char *target;

	scene_begin (&scene, tmp, NEMO_ARCHIVE_FORMAT_RAR, g_strdup (junction ? "long-junction" : "long-target"));
	scene_file (&scene, "held/a.txt", "alpha");
	scene_pick (&scene, "held");
	scene.options.delete_sources = TRUE;
	if (junction) {
		gsize room = strlen (scene.root) + 1;
		char *pad = g_strnfill (room < 120 ? 128 - room : 8, 'x');

		target = g_build_filename (scene.root, pad, NULL);
		g_mkdir_with_parents (target, 0700);
		write_bytes (target, "d.txt", "delta", 5);
		scene_link (&scene, "held/far", target, NEMO_LINK_JUNCTION);
		arc_link_options_set_junctions (&scene.options.links, ARC_LINK_STORE_JUNCTION);
		g_free (pad);
	} else {
		target = g_strnfill (140, 'x');
		scene_link (&scene, "held/far", target, NEMO_LINK_FILE_SYMLINK);
		scene.options.links.symlinks = ARC_LINK_STORE_SYMLINK;
	}

	check (scene_run (&scene));
	check (scene.told.errors == 0);
	if (long_targets_unlisted ()) {
		check (scene.told.asked == 0);
		check (scene.told.warnings == 1);
		check (told_says (&scene.told, "too long to read back"));
		check (scene_has (&scene, "held/a.txt"));
		check (scene_has (&scene, "held/far"));
	} else {
		check (scene.told.asked == 1);
		check (!scene_has (&scene, "held"));
	}
	if (junction) {
		check (exists (target, "d.txt"));
	}
	if (failures > scene.before) {
		g_printerr ("  with %s\n", archive_version_string ());
	}

	g_free (target);
	scene_end (&scene);
}

/* A link that leads nowhere inside a linked folder that is followed. 7-Zip won't keep a link on a path through a linked folder, so under 7z it is left out and named, and the link beside the folder still goes in. */
static void
check_dangling_deep (const char *tmp, NemoArchiveFormat format)
{
	Scene scene;
	gboolean kept, deep_kept;

	scene_begin (&scene, tmp, format, g_strdup_printf ("dangling-deep-%s", nemo_archive_format_id (format)));
	scene_file (&scene, "held/a.txt", "alpha");
	/* For the folder alone, since the link has to be all that's in it. */
	{
		char *outer = scene_path (&scene, "outer");

		check (g_mkdir_with_parents (outer, 0700) == 0);
		g_free (outer);
	}
	scene_link (&scene, "held/gone", "nowhere", NEMO_LINK_FILE_SYMLINK);
	scene_link (&scene, "outer/deep", "nowhere", NEMO_LINK_FILE_SYMLINK);
	scene_link (&scene, "held/linked", ".." G_DIR_SEPARATOR_S "outer", NEMO_LINK_DIR_SYMLINK);
	scene_pick (&scene, "held");
	scene.options.links.symlinks = ARC_LINK_FOLLOW;

	check (scene_run (&scene));
	check (scene.told.errors == 0);
	kept = dangling_kept (&scene, "held/gone", FALSE);
	deep_kept = dangling_kept (&scene, "held/linked/deep", TRUE);

	check (entry_is (scene.found, "held/a.txt", ENTRY_FILE));
	check (entry_is (scene.found, "held/gone", kept ? ENTRY_LINK : ENTRY_ABSENT));
	check (entry_is (scene.found, "held/linked/deep", deep_kept ? ENTRY_LINK : ENTRY_ABSENT));
	check (scene.told.warnings == ((kept && deep_kept) ? 0 : 1));
	check (deep_kept || told_says (&scene.told, "held/linked/deep"));
	check (kept || told_says (&scene.told, "held/gone"));

	scene_end (&scene);
}

/* Selected names that start with @, which rar reads as a list file. The linked folder is on another filesystem, so it stays out, and the link that leads nowhere goes in as a link where it can. */
static void
check_at_names (const char *tmp, NemoArchiveFormat format)
{
	Scene scene;
	char *linked = g_build_filename (outside, "linked", NULL);
	gboolean kept;

	scene_begin (&scene, tmp, format, g_strdup_printf ("at-%s", nemo_archive_format_id (format)));
	scene_file (&scene, "a.txt", "alpha");
	scene_link (&scene, "@x", linked, NEMO_LINK_DIR_SYMLINK);
	scene_pick (&scene, "a.txt");
	scene_pick (&scene, "@x");
	scene.options.links.symlinks = ARC_LINK_FOLLOW;

	/* The linked folder on its own first. */
	check (scene_run (&scene));
	check (scene.told.errors == 0);
	check (scene.told.warnings == 0);
	check (entry_is (scene.found, "a.txt", ENTRY_FILE));
	check (entry_is (scene.found, "@x/c.txt", ENTRY_ABSENT));

	/* Made only now, since rar with -r, as on a line edited in the settings, tries every name beside the selection, picked or not. */
	scene_link (&scene, "@gone", "nowhere", NEMO_LINK_FILE_SYMLINK);
	scene_pick (&scene, "@gone");
	check (scene_run (&scene));
	check (scene.told.errors == 0);
	kept = dangling_kept (&scene, "@gone", FALSE);
	check (entry_is (scene.found, "a.txt", ENTRY_FILE));
	check (entry_is (scene.found, "@x/c.txt", ENTRY_ABSENT));
	check (entry_is (scene.found, "@gone", kept ? ENTRY_LINK : ENTRY_ABSENT));
	check (scene.told.warnings == (kept ? 0 : 1));
	check (kept || told_says (&scene.told, "@gone"));

	scene_end (&scene);
	g_free (linked);
}

/* What is beside the selection or below it plays no part: a file picked by name doesn't bring the same name from a folder below, and a link that leads nowhere, not picked, isn't looked at. */
static void
check_beside (const char *tmp, NemoArchiveFormat format)
{
	Scene scene;
	int pass;

	scene_begin (&scene, tmp, format, g_strdup_printf ("beside-%s", nemo_archive_format_id (format)));
	scene_file (&scene, "a.txt", "alpha");
	scene_file (&scene, "held/b.txt", "bravo");
	scene_file (&scene, "sub/a.txt", "under");
	scene_file (&scene, "sub/held/b.txt", "under");
	scene_pick (&scene, "a.txt");
	scene_pick (&scene, "held");

	/* Then again with the link beside it, made only now so each half fails on its own. */
	for (pass = 0; pass < (with_links ? 2 : 1); pass++) {
		if (pass == 1) {
			scene_link (&scene, "gone", "nowhere", NEMO_LINK_FILE_SYMLINK);
		}
		check (scene_run (&scene));
		check (scene.told.errors == 0);
		check (scene.told.warnings == 0);
		check (entry_is (scene.found, "a.txt", ENTRY_FILE));
		check (entry_is (scene.found, "held/b.txt", ENTRY_FILE));
		check (g_hash_table_size (scene.found) == 2);
	}

	scene_end (&scene);
}

#ifndef G_OS_WIN32
/* Names with * or ? in them are names, not patterns. A linked folder "a*" that is left out must not take "abc" or "apple.txt" with it, and a folder "a?c" picked on its own must not bring "abc" along. rar has no way to say that, so it refuses rather than writing the wrong archive. */
static void
check_patterns (const char *tmp, NemoArchiveFormat format)
{
	Scene scene;
	char *linked = g_build_filename (outside, "linked", NULL);
	gboolean ok;

	scene_begin (&scene, tmp, format, g_strdup_printf ("patterns-%s", nemo_archive_format_id (format)));
	scene_file (&scene, "wild/abc/x.txt", "xray");
	scene_file (&scene, "wild/a?c/q.txt", "quebec");
	scene_file (&scene, "wild/apple.txt", "apple");
	scene_link (&scene, "wild/a*", linked, NEMO_LINK_DIR_SYMLINK);

	/* The linked folder, left out by name. */
	scene_pick (&scene, "wild");
	ok = scene_run (&scene);
	if (scene.backend == NEMO_ARCHIVE_BACKEND_RAR) {
		check (!ok);
		check (scene.told.errors == 1);
		check (told_says (&scene.told, "a*"));
		check (!g_file_test (scene.archive, G_FILE_TEST_EXISTS));
	} else {
		check (ok);
		check (scene.told.errors == 0);
		check (entry_is (scene.found, "wild/abc/x.txt", ENTRY_FILE));
		check (entry_is (scene.found, "wild/apple.txt", ENTRY_FILE));
		check (entry_is (scene.found, "wild/a?c/q.txt", ENTRY_FILE));
		check (entry_is (scene.found, "wild/a*/c.txt", ENTRY_ABSENT));
	}

	/* A selected folder whose name reads as a pattern for its sibling. */
	g_list_free_full (g_steal_pointer (&scene.sources), g_object_unref);
	scene_pick (&scene, "wild/a?c");
	ok = scene_run (&scene);
	if (scene.backend == NEMO_ARCHIVE_BACKEND_RAR) {
		check (!ok);
		check (scene.told.errors == 1);
		check (told_says (&scene.told, "a?c"));
		check (!g_file_test (scene.archive, G_FILE_TEST_EXISTS));
	} else {
		check (ok);
		check (scene.told.errors == 0);
		check (entry_is (scene.found, "a?c/q.txt", ENTRY_FILE));
		check (entry_is (scene.found, "abc/x.txt", ENTRY_ABSENT));
	}

	scene_end (&scene);
	g_free (linked);
}
#endif

#ifndef G_OS_WIN32
/* rar failing the run that puts the links in first fails the job, with what it said. It used to drop the links as if the options couldn't keep them (2026101913111713). A script ahead of rar on the line fails that run only. */
static void
check_links_run_fails (const char *tmp)
{
	static const char balk[] =
		"#!/bin/sh\n"
		"echo \"$@\" >> \"$0.log\"\n"
		"for a in \"$@\"; do [ \"$a\" = \"-r-\" ] && { echo 'balked at the links' >&2; exit 2; }; done\n"
		"exec \"$@\"\n";
	NemoConfigGroup *group = nemo_config_get_group (NEMO_ARCHIVE_COMMANDS_GROUP);
	Scene scene;
	char *script, *quoted, *edited;

	scene_begin (&scene, tmp, NEMO_ARCHIVE_FORMAT_RAR, g_strdup ("links-run-fails"));
	scene_file (&scene, "held/a.txt", "alpha");
	scene_file (&scene, "balk.sh", balk);
	scene_file (&scene, "target.txt", "target");
	scene_link (&scene, "held/good", ".." G_DIR_SEPARATOR_S "target.txt", NEMO_LINK_FILE_SYMLINK);
	scene_link (&scene, "held/gone", "nowhere", NEMO_LINK_FILE_SYMLINK);
	scene_pick (&scene, "held");
	script = scene_path (&scene, "balk.sh");
	quoted = g_shell_quote (script);
	edited = g_strconcat (quoted, " ", NEMO_ARCHIVE_COMMAND_RAR_DEFAULT, NULL);
	check (g_chmod (script, 0700) == 0);
	nemo_config_set_string (group, NEMO_ARCHIVE_COMMAND_KEY_RAR, edited);

	/* Under Follow, the link that leads nowhere goes in first, as a link, and good is followed by the real run. */
	scene.options.links.symlinks = ARC_LINK_FOLLOW;
	check (!scene_run (&scene));
	check (scene.told.errors == 1);
	check (scene.told.warnings == 0);
	check (told_says (&scene.told, "balked at the links"));
	check (!g_file_test (scene.archive, G_FILE_TEST_EXISTS));
	check (scene_has (&scene, "held/gone"));
	if (failures > scene.before) {
		char *log_path = g_strconcat (script, ".log", NULL);
		char *ran = NULL;

		if (!g_file_get_contents (log_path, &ran, NULL, NULL)) {
			ran = g_strdup ("nothing");
		}
		g_printerr ("  ran: %s\n", ran);
		g_free (ran);
		g_free (log_path);
	}

	nemo_config_reset (group, NEMO_ARCHIVE_COMMAND_KEY_RAR);
	g_free (edited);
	g_free (quoted);
	g_free (script);
	scene_end (&scene);
}
#endif

/* The same cases with the lines in the settings edited the way that once let
   a pattern through: 7-Zip without -spd, and rar with -r. The app adds what
   the line needs at run time. */
static void
check_edited_lines (const char *tmp)
{
	NemoConfigGroup *group = nemo_config_get_group (NEMO_ARCHIVE_COMMANDS_GROUP);
	char *edited = g_build_filename (tmp, "edited", NULL);

	g_mkdir_with_parents (edited, 0700);
	nemo_config_set_string (group, NEMO_ARCHIVE_COMMAND_KEY_7Z,
				"{{PROGRAM}} a {{FORMAT}} {{LEVEL}} {{THREADS}} -y -bsp1 -sccUTF-8 "
				"{{PASSWORD}} {{SPLIT}} {{SOLID}} {{LINKS}} -- {{TARGET_ARCHIVE}} {{SOURCE_ITEMS}}");
	nemo_config_set_string (group, NEMO_ARCHIVE_COMMAND_KEY_RAR,
				"{{PROGRAM}} a -r {{LEVEL}} {{THREADS}} -y -scfr {{PASSWORD}} {{SPLIT}} "
				"{{SOLID}} {{DEDUPE}} {{RECOVERY}} {{LOCK}} {{LINKS}} -- "
				"{{TARGET_ARCHIVE}} {{SOURCE_ITEMS}}");

#ifndef G_OS_WIN32
	if (with_links && nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z)) {
		check_patterns (edited, NEMO_ARCHIVE_FORMAT_7Z);
	} else {
		g_printerr ("note: no 7z command or no links here, edited 7-Zip line not checked\n");
	}
#endif
	if (nemo_archive_format_available (NEMO_ARCHIVE_FORMAT_RAR)) {
		check_beside (edited, NEMO_ARCHIVE_FORMAT_RAR);
	} else {
		g_printerr ("note: no rar command here, edited rar line not checked\n");
	}

	nemo_config_reset (group, NEMO_ARCHIVE_COMMAND_KEY_7Z);
	nemo_config_reset (group, NEMO_ARCHIVE_COMMAND_KEY_RAR);
	g_free (edited);
}

/* On Windows the delete goes to the real Recycle Bin, not the scratch trash, and every run used to leave some hundreds of items there. Take back out whatever came from under this run's home. */
static void
purge_recycled (G_GNUC_UNUSED const char *home)
{
#ifdef G_OS_WIN32
	GFile *root;
	GFileEnumerator *children;
	GFileInfo *info;
	char *prefix;
	gsize prefix_len;
	int purged = 0;

	nemo_trash_win32_register ();
	root = g_file_new_for_uri ("trash:///");
	children = g_file_enumerate_children (root, "standard::name,trash::orig-path",
					      G_FILE_QUERY_INFO_NONE, NULL, NULL);
	if (children == NULL) {
		g_printerr ("FAIL: could not list the Recycle Bin to clear it\n");
		failures++;
		g_object_unref (root);
		return;
	}

	prefix = g_strconcat (home, "\\", NULL);
	g_strdelimit (prefix, "/", '\\');
	prefix_len = strlen (prefix);

	while ((info = g_file_enumerator_next_file (children, NULL, NULL)) != NULL) {
		const char *orig = g_file_info_get_attribute_byte_string (info, "trash::orig-path");

		if (orig != NULL && strlen (orig) > prefix_len &&
		    g_ascii_strncasecmp (orig, prefix, prefix_len) == 0) {
			GFile *item = g_file_get_child (root, g_file_info_get_name (info));
			GError *error = NULL;

			if (g_file_delete (item, NULL, &error)) {
				purged++;
			} else {
				g_printerr ("FAIL: could not clear %s from the Recycle Bin: %s\n",
					    orig, error->message);
				failures++;
				g_error_free (error);
			}
			g_object_unref (item);
		}
		g_object_unref (info);
	}

	g_print ("cleared %d items from the Recycle Bin\n", purged);
	g_free (prefix);
	g_object_unref (children);
	g_object_unref (root);
#endif
}

/* The text of the one file in an archive, and its name. NULL when it won't read. */
static char *
only_file_text (const char *path, char **name_out)
{
	struct archive *a = archive_read_new ();
	struct archive_entry *entry;
	GString *text = NULL;
	char buffer[8192];
	la_ssize_t got;

	*name_out = NULL;
	archive_read_support_format_all (a);
	archive_read_support_filter_all (a);
	if (archive_read_open_filename (a, path, 16384) == ARCHIVE_OK &&
	    archive_read_next_header (a, &entry) == ARCHIVE_OK) {
		*name_out = g_strdup (archive_entry_pathname (entry));
		text = g_string_new (NULL);
		while ((got = archive_read_data (a, buffer, sizeof buffer)) > 0) {
			g_string_append_len (text, buffer, got);
		}
		if (got < 0 || archive_read_next_header (a, &entry) != ARCHIVE_EOF) {
			g_string_free (text, TRUE);
			text = NULL;
		}
	}
	archive_read_free (a);

	return text != NULL ? g_string_free (text, FALSE) : NULL;
}

/* Item 4, Code review 20261128: compressed separately with the originals deleted, 2 items of one name from 2 folders, as search results can show them, and 2 that differ only in case from one folder. Each gets an archive of its own with it inside, so every original that goes is in one. */
static void
check_same_names (const char *tmp, NemoArchiveFormat format)
{
	static const struct {
		const char *path;
		const char *text;
		const char *archive;
	} items[] = {
		{ "a/report.txt", "from folder a", "report.txt" },
		{ "b/report.txt", "from folder b", "report.txt (1)" },
		{ "c/Report.txt", "upper case, folder c", "Report.txt (2)" },
		{ "c/report.txt", "lower case, folder c", "report.txt (3)" },
	};
	Scene scene;
	char *out, *twin, *twin_text = NULL;
	guint count = 2;
	guint i;

	scene_begin (&scene, tmp, format, g_strdup_printf ("same-names-%s", nemo_archive_format_id (format)));
	out = scene_path (&scene, "out");
	check (g_mkdir_with_parents (out, 0700) == 0);
	for (i = 0; i < G_N_ELEMENTS (items); i++) {
		scene_file (&scene, items[i].path, items[i].text);
	}
	/* A drive that folds case made one file of the last 2. */
	twin = scene_path (&scene, items[2].path);
	if (g_file_get_contents (twin, &twin_text, NULL, NULL) && g_strcmp0 (twin_text, items[2].text) == 0) {
		count = G_N_ELEMENTS (items);
	}
	for (i = 0; i < count; i++) {
		scene_pick (&scene, items[i].path);
	}
	scene.options.delete_sources = TRUE;

	check (run_job (scene.sources, out, &scene.options, TRUE, &scene.told));
	check (scene.told.errors == 0);
	check (scene.told.warnings == 0);
	check (scene.told.asked == 1);
	check (test_count_entries (out) == count);
	for (i = 0; i < count; i++) {
		char *base = g_strconcat (items[i].archive, nemo_archive_format_extension (format), NULL);
		char *path = g_build_filename (out, base, NULL);
		char *entry = NULL;
		char *text = only_file_text (path, &entry);

		check (g_strcmp0 (text, items[i].text) == 0);
		check (g_strcmp0 (entry, items[i].path + strlen ("a/")) == 0);
		check (!scene_has (&scene, items[i].path));
		g_free (entry);
		g_free (text);
		g_free (path);
		g_free (base);
	}

	g_free (twin_text);
	g_free (twin);
	g_free (out);
	scene_end (&scene);
}

/* Every row for one format, then the rows for links. again is a second go
   at a format with 7-Zip hidden, which takes only what the library does
   differently: the crossed rows and each link choice. */
static void
run_format (const char *tmp, NemoArchiveFormat format, gboolean again)
{
	NemoArchiveOptions options;
	int counts[N_PARAMS];
	gboolean by_library;
	GArray *rows;
	guint k;

	options_for (format, &options);
	by_library = nemo_archive_pick_backend (format, &options) == NEMO_ARCHIVE_BACKEND_LIBARCHIVE;
	nemo_archive_options_clear (&options);

	value_counts (format, counts);
	rows = plan_rows (counts);
	for (k = 0; k < rows->len; k++) {
		run_row (tmp, format, &g_array_index (rows, Row, k));
	}
	g_print ("%s: %u combinations\n", nemo_archive_format_id (format), rows->len);
	g_array_free (rows, TRUE);

	if (again) {
		if (with_links) {
			check_loop (tmp, format);
			check_link_choices (tmp, format);
		}
		return;
	}

	if (with_links) {
		int store, del;

		/* Links not stored are followed here: under Ignore a link that
		   leads nowhere is left out like any other, see check_link_choice. */
		for (store = 0; store < 2; store++) {
			for (del = 0; del < 2; del++) {
				check_dangling (tmp, format, store, del, FALSE, FALSE);
			}
		}
		if (nemo_archive_format_caps (format) & NEMO_ARCHIVE_CAP_SPLIT) {
			check_dangling (tmp, format, FALSE, FALSE, TRUE, FALSE);
		}
		check_loop (tmp, format);
		if (format == NEMO_ARCHIVE_FORMAT_RAR) {
			check_long_target (tmp, FALSE);
		}
		if (format == NEMO_ARCHIVE_FORMAT_7Z && !by_library) {
			check_locked_plain (tmp);
			for (del = 0; del < 2; del++) {
				check_dangling (tmp, format, FALSE, del, FALSE, TRUE);
			}
			check_dangling (tmp, format, TRUE, FALSE, FALSE, TRUE);
		}
		check_link_choices (tmp, format);
		if (!by_library) {
			/* A link that leads nowhere picked alone, and @gone beside an @
			   folder, both about how a name is handed to a program. */
			check_dangling_alone (tmp, format);
			check_at_names (tmp, format);
		}
		check_dangling_deep (tmp, format);
#ifndef G_OS_WIN32
		check_patterns (tmp, format);
#endif
	}
	if (with_junctions && format == NEMO_ARCHIVE_FORMAT_RAR) {
		check_long_target (tmp, TRUE);
	}
	check_beside (tmp, format);
}

/* Returns: (transfer full): free with arc_mount_table_free */
static ArcMountTable *
made_up_mounts (void)
{
#ifdef G_OS_WIN32
	ArcMountEntry entries[] = {
		{ mount_scratch, "\\\\?\\Volume{aaaa}\\", NULL },
		{ mount_linked, "\\\\?\\Volume{bbbb}\\", NULL },
		{ mount_sub, "\\\\?\\Volume{cccc}\\", NULL },
	};
	gboolean windows = TRUE;
#else
	ArcMountEntry entries[] = {
		{ mount_scratch, "tank/combos", "zfs" },
		{ mount_linked, "/dev/sdz9", "ext4" },
		{ mount_sub, "tank/combos/sub", "zfs" },
	};
	gboolean windows = FALSE;
#endif

	return arc_mount_table_new (entries, mount_sub != NULL ? 3 : 2, windows);
}

int
main (int argc, char *argv[])
{
	char *home, *data_home, *tmp, *linked, *jdir;
	int format;

	/* Short, since a junction's target can only be the whole path. */
	home = test_scratch_config_home ("ac-home-XXXXXX");
	/* The trash the delete uses. */
	data_home = g_build_filename (home, "data", NULL);
	g_setenv ("XDG_DATA_HOME", data_home, TRUE);
	nemo_global_preferences_init ();
	test_init (&argc, &argv);

	/* See test-nemo-link-copy-job.c: without a manager the queue never
	   starts a second job. */
	manager = nemo_progress_info_manager_new ();
	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);

	/* Beside home, so the trash is on the same file system. */
	tmp = test_scratch_dir_in (home, "ac-XXXXXX", NULL);
#ifndef G_OS_WIN32
	{
		/* The job's walk goes by real paths, and the made-up mounts have
		   to match. */
		char *real = realpath (tmp, NULL);

		check (real != NULL);
		g_free (tmp);
		tmp = g_strdup (real);
		free (real);
	}
#endif
	with_links = (nemo_link_kinds_supported (tmp) & NEMO_LINK_FILE_SYMLINK) &&
		     (nemo_link_kinds_supported (tmp) & NEMO_LINK_DIR_SYMLINK);
	if (!with_links) {
		g_printerr ("note: no symlinks here, so no links in the selection\n");
	}

	outside = g_build_filename (tmp, "outside", NULL);
	linked = g_build_filename (outside, "linked", NULL);
	jdir = g_build_filename (outside, "jdir", NULL);
	g_mkdir_with_parents (linked, 0700);
	g_mkdir_with_parents (jdir, 0700);
	write_bytes (outside, "target.txt", "target", 6);
	write_bytes (linked, "c.txt", "charlie", 7);
	write_bytes (jdir, "d.txt", "delta", 5);
	{
		/* wine says yes to a junction and makes nothing. */
		char *probe = g_build_filename (tmp, "junction-probe", NULL);
		GFile *made = g_file_new_for_path (probe);

		with_junctions = (nemo_link_kinds_supported (tmp) & NEMO_LINK_JUNCTION) &&
				 nemo_link_create (jdir, probe, NULL, NEMO_LINK_JUNCTION, NULL) &&
				 g_file_query_file_type (made, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
							 NULL) != G_FILE_TYPE_UNKNOWN;
		if (with_junctions) {
			check (g_file_delete (made, NULL, NULL));
		}
		g_object_unref (made);
		g_free (probe);
	}
	mount_scratch = g_strdup (tmp);
	mount_linked = g_strdup (linked);
	nemo_archive_set_mounts_for_test (made_up_mounts);

	window = test_window_new ("archive combinations test", 5);
	gtk_widget_show (window);

	make_contents ();
	for (format = 0; format < NEMO_ARCHIVE_N_FORMATS; format++) {
		if (!nemo_archive_format_available (format)) {
			g_printerr ("note: nothing here writes %s, skipped\n",
				    nemo_archive_format_id (format));
			continue;
		}
		run_format (tmp, format, FALSE);
	}
	/* The library's own 7z writer, which 7-Zip gets ahead of. */
	if (nemo_archive_backend_present (NEMO_ARCHIVE_BACKEND_7Z)) {
		g_print ("7z with 7-Zip hidden:\n");
		nemo_archive_hide_backend (NEMO_ARCHIVE_BACKEND_7Z, TRUE);
		run_format (tmp, NEMO_ARCHIVE_FORMAT_7Z, TRUE);
		nemo_archive_hide_backend (NEMO_ARCHIVE_BACKEND_7Z, FALSE);
	}
	check_edited_lines (tmp);
	check_same_names (tmp, NEMO_ARCHIVE_FORMAT_ZIP);
	if (nemo_archive_format_available (NEMO_ARCHIVE_FORMAT_7Z)) {
		check_same_names (tmp, NEMO_ARCHIVE_FORMAT_7Z);
	}
#ifndef G_OS_WIN32
	if (with_links && nemo_archive_format_available (NEMO_ARCHIVE_FORMAT_RAR)) {
		check_links_run_fails (tmp);
	}
#endif

	purge_recycled (home);

	nemo_archive_set_mounts_for_test (NULL);
	g_free (mount_linked);
	g_free (mount_scratch);
	g_object_unref (manager);
	g_clear_pointer (&contents, g_hash_table_destroy);
	g_free (jdir);
	g_free (linked);
	g_free (outside);
	g_free (tmp);
	g_free (data_home);
	g_free (home);

	if (failures > 0) {
		return EXIT_FAILURE;
	}

	g_print ("archive combinations: %u runs, all checks passed\n", runs);
	return EXIT_SUCCESS;
}
