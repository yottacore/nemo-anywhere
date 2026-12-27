/* A move or copy onto a name that's already there, through the real job, with
 * each answer the conflict dialog can give. The dialog is answered from here
 * by a script per case, and any question the script didn't expect fails the
 * case and is canceled.
 *
 * A move to another file system is a rename that fails and is then redone as
 * a copy and delete. That copy has to go to the name the dialog settled on: a
 * typed name, a Keep both name, or the folder a merge goes into. Replace was
 * answered for that one file, so a copy that works the name out again from the
 * source overwrites a file nobody was asked about.
 *
 * Every case runs across 2 file systems, where there are 2, and on one, as a
 * move and as a copy. A merge falls back to the copy even on one file system.
 *
 * With "guard" as its argument, the delete test guard is on and only Replace
 * runs, as a move. The rename and the copy it falls back to each asked the
 * guard about the overwrite (2026101512522482), and once is right.
 *
 * With "read-only", which is Windows only, the files have that mark. GLib won't replace one, or delete the original in a move to another drive (2026122611114357).
 *
 * A typed "." or ".." named the folder or its parent, and Replace removed it whole (2026112815520005). A job whose one file was skipped left an undo that crashed (2026112815520019).
 */

#include "test.h"

#include <libnemo-private/nemo-file-conflict-dialog.h>
#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-file-undo-manager.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-link-copy.h>
#include <libnemo-private/nemo-progress-info-manager.h>

#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>

#include "test-archive-tools.h"
#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"
#include "test-read-only.h"

typedef struct {
	const char *asked;	/* the name the dialog is about */
	int response;
	const char *new_name;	/* typed, for Rename */
	gboolean all;
} Answer;

#define END { NULL, 0, NULL, FALSE }

static const Answer *script;
static int answered;
static const char *case_name;
static gboolean guard_mode;
static int overwrite_asks;
static const char *warning_expected;	/* answered with Skip */
static int warnings_seen;

static void
job_done (G_GNUC_UNUSED GHashTable *debuting_uris,
	  G_GNUC_UNUSED gboolean success,
	  G_GNUC_UNUSED gpointer data)
{
	gtk_main_quit ();
}

static void
find_widgets (GtkWidget *widget, GList **found)
{
	*found = g_list_prepend (*found, widget);
	if (GTK_IS_CONTAINER (widget)) {
		GList *children = gtk_container_get_children (GTK_CONTAINER (widget));

		for (GList *l = children; l != NULL; l = l->next) {
			find_widgets (l->data, found);
		}
		g_list_free (children);
	}
}

static void
set_entry_and_toggle (GtkWidget *dialog, const char *new_name, gboolean all)
{
	GList *found = NULL;

	find_widgets (dialog, &found);
	for (GList *l = found; l != NULL; l = l->next) {
		if (new_name != NULL && GTK_IS_ENTRY (l->data)) {
			gtk_entry_set_text (GTK_ENTRY (l->data), new_name);
		}
		if (all && GTK_IS_CHECK_BUTTON (l->data)) {
			gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (l->data), TRUE);
		}
	}
	g_list_free (found);
}

