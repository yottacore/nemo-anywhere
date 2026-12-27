/* The scan behind the archive size totals, on a scratch tree: folder and
 * file links, a link back up that loops, one to itself, one that leads
 * nowhere, a .lnk, made-up nested, other, and share mounts, and on Windows a
 * junction and a junction loop. Each mix's total against what that mix lets
 * in, an option turned off and one turned on mid-scan, the gap between
 * reports, Cancel, and the app's own host on the same tree. Then the job's
 * list from the same walk, for each link choice. */

#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gio/gio.h>

#include "arc-host.h"
#include "arc-compress.h"
#include "arc-scan.h"
#include "arc-verify.h"
#include <libnemo-private/nemo-archive-host.h>
#include <libnemo-private/nemo-share.h>
#ifdef G_OS_WIN32
#include <libnemo-private/nemo-link-win32.h>
#endif

#include <eel/eel-analyzer.h>
#include "test-check.h"
#include "test-scratch.h"

#define SYM   ARC_FOLLOW_SYMLINKS
#define JUN   ARC_FOLLOW_JUNCTIONS
#define OTHER ARC_FOLLOW_OTHER_FS
#define NEVER 0x10u		/* needs more than any mix has */

#ifdef G_OS_WIN32
#define NESTED ARC_FOLLOW_OTHER_FS	/* Windows has no nested kind */
#else
#define NESTED ARC_FOLLOW_NESTED_FS
#endif

/* A file in the tree, what its shortest path needs, and the link it is
   reached through, which may not have been made. */
typedef struct {
	const char *path;
	guint64     bytes;
	guint       needs;
	const char *via;
	gboolean    there;
} Piece;

static Piece pieces[] = {
	{ "sel/a.bin",                1, 0,            NULL,      TRUE },
	{ "sel/sub/b.bin",            2, 0,            NULL,      TRUE },
	{ "sel/sub/deeper/c.bin",     4, 0,            NULL,      TRUE },
	{ "sel/shortcut.lnk",         8, 0,            NULL,      TRUE },
	{ "outside/f.bin",           16, SYM,          "flink",   TRUE },
	{ "outside/dir/g.bin",       32, SYM,          "dlink",   TRUE },
	{ "sel/nest/h.bin",          64, NESTED,       NULL,      TRUE },
	{ "sel/other/i.bin",        128, OTHER,        NULL,      TRUE },
	{ "sel/share/j.bin",        256, NEVER,        NULL,      TRUE },
	{ "sel/gate/k.bin",         512, 0,            NULL,      TRUE },
	{ "outside/jdir/l.bin",    1024, JUN,          "jlink",   FALSE },
	{ "nest2/m.bin",           2048, SYM | NESTED, "tonest",  TRUE },
	{ "other2/n.bin",          4096, SYM | OTHER,  "toother", TRUE },
	{ "sel/share/inner/p.bin", 8192, NEVER,        NULL,      TRUE },
	{ "outside/dir/deep/q.bin", 16384, SYM,        "dlink",   TRUE },
	{ "hold/x.bin",           32768, NEVER,        NULL,      TRUE },	/* not in sel */
};

typedef enum {
	FILE_LINK,
	FOLDER_LINK,
	JUNCTION_LINK,
} LinkKind;

typedef struct {
	const char *path;
	const char *target;	/* relative, or from the root for a junction */
	LinkKind    kind;
	gboolean    made;
} Link;

static Link links[] = {
	{ "sel/flink",     "../outside/f.bin", FILE_LINK,     FALSE },
	{ "sel/dlink",     "../outside/dir",   FOLDER_LINK,   FALSE },
	{ "sel/again",     "sub",              FOLDER_LINK,   FALSE },
	{ "sel/sub/loop",  "..",               FOLDER_LINK,   FALSE },
	{ "sel/self",      "self",             FILE_LINK,     FALSE },
	{ "sel/nowhere",   "missing",          FILE_LINK,     FALSE },
	{ "sel/tonest",    "../nest2",         FOLDER_LINK,   FALSE },
	{ "sel/toother",   "../other2",        FOLDER_LINK,   FALSE },
	{ "sel/toshare",   "share/inner",      FOLDER_LINK,   FALSE },
	/* Onto the share by its second hop. */
	{ "outside/toshare2", "../sel/share/inner", FOLDER_LINK, FALSE },
	{ "sel/hop",       "../outside/toshare2", FOLDER_LINK, FALSE },
	{ "lead",          "outside/dir",      FOLDER_LINK,   FALSE },
#ifdef G_OS_WIN32
	{ "sel/jlink",     "outside/jdir",     JUNCTION_LINK, FALSE },
	{ "sel/sub/jloop", "sel",              JUNCTION_LINK, FALSE },
#endif
};

static char *root;

/* Returns: (transfer full) */
static char *
at (const char *relative)
{
	char *path = g_build_filename (root, relative, NULL);
	char *c;

	for (c = path; *c != '\0'; c++) {
		if (*c == '/') {
			*c = G_DIR_SEPARATOR;
		}
	}
	return path;
}

static gboolean
link_made (const char *name)
{
	char *path = g_strconcat ("sel/", name, NULL);
	gboolean made = FALSE;
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (links); i++) {
		if (strcmp (links[i].path, path) == 0 || strcmp (links[i].path, name) == 0) {
			made = links[i].made;
		}
	}
	g_free (path);
	return made;
}

