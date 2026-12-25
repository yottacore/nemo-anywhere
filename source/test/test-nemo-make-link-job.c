/* Make link, through the real job, with what the dialog would have answered
 * handed in up front.
 *
 * Argument: "relative" (default), "absolute", "hardlink", "junction",
 * "shortcut", "shortcut-portable" (the same, under home, where a variable
 * covers the files), "names" for what links made beside their originals
 * are called, "every" for every answer the dialog can give, made both beside
 * the originals and in another folder, "redo" for links made again after
 * an undo, or "shortcut-upper" for shortcuts to shortcuts named .LNK and
 * .Lnk, which keep their names.
 */

#include "test.h"

#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-file-undo-manager.h>
#include <libnemo-private/nemo-link-copy.h>
#ifdef G_OS_WIN32
#include <libnemo-private/nemo-shortcut-win32.h>
#endif
#include <libnemo-private/nemo-lnk.h>

#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"
#include "test-wine.h"

#define JOB_SECONDS 20

/* Where links are made from and to, which can be one folder. */
typedef struct {
	char *root;
	char *from;
	char *to;
	char *payload;	/* a file and a folder in from */
	char *folder;
} Place;

static gboolean job_finished;
static gboolean job_succeeded;
static GtkWidget *window;
static guint supported;		/* the kinds of link there can be in the place */
static Place place;		/* the run's own. The ones with many cases make more in its root */
static gboolean portable;	/* a variable covers the place, so a shortcut has that path too */

static void
job_done (G_GNUC_UNUSED GHashTable *debuting_uris,
          gboolean success,
          G_GNUC_UNUSED gpointer data)
{
	job_succeeded = success;
	job_finished = TRUE;
	gtk_main_quit ();
}

static NemoLinkKind
kind_of (const char *path)
{
	GFile *file = g_file_new_for_path (path);
	NemoLinkKind kind = nemo_link_kind (file, NULL);

	g_object_unref (file);
	return kind;
}

static char *
target_of (const char *path)
{
	GFile *file = g_file_new_for_path (path);
	char *target = NULL;

	nemo_link_read_target (file, &target, NULL);
	g_object_unref (file);
	return target;
}

static char *
uri_of (const char *path)
{
	return g_filename_to_uri (path, NULL, NULL);
}

/* The flag word in the header says which parts went in. */
#define HAS_LINK_INFO 0x002
#define HAS_RELATIVE  0x008
#define HAS_ENV       0x200

static guint32
lnk_flags (const char *lnk_path)
{
	char *bytes = NULL;
	gsize length = 0;
	guint32 flags = 0;

	if (g_file_get_contents (lnk_path, &bytes, &length, NULL) && length >= 0x4c) {
		flags = ((guint8) bytes[20]) | ((guint8) bytes[21] << 8);
	}
	g_free (bytes);

	return flags;
}

/* The shortcut at lnk_path leads to want, read the way this platform reads
   one, with the absolute and relative paths in it. With check_env, a
   variable covers want, so the portable path must be there too. */
static void
check_shortcut (const char *lnk_path, const char *want, gboolean check_env)
{
	guint32 flags = lnk_flags (lnk_path);

#ifdef G_OS_WIN32
	char *target = NULL;

	check (nemo_shortcut_win32_read (lnk_path, &target, NULL));
	check (target != NULL && g_ascii_strcasecmp (target, want) == 0);
	g_free (target);
#else
	NemoLnk lnk;
	char *uri, *want_uri = uri_of (want);

	check (nemo_lnk_read (lnk_path, &lnk));
	uri = nemo_lnk_resolve (lnk_path, &lnk);
	check (g_strcmp0 (uri, want_uri) == 0);
	check (nemo_lnk_is_dir (&lnk) == g_file_test (want, G_FILE_TEST_IS_DIR));
	nemo_lnk_clear (&lnk);
	g_free (uri);
	g_free (want_uri);
#endif
	check ((flags & HAS_LINK_INFO) != 0);
	/* Wine's shell writes neither the relative path nor the variable. */
	if (test_under_wine ()) {
		static gboolean said;

		if (!said) {
			g_print ("SKIP relative and portable paths (wine's shell writes neither)\n");
			said = TRUE;
		}
		return;
	}
	check ((flags & HAS_RELATIVE) != 0);
	/* Only where a variable covers the target, which it does here for the
	   portable run alone, so only that one is checked. */
	if (check_env) {
		check ((flags & HAS_ENV) != 0);
	}
}