static void
answer_conflict (GtkWidget *dialog)
{
	g_autofree char *asked = nemo_file_conflict_dialog_get_new_name (NEMO_FILE_CONFLICT_DIALOG (dialog));
	const Answer *next;

	/* Empty until the dialog has read both files. */
	if (asked == NULL || *asked == '\0') {
		return;
	}
	g_object_set_data (G_OBJECT (dialog), "answered", GINT_TO_POINTER (1));

	next = &script[answered];
	if (next->asked == NULL) {
		g_printerr ("FAIL %s: asked about \"%s\" again, after the script ran out\n",
			    case_name, asked);
		failures++;
		gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_CANCEL);
		return;
	}
	answered++;

	if (strcmp (asked, next->asked) != 0) {
		g_printerr ("FAIL %s: asked about \"%s\", expected \"%s\"\n",
			    case_name, asked, next->asked);
		failures++;
		gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_CANCEL);
		return;
	}

	set_entry_and_toggle (dialog, next->new_name, next->all);
	/* Rename grays out for "." and "..", and is pressed anyway, so the job's own check runs. */
	if (next->response == CONFLICT_RESPONSE_RENAME) {
		GtkWidget *rename = gtk_dialog_get_widget_for_response (GTK_DIALOG (dialog), CONFLICT_RESPONSE_RENAME);
		gboolean grayed = rename != NULL && !gtk_widget_get_sensitive (rename);
		gboolean refused = g_strcmp0 (next->new_name, ".") == 0 || g_strcmp0 (next->new_name, "..") == 0;

		if (grayed != refused) {
			g_printerr ("FAIL %s: Rename to \"%s\" is %s\n", case_name, next->new_name,
				    grayed ? "grayed" : "not grayed");
			failures++;
		}
	}
	gtk_dialog_response (GTK_DIALOG (dialog), next->response);
}

/* The delete guard's own question. Those about an overwrite are counted. */
static void
answer_guard (GtkWidget *dialog)
{
	GList *found = NULL;
	gboolean overwrite = FALSE;

	find_widgets (dialog, &found);
	for (GList *l = found; l != NULL; l = l->next) {
		overwrite = overwrite || (GTK_IS_LABEL (l->data) && strstr (gtk_label_get_text (l->data), "Overwrite") != NULL);
	}
	g_list_free (found);
	overwrite_asks += overwrite;
	g_object_set_data (G_OBJECT (dialog), "answered", GINT_TO_POINTER (1));
	gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
}

/* A warning a case expects, or one that nothing should have shown. */
static void
answer_other (GtkWidget *dialog)
{
	g_autofree char *text = NULL;

	if (GTK_IS_MESSAGE_DIALOG (dialog)) {
		g_object_get (dialog, "text", &text, NULL);
	}
	g_object_set_data (G_OBJECT (dialog), "answered", GINT_TO_POINTER (1));
	if (warning_expected != NULL && g_strcmp0 (text, warning_expected) == 0) {
		warnings_seen++;
		gtk_dialog_response (GTK_DIALOG (dialog), 2);	/* Skip */
		return;
	}
	g_printerr ("FAIL %s: unexpected dialog: %s\n", case_name, text != NULL ? text : "(no text)");
	failures++;
	gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_DELETE_EVENT);
}

static gboolean
answer_dialogs (G_GNUC_UNUSED gpointer data)
{
	GList *windows = gtk_window_list_toplevels ();

	for (GList *l = windows; l != NULL; l = l->next) {
		GtkWidget *dialog = l->data;

		if (!GTK_IS_DIALOG (dialog) || !gtk_widget_get_mapped (dialog) ||
		    g_object_get_data (G_OBJECT (dialog), "answered") != NULL) {
			continue;
		}

		if (NEMO_IS_FILE_CONFLICT_DIALOG (dialog)) {
			answer_conflict (dialog);
		} else if (guard_mode && g_strcmp0 (gtk_window_get_title (GTK_WINDOW (dialog)), "Delete/overwrite test guard") == 0) {
			answer_guard (dialog);
		} else {
			answer_other (dialog);
		}
	}
	g_list_free (windows);

	return G_SOURCE_CONTINUE;
}

static void
put (const char *dir, const char *name, const char *contents)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);
	g_autofree char *parent = g_path_get_dirname (path);

	check (g_mkdir_with_parents (parent, 0700) == 0);
	check (g_file_set_contents (path, contents, -1, NULL));
}

static gboolean
holds (const char *dir, const char *name, const char *want)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);

	return test_reads_as (path, want);
}

static gboolean
there (const char *dir, const char *name)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);
	GStatBuf st;

	return g_lstat (path, &st) == 0;
}