static gboolean
make_link (Link *link)
{
	char *path = at (link->path);
	GFile *file = g_file_new_for_path (path);
	gboolean made = FALSE;
#ifdef G_OS_WIN32
	char *target = link->kind == JUNCTION_LINK ? at (link->target) : g_strdup (link->target);
	char *folder = g_path_get_dirname (path);
	char *c;

	/* Every link in the table has a target. */
	g_assert (target != NULL);
	for (c = target; *c != '\0'; c++) {
		if (*c == '/') {
			*c = '\\';
		}
	}
	made = nemo_win32_link_create (target, path, folder,
				       link->kind == JUNCTION_LINK ? NEMO_LINK_JUNCTION
				       : link->kind == FOLDER_LINK ? NEMO_LINK_DIR_SYMLINK
				       : NEMO_LINK_FILE_SYMLINK, NULL);
	g_free (folder);
	g_free (target);
#else
	made = g_file_make_symbolic_link (file, link->target, NULL, NULL);
#endif
	/* wine says yes to a symlink and makes nothing. */
	made = made && g_file_query_file_type (file, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) != G_FILE_TYPE_UNKNOWN;
	g_object_unref (file);
	g_free (path);
	return made;
}

static gboolean
make_tree (void)
{
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (pieces); i++) {
		char *path = at (pieces[i].path);
		char *dir = g_path_get_dirname (path);
		char *bytes = g_malloc0 (pieces[i].bytes);
		gboolean ok;

		ok = g_mkdir_with_parents (dir, 0755) == 0 &&
		     g_file_set_contents (path, bytes, (gssize) pieces[i].bytes, NULL);
		g_free (bytes);
		g_free (dir);
		g_free (path);
		if (!ok) {
			return FALSE;
		}
	}

	for (i = 0; i < G_N_ELEMENTS (links); i++) {
		links[i].made = make_link (&links[i]);
		if (!links[i].made) {
			g_printerr ("note: no %s here\n", links[i].path);
		}
	}
	for (i = 0; i < G_N_ELEMENTS (pieces); i++) {
		if (pieces[i].via != NULL) {
			pieces[i].there = link_made (pieces[i].via);
		}
	}
	return TRUE;
}

/* What the selection sel puts in for a mix. */
static guint64
expected (guint mix)
{
	guint64 total = 0;
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (pieces); i++) {
		if (pieces[i].there && (pieces[i].needs & ~mix) == 0) {
			total += pieces[i].bytes;
		}
	}
	return total;
}

static guint
expected_files (guint mix)
{
	guint files = 0;
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (pieces); i++) {
		if (pieces[i].there && (pieces[i].needs & ~mix) == 0) {
			files++;
		}
	}
	return files;
}

/* Counted by where they lead. The links onto the share both lead to the
   same place, and are only counted when they would be followed. */
static guint
expected_shares (guint mix)
{
	guint shares = 0;

	if (mix & OTHER) {
		shares++;
		if ((mix & SYM) && (link_made ("toshare") || link_made ("hop"))) {
			shares++;
		}
	}
	return shares;
}

/* Made up, around the real scratch tree. The share is a cifs mount, nest
   and nest2 are in the root's pool, other and other2 on disks of their own.
   Returns: (transfer full) */
static ArcMountTable *
made_up_mounts (void)
{
	char *where[6] = { at (""), at ("sel/nest"), at ("nest2"), at ("sel/other"), at ("other2"), at ("sel/share") };
#ifdef G_OS_WIN32
	ArcMountEntry entries[] = {
		{ where[0], "\\\\?\\Volume{aaaa}\\", NULL },
		{ where[1], "\\\\?\\Volume{bbbb}\\", NULL },
		{ where[2], "\\\\?\\Volume{cccc}\\", NULL },
		{ where[3], "\\\\?\\Volume{dddd}\\", NULL },
		{ where[4], "\\\\?\\Volume{eeee}\\", NULL },
		{ where[5], NULL, NULL },
	};
	gboolean windows = TRUE;
#else
	ArcMountEntry entries[] = {
		{ where[0], "tank/scratch", "zfs" },
		{ where[1], "tank/scratch/nest", "zfs" },
		{ where[2], "tank/nest2", "zfs" },
		{ where[3], "/dev/sdz9", "ext4" },
		{ where[4], "/dev/sdy9", "ext4" },
		{ where[5], "//server/share", "cifs" },
	};
	gboolean windows = FALSE;
#endif
	ArcMountTable *table = arc_mount_table_new (entries, G_N_ELEMENTS (entries), windows);
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (where); i++) {
		g_free (where[i]);
	}
	return table;
}

/* What the fake host saw, and where its walk waits. */
typedef struct {
	GMutex     lock;
	GCond      cond;
	GPtrArray *listed;	/* "path\tattributes" */
	char      *gate;
	gboolean   at_gate;
	gboolean   open;
	char      *share;
	gboolean   blind;	/* see check_undescribed */
	char      *breaks;	/* the folder whose listing fails after one name */
	char      *refuses;	/* the folder that can't be opened */
} Fake;

static Fake fake;

static gboolean
is_under (const char *path,
	  const char *top)
{
	gsize n = strlen (top);

	return strncmp (path, top, n) == 0 && (path[n] == '\0' || G_IS_DIR_SEPARATOR (path[n]));
}

/* Hands out the real listing, less what the system would leave out for a
   name it won't describe. */
typedef struct {
	GFileEnumerator  parent;
	GFileEnumerator *real;
	gboolean         breaks;
	guint            given;
} Blind;
typedef GFileEnumeratorClass BlindClass;

GType blind_get_type (void);
G_DEFINE_TYPE (Blind, blind, G_TYPE_FILE_ENUMERATOR)

static GFileInfo *
blind_next_file (GFileEnumerator  *enumerator,
		 GCancellable     *cancellable,
		 GError          **error)
{
	Blind *self = (Blind *) enumerator;
	GFileInfo *info;
	const char *name;

	if (self->breaks && self->given++ > 0) {
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "the drive went away");
		return NULL;
	}
	info = g_file_enumerator_next_file (self->real, cancellable, error);
	name = info != NULL ? g_file_info_get_name (info) : NULL;
	if (self->breaks) {
		return info;
	}

	if (g_strcmp0 (name, "b.bin") == 0) {
		g_file_info_remove_attribute (info, G_FILE_ATTRIBUTE_STANDARD_SIZE);
	} else if (g_strcmp0 (name, "deeper") == 0) {
		g_file_info_remove_attribute (info, G_FILE_ATTRIBUTE_STANDARD_SIZE);
		g_file_info_remove_attribute (info, G_FILE_ATTRIBUTE_STANDARD_TYPE);
	}
	return info;
}