static void
make_place (const char *root, gboolean beside, Place *made)
{
	made->root = g_strdup (root);
	made->from = g_build_filename (root, "from", NULL);
	made->to = beside ? g_strdup (made->from) : g_build_filename (root, "to", NULL);
	made->payload = g_build_filename (made->from, "payload.txt", NULL);
	made->folder = g_build_filename (made->from, "folder", NULL);
	check (g_mkdir_with_parents (made->folder, 0700) == 0);
	check (g_mkdir_with_parents (made->to, 0700) == 0);
	check (g_file_set_contents (made->payload, "payload", -1, NULL));
}

/* The files stay, for the scratch folder's own cleanup. */
static void
clear_place (Place *made)
{
	g_free (made->root);
	g_free (made->from);
	g_free (made->to);
	g_free (made->payload);
	g_free (made->folder);
}

static gboolean
run_link_job (GList *uris, const char *dir, const NemoLinkOptions *options)
{
	g_autofree char *dir_uri = uri_of (dir);
	NemoLinkOptions asked = *options;

	job_finished = FALSE;
	job_succeeded = FALSE;
	nemo_file_operations_symlink (uris, NULL, dir_uri, &asked, window, job_done, NULL);
	test_main_until (JOB_SECONDS, "the link job");

	return job_finished && job_succeeded;
}

/* One job for either or both of the pair. */
static gboolean
link_pair (const Place *at, const NemoLinkOptions *options, gboolean with_file, gboolean with_folder)
{
	GList *uris = NULL;
	gboolean made;

	if (with_file) {
		uris = g_list_append (uris, uri_of (at->payload));
	}
	if (with_folder) {
		uris = g_list_append (uris, uri_of (at->folder));
	}
	made = run_link_job (uris, at->to, options);
	g_list_free_full (uris, g_free);

	return made;
}

static void
check_named (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	if (!g_file_test (path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK)) {
		g_printerr ("FAIL: no \"%s\"\n", name);
		failures++;
	}
	g_free (path);
}

/* Beside its original a link says what kind it is, and the extension stays
   last except on a shortcut. Elsewhere the name is kept, which the other
   runs check. */
static void
check_names (void)
{
	NemoLinkOptions options = { NEMO_MAKE_SYMLINK, NEMO_MAKE_SYMLINK, TRUE };
	const char *dir = place.from;
	Place beside = place;

	beside.to = place.from;
	if (supported & NEMO_LINK_FILE_SYMLINK) {
		check (link_pair (&beside, &options, TRUE, TRUE));
		check_named (dir, "payload - symlink.txt");
		check_named (dir, "folder - symlink");

		check (link_pair (&beside, &options, TRUE, TRUE));
		check_named (dir, "payload - symlink 2.txt");
		check_named (dir, "folder - symlink 2");
	} else {
		g_printerr ("note: no symlinks here, only hardlink and shortcut names checked\n");
	}

	options.file_kind = NEMO_MAKE_HARDLINK;
	check (link_pair (&beside, &options, TRUE, FALSE));
	check_named (dir, "payload - hardlink.txt");

	options.file_kind = NEMO_MAKE_SHORTCUT;
	options.folder_kind = NEMO_MAKE_SHORTCUT;
	check (link_pair (&beside, &options, TRUE, TRUE));
	check_named (dir, "payload.txt - shortcut.lnk");
	check_named (dir, "folder - shortcut.lnk");

	check (link_pair (&beside, &options, TRUE, FALSE));
	check_named (dir, "payload.txt - shortcut 2.lnk");
}

/* Made in another folder a shortcut keeps the whole name, and one already
   ending in .lnk in any case gets no second one. */
static void
check_upper_lnk (void)
{
	NemoLinkOptions options = { NEMO_MAKE_SHORTCUT, NEMO_MAKE_SHORTCUT, TRUE };
	const char *names[] = { "notes.LNK", "old.Lnk" };
	GList *uris = NULL;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		char *path = g_build_filename (place.from, names[i], NULL);

		check (nemo_lnk_write (path, place.from, FALSE, NULL));
		uris = g_list_append (uris, uri_of (path));
		g_free (path);
	}

	check (run_link_job (uris, place.to, &options));

	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		char *made = g_build_filename (place.to, names[i], NULL);
		char *doubled = g_strconcat (made, ".lnk", NULL);
		char *original = g_build_filename (place.from, names[i], NULL);

		check_named (place.to, names[i]);
		if (g_file_test (doubled, G_FILE_TEST_EXISTS)) {
			g_printerr ("FAIL: \"%s\" got a second .lnk\n", names[i]);
			failures++;
		}