/* The one entry in dir other than skip, which contains want. */
static gboolean
other_holds (const char *dir, const char *skip, const char *want)
{
	GDir *listing = g_dir_open (dir, 0, NULL);
	const char *name;
	gboolean found = FALSE;

	if (listing == NULL) {
		return FALSE;
	}
	while ((name = g_dir_read_name (listing)) != NULL) {
		if (strcmp (name, skip) != 0 && holds (dir, name, want)) {
			found = TRUE;
		}
	}
	g_dir_close (listing);
	return found;
}

static void
run_job (GtkWidget *window, gboolean is_move, const char *from,
	 const char * const *names, const char *to, const Answer *answers)
{
	GList *sources = NULL;
	GFile *dest = g_file_new_for_path (to);
	guint answer_id;

	for (int i = 0; names[i] != NULL; i++) {
		g_autofree char *path = g_build_filename (from, names[i], NULL);

		sources = g_list_append (sources, g_file_new_for_path (path));
	}
	g_assert_nonnull (sources);

	script = answers;
	answered = 0;

	answer_id = g_timeout_add (50, answer_dialogs, NULL);

	if (is_move) {
		nemo_file_operations_move (sources, NULL, dest, GTK_WINDOW (window), job_done, NULL);
	} else {
		nemo_file_operations_copy (sources, NULL, dest, GTK_WINDOW (window), job_done, NULL);
	}

	test_main_until (30, case_name);
	g_source_remove (answer_id);

	if (script[answered].asked != NULL) {
		g_printerr ("FAIL %s: never asked about \"%s\"\n", case_name, script[answered].asked);
		failures++;
	}

	g_list_free_full (sources, g_object_unref);
	g_object_unref (dest);
}

typedef struct {
	const char *from_base;
	const char *to_base;
	const char *where;
	gboolean is_move;
	GtkWidget *window;
} Run;

/* Fresh folders for one case. */
static void
case_dirs (const Run *run, const char *name, char **from, char **to)
{
	g_autofree char *dir = g_strdup_printf ("%s-%s-%s", name, run->where,
						run->is_move ? "move" : "copy");

	*from = g_build_filename (run->from_base, dir, "from", NULL);
	*to = g_build_filename (run->to_base, dir, "to", NULL);
	check (g_mkdir_with_parents (*from, 0700) == 0);
	check (g_mkdir_with_parents (*to, 0700) == 0);
}

static void
begin (const Run *run, const char *name)
{
	static char label[128];

	g_snprintf (label, sizeof label, "%s, %s, %s", name, run->where,
		    run->is_move ? "move" : "copy");
	case_name = label;
	g_print ("case: %s\n", label);
}

/* The source is gone after a move and still there after a copy. */
static void
check_source (const Run *run, const char *from, const char *name, const char *contents)
{
	if (run->is_move) {
		check (!there (from, name));
	} else {
		check (holds (from, name, contents));
	}
}

/* The job most cases are about: a.txt with "new" in it, onto an a.txt with "old a". label is for the output, and dir for its folders. */
static void
a_onto_a (const Run *run, const char *label, const char *dir, const Answer *answers, char **from, char **to)
{
	static const char * const names[] = { "a.txt", NULL };

	begin (run, label);
	case_dirs (run, dir, from, to);
	put (*from, "a.txt", "new");
	put (*to, "a.txt", "old a");
	run_job (run->window, run->is_move, *from, names, *to, answers);
}

/* The case from the report: Rename to a name that's taken too, then Replace
   that one. */
static void
case_rename_then_replace (const Run *run)
{
	static const char * const names[] = { "a.txt", NULL };
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_RENAME, "b", FALSE },
		{ "b", CONFLICT_RESPONSE_REPLACE, NULL, FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;

	begin (run, "rename then replace");
	case_dirs (run, "rr", &from, &to);
	put (from, "a.txt", "new");
	put (to, "a.txt", "old a");
	put (to, "b", "old b");

	run_job (run->window, run->is_move, from, names, to, answers);

	check (holds (to, "a.txt", "old a"));
	check (holds (to, "b", "new"));
	check (test_count_entries (to) == 2);
	check_source (run, from, "a.txt", "new");
}