static gboolean
blind_close (GFileEnumerator  *enumerator,
	     GCancellable     *cancellable,
	     GError          **error)
{
	return g_file_enumerator_close (((Blind *) enumerator)->real, cancellable, error);
}

static void
blind_finalize (GObject *object)
{
	g_object_unref (((Blind *) object)->real);
	G_OBJECT_CLASS (blind_parent_class)->finalize (object);
}

static void
blind_init (G_GNUC_UNUSED Blind *self)
{
}

static void
blind_class_init (BlindClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = blind_finalize;
	klass->next_file = blind_next_file;
	klass->close_fn = blind_close;
}

static GFileEnumerator *
fake_children (gpointer             data,
	       GFile               *dir,
	       const char          *attributes,
	       GFileQueryInfoFlags  flags,
	       GCancellable        *cancellable,
	       GError             **error)
{
	const char *path = g_file_peek_path (dir);
	gboolean breaks = g_strcmp0 (path, fake.breaks) == 0;

	check (data == &fake);
	g_mutex_lock (&fake.lock);
	g_ptr_array_add (fake.listed, g_strdup_printf ("%s\t%s", path, attributes));
	if (fake.gate != NULL && strcmp (path, fake.gate) == 0) {
		g_clear_pointer (&fake.gate, g_free);
		fake.at_gate = TRUE;
		g_cond_broadcast (&fake.cond);
		while (!fake.open && !g_cancellable_is_cancelled (cancellable)) {
			g_cond_wait_until (&fake.cond, &fake.lock, g_get_monotonic_time () + G_TIME_SPAN_MILLISECOND * 20);
		}
	}
	g_mutex_unlock (&fake.lock);

	if (g_strcmp0 (path, fake.refuses) == 0) {
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED, "locked");
		return NULL;
	}
	if (breaks || (fake.blind && is_under (path, root) && g_str_has_suffix (path, G_DIR_SEPARATOR_S "sel" G_DIR_SEPARATOR_S "sub"))) {
		GFileEnumerator *real = g_file_enumerate_children (dir, attributes, flags, cancellable, error);
		Blind *blind;

		if (real == NULL) {
			return NULL;
		}
		blind = g_object_new (blind_get_type (), "container", dir, NULL);
		blind->real = real;
		blind->breaks = breaks;
		return G_FILE_ENUMERATOR (blind);
	}
	return g_file_enumerate_children (dir, attributes, flags, cancellable, error);
}

static gboolean
fake_leaves_for (gpointer    data,
		 const char *folder,
		 const char *path)
{
	char *full = g_canonicalize_filename (path, folder);
	gboolean leaves = is_under (full, fake.share) && !is_under (folder, fake.share);

	check (data == &fake);
	g_free (full);
	return leaves;
}

static const ArcHost fake_host = {
	.walk = { fake_children },
	.shares = { fake_leaves_for },
	.data = &fake,
};

static void
fake_reset (const char *gate)
{
	g_mutex_lock (&fake.lock);
	g_ptr_array_set_size (fake.listed, 0);
	g_free (fake.gate);
	fake.gate = gate != NULL ? at (gate) : NULL;
	fake.at_gate = FALSE;
	fake.open = FALSE;
	g_mutex_unlock (&fake.lock);
}

static void
fake_open (void)
{
	g_mutex_lock (&fake.lock);
	fake.open = TRUE;
	g_cond_broadcast (&fake.cond);
	g_mutex_unlock (&fake.lock);
}

static gboolean
fake_wait_at_gate (void)
{
	gint64 end = g_get_monotonic_time () + (gint64) (10 * test_slowness () * G_USEC_PER_SEC);
	gboolean there;

	g_mutex_lock (&fake.lock);
	while (!fake.at_gate && g_cond_wait_until (&fake.cond, &fake.lock, end)) {
	}
	there = fake.at_gate;
	g_mutex_unlock (&fake.lock);
	return there;
}

/* How many times a folder was listed, and whether with names only. */
static guint
times_listed (const char *relative,
	      gboolean   *names_only)
{
	char *path = at (relative);
	char *line = g_strconcat (path, "\t", NULL);
	guint times = 0;
	guint i;

	g_mutex_lock (&fake.lock);
	for (i = 0; i < fake.listed->len; i++) {
		const char *seen = g_ptr_array_index (fake.listed, i);

		if (g_str_has_prefix (seen, line)) {
			times++;
			if (names_only != NULL) {
				*names_only = strcmp (seen + strlen (line), "standard::name,standard::type") == 0;
			}
		}
	}
	g_mutex_unlock (&fake.lock);
	g_free (line);
	g_free (path);
	return times;
}

static gboolean
listed_under (const char *relative)
{
	char *path = at (relative);
	gboolean found = FALSE;
	guint i;

	g_mutex_lock (&fake.lock);
	for (i = 0; i < fake.listed->len && !found; i++) {
		char *seen = g_strdup (g_ptr_array_index (fake.listed, i));

		*strchr (seen, '\t') = '\0';
		found = is_under (seen, path);
		g_free (seen);
	}
	g_mutex_unlock (&fake.lock);
	g_free (path);
	return found;
}

/* Every report, and the narrowest gap between 2. */
typedef struct {
	ArcScanReport last;
	guint         count;
	gint64        at;
	gint64        gap;
	gboolean      free_in_report;
	ArcScan      *scan;
	guint         count_at_free;
} Seen;