#ifdef G_OS_WIN32
		/* The shell may take a .lnk target its own way; the name is what
		   this checks. */
		{
			char *target = NULL;

			check (nemo_shortcut_win32_read (made, &target, NULL));
			g_free (target);
		}
#else
		check_shortcut (made, original, FALSE);
#endif
		g_free (original);
		g_free (doubled);
		g_free (made);
	}

	g_list_free_full (uris, g_free);
}

static const char *
make_word (NemoMakeLink kind)
{
	switch (kind) {
	case NEMO_MAKE_JUNCTION:
		return "junction";
	case NEMO_MAKE_HARDLINK:
		return "hardlink";
	case NEMO_MAKE_SHORTCUT:
		return "shortcut";
	default:
		return "symlink";
	}
}

/* What a link made from name comes out called: beside its original it says
   what it is, before the extension except on a shortcut. */
static char *
made_name (const char *name, NemoMakeLink kind, gboolean beside)
{
	const char *dot = strrchr (name, '.');
	char *stem;
	char *made;

	if (kind == NEMO_MAKE_SHORTCUT) {
		return beside ? g_strdup_printf ("%s - shortcut.lnk", name)
			      : g_strdup_printf ("%s.lnk", name);
	}
	if (!beside) {
		return g_strdup (name);
	}

	stem = dot != NULL ? g_strndup (name, dot - name) : g_strdup (name);
	made = g_strdup_printf ("%s - %s%s", stem, make_word (kind), dot != NULL ? dot : "");
	g_free (stem);
	return made;
}

/* A hardlink is a second name: written through it, seen through the original. */
static gboolean
written_through (const char *path, const char *original)
{
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	FILE *fp = g_fopen (path, "ab");

	if (fp == NULL) {
		return FALSE;
	}
	fputs (" more", fp);

	return fclose (fp) == 0 && test_reads_as (original, "payload more");
}

/* One link, whatever kind was asked for, checked against what it was made
   from. */
static void
check_made (const char *dir, const char *made, const char *original,
	    NemoMakeLink kind, gboolean is_dir, const NemoLinkOptions *options)
{
	char *path = g_build_filename (dir, made, NULL);
	char *target;

	if (!g_file_test (path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK)) {
		g_printerr ("FAIL: no \"%s\"\n", made);
		failures++;
		g_free (path);
		return;
	}

	switch (kind) {
	case NEMO_MAKE_SYMLINK:
		check (kind_of (path) == (is_dir ? NEMO_LINK_DIR_SYMLINK : NEMO_LINK_FILE_SYMLINK));
		target = target_of (path);
		check (target != NULL && g_path_is_absolute (target) == !options->relative);
		g_free (target);
		if (is_dir) {
			check (g_file_test (path, G_FILE_TEST_IS_DIR));
		} else {
			check (test_reads_as (path, "payload"));
		}
		break;
	case NEMO_MAKE_JUNCTION:
		check (kind_of (path) == NEMO_LINK_JUNCTION);
		check (g_file_test (path, G_FILE_TEST_IS_DIR));
		break;
	case NEMO_MAKE_HARDLINK:
		check (kind_of (path) == NEMO_LINK_NONE);
		check (written_through (path, original));
		break;
	default:
		check_shortcut (path, original, FALSE);
		break;
	}

	g_free (path);
}

/* What link_pair made, by the names it should have. */
static void
check_pair (const Place *at, const NemoLinkOptions *options, gboolean beside, gboolean with_file, gboolean with_folder)
{
	if (with_file) {
		g_autofree char *made = made_name ("payload.txt", options->file_kind, beside);

		check_made (at->to, made, at->payload, options->file_kind, FALSE, options);
	}
	if (with_folder) {
		g_autofree char *made = made_name ("folder", options->folder_kind, beside);

		check_made (at->to, made, at->folder, options->folder_kind, TRUE, options);
	}
}

/* FALSE when it can't be made here, or gives nothing new: a kind that isn't in the selection, or a path choice with no symlink made. */
static gboolean
is_new_case (gboolean with_file, gboolean with_folder, int fo, int fi, const NemoLinkOptions *options)
{
	gboolean symlink = (with_folder && options->folder_kind == NEMO_MAKE_SYMLINK) ||
			   (with_file && options->file_kind == NEMO_MAKE_SYMLINK);

	if ((!with_folder && fo > 0) || (!with_file && fi > 0) || (!symlink && options->relative)) {
		return FALSE;
	}
	if (symlink && !(supported & NEMO_LINK_FILE_SYMLINK)) {
		return FALSE;
	}

	return !with_folder || options->folder_kind != NEMO_MAKE_JUNCTION || (supported & NEMO_LINK_JUNCTION);
}