/* Rename to a name nothing has: one question, and the file goes there. */
static void
case_rename_free (const Run *run)
{
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_RENAME, "c.txt", FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;

	a_onto_a (run, "rename to a free name", "rf", answers, &from, &to);

	check (holds (to, "a.txt", "old a"));
	check (holds (to, "c.txt", "new"));
	check (test_count_entries (to) == 2);
	check_source (run, from, "a.txt", "new");
}

static void
case_skip (const Run *run)
{
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_SKIP, NULL, FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;

	a_onto_a (run, "skip", "sk", answers, &from, &to);

	check (holds (to, "a.txt", "old a"));
	check (test_count_entries (to) == 1);
	check (holds (from, "a.txt", "new"));
}

static void
case_replace (const Run *run)
{
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_REPLACE, NULL, FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;

	a_onto_a (run, "replace", "re", answers, &from, &to);

	check (holds (to, "a.txt", "new"));
	check (test_count_entries (to) == 1);
	check_source (run, from, "a.txt", "new");
}

/* Asked once, for the first file. */
static void
case_replace_all (const Run *run)
{
	static const char * const names[] = { "a.txt", "x.txt", NULL };
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_REPLACE, NULL, TRUE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;

	begin (run, "replace all");
	case_dirs (run, "ra", &from, &to);
	put (from, "a.txt", "new a");
	put (from, "x.txt", "new x");
	put (to, "a.txt", "old a");
	put (to, "x.txt", "old x");

	run_job (run->window, run->is_move, from, names, to, answers);

	check (holds (to, "a.txt", "new a"));
	check (holds (to, "x.txt", "new x"));
	check (test_count_entries (to) == 2);
	check_source (run, from, "a.txt", "new a");
	check_source (run, from, "x.txt", "new x");
}

/* Keep both, for this one file only. */
static void
case_keep_both (const Run *run)
{
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_AUTO_RENAME, NULL, FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;

	a_onto_a (run, "keep both", "kb", answers, &from, &to);

	check (holds (to, "a.txt", "old a"));
	check (other_holds (to, "a.txt", "new"));
	check (test_count_entries (to) == 2);
	check_source (run, from, "a.txt", "new");
}