static void
saw_report (gpointer             data,
	    const ArcScanReport *report)
{
	Seen *seen = data;
	gint64 now = g_get_monotonic_time ();

	if (seen->count > 0 && now - seen->at < seen->gap) {
		seen->gap = now - seen->at;
	}
	seen->last = *report;
	seen->count++;
	seen->at = now;

	if (seen->free_in_report && report->done) {
		arc_scan_free (seen->scan);
		seen->scan = NULL;
		seen->count_at_free = seen->count;
	}
}

static void
seen_reset (Seen *seen)
{
	memset (seen, 0, sizeof *seen);
	seen->gap = G_MAXINT64;
}

/* Until a report says done, or until the time runs out. */
static gboolean
run_until_done (Seen *seen)
{
	gint64 end = g_get_monotonic_time () + (gint64) (30 * test_slowness () * G_USEC_PER_SEC);

	while (!(seen->count > 0 && seen->last.done) && g_get_monotonic_time () < end) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
	return seen->count > 0 && seen->last.done;
}

static void
run_for (gint64 usecs)
{
	gint64 end = g_get_monotonic_time () + usecs;

	while (g_get_monotonic_time () < end) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
}

/* Returns: (transfer full): free with arc_scan_free */
static ArcScan *
scan_of (const ArcHost *host,
	 const char    *first,
	 const char    *second,
	 guint          follow)
{
	char *paths[3] = { at (first), second != NULL ? at (second) : NULL, NULL };
	ArcScan *scan = arc_scan_new (host, root, (const char * const *) paths, follow, FALSE, made_up_mounts ());

	g_free (paths[0]);
	g_free (paths[1]);
	return scan;
}

/* A whole scan, nothing in its way, waited for. Returns: (transfer full): free with arc_scan_free */
static ArcScan *
scan_through (Seen          *seen,
	      const ArcHost *host,
	      const char    *first,
	      const char    *second,
	      guint          follow)
{
	ArcScan *scan;

	seen_reset (seen);
	fake_reset (NULL);
	scan = scan_of (host, first, second, follow);
	arc_scan_start (scan, saw_report, seen);
	check (run_until_done (seen));
	return scan;
}

/* The gap is a floor, so it holds under load too. */
#define GAP_FLOOR (G_USEC_PER_SEC / 4 - G_TIME_SPAN_MILLISECOND)

static void
check_report_matches (const ArcScanReport *report,
		      guint                mix)
{
	guint sub;

	check (report->follow == mix);
	check (arc_scan_report_total (report) == expected (mix));
	/* Everything a mix that follows less lets in was walked too. */
	for (sub = 0; sub < ARC_MIX_COUNT; sub++) {
		if ((sub & ~mix) == 0 && report->totals[sub] != expected (sub)) {
			g_printerr ("mix %u, sub-mix %u: %" G_GUINT64_FORMAT " for %" G_GUINT64_FORMAT "\n",
				    mix, sub, report->totals[sub], expected (sub));
			failures++;
		}
	}
	check (report->files == expected_files (mix));
	check (report->shares == expected_shares (mix));
	check (report->unreadable == 0);
}

static void
check_every_mix (void)
{
	guint mix;

	for (mix = 0; mix < ARC_MIX_COUNT; mix++) {
		Seen seen;
		ArcScan *scan;
		gboolean names_only = FALSE;
		guint option;

		scan = scan_through (&seen, &fake_host, "sel", NULL, mix);
		check_report_matches (&seen.last, mix);

		for (option = SYM; option <= OTHER; option <<= 1) {
			guint64 change = (mix & option) ? expected (mix) - expected (mix & ~option) : 0;

			check (arc_scan_report_change (&seen.last, (ArcFollow) option) == change);
		}

		/* The share is never listed, nor even looked at in the folder
		   it is mounted in. */
		check (!listed_under ("sel/share"));
		check (times_listed ("sel", &names_only) == 1);
		check (names_only);
		/* Twice when the link to it comes first in the listing: by the
		   link, then again by the path that needs less. */
		check (times_listed ("sel/sub", NULL) >= 1 && times_listed ("sel/sub", NULL) <= ((mix & SYM) ? 2 : 1));
		check (seen.gap >= GAP_FLOOR);

		arc_scan_free (scan);
	}
}

/* Symlinks turned off while the walk waits inside a symlinked folder: it
   backs out without reading that folder, and goes on to the rest. */
static void
check_narrowed_mid_scan (void)
{
	guint all = ARC_FOLLOW_ALL;
	guint less = ARC_FOLLOW_ALL & ~SYM;
	Seen seen;
	ArcScan *scan;

	if (!link_made ("lead")) {
		g_printerr ("note: no symlinks here, so nothing to narrow\n");
		return;
	}

	seen_reset (&seen);
	fake_reset ("outside/dir");
	scan = scan_of (&fake_host, "lead", "sel", all);
	arc_scan_start (scan, saw_report, &seen);
	check (fake_wait_at_gate ());
	check (times_listed ("sel", NULL) == 0);

	arc_scan_set_follow (scan, less);
	fake_open ();
	check (run_until_done (&seen));

	check_report_matches (&seen.last, less);
	/* Nothing went in by a symlink after the change, so the mix with
	   everything on has only what the narrower one has: g and q, behind
	   the gate, never went in. */
	check (seen.last.totals[all] == expected (less));
	check (!listed_under ("outside/dir/deep"));
	check (times_listed ("sel", NULL) == 1);
	check (seen.gap >= GAP_FLOOR);

	arc_scan_free (scan);
}

/* Symlinks and nested turned on while the walk waits in the first folder:
   it starts again, and the list ends with each file once. */