/* Every answer that changes what comes out. The path choice only matters
   while a symlink is made, so it is only varied then. Each one in its own
   folder, since a hardlink check writes to the original. */
static void
check_every (void)
{
	static const NemoMakeLink folder_kinds[] = {
		NEMO_MAKE_SYMLINK, NEMO_MAKE_JUNCTION, NEMO_MAKE_SHORTCUT
	};
	static const NemoMakeLink file_kinds[] = {
		NEMO_MAKE_SYMLINK, NEMO_MAKE_HARDLINK, NEMO_MAKE_SHORTCUT
	};
	int number = 0;
	int pick, fo, fi, rel, beside;

	/* 1 is the file alone, 2 the folder alone, 3 both. */
	for (pick = 1; pick <= 3; pick++)
	for (fo = 0; fo < (int) G_N_ELEMENTS (folder_kinds); fo++)
	for (fi = 0; fi < (int) G_N_ELEMENTS (file_kinds); fi++)
	for (rel = 0; rel <= 1; rel++)
	for (beside = 0; beside <= 1; beside++) {
		gboolean with_file = (pick & 1) != 0;
		gboolean with_folder = (pick & 2) != 0;
		NemoLinkOptions options = { folder_kinds[fo], file_kinds[fi], rel };
		g_autofree char *name = NULL;
		g_autofree char *root = NULL;
		Place at;
		int before = failures;

		if (!is_new_case (with_file, with_folder, fo, fi, &options)) {
			continue;
		}

		name = g_strdup_printf ("case-%03d", number++);
		root = g_build_filename (place.root, name, NULL);
		make_place (root, beside, &at);
		check (link_pair (&at, &options, with_file, with_folder));
		check_pair (&at, &options, beside, with_file, with_folder);

		/* The originals are still what they were. */
		check (kind_of (at.payload) == NEMO_LINK_NONE);
		check (kind_of (at.folder) == NEMO_LINK_NONE && g_file_test (at.folder, G_FILE_TEST_IS_DIR));

		if (failures > before) {
			g_printerr ("  in %s: %s%s%s, %s, %s\n", name,
				    with_file ? make_word (options.file_kind) : "",
				    with_file && with_folder ? " and " : "",
				    with_folder ? make_word (options.folder_kind) : "",
				    rel ? "relative" : "absolute",
				    beside ? "beside" : "elsewhere");
		}

		clear_place (&at);
	}

	g_print ("make link job (every): %d combinations\n", number);
}

static void
redo_done (GObject *source, GAsyncResult *res, G_GNUC_UNUSED gpointer data)
{
	gboolean user_cancel = FALSE;

	job_succeeded = nemo_file_undo_info_apply_finish (NEMO_FILE_UNDO_INFO (source), res,
							  &user_cancel, NULL);
	job_finished = TRUE;
	gtk_main_quit ();
}

/* Takes away a link Make link left in dir, the way an undo would. */
static void
remove_made (const char *dir, const char *name, NemoMakeLink kind)
{
	char *made = made_name (name, kind, FALSE);
	char *path = g_build_filename (dir, made, NULL);

	if (kind_of (path) == NEMO_LINK_JUNCTION) {
		check (g_rmdir (path) == 0);
	} else {
		check (g_remove (path) == 0);
	}
	g_free (path);
	g_free (made);
}

/* The links go, and the redo makes them again. */
static void
redo_links (NemoFileUndoInfo *info, const Place *at, const NemoLinkOptions *options)
{
	g_object_ref (info);
	remove_made (at->to, "payload.txt", options->file_kind);
	remove_made (at->to, "folder", options->folder_kind);
	check (g_file_set_contents (at->payload, "payload", -1, NULL));
	job_finished = FALSE;
	job_succeeded = FALSE;
	nemo_file_undo_manager_push_flag ();
	nemo_file_undo_info_apply_async (info, FALSE, GTK_WINDOW (window), redo_done, NULL);
	test_main_until (JOB_SECONDS, "the redo");
	check (job_finished && job_succeeded);
	g_object_unref (info);
}