/* A folder renamed onto another folder that's there, then merged into it. */
static void
case_rename_then_merge (const Run *run)
{
	static const char * const names[] = { "d", NULL };
	static const Answer answers[] = {
		{ "d", CONFLICT_RESPONSE_RENAME, "e", FALSE },
		{ "e", CONFLICT_RESPONSE_REPLACE, NULL, FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;
	g_autofree char *to_d = NULL, *to_e = NULL;

	begin (run, "rename then merge");
	case_dirs (run, "rm", &from, &to);
	put (from, "d/inner.txt", "new");
	put (to, "d/other.txt", "old d");
	put (to, "e/keep.txt", "old e");

	run_job (run->window, run->is_move, from, names, to, answers);

	to_d = g_build_filename (to, "d", NULL);
	to_e = g_build_filename (to, "e", NULL);
	check (holds (to_e, "inner.txt", "new"));
	check (holds (to_e, "keep.txt", "old e"));
	check (holds (to_d, "other.txt", "old d"));
	check (!there (to_d, "inner.txt"));
	check (test_count_entries (to) == 2);
	if (run->is_move) {
		check (!there (from, "d"));
	} else {
		g_autofree char *from_d = g_build_filename (from, "d", NULL);

		check (holds (from_d, "inner.txt", "new"));
	}
}

/* A link renamed to a free name. It's taken as a link either way. */
static void
case_link_renamed (const Run *run)
{
	static const char * const names[] = { "l", NULL };
	static const Answer answers[] = {
		{ "l", CONFLICT_RESPONSE_RENAME, "m", FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;
	g_autofree char *target = NULL, *link = NULL, *moved_to = NULL;
	g_autoptr (GFile) moved_link = NULL;

	if (!(nemo_link_kinds_supported (run->from_base) & NEMO_LINK_FILE_SYMLINK) ||
	    !(nemo_link_kinds_supported (run->to_base) & NEMO_LINK_FILE_SYMLINK)) {
		g_print ("note: no file symlinks here, link case not run\n");
		return;
	}

	begin (run, "link renamed");
	case_dirs (run, "lr", &from, &to);
	put (run->from_base, "away/payload.txt", "payload");
	target = g_build_filename (run->from_base, "away", "payload.txt", NULL);
	link = g_build_filename (from, "l", NULL);
	check (nemo_link_create (target, link, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	put (to, "l", "old l");

	run_job (run->window, run->is_move, from, names, to, answers);

	moved_to = g_build_filename (to, "m", NULL);
	moved_link = g_file_new_for_path (moved_to);
	check (nemo_link_kind (moved_link, NULL) == NEMO_LINK_FILE_SYMLINK);
	check (holds (to, "m", "payload"));
	check (holds (to, "l", "old l"));
	check (test_count_entries (to) == 2);
	check (there (from, "l") == !run->is_move);
}

/* "." and ".." are refused by the dialog, and by the job when pressed anyway. Then asked again, and skipped. The folder with both from and to in it stays. */
static void
case_rename_dot_names (const Run *run)
{
	static const char * const names[] = { "a.txt", NULL };
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_RENAME, "..", FALSE },
		{ "a.txt", CONFLICT_RESPONSE_RENAME, ".", FALSE },
		{ "a.txt", CONFLICT_RESPONSE_SKIP, NULL, FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL, *up = NULL;

	begin (run, "rename to . and ..");
	case_dirs (run, "rd", &from, &to);
	up = g_path_get_dirname (to);
	put (from, "a.txt", "new");
	put (to, "a.txt", "old a");
	put (to, "b.txt", "old b");
	put (up, "keep.txt", "keep");

	run_job (run->window, run->is_move, from, names, to, answers);

	check (holds (up, "keep.txt", "keep"));
	check (holds (to, "a.txt", "old a"));
	check (holds (to, "b.txt", "old b"));
	check (test_count_entries (to) == 2);
	check (holds (from, "a.txt", "new"));
}

/* Renamed to the folder the source is in, which Replace would remove with the source inside. */
static void
case_rename_onto_source_folder (const Run *run)
{
	static const char * const names[] = { "a.txt", NULL };
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_RENAME, "sub", FALSE },
		END
	};
	g_autofree char *dir = NULL, *to = NULL, *sub = NULL;

	begin (run, "rename onto the source's folder");
	case_dirs (run, "rs", &dir, &to);
	sub = g_build_filename (to, "sub", NULL);
	put (sub, "a.txt", "new");
	put (to, "a.txt", "old a");

	warning_expected = run->is_move ? "You can't move a file over itself." : "You can't copy a file over itself.";
	warnings_seen = 0;
	run_job (run->window, run->is_move, sub, names, to, answers);
	warning_expected = NULL;

	check (warnings_seen == 1);
	check (holds (sub, "a.txt", "new"));
	check (holds (to, "a.txt", "old a"));
	check (test_count_entries (to) == 2);
}

/* Skip leaves nothing to undo, and the last undo stays as it was. */
static void
case_skip_undo (const Run *run)
{
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_SKIP, NULL, FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL;

	nemo_file_undo_manager_set_action (NULL);
	a_onto_a (run, "skip leaves no undo", "su", answers, &from, &to);

	if (nemo_file_undo_manager_get_state () != NEMO_FILE_UNDO_MANAGER_STATE_NONE) {
		g_printerr ("FAIL %s: undo offered for a job that did nothing\n", case_name);
		failures++;
		nemo_file_undo_manager_set_action (NULL);
	}
	check (holds (to, "a.txt", "old a"));
	check (holds (from, "a.txt", "new"));
}

/* Every kind of record a job hands in, with nothing in it, is turned away. */
static void
check_empty_records (void)
{
	static const NemoFileUndoOp ops[] = {
		NEMO_FILE_UNDO_OP_MOVE,
		NEMO_FILE_UNDO_OP_RESTORE_FROM_TRASH,
		NEMO_FILE_UNDO_OP_COPY,
		NEMO_FILE_UNDO_OP_DUPLICATE,
		NEMO_FILE_UNDO_OP_CREATE_LINK,
	};
	static const NemoFileUndoOp creates[] = {
		NEMO_FILE_UNDO_OP_CREATE_EMPTY_FILE,
		NEMO_FILE_UNDO_OP_CREATE_FILE_FROM_TEMPLATE,
		NEMO_FILE_UNDO_OP_CREATE_FOLDER,
	};
	g_autoptr (GFile) here = g_file_new_for_path (g_get_tmp_dir ());
	g_autoptr (GFile) origin = g_file_get_child (here, "a.txt");
	g_autoptr (GFile) target = g_file_get_child (here, "b.txt");
	GPtrArray *empty = g_ptr_array_new_with_free_func (g_object_unref);
	NemoFileUndoInfo *full;

	case_name = "empty undo records";
	for (guint i = 0; i < G_N_ELEMENTS (ops); i++) {
		g_ptr_array_add (empty, nemo_file_undo_info_ext_new (ops[i], 1, here, here));
	}
	for (guint i = 0; i < G_N_ELEMENTS (creates); i++) {
		g_ptr_array_add (empty, nemo_file_undo_info_create_new (creates[i]));
	}
	g_ptr_array_add (empty, nemo_file_undo_info_trash_new (1));

	full = nemo_file_undo_info_ext_new (NEMO_FILE_UNDO_OP_COPY, 1, here, here);
	nemo_file_undo_info_ext_add_origin_target_pair (NEMO_FILE_UNDO_INFO_EXT (full), origin, target);
	check (!nemo_file_undo_info_is_empty (full));

	for (guint i = 0; i < empty->len; i++) {
		NemoFileUndoInfo *info = g_ptr_array_index (empty, i);

		nemo_file_undo_manager_set_action (full);
		check (nemo_file_undo_info_is_empty (info));
		nemo_file_undo_manager_set_action (info);
		if (nemo_file_undo_manager_get_action () != full) {
			g_printerr ("FAIL %s: record %u replaced the last undo\n", case_name, i);
			failures++;
		}
	}
	nemo_file_undo_manager_set_action (NULL);
	g_object_unref (full);
	g_ptr_array_free (empty, TRUE);
}

static void
run_all (Run *run)
{
	for (int move = 0; move <= 1; move++) {
		run->is_move = move;
		case_rename_then_replace (run);
		case_rename_free (run);
		case_skip (run);
		case_replace (run);
		case_replace_all (run);
		case_keep_both (run);
		case_rename_then_merge (run);
		case_link_renamed (run);
		case_rename_dot_names (run);
		case_rename_onto_source_folder (run);
		case_skip_undo (run);
	}
}

#ifdef G_OS_WIN32

static void
mark (const char *dir, const char *name)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);

	test_mark_read_only (path);
}

static gboolean
marked (const char *dir, const char *name)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);

	return test_is_read_only (path);
}

