/* Deleting or moving a link takes the link and nothing it points at. Runs the
 * real jobs; whatever they ask is answered yes from here, since nobody is
 * there to click. One job per run: nothing here keeps the progress manager,
 * and without it the queue never starts a second job. test-nemo-link-copy-job.c
 * says why.
 *
 * Argument: "delete" (default), "delete-asked", "move", "read-only",
 * "metadata-delete" or "metadata-trash". "read-only" is Windows only, where the
 * system refuses to delete anything with that mark (2026122415400025). The last
 * 2 check that a file the job removes takes its
 * metadata with it (2026112815520026). The move needs a
 * second file system so the job falls back to copy and delete, and asks for the
 * contents. A move takes the link anyway. On Windows it used to walk into a
 * junction, which GIO calls a folder, and move the contents out of the folder
 * it pointed at. "delete-asked" is the delete with the test guard off, so the
 * job's own question comes up instead of the guard's.
 *
 * The test guard starts on Cancel, so a stray Enter there is never what
 * removes files. The job's own questions start on the button that goes ahead,
 * as every other dialog does. That is checked on each one before it is
 * answered.
 */

#include "test.h"

#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-link-copy.h>
#include <libnemo-private/nemo-metadata-store.h>
#ifdef G_OS_WIN32
#include <windows.h>
#include <libnemo-private/nemo-delete-guard.h>
#include <libnemo-private/nemo-delete-testguard.h>
#include <libnemo-private/nemo-shortcut-win32.h>
#endif

#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>

#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"
#include "test-wine.h"

static void
delete_done (G_GNUC_UNUSED GHashTable *debuting_uris, G_GNUC_UNUSED gboolean user_cancel, G_GNUC_UNUSED gpointer data)
{
	gtk_main_quit ();
}

static void
move_done (G_GNUC_UNUSED GHashTable *debuting_uris, G_GNUC_UNUSED gboolean success, G_GNUC_UNUSED gpointer data)
{
	gtk_main_quit ();
}

static int removal_questions;
static int delete_questions;

static gboolean
is_label (const char *label, const char *want)
{
	return label != NULL && want != NULL && strcmp (label, want) == 0;
}

static gboolean
is_guard (GtkWidget *dialog)
{
	return g_strcmp0 (gtk_window_get_title (GTK_WINDOW (dialog)), "Delete/overwrite test guard") == 0;
}

/* Delete, Move to Trash, and Empty Trash, as the jobs write them, and the test guard, whose OK is a delete or a move going ahead. */
static gboolean
can_remove (GtkWidget *dialog, GList *buttons)
{
	GList *l;

	if (is_guard (dialog)) {
		return TRUE;
	}

	for (l = buttons; l != NULL; l = l->next) {
		const char *label = gtk_button_get_label (l->data);

		if (is_label (label, GTK_STOCK_DELETE) ||
		    is_label (label, _("Delete _all")) ||
		    is_label (label, _("Move to _Trash")) ||
		    is_label (label, _("Empty _Trash"))) {
			return TRUE;
		}
	}

	return FALSE;
}

static void
check_starts_on_cancel (GtkWidget *dialog, GList *buttons)
{
	GtkWidget *start;
	const char *label;
	gboolean guard;

	if (!can_remove (dialog, buttons)) {
		return;
	}
	removal_questions++;

	start = gtk_window_get_default_widget (GTK_WINDOW (dialog));
	label = GTK_IS_BUTTON (start) ? gtk_button_get_label (GTK_BUTTON (start)) : NULL;
	guard = is_guard (dialog);

	/* Off since 2026101816495207: only the test guard starts on Cancel now,
	   and a job's delete question starts on Delete.
	if (!is_label (label, GTK_STOCK_CANCEL) && !is_label (label, _("_Cancel"))) {
		g_printerr ("FAIL a question that can remove files starts on %s\n",
			    label != NULL ? label : "nothing");
		failures++;
	}
	*/
	if (guard && !is_label (label, GTK_STOCK_CANCEL)) {
		g_printerr ("FAIL the test guard starts on %s\n", label != NULL ? label : "nothing");
		failures++;
	}
	if (!guard && (buttons == NULL || start != g_list_last (buttons)->data)) {
		g_printerr ("FAIL a job's question starts on %s, not its last button\n",
			    label != NULL ? label : "nothing");
		failures++;
	}
	if (start == NULL || gtk_window_get_focus (GTK_WINDOW (dialog)) != start ||
	    !gtk_window_get_focus_visible (GTK_WINDOW (dialog))) {
		g_printerr ("FAIL the default button of a question that can remove files isn't shown focused\n");
		failures++;
	}
}