/* A redo makes the same kind of link the dialog asked for the first time. */
static void
check_redo (void)
{
	static const NemoLinkOptions sets[] = {
		{ NEMO_MAKE_SHORTCUT, NEMO_MAKE_HARDLINK, FALSE },
		{ NEMO_MAKE_SYMLINK, NEMO_MAKE_SYMLINK, TRUE },
		{ NEMO_MAKE_JUNCTION, NEMO_MAKE_SHORTCUT, FALSE },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (sets); i++) {
		const NemoLinkOptions *options = &sets[i];
		g_autofree char *name = g_strdup_printf ("redo-%u", i);
		g_autofree char *root = g_build_filename (place.root, name, NULL);
		NemoFileUndoInfo *info;
		Place at;
		int round;

		if ((options->file_kind == NEMO_MAKE_SYMLINK && !(supported & NEMO_LINK_FILE_SYMLINK)) ||
		    (options->folder_kind == NEMO_MAKE_JUNCTION && !(supported & NEMO_LINK_JUNCTION))) {
			continue;
		}

		make_place (root, FALSE, &at);
		check (link_pair (&at, options, TRUE, TRUE));
		info = nemo_file_undo_manager_get_action ();
		check (info != NULL);

		/* The first run, then the redo, each checked the same way. */
		for (round = 0; round < 2 && info != NULL; round++) {
			int before = failures;

			if (round == 1) {
				redo_links (info, &at, options);
			}
			check_pair (&at, options, FALSE, TRUE, TRUE);
			if (failures > before) {
				g_printerr ("  in %s, %s: file %s, folder %s, %s\n", name,
					    round == 0 ? "first run" : "redo",
					    make_word (options->file_kind), make_word (options->folder_kind),
					    options->relative ? "relative" : "absolute");
			}
		}
		clear_place (&at);
	}
}

static void
check_relative (void)
{
	g_autofree char *file = g_build_filename (place.to, "payload.txt", NULL);
	g_autofree char *folder = g_build_filename (place.to, "folder", NULL);
	g_autofree char *want_file = g_build_filename ("..", "from", "payload.txt", NULL);
	g_autofree char *want_folder = g_build_filename ("..", "from", "folder", NULL);
	g_autofree char *file_target = target_of (file);
	g_autofree char *folder_target = target_of (folder);

	check (g_strcmp0 (file_target, want_file) == 0);
	check (g_strcmp0 (folder_target, want_folder) == 0);
	check (kind_of (folder) == NEMO_LINK_DIR_SYMLINK);
	/* And it leads where it should. */
	check (test_reads_as (file, "payload"));
}

static void
check_absolute (void)
{
	g_autofree char *file = g_build_filename (place.to, "payload.txt", NULL);
	g_autofree char *folder = g_build_filename (place.to, "folder", NULL);
	g_autofree char *target = target_of (file);

	check (target != NULL && g_path_is_absolute (target));
	check (g_strcmp0 (target, place.payload) == 0);
	check (kind_of (folder) == NEMO_LINK_DIR_SYMLINK);
}

static void
check_hardlink (void)
{
	g_autofree char *file = g_build_filename (place.to, "payload.txt", NULL);

	/* Not a link at all to look at. */
	check (kind_of (file) == NEMO_LINK_NONE);
	check (written_through (file, place.payload));
}

/* The pair moved together still finds its way on the relative path. Windows needs its own resolve for that, so only here. */
static void
check_moved_pair (void)
{
#ifndef G_OS_WIN32
	g_autofree char *moved = g_build_filename (place.root, "moved", NULL);
	g_autofree char *from = g_build_filename (moved, "from", NULL);
	g_autofree char *to = g_build_filename (moved, "to", NULL);
	g_autofree char *lnk = g_build_filename (to, "payload.txt.lnk", NULL);
	g_autofree char *payload = g_build_filename (from, "payload.txt", NULL);

	check (g_mkdir (moved, 0700) == 0);
	check (g_rename (place.from, from) == 0);
	check (g_rename (place.to, to) == 0);
	check_shortcut (lnk, payload, portable);
	check (g_rename (from, place.from) == 0);
	check (g_rename (to, place.to) == 0);
#endif
}

static void
check_shortcuts (void)
{
	g_autofree char *file = g_build_filename (place.to, "payload.txt", NULL);
	g_autofree char *folder = g_build_filename (place.to, "folder", NULL);
	g_autofree char *lnk_file = g_strconcat (file, ".lnk", NULL);
	g_autofree char *lnk_folder = g_strconcat (folder, ".lnk", NULL);

	/* Only the .lnk files, under their own names. */
	check (!g_file_test (file, G_FILE_TEST_EXISTS));
	check (!g_file_test (folder, G_FILE_TEST_EXISTS));
	check_shortcut (lnk_file, place.payload, portable);
	check_shortcut (lnk_folder, place.folder, portable);
	check_moved_pair ();
}