static void
unmark (const char *dir, const char *name)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);

	test_unmark_read_only (path);
}

/* The new file has the source's mark, never the old one's. */
static void
case_read_only_replaced (const Run *run)
{
	static const char * const names[] = { "a.txt", "b.txt", "c.txt", NULL };
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_REPLACE, NULL, TRUE },
		END
	};
	g_autofree char *from = NULL, *to = NULL, *old = NULL, *twin = NULL;
	gboolean linked;

	begin (run, "read-only replaced");
	case_dirs (run, "rp", &from, &to);
	put (from, "a.txt", "new a");
	put (from, "b.txt", "new b");
	put (from, "c.txt", "new c");
	put (to, "a.txt", "old a");
	put (to, "b.txt", "old b");
	put (to, "c.txt", "old c");
	mark (to, "a.txt");
	mark (from, "b.txt");
	mark (from, "c.txt");
	mark (to, "c.txt");
	/* Another name for the old file, which keeps its contents and its mark. */
	old = g_build_filename (to, "a.txt", NULL);
	twin = g_build_filename (to, "twin", NULL);
	linked = nemo_link_create_hard (old, twin, NULL);
	if (!linked) {
		g_print ("note: no hard links here, that part is left out\n");
	}

	run_job (run->window, run->is_move, from, names, to, answers);

	check (holds (to, "a.txt", "new a"));
	check (holds (to, "b.txt", "new b"));
	check (holds (to, "c.txt", "new c"));
	check (!marked (to, "a.txt"));
	check (marked (to, "b.txt"));
	check (marked (to, "c.txt"));
	check_source (run, from, "a.txt", "new a");
	check_source (run, from, "b.txt", "new b");
	check_source (run, from, "c.txt", "new c");
	check (test_count_entries (to) == (linked ? 4 : 3));
	if (linked) {
		check (holds (to, "twin", "old a"));
		/* wine can't open a file by its id */
		check (marked (to, "twin") || test_under_wine ());
	}

	for (int i = 0; names[i] != NULL; i++) {
		unmark (from, names[i]);
		unmark (to, names[i]);
	}
	unmark (to, "twin");
}