static void
check_widened_mid_scan (void)
{
	guint less = 0;
	guint more = SYM | NESTED;
	Seen seen;
	ArcScan *scan;
	guint64 hold = 32768;

	seen_reset (&seen);
	fake_reset ("hold");
	scan = scan_of (&fake_host, "hold", "sel", less);
	arc_scan_start (scan, saw_report, &seen);
	check (fake_wait_at_gate ());

	arc_scan_set_follow (scan, more);
	fake_open ();
	check (run_until_done (&seen));

	check (seen.last.follow == more);
	check (arc_scan_report_total (&seen.last) == expected (more) + hold);
	check (seen.last.totals[less] == expected (less) + hold);
	check (seen.last.files == expected_files (more) + 1);
	check (times_listed ("hold", NULL) == 2);
	check (seen.gap >= GAP_FLOOR);

	/* Back to less is already walked: a report, and nothing listed. */
	fake_reset (NULL);
	seen.last.done = FALSE;
	arc_scan_set_follow (scan, less);
	check (run_until_done (&seen));
	check (seen.last.follow == less);
	check (arc_scan_report_total (&seen.last) == expected (less) + hold);
	check (times_listed ("hold", NULL) == 0);

	/* And on again too, since a pass by more finished. */
	seen.last.done = FALSE;
	arc_scan_set_follow (scan, more);
	check (run_until_done (&seen));
	check (arc_scan_report_total (&seen.last) == expected (more) + hold);
	check (times_listed ("sel", NULL) == 0);

	/* Something not walked yet starts it again. Not other filesystems,
	   which is what nested is on Windows. */
	seen.last.done = FALSE;
	arc_scan_set_follow (scan, more | JUN);
	check (run_until_done (&seen));
	check (arc_scan_report_total (&seen.last) == expected (more | JUN) + hold);
	check (times_listed ("sel", NULL) == 1);
	check (seen.gap >= GAP_FLOOR);

	arc_scan_free (scan);
}

static guint64
outside_bytes (void)
{
	guint64 total = 0;
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (pieces); i++) {
		if (g_str_has_prefix (pieces[i].path, "outside/")) {
			total += pieces[i].bytes;
		}
	}
	return total;
}

/* A folder reached by a link first and then by a path that needs nothing
   is walked again, so its files count in every mix. The other way round,
   once is enough. Roots go in order, so which comes first is known. */
static void
check_reached_twice (void)
{
	const char *orders[2][2] = { { "lead", "outside" }, { "outside", "lead" } };
	guint i;

	if (!link_made ("lead")) {
		return;
	}
	for (i = 0; i < 2; i++) {
		Seen seen;
		ArcScan *scan;

		scan = scan_through (&seen, &fake_host, orders[i][0], orders[i][1], SYM);
		check (seen.last.totals[0] == outside_bytes ());
		check (seen.last.totals[SYM] == outside_bytes ());
		check (times_listed ("outside/dir", NULL) == (i == 0 ? 2 : 1));
		arc_scan_free (scan);
	}
}

/* A name listed with no size, as in a folder that can be read but not
   searched, and one with no type either, as a system file in
   System Volume Information. Neither goes in the list, nor anything below
   them; both count as unreadable. b.bin has no size, deeper no type, so
   c.bin is never seen. */
static void
check_undescribed (void)
{
	guint mixes[] = { 0, ARC_FOLLOW_ALL };
	guint i;

	fake.blind = TRUE;
	for (i = 0; i < G_N_ELEMENTS (mixes); i++) {
		Seen seen;
		ArcScan *scan;

		scan = scan_through (&seen, &fake_host, "sel", NULL, mixes[i]);
		check (arc_scan_report_total (&seen.last) == expected (mixes[i]) - 2 - 4);
		check (seen.last.files == expected_files (mixes[i]) - 2);
		check (seen.last.unreadable == 2);
		arc_scan_free (scan);
	}
	fake.blind = FALSE;
}

/* A listing that fails partway had more to say. The folder counts as unreadable, and an archive that has all the walk was given still isn't whole, though the check's walk stops at the same place. */
static void
check_listing_breaks (void)
{
	Seen seen;
	ArcScan *scan;
	ArcSettings settings = { { NULL }, 1 };
	ArcOptions options;
	ArcCompress *job;
	char *cut = at ("cut");
	char *one = at ("cut/one.bin");
	char *two = at ("cut/two.bin");
	char *path = at ("cut.zip");
	GFile *top = g_file_new_for_path (root);
	GFile *archive = g_file_new_for_path (path);
	GList *sources = g_list_prepend (NULL, g_file_new_for_path (cut));
	char *reason = NULL;
	guint pass;

	check (g_mkdir (cut, 0700) == 0);
	check (g_file_set_contents (one, "1", 1, NULL));
	check (g_file_set_contents (two, "22", 2, NULL));
	arc_options_init (&options);
	options.format = ARC_FORMAT_ZIP;

	/* Broken, then whole, so the check is shown to pass on this tree. */
	for (pass = 0; pass < 2; pass++) {
		gboolean broken = pass == 0;

		fake.breaks = broken ? g_strdup (cut) : NULL;
		scan = scan_through (&seen, &fake_host, "cut", NULL, 0);
		check (seen.last.unreadable == (broken ? 1u : 0u));
		check (seen.last.files == (broken ? 1u : 2u));
		arc_scan_free (scan);

		job = arc_compress_new (&fake_host, &settings, &options, NULL, top);
		arc_compress_add (job, sources, archive);
		arc_compress_run (job);
		check (arc_compress_succeeded (job));
		arc_compress_free (job);
		check (arc_verify (&fake_host, archive, sources, &options, ARC_BACKEND_LIBARCHIVE, NULL, &reason) == !broken);
		check ((reason != NULL) == broken);
		g_clear_pointer (&reason, g_free);
		g_clear_pointer (&fake.breaks, g_free);
	}

	arc_options_clear (&options);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (archive);
	g_object_unref (top);
	g_free (path);
	g_free (two);
	g_free (one);
	g_free (cut);
}

