/* A trash that comes back canceled was already answered No, so the trash job
 * skips the file. It doesn't ask to delete it instead, and Delete all from an
 * earlier file doesn't take it either (2026112815520037).
 *
 * On Windows the No is to the shell's warning for a drive with no Recycle
 * Bin, which nemo_trash_win32_recycle reports as G_IO_ERROR_CANCELLED. Here
 * g_file_trash is replaced in this program to give the same answer, so the
 * real job runs on it. POSIX only: on Windows the job doesn't call it.
 *
 * Argument: "one", a lone declined file, or "delete-all", a file the trash
 * refuses, answered Delete all, then a declined one.
 */

#include "test.h"

#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-global-preferences.h>

#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>

#include "test-scratch.h"
#include "test-check.h"

#define JOB_TIMEOUT_SECONDS 30

static gboolean job_finished;
static gboolean job_user_cancel;
static int delete_offers;
static int trash_calls;

/* Shadows GIO's for the job linked into this program. Nothing else here trashes. */
gboolean
g_file_trash (GFile *file, G_GNUC_UNUSED GCancellable *cancellable, GError **error)
{
	char *name = g_file_get_basename (file);
	gboolean declined = g_str_has_prefix (name, "declined");

	trash_calls++;
	g_free (name);

	if (declined) {
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Canceled.");
	} else {
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED, "No trash here.");
	}
	return FALSE;
}

static void
delete_done (G_GNUC_UNUSED GHashTable *debuting_uris, gboolean user_cancel, G_GNUC_UNUSED gpointer data)
{
	job_finished = TRUE;
	job_user_cancel = user_cancel;
	gtk_main_quit ();
}

static gboolean
give_up (gpointer data)
{
	*(guint *) data = 0;
	g_printerr ("FAIL: the job didn't finish within %.0f seconds\n", JOB_TIMEOUT_SECONDS * test_slowness ());
	failures++;
	gtk_main_quit ();
	return G_SOURCE_REMOVE;
}

static GtkWidget *
button_labeled (GList *buttons, const char *want)
{
	GList *l;

	for (l = buttons; l != NULL; l = l->next) {
		if (g_strcmp0 (gtk_button_get_label (l->data), want) == 0) {
			return l->data;
		}
	}
	return NULL;
}

/* The offer to delete gets Delete all, the rest their last button. */
static gboolean
answer_dialogs (G_GNUC_UNUSED gpointer data)
{
	GList *windows, *l;

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		GtkWidget *area, *pick;
		GList *buttons;
		char *text = NULL;

		if (!GTK_IS_DIALOG (l->data) || !gtk_widget_get_mapped (l->data)) {
			continue;
		}

		if (GTK_IS_MESSAGE_DIALOG (l->data)) {
			g_object_get (l->data, "text", &text, NULL);
		}
		g_printerr ("answering: %s\n", text != NULL ? text : "(a dialog)");

		area = gtk_dialog_get_action_area (GTK_DIALOG (l->data));
		buttons = gtk_container_get_children (GTK_CONTAINER (area));
		pick = buttons != NULL ? g_list_last (buttons)->data : NULL;
		if (text != NULL && g_str_has_prefix (text, "Can't move file to trash")) {
			delete_offers++;
			if (button_labeled (buttons, _("Delete _all")) != NULL) {
				pick = button_labeled (buttons, _("Delete _all"));
			}
		}
		if (pick != NULL) {
			gtk_button_clicked (GTK_BUTTON (pick));
		}
		g_list_free (buttons);
		g_free (text);
	}
	g_list_free (windows);

	return G_SOURCE_CONTINUE;
}

static void
run_trash (GList *sources)
{
	GtkWidget *window;
	guint timeout_id, answer_id;

	window = test_window_new ("trash declined test", 5);
	gtk_widget_show (window);

	answer_id = g_timeout_add (100, answer_dialogs, NULL);
	timeout_id = g_timeout_add_seconds ((guint) (JOB_TIMEOUT_SECONDS * test_slowness ()), give_up, &timeout_id);

	nemo_file_operations_trash_or_delete (sources, GTK_WINDOW (window), delete_done, NULL);

	gtk_main ();
	if (timeout_id != 0) {
		g_source_remove (timeout_id);
	}
	g_source_remove (answer_id);
	gtk_widget_destroy (window);

	check (job_finished);
}

static char *
make_file (const char *root, const char *name)
{
	char *path = g_build_filename (root, name, NULL);

	check (g_file_set_contents (path, "x", -1, NULL));
	return path;
}

int
main (int argc, char *argv[])
{
	const char *how;
	char *config, *root, *declined, *refused = NULL;
	GList *sources = NULL;

	how = (argc > 1) ? argv[1] : "one";

	/* The job's own questions, not the guard's, which asks once for the whole job. Read once, so before anything asks. */
	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);

	config = test_scratch_config_home ("nemo-trash-declined-home-XXXXXX");
	test_init (&argc, &argv);
	nemo_global_preferences_init ();

	root = test_scratch_dir ("nemo-trash-declined-XXXXXX", NULL);
	declined = make_file (root, "declined.txt");
	sources = g_list_prepend (sources, g_file_new_for_path (declined));
	if (strcmp (how, "delete-all") == 0) {
		refused = make_file (root, "refused.txt");
		sources = g_list_prepend (sources, g_file_new_for_path (refused));
	}

	run_trash (sources);
	g_list_free_full (sources, g_object_unref);

	/* Otherwise the replacement above wasn't the one the job called, and nothing was tested. */
	check (trash_calls == (refused != NULL ? 2 : 1));
	check (g_file_test (declined, G_FILE_TEST_EXISTS));
	if (refused != NULL) {
		/* The refused file's offer, and nothing for the declined one. */
		check (delete_offers == 1);
		check (!g_file_test (refused, G_FILE_TEST_EXISTS));
		check (!job_user_cancel);
	} else {
		check (delete_offers == 0);
		/* Every file skipped reads as called off, as a Skip does. */
		check (job_user_cancel);
	}

	g_free (refused);
	g_free (declined);
	g_free (root);
	g_free (config);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