/* Nothing in the way: a file, and a folder with one in it. */
static void
case_read_only_taken (const Run *run)
{
	static const char * const names[] = { "a.txt", "d", NULL };
	static const Answer answers[] = { END };
	g_autofree char *from = NULL, *to = NULL, *inner = NULL;

	begin (run, "read-only taken");
	case_dirs (run, "rt", &from, &to);
	inner = g_build_filename ("d", "inner.txt", NULL);
	put (from, "a.txt", "new");
	put (from, inner, "new inner");
	mark (from, "a.txt");
	mark (from, inner);
	mark (from, "d");

	run_job (run->window, run->is_move, from, names, to, answers);

	check (holds (to, "a.txt", "new"));
	check (holds (to, inner, "new inner"));
	check (marked (to, "a.txt"));
	check (marked (to, inner));
	check (test_count_entries (to) == 2);
	check_source (run, from, "a.txt", "new");
	check_source (run, from, inner, "new inner");
	check (there (from, "d") == !run->is_move);

	unmark (from, "a.txt");
	unmark (from, inner);
	unmark (from, "d");
	unmark (to, "a.txt");
	unmark (to, inner);
	unmark (to, "d");
}

/* Open somewhere that shares nothing but reads, so it can't be replaced. It keeps what it had, mark included, and so does the source. */
static void
case_read_only_held (const Run *run)
{
	static const char * const names[] = { "a.txt", NULL };
	static const Answer answers[] = {
		{ "a.txt", CONFLICT_RESPONSE_REPLACE, NULL, FALSE },
		END
	};
	g_autofree char *from = NULL, *to = NULL, *held = NULL;
	g_autofree gunichar2 *wide = NULL;
	HANDLE handle;

	begin (run, "read-only held open");
	case_dirs (run, "rh", &from, &to);
	put (from, "a.txt", "new");
	put (to, "a.txt", "old a");
	mark (to, "a.txt");
	held = g_build_filename (to, "a.txt", NULL);
	wide = g_utf8_to_utf16 (held, -1, NULL, NULL, NULL);
	handle = CreateFileW ((LPCWSTR) wide, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	check (handle != INVALID_HANDLE_VALUE);

	/* A move to another drive says copying, since that's the part that failed. Under wine it's a rename there too. */
	warning_expected = run->is_move && (strcmp (run->where, "1 drive") == 0 || test_under_wine ()) ? "Error while moving \"a.txt\"." : "Error while copying \"a.txt\".";
	warnings_seen = 0;
	run_job (run->window, run->is_move, from, names, to, answers);
	warning_expected = NULL;
	CloseHandle (handle);

	check (warnings_seen == 1);
	check (holds (to, "a.txt", "old a"));
	check (marked (to, "a.txt"));
	check (holds (from, "a.txt", "new"));
	check (test_count_entries (to) == 1);
	unmark (to, "a.txt");
}

static void
run_read_only (Run *run, const char *here, const char *other)
{
	run->from_base = here;
	for (int i = other != NULL ? 0 : 1; i < 2; i++) {
		run->to_base = i == 0 ? other : here;
		run->where = i == 0 ? "2 drives" : "1 drive";
		for (int move = 0; move <= 1; move++) {
			run->is_move = move;
			case_read_only_replaced (run);
			case_read_only_taken (run);
			case_read_only_held (run);
		}
	}
}

#endif /* G_OS_WIN32 */

/* The guard asks about the overwrite once, on 2 drives, where there are 2, and on one. */
static void
run_guard (Run *run, const char *here, const char *other)
{
	run->is_move = TRUE;
	run->from_base = here;
	for (int i = other != NULL ? 0 : 1; i < 2; i++) {
		run->to_base = i == 0 ? other : here;
		run->where = i == 0 ? "2 drives" : "1 drive";
		overwrite_asks = 0;
		case_replace (run);
		if (overwrite_asks != 1) {
			g_printerr ("FAIL replace, %s: the guard was asked about the overwrite %d times\n", run->where, overwrite_asks);
			failures++;
		}
	}
}

/* Every case, on 2 drives, where there are 2, and on one. */
static void
run_cases (Run *run, const char *here, const char *other)
{
	check_empty_records ();
	run->from_base = here;
	if (other != NULL) {
		run->to_base = other;
		run->where = "2 drives";
		run_all (run);
	}
	run->to_base = here;
	run->where = "1 drive";
	run_all (run);
}

int
main (int argc, char *argv[])
{
	NemoProgressInfoManager *manager;
	g_autofree char *config = NULL, *tmp = NULL, *base = NULL, *other = NULL;
	Run run = { 0 };
#ifdef G_OS_WIN32
	gboolean read_only_mode = argc > 1 && strcmp (argv[argc - 1], "read-only") == 0;
#endif

	guard_mode = argc > 1 && strcmp (argv[argc - 1], "guard") == 0;

	/* The guard would ask before each move and overwrite. Read once, so
	   before anything asks. */
	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", guard_mode ? "1" : "0", TRUE);
	g_setenv ("NEMO_LINK_COPY", "file=keep", TRUE);

	config = test_scratch_config_home ("nemo-move-conflict-home-XXXXXX");
	check (config != NULL);
	test_init (&argc, &argv);
	nemo_global_preferences_init ();

	/* Keeps each job's progress until the queue has started the next one.
	   test-nemo-link-copy-job.c says why. */
	manager = nemo_progress_info_manager_new ();

	tmp = test_scratch_dir ("nemo-move-conflict-XXXXXX", NULL);
	/* A share, say, in place of the second drive. */
	base = g_strdup (g_getenv ("NEMO_TEST_OTHER_VOLUME"));
	if (base == NULL) {
		base = test_other_volume (tmp);
	}
	if (base != NULL) {
		other = test_scratch_dir_in (base, "nemo-move-conflict-XXXXXX", NULL);
	}

	run.window = test_window_new ("move conflict test", 5);
	gtk_widget_show (run.window);

	if (guard_mode) {
		run_guard (&run, tmp, other);
#ifdef G_OS_WIN32
	} else if (read_only_mode) {
		run_read_only (&run, tmp, other);
#endif
	} else {
		run_cases (&run, tmp, other);
	}

	g_object_unref (manager);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	if (other == NULL) {
		g_printerr ("SKIP: no second file system here, so only the moves on one were checked\n");
		return 77;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