/* A link is among the picked items, so the delete question's second line
   says a link goes on its own. */
static void
check_says_links_stay (GtkWidget *dialog)
{
	char *secondary = NULL;

	delete_questions++;
	g_object_get (dialog, "secondary-text", &secondary, NULL);
	check (secondary != NULL && strstr (secondary, "A link is deleted on its own") != NULL);
	if (secondary == NULL || strstr (secondary, "A link is deleted on its own") == NULL) {
		g_printerr ("delete question's second line: %s\n", secondary != NULL ? secondary : "(none)");
	}
	g_free (secondary);
}

/* The go-ahead is the last button on every dialog these jobs put up. An error
   dialog gets its last button too, which is Skip, and says so on stderr. */
static gboolean
answer_dialogs (G_GNUC_UNUSED gpointer data)
{
	GList *windows, *l;

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		GtkWidget *area;
		GList *buttons;
		char *text = NULL;

		if (!GTK_IS_DIALOG (l->data) || !gtk_widget_get_mapped (l->data)) {
			continue;
		}

		if (GTK_IS_MESSAGE_DIALOG (l->data)) {
			g_object_get (l->data, "text", &text, NULL);
		}
		g_printerr ("answering: %s\n", text != NULL ? text : "(a dialog)");
		if (text != NULL && g_str_has_prefix (text, "Are you sure you want to permanently delete")) {
			check_says_links_stay (l->data);
		}
		g_free (text);

		area = gtk_dialog_get_action_area (GTK_DIALOG (l->data));
		buttons = gtk_container_get_children (GTK_CONTAINER (area));
		check_starts_on_cancel (l->data, buttons);
		if (buttons != NULL) {
			gtk_button_clicked (GTK_BUTTON (g_list_last (buttons)->data));
		}
		g_list_free (buttons);
	}
	g_list_free (windows);

	return G_SOURCE_CONTINUE;
}

static gboolean
exists (const char *path)
{
	GStatBuf st;

	return g_lstat (path, &st) == 0;
}

static gboolean
make_folder_link (const char *target, const char *link)
{
#ifdef G_OS_WIN32
	return nemo_link_create (target, link, NULL, NEMO_LINK_JUNCTION, NULL);
#else
	return nemo_link_create (target, link, NULL, NEMO_LINK_DIR_SYMLINK, NULL);
#endif
}

static gboolean trash_instead;

static void
run_job (GtkWidget *window, GList *sources, GFile *dest)
{
	guint answer_id;

	answer_id = g_timeout_add (100, answer_dialogs, NULL);

	if (dest == NULL && trash_instead) {
		nemo_file_operations_trash_or_delete (sources, GTK_WINDOW (window), delete_done, NULL);
	} else if (dest == NULL) {
		nemo_file_operations_delete (sources, GTK_WINDOW (window), delete_done, NULL);
	} else {
		g_setenv ("NEMO_LINK_COPY", "copy", TRUE);
		nemo_file_operations_move (sources, NULL, dest, GTK_WINDOW (window), move_done, NULL);
	}

	test_main_until (30, "the job");
	g_source_remove (answer_id);
}