/* Cancel while the walk waits: it stops, and nothing is reported after. */
static void
check_cancel (void)
{
	Seen seen;
	ArcScan *scan;
	guint count;
	gint64 start;

	seen_reset (&seen);
	fake_reset ("sel/sub");
	scan = scan_of (&fake_host, "sel", NULL, ARC_FOLLOW_ALL);
	arc_scan_start (scan, saw_report, &seen);
	check (fake_wait_at_gate ());
	run_for (G_USEC_PER_SEC / 2);

	count = seen.count;
	start = g_get_monotonic_time ();
	arc_scan_free (scan);
	check (g_get_monotonic_time () - start < (gint64) (5 * test_slowness () * G_USEC_PER_SEC));
	run_for (G_USEC_PER_SEC / 2);
	check (seen.count == count);

	/* And from inside the report, which is where a dialog's OK may be. */
	seen_reset (&seen);
	fake_reset (NULL);
	seen.free_in_report = TRUE;
	seen.scan = scan_of (&fake_host, "sel", NULL, 0);
	arc_scan_start (seen.scan, saw_report, &seen);
	check (run_until_done (&seen));
	check (seen.scan == NULL);
	run_for (G_USEC_PER_SEC / 2);
	check (seen.count == seen.count_at_free);
}

/* No walk to ask: every folder is unreadable, nothing counts, it ends. With
   no share check, every link and mount might be a share, so each is left
   out. */
static void
check_bare_host (void)
{
	ArcHost walk_only = { .walk = { fake_children }, .data = &fake };
	Seen seen;
	ArcScan *scan;

	scan = scan_through (&seen, NULL, "sel", NULL, ARC_FOLLOW_ALL);
	check (arc_scan_report_total (&seen.last) == 0);
	check (seen.last.unreadable == 1);
	arc_scan_free (scan);

	scan = scan_through (&seen, &walk_only, "sel", NULL, ARC_FOLLOW_ALL);
	check (arc_scan_report_total (&seen.last) == expected (0));
	check (seen.last.shares >= 3);
	check (!listed_under ("sel/share"));
	check (!listed_under ("sel/nest"));
	check (!listed_under ("outside"));
	arc_scan_free (scan);
}

/* The app's host on the same tree: its walk, and its share check with the
   share folder made one for the test. */
static void
check_app_host (void)
{
	char *share = at ("sel/share");
	const char *shares[] = { share, NULL };
	ArcHost host;
	Seen seen;
	ArcScan *scan;

	nemo_archive_host_init (&host);
	nemo_share_set_roots_for_test (shares);

	scan = scan_through (&seen, &host, "sel", NULL, ARC_FOLLOW_ALL);
	check_report_matches (&seen.last, ARC_FOLLOW_ALL);
	arc_scan_free (scan);

	nemo_share_set_roots_for_test (NULL);
	g_free (share);
}

static const ArcItem *
item_named (const ArcScanList *list,
	    const char        *name)
{
	guint i;

	for (i = 0; i < list->items->len; i++) {
		const ArcItem *item = g_ptr_array_index (list->items, i);

		if (strcmp (item->name, name) == 0) {
			return item;
		}
	}
	return NULL;
}

static gboolean
named_in (GPtrArray  *names,
	  const char *name)
{
	guint i;

	for (i = 0; i < names->len; i++) {
		if (strcmp (g_ptr_array_index (names, i), name) == 0) {
			return TRUE;
		}
	}
	return FALSE;
}

static ArcScanList *
list_of (ArcLinkChoice symlinks,
	 gboolean      filesystems,
	 guint         stores)
{
	char *sel = at ("sel");
	const char *paths[] = { sel, NULL };
	ArcLinkOptions link_opts;
	ArcScanList *list;

	arc_link_options_init (&link_opts);
	link_opts.symlinks = symlinks;
	link_opts.follow_nested = filesystems;
	link_opts.follow_other = filesystems;
	fake_reset (NULL);
	list = arc_scan_list (&fake_host, root, paths, &link_opts, stores, made_up_mounts (), NULL, NULL, NULL);
	g_free (sel);
	/* NULL only when canceled, and nothing can cancel this. Every check
	   after it reads the list. */
	if (list == NULL) {
		EEL_ANALYZER_SKIP ("infinite-loop") // g_error's for (;;) after a fatal g_log
		g_error ("arc_scan_list gave no list");
		EEL_ANALYZER_END
	}
	return list;
}

/* Every symlink in sel itself. */
static const char * const in_sel[] = { "flink", "dlink", "again", "self", "nowhere", "tonest", "toother", "toshare", "hop" };

/* Junctions go by Symlinks' choice, with what the library stores. */
#define LIBRARY_STORES (ARC_STORES_SYMLINKS | ARC_STORES_JUNCTIONS_AS_SYMLINKS)

typedef struct {
	guint  warnings;
	guint  trashed;
	char  *primary;
	char  *details;
} Told;

static Told told;

static void
told_warning (G_GNUC_UNUSED gpointer data,
	      const char *primary,
	      const char *details)
{
	told.warnings++;
	g_free (told.primary);
	g_free (told.details);
	told.primary = g_strdup (primary);
	told.details = g_strdup (details);
}

static void
told_trash (G_GNUC_UNUSED gpointer data,
	    GList *files)
{
	told.trashed += g_list_length (files);
}

/* Compresses the names in root, in one archive or one each, and keeps what was said at the end. */
static void
compress_telling (const char * const *names,
		  gboolean            each,
		  gboolean            delete_sources)
{
	ArcHost host = fake_host;
	ArcSettings settings = { { NULL }, 1 };
	ArcOptions options;
	ArcCompress *job;
	GFile *top = g_file_new_for_path (root);
	GPtrArray *made = g_ptr_array_new_with_free_func (g_object_unref);
	GList *all = NULL;
	guint i;

	g_clear_pointer (&told.primary, g_free);
	g_clear_pointer (&told.details, g_free);
	told.warnings = told.trashed = 0;
	host.ask.warning = told_warning;
	host.deletes.trash_by_user = told_trash;

	arc_options_init (&options);
	options.format = ARC_FORMAT_ZIP;
	options.delete_sources = delete_sources;
	job = arc_compress_new (&host, &settings, &options, NULL, top);
	for (i = 0; names[i] != NULL; i++) {
		GFile *source = g_file_get_child (top, names[i]);

		all = g_list_append (all, source);
		if (each || names[i + 1] == NULL) {
			char *name = g_strdup_printf ("told-%u.zip", i);
			GFile *archive = g_file_get_child (top, name);

			arc_compress_add (job, all, archive);
			g_ptr_array_add (made, archive);
			g_list_free_full (all, g_object_unref);
			all = NULL;
			g_free (name);
		}
	}
	arc_compress_run (job);
	check (arc_compress_succeeded (job));
	arc_compress_finish (job);
	arc_compress_free (job);

	for (i = 0; i < made->len; i++) {
		check (g_file_delete (g_ptr_array_index (made, i), NULL, NULL));
	}
	g_ptr_array_unref (made);
	arc_options_clear (&options);
	g_object_unref (top);
}