static void
check_junction (void)
{
	g_autofree char *folder = g_build_filename (place.to, "folder", NULL);

	check (kind_of (folder) == NEMO_LINK_JUNCTION);
}

/* The arguments for one job of one kind. needs is what the place has to take, or it's a skip. */
static const struct {
	const char     *how;
	NemoLinkOptions options;
	gboolean        with_file;
	gboolean        with_folder;
	guint           needs;
	void          (*look) (void);
} plain[] = {
	{ "relative", { NEMO_MAKE_SYMLINK, NEMO_MAKE_SYMLINK, TRUE }, TRUE, TRUE, NEMO_LINK_FILE_SYMLINK, check_relative },
	{ "absolute", { NEMO_MAKE_SYMLINK, NEMO_MAKE_SYMLINK, FALSE }, TRUE, TRUE, NEMO_LINK_FILE_SYMLINK, check_absolute },
	{ "hardlink", { NEMO_MAKE_SYMLINK, NEMO_MAKE_HARDLINK, TRUE }, TRUE, FALSE, 0, check_hardlink },
	{ "shortcut", { NEMO_MAKE_SHORTCUT, NEMO_MAKE_SHORTCUT, TRUE }, TRUE, TRUE, 0, check_shortcuts },
	{ "shortcut-portable", { NEMO_MAKE_SHORTCUT, NEMO_MAKE_SHORTCUT, TRUE }, TRUE, TRUE, 0, check_shortcuts },
	{ "junction", { NEMO_MAKE_JUNCTION, NEMO_MAKE_SYMLINK, TRUE }, FALSE, TRUE, NEMO_LINK_JUNCTION, check_junction },
};

/* And the ones with jobs of their own. */
static const struct {
	const char *how;
	void      (*run) (void);
} scenes[] = {
	{ "every", check_every },
	{ "redo", check_redo },
	{ "shortcut-upper", check_upper_lnk },
	{ "names", check_names },
};

/* What main returns, or -1 when there's no such argument. */
static int
run (const char *how)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (scenes); i++) {
		if (strcmp (how, scenes[i].how) == 0) {
			scenes[i].run ();
			return failures > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
		}
	}

	for (i = 0; i < G_N_ELEMENTS (plain); i++) {
		if (strcmp (how, plain[i].how) != 0) {
			continue;
		}
		if ((supported & plain[i].needs) != plain[i].needs) {
			g_printerr ("note: that kind of link cannot be made here, nothing to check\n");
			return 77;
		}
		check (link_pair (&place, &plain[i].options, plain[i].with_file, plain[i].with_folder));
		plain[i].look ();
		/* The originals are where they were. */
		check (kind_of (place.payload) == NEMO_LINK_NONE);
		check (g_file_test (place.folder, G_FILE_TEST_IS_DIR));
		return failures > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
	}

	return -1;
}

int
main (int argc, char *argv[])
{
	g_autofree char *home = test_scratch_config_home ("nemo-make-link-home-XXXXXX");
	g_autofree char *root = NULL;
	const char *how;
	int status;

	nemo_global_preferences_init ();
	test_init (&argc, &argv);
	how = argc > 1 ? argv[1] : "relative";
	portable = strcmp (how, "shortcut-portable") == 0;

	/* Portable needs the files where a variable covers them, and home is
	   the one there is off Windows. */
	if (portable || strcmp (how, "every") == 0) {
		root = test_scratch_dir_in (g_get_home_dir (), "nemo-make-link-XXXXXX", NULL);
	} else {
		root = test_scratch_dir ("nemo-make-link-XXXXXX", NULL);
	}
	g_assert_nonnull (root);
	make_place (root, FALSE, &place);
	supported = nemo_link_kinds_supported (place.to);
	window = test_window_new ("make link test", 5);
	gtk_widget_show (window);

	status = run (how);
	clear_place (&place);
	if (status == -1) {
		g_printerr ("FAIL: no test by the name \"%s\"\n", how);
		return EXIT_FAILURE;
	}
	if (status == EXIT_SUCCESS) {
		g_print ("make link job (%s): all checks passed\n", how);
	}

	return status;
}