/* A folder full of links, and a link on its own, deleted together. */
static int
test_delete (const char *root, const char *outside, const char *precious, const char *deep)
{
	GtkWidget *window;
	GList *sources;
	char *victim, *inner, *inner_file, *dir_link, *file_link, *shortcut, *lone_link;

	victim = g_build_filename (root, "victim", NULL);
	inner = g_build_filename (victim, "inner", NULL);
	inner_file = g_build_filename (inner, "scratch.txt", NULL);
	dir_link = g_build_filename (victim, "folder-link", NULL);
	file_link = g_build_filename (victim, "file-link", NULL);
	lone_link = g_build_filename (root, "lone-link", NULL);
	g_mkdir_with_parents (inner, 0700);
	check (g_file_set_contents (inner_file, "x", -1, NULL));

	if (!make_folder_link (outside, dir_link) || !make_folder_link (outside, lone_link)) {
		g_printerr ("SKIP: no folder links here\n");
		g_free (lone_link);
		g_free (file_link);
		g_free (dir_link);
		g_free (inner_file);
		g_free (inner);
		g_free (victim);
		return 77;
	}

	if (nemo_link_kinds_supported (root) & NEMO_LINK_FILE_SYMLINK) {
		check (nemo_link_create (precious, file_link, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	}

#ifdef G_OS_WIN32
	shortcut = g_build_filename (victim, "shortcut.lnk", NULL);
	check (nemo_shortcut_win32_create (outside, shortcut, NULL, NULL, NULL, NULL));
#else
	{
		char *uri = g_filename_to_uri (outside, NULL, NULL);
		char *entry = g_strdup_printf ("[Desktop Entry]\nType=Link\nName=Outside\nURL=%s\n", uri);

		shortcut = g_build_filename (victim, "outside.desktop", NULL);
		check (g_file_set_contents (shortcut, entry, -1, NULL));
		g_free (entry);
		g_free (uri);
	}
#endif

	window = test_window_new ("link delete test", 5);
	gtk_widget_show (window);

	sources = g_list_prepend (NULL, g_file_new_for_path (lone_link));
	sources = g_list_prepend (sources, g_file_new_for_path (victim));
	run_job (window, sources, NULL);
	g_list_free_full (sources, g_object_unref);

	check (!exists (victim));
	check (!exists (lone_link));
	check (exists (precious));
	check (exists (deep));

	g_free (shortcut);
	g_free (lone_link);
	g_free (file_link);
	g_free (dir_link);
	g_free (inner_file);
	g_free (inner);
	g_free (victim);

	return 0;
}

#ifdef G_OS_WIN32
static DWORD
attributes_of (const char *path)
{
	g_autofree gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);

	return GetFileAttributesW ((LPCWSTR) wide);
}

static gboolean
is_read_only (const char *path)
{
	DWORD attributes = attributes_of (path);

	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0;
}

static void
mark_read_only (const char *path)
{
	g_autofree gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);

	check (SetFileAttributesW ((LPCWSTR) wide, attributes_of (path) | FILE_ATTRIBUTE_READONLY));
	/* wine doesn't keep it on a folder */
	check (is_read_only (path) || (test_under_wine () && g_file_test (path, G_FILE_TEST_IS_DIR)));
}