/* A folder that couldn't be opened, or only partway listed, went in empty or short without a warning (2026122417192554). */
static void
check_unreadable_named (void)
{
	static const char * const both[] = { "told", "plain", NULL };
	char *plain = at ("plain");
	char *locked = at ("told/locked");
	char *open = at ("told/open");
	char *in_plain = at ("plain/a.bin");
	char *in_locked = at ("told/locked/a.bin");
	char *in_open = at ("told/open/a.bin");
	char *more = at ("told/open/b.bin");
	guint each;

	check (g_mkdir_with_parents (plain, 0700) == 0);
	check (g_mkdir_with_parents (locked, 0700) == 0);
	check (g_mkdir_with_parents (open, 0700) == 0);
	check (g_file_set_contents (in_plain, "1", 1, NULL));
	check (g_file_set_contents (in_locked, "1", 1, NULL));
	check (g_file_set_contents (in_open, "1", 1, NULL));
	check (g_file_set_contents (more, "1", 1, NULL));

	fake_reset (NULL);
	for (each = 0; each < 2; each++) {
		compress_telling (both, each == 1, FALSE);
		check (told.warnings == 0);

		fake.refuses = g_strdup (locked);
		compress_telling (both, each == 1, FALSE);
		check (told.warnings == 1);
		check (told.details != NULL && g_str_has_suffix (told.details, "\ntold/locked"));

		/* The originals stay, and one dialog says both. */
		compress_telling (both, each == 1, TRUE);
		check (told.warnings == 1);
		check (told.details != NULL && strstr (told.details, "\ntold/locked") != NULL);
		check (told.trashed == each);

		fake.breaks = g_strdup (open);
		compress_telling (both, each == 1, FALSE);
		check (told.warnings == 1);
		check (told.details != NULL && strstr (told.details, "\ntold/locked") != NULL && strstr (told.details, "\ntold/open") != NULL);
		check (told.details != NULL && strstr (told.details, "plain") == NULL);
		g_clear_pointer (&fake.refuses, g_free);

		compress_telling (both, each == 1, FALSE);
		check (told.warnings == 1);
		check (told.details != NULL && g_str_has_suffix (told.details, "\ntold/open"));
		g_clear_pointer (&fake.breaks, g_free);
	}

	/* The locked folder is all that was picked. */
	fake.refuses = g_strdup (plain);
	compress_telling ((const char * const[]) { "plain", NULL }, FALSE, FALSE);
	check (told.warnings == 1);
	check (told.details != NULL && g_str_has_suffix (told.details, "\nplain"));
	g_clear_pointer (&fake.refuses, g_free);

	g_clear_pointer (&told.primary, g_free);
	g_clear_pointer (&told.details, g_free);
	g_free (more);
	g_free (in_open);
	g_free (in_locked);
	g_free (in_plain);
	g_free (open);
	g_free (locked);
	g_free (plain);
}

/* The job's own list. Ignore leaves links out by name, and the mounts too with the filesystem options off. */
static void
check_list_ignore (void)
{
	ArcScanList *list;
	const ArcItem *item;
	gsize i;

	list = list_of (ARC_LINK_IGNORE, FALSE, LIBRARY_STORES);
	item = item_named (list, "sel/a.bin");
	check (item != NULL && item->kind == ARC_ITEM_FILE);
	check (item_named (list, "sel/sub/deeper/c.bin") != NULL);
	check (item_named (list, "sel/shortcut.lnk") != NULL);
	check (item_named (list, "sel/sub") != NULL && item_named (list, "sel/sub")->kind == ARC_ITEM_FOLDER);
	check (item_named (list, "sel/nest/h.bin") == NULL && named_in (list->left_out, "sel/nest"));
	check (item_named (list, "sel/other/i.bin") == NULL && named_in (list->left_out, "sel/other"));
	check (item_named (list, "sel/share/j.bin") == NULL && named_in (list->left_out, "sel/share"));
	for (i = 0; i < G_N_ELEMENTS (in_sel); i++) {
		char *name = g_strconcat ("sel/", in_sel[i], NULL);

		check (!link_made (in_sel[i]) || (named_in (list->left_out, name) && item_named (list, name) == NULL));
		g_free (name);
	}
	check (list->files == expected_files (0));
	check (list->bytes == expected (0));
	check (list->unreadable->len == 0);
	arc_scan_list_free (list);
}