/* A folder with a read-only file, folder and folder link in it, all of them deleted by the job. What the link points at stays, and so does the mark on a hard link's other name. */
static int
test_read_only (const char *root, const char *outside, const char *precious)
{
	g_autofree char *victim = g_build_filename (root, "victim", NULL);
	g_autofree char *inner = g_build_filename (victim, "inner", NULL);
	g_autofree char *plain = g_build_filename (inner, "object", NULL);
	g_autofree char *twin = g_build_filename (inner, "twin", NULL);
	g_autofree char *dir_link = g_build_filename (victim, "folder-link", NULL);
	g_autofree char *kept = g_build_filename (root, "kept", NULL);
	g_autofree char *lone = g_build_filename (root, "lone.txt", NULL);
	g_autofree char *held = g_build_filename (root, "held.txt", NULL);
	g_autofree char *tree = g_build_filename (root, "tree", NULL);
	g_autofree char *leaf = g_build_filename (tree, "leaf", NULL);
	g_autofree gunichar2 *held_wide = g_utf8_to_utf16 (held, -1, NULL, NULL, NULL);
	g_autoptr (GFile) kept_file = g_file_new_for_path (kept);
	g_autoptr (GFile) held_file = g_file_new_for_path (held);
	g_autoptr (GFile) tree_file = g_file_new_for_path (tree);
	g_autoptr (GFile) link_file = g_file_new_for_path (dir_link);
	g_autoptr (GError) error = NULL;
	GtkWidget *window;
	GList *sources;
	HANDLE handle;
	gboolean linked;

	g_mkdir_with_parents (inner, 0700);
	g_mkdir_with_parents (tree, 0700);
	check (g_file_set_contents (plain, "x", -1, NULL));
	check (g_file_set_contents (lone, "x", -1, NULL));
	check (g_file_set_contents (held, "x", -1, NULL));
	check (g_file_set_contents (leaf, "x", -1, NULL));
	check (g_file_set_contents (kept, "x", -1, NULL));
	linked = nemo_link_create_hard (kept, twin, NULL);
	if (linked) {
		mark_read_only (twin);
	} else {
		g_printerr ("no hard links here, so that part is left out\n");
	}

	/* A link put back as another one goes this way. */
	if (make_folder_link (outside, dir_link)) {
		mark_read_only (dir_link);
		check (nemo_delete_guard_remove_link (link_file, &error));
		g_clear_error (&error);
		check (!exists (dir_link));
		check (make_folder_link (outside, dir_link));
		mark_read_only (dir_link);
	} else {
		g_printerr ("no folder links here, so that part is left out\n");
	}

	/* Open somewhere that doesn't share deletes. It can't go, and keeps its mark. */
	mark_read_only (held);
	handle = CreateFileW ((LPCWSTR) held_wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	check (handle != INVALID_HANDLE_VALUE);
	check (!nemo_delete_guard_delete_local (held_file, FALSE, &error));
	check (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED));
	g_printerr ("held file: %s\n", error != NULL ? error->message : "(no error)");
	g_clear_error (&error);
	check (is_read_only (held));
	CloseHandle (handle);
	/* asked for a folder only, so the file stays too */
	check (!nemo_delete_guard_delete_local (held_file, TRUE, NULL));
	check (is_read_only (held));
	check (nemo_delete_guard_delete_local (held_file, FALSE, NULL));
	check (!exists (held));

	mark_read_only (plain);
	mark_read_only (inner);
	mark_read_only (victim);
	mark_read_only (lone);
	mark_read_only (leaf);
	mark_read_only (tree);

	window = test_window_new ("read-only delete test", 5);
	gtk_widget_show (window);

	sources = g_list_prepend (NULL, g_file_new_for_path (lone));
	sources = g_list_prepend (sources, g_file_new_for_path (victim));
	run_job (window, sources, NULL);
	g_list_free_full (sources, g_object_unref);

	check (!exists (victim));
	check (!exists (lone));
	check (exists (precious));
	if (linked) {
		check (is_read_only (kept));
		/* or the scratch folder couldn't go */
		check (nemo_delete_guard_delete_local (kept_file, FALSE, NULL));
	}

	/* The archive job's way out of a folder it made. */
	nemo_delete_testguard_begin ();
	check (nemo_delete_guard_remove_tree (tree_file, NULL));
	nemo_delete_testguard_end ();
	check (!exists (tree));

	return 0;
}
#endif

static gboolean
has_note (const char *path)
{
	char *uri = g_filename_to_uri (path, NULL, NULL);
	char *value = nemo_metadata_store_get_string (uri, "annotation");
	gboolean found = value != NULL;

	g_free (value);
	g_free (uri);

	return found;
}

static void
put_note (const char *path)
{
	char *uri = g_filename_to_uri (path, NULL, NULL);

	nemo_metadata_store_set_string (uri, "annotation", "old note");
	g_free (uri);
}

/* A file and a folder with a file in it, each with a note, removed by the job. The notes go with them, so a new file of the same name starts clean. A trashed one's comes back on its restore. */
static int
test_metadata (const char *root)
{
	GtkWidget *window;
	GList *sources;
	char *report, *folder, *inner, *keep;

	report = g_build_filename (root, "report.txt", NULL);
	folder = g_build_filename (root, "folder", NULL);
	inner = g_build_filename (folder, "inner.txt", NULL);
	keep = g_build_filename (root, "report.txt2", NULL);
	g_mkdir_with_parents (folder, 0700);
	check (g_file_set_contents (report, "x", -1, NULL));
	check (g_file_set_contents (inner, "x", -1, NULL));
	check (g_file_set_contents (keep, "x", -1, NULL));
	put_note (report);
	put_note (folder);
	put_note (inner);
	put_note (keep);

	window = test_window_new ("metadata delete test", 5);
	gtk_widget_show (window);

	sources = g_list_prepend (NULL, g_file_new_for_path (folder));
	sources = g_list_prepend (sources, g_file_new_for_path (report));
	run_job (window, sources, NULL);
	g_list_free_full (sources, g_object_unref);

	check (!exists (report) && !exists (folder));
	check (!has_note (report));
	check (!has_note (folder));
	check (!has_note (inner));
	check (has_note (keep));

	/* The trash's own restore is a move out of trash:///, which this run has no backend for; the undo's plain move is the other way back. */
	if (trash_instead) {
		char *uri = g_filename_to_uri (report, NULL, NULL);

		nemo_metadata_store_untrash (uri);
		check (has_note (report));
		g_free (uri);
	}

	g_free (keep);
	g_free (inner);
	g_free (folder);
	g_free (report);

	return 0;
}