/* Store puts each link in as itself, the one that leads nowhere too. */
static void
check_list_store (void)
{
	ArcScanList *list;
	const ArcItem *item;
	gsize i;

	list = list_of (ARC_LINK_STORE_SYMLINK, TRUE, LIBRARY_STORES);
	for (i = 0; i < G_N_ELEMENTS (in_sel); i++) {
		char *name = g_strconcat ("sel/", in_sel[i], NULL);

		item = item_named (list, name);
		check (!link_made (in_sel[i]) || (item != NULL && item->kind == ARC_ITEM_LINK && item->target != NULL));
		g_free (name);
	}
	item = item_named (list, "sel/flink");
	check (!link_made ("flink") || (item != NULL && (g_strcmp0 (item->target, "../outside/f.bin") == 0 || g_strcmp0 (item->target, "..\\outside\\f.bin") == 0)));
	check (item_named (list, "sel/nest/h.bin") != NULL);
	check (item_named (list, "sel/other/i.bin") != NULL);
	check (item_named (list, "sel/share/inner/p.bin") != NULL);
	check (list->left_out->len == 0);
	item = item_named (list, "sel/jlink");
	check (!link_made ("jlink") || (item != NULL && item->kind == ARC_ITEM_LINK && item->junction));
	arc_scan_list_free (list);

	/* A store the writer can't do is Ignore. */
	list = list_of (ARC_LINK_STORE_SYMLINK, TRUE, 0);
	check (!link_made ("flink") || named_in (list->left_out, "sel/flink"));
	check (item_named (list, "sel/flink") == NULL);
	arc_scan_list_free (list);
}

/* Follow puts in what the links lead to under their own names, and the one that leads nowhere as a link. A share is followed, since OK was the person's action. */
static void
check_list_follow (void)
{
	ArcScanList *list;

	list = list_of (ARC_LINK_FOLLOW, TRUE, LIBRARY_STORES);
	if (link_made ("flink")) {
		char *real = at ("outside/f.bin");
		const ArcItem *item = item_named (list, "sel/flink");

		check (item != NULL && item->kind == ARC_ITEM_FILE && item->bytes == 16 &&
		       item->needs == ARC_FOLLOW_SYMLINKS && g_strcmp0 (item->path, real) == 0);
		g_free (real);
	}
	check (!link_made ("dlink") || item_named (list, "sel/dlink/deep/q.bin") != NULL);
	check (!link_made ("nowhere") || (item_named (list, "sel/nowhere") != NULL &&
					  item_named (list, "sel/nowhere")->kind == ARC_ITEM_LINK));
	check (!link_made ("self") || (item_named (list, "sel/self") != NULL &&
				       item_named (list, "sel/self")->kind == ARC_ITEM_LINK));
	check (!link_made ("tonest") || item_named (list, "sel/tonest/m.bin") != NULL);
	check (!link_made ("toother") || item_named (list, "sel/toother/n.bin") != NULL);
	/* Back up into the selection, which was walked by a path needing less. */
	check (item_named (list, "sel/sub/loop") == NULL && !named_in (list->left_out, "sel/sub/loop"));
	check (item_named (list, "sel/sub/loop/a.bin") == NULL);
	/* Named, so a program walking for itself can be told to leave it out. */
	check (!link_made ("sub/loop") || named_in (list->again, "sel/sub/loop"));
	check (!link_made ("nowhere") || (item_named (list, "sel/nowhere") != NULL && item_named (list, "sel/nowhere")->nowhere));
	check (!link_made ("flink") || (item_named (list, "sel/flink") != NULL && !item_named (list, "sel/flink")->nowhere));
	check (item_named (list, "sel/share/j.bin") != NULL);
	check (!link_made ("jlink") || item_named (list, "sel/jlink/l.bin") != NULL);
	check (list->left_out->len == 0);
	check (list->unreadable->len == 0);
	arc_scan_list_free (list);
}

/* Follow with the filesystems off: the links that cross are left out by name, like the mounts. */
static void
check_list_follow_no_crossing (void)
{
	ArcScanList *list;

	list = list_of (ARC_LINK_FOLLOW, FALSE, LIBRARY_STORES);
	check (!link_made ("tonest") || named_in (list->left_out, "sel/tonest"));
	check (!link_made ("toother") || named_in (list->left_out, "sel/toother"));
	check (item_named (list, "sel/tonest/m.bin") == NULL);
	check (!link_made ("flink") || item_named (list, "sel/flink") != NULL);
	arc_scan_list_free (list);
}

static void
check_list_canceled (void)
{
	GCancellable *stopped = g_cancellable_new ();
	char *sel = at ("sel");
	const char *paths[] = { sel, NULL };
	ArcLinkOptions link_opts;

	g_cancellable_cancel (stopped);
	arc_link_options_init (&link_opts);
	check (arc_scan_list (&fake_host, root, paths, &link_opts, 0, made_up_mounts (), stopped, NULL, NULL) == NULL);
	g_object_unref (stopped);
	g_free (sel);
}

int
main (G_GNUC_UNUSED int argc,
      G_GNUC_UNUSED char **argv)
{
	GError *error = NULL;
	char *made;

	made = test_scratch_dir ("arc-scan-XXXXXX", &error);
	if (made == NULL) {
		g_printerr ("no scratch folder: %s\n", error->message);
		return EXIT_FAILURE;
	}
#ifdef G_OS_WIN32
	root = made;
#else
	{
		/* The scan goes by real paths, and the made-up mounts have to
		   match. */
		char *real = realpath (made, NULL);

		g_free (made);
		if (real == NULL) {
			g_printerr ("no real path for the scratch folder\n");
			return EXIT_FAILURE;
		}
		root = g_strdup (real);
		free (real);
	}
#endif

	if (!make_tree ()) {
		g_printerr ("could not make the tree\n");
		return EXIT_FAILURE;
	}

	g_mutex_init (&fake.lock);
	g_cond_init (&fake.cond);
	fake.listed = g_ptr_array_new_with_free_func (g_free);
	fake.share = at ("sel/share");

	check_every_mix ();
	check_narrowed_mid_scan ();
	check_widened_mid_scan ();
	check_reached_twice ();
	check_undescribed ();
	check_listing_breaks ();
	check_unreadable_named ();
	check_cancel ();
	check_bare_host ();
	check_app_host ();
	check_list_ignore ();
	check_list_store ();
	check_list_follow ();
	check_list_follow_no_crossing ();
	check_list_canceled ();

	g_ptr_array_unref (fake.listed);
	g_free (fake.share);
	g_free (fake.gate);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