/* A folder link moved to another file system, told to take what's in it. It
   goes as a link, and the folder it pointed at keeps its contents. */
static int
test_move (const char *root, const char *outside, const char *precious, const char *deep)
{
	GtkWidget *window;
	GList *sources;
	GFile *dest, *moved_gf;
	NemoLinkKind landed_kind;
	char *base, *other, *link, *moved_link, *moved_file;

	base = test_other_volume (root);
	if (base == NULL) {
		g_printerr ("SKIP: no second file system here\n");
		return 77;
	}

	other = test_scratch_dir_in (base, "nemo-link-move-XXXXXX", NULL);
	if (other == NULL) {
		g_printerr ("SKIP: could not make a folder in %s\n", base);
		g_free (base);
		return 77;
	}

	link = g_build_filename (root, "folder-link", NULL);
	moved_link = g_build_filename (other, "folder-link", NULL);
	moved_file = g_build_filename (moved_link, "precious.txt", NULL);
	check (make_folder_link (outside, link));

	window = test_window_new ("link move test", 5);
	gtk_widget_show (window);

	sources = g_list_prepend (NULL, g_file_new_for_path (link));
	dest = g_file_new_for_path (other);
	run_job (window, sources, dest);
	g_list_free_full (sources, g_object_unref);
	g_object_unref (dest);

	check (!exists (link));
	check (exists (moved_file));
	check (exists (precious));
	check (exists (deep));

	moved_gf = g_file_new_for_path (moved_link);
	landed_kind = nemo_link_kind (moved_gf, NULL);
	g_object_unref (moved_gf);
#ifdef G_OS_WIN32
	check (landed_kind == NEMO_LINK_JUNCTION);
#else
	check (landed_kind == NEMO_LINK_DIR_SYMLINK);
#endif

	g_free (moved_file);
	g_free (moved_link);
	g_free (link);
	g_free (other);
	g_free (base);

	return 0;
}

int
main (int argc, char *argv[])
{
	const char *how;
	char *config, *root, *outside, *sub, *precious, *deep;
	int res;

	how = (argc > 1) ? argv[1] : "delete";

	/* The guard's variable is read once, so this goes before anything asks. Only delete-asked wants the job's own question, and the rest are asked by the guard. */
	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", strcmp (how, "delete-asked") == 0 ? "0" : "1", TRUE);

	config = test_scratch_config_home ("nemo-link-delete-home-XXXXXX");
	test_init (&argc, &argv);
	nemo_global_preferences_init ();

	root = test_scratch_dir ("nemo-link-delete-XXXXXX", NULL);
	outside = g_build_filename (root, "outside", NULL);
	sub = g_build_filename (outside, "sub", NULL);
	precious = g_build_filename (outside, "precious.txt", NULL);
	deep = g_build_filename (sub, "deep.txt", NULL);
	g_mkdir_with_parents (sub, 0700);
	check (g_file_set_contents (precious, "keep me", -1, NULL));
	check (g_file_set_contents (deep, "and me", -1, NULL));

	if (g_str_has_prefix (how, "metadata-")) {
		trash_instead = strcmp (how, "metadata-trash") == 0;
#ifdef G_OS_WIN32
		/* The job's trash on Windows is the real Recycle Bin. */
		if (trash_instead) {
			g_printerr ("SKIP: the trash here is the real Recycle Bin\n");
			res = 77;
		} else {
			res = test_metadata (root);
		}
#else
		res = test_metadata (root);
#endif
	} else if (strcmp (how, "move") == 0) {
		res = test_move (root, outside, precious, deep);
	} else if (strcmp (how, "read-only") == 0) {
#ifdef G_OS_WIN32
		res = test_read_only (root, outside, precious);
#else
		g_printerr ("SKIP: only Windows refuses a read-only file\n");
		res = 77;
#endif
	} else {
		res = test_delete (root, outside, precious, deep);
	}

	/* Otherwise the start check above had nothing to look at. */
	if (res == 0) {
		check (removal_questions > 0);
	}
	/* or the line about links went unread */
	if (res == 0 && strcmp (how, "delete-asked") == 0) {
		check (delete_questions > 0);
	}

	g_free (deep);
	g_free (precious);
	g_free (sub);
	g_free (outside);
	g_free (root);
	g_free (config);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	if (res == 77) {
		return 77;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
