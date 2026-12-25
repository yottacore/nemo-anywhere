/* While the delete test guard waits on an answer, the job that asked has its
 * progress paused. Otherwise the job's "Preparing" window comes up 2 seconds
 * in, beside the guard dialog, the way it did before 20260924.
 *
 * Runs a real job through the job queue, finds the guard dialog when it comes
 * up, checks the pause and answers Cancel. Then again with the job already
 * paused, as by the user, which must still be paused after the answer. Then
 * with the job asking before the main loop runs, where the dialog still has to
 * come up on the main thread.
 * Needs a display; exits 77 without. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-delete-testguard.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-job-queue.h>
#include <libnemo-private/nemo-progress-info.h>
#include <libnemo-private/nemo-progress-info-manager.h>

#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"

#define GUARD_TITLE "Delete/overwrite test guard"

typedef struct {
	NemoProgressInfo *info;
	GFile *file;
	gboolean user_paused;
	gboolean own_info;
	gboolean go_ahead;
	gboolean paused_after;
	gboolean seen_dialog;
	gboolean paused_while_asking;
	gboolean on_main_thread;
	gint asking;
	gboolean done;
} Run;

static GThread *main_thread;

static gboolean
job_done (gpointer user_data)
{
	Run *run = user_data;

	run->done = TRUE;
	nemo_progress_info_finish (run->info);
	gtk_main_quit ();

	return G_SOURCE_REMOVE;
}

static gboolean
guard_job (GIOSchedulerJob *io_job,
	   G_GNUC_UNUSED GCancellable    *cancellable,
	   gpointer         user_data)
{
	Run *run = user_data;

	run->own_info = (nemo_job_queue_get_current_info () == run->info);
	nemo_progress_info_start (run->info);
	if (run->user_paused) {
		nemo_progress_info_pause (run->info);
	}

	g_atomic_int_set (&run->asking, 1);
	run->go_ahead = nemo_delete_testguard_ask_one ("Delete", run->file);
	run->paused_after = nemo_progress_info_get_is_paused (run->info);

	if (run->user_paused) {
		nemo_progress_info_resume (run->info);
	}

	g_io_scheduler_job_send_to_mainloop_async (io_job, job_done, run, NULL);

	return FALSE;
}

static GtkWidget *
find_guard_dialog (void)
{
	GList *windows, *l;
	GtkWidget *found = NULL;

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		const char *title = gtk_window_get_title (l->data);

		if (GTK_IS_DIALOG (l->data) && gtk_widget_get_visible (l->data) &&
		    g_strcmp0 (title, GUARD_TITLE) == 0) {
			found = l->data;
			break;
		}
	}
	g_list_free (windows);

	return found;
}

static gboolean
answer_guard (gpointer user_data)
{
	Run *run = user_data;
	GtkWidget *dialog = find_guard_dialog ();

	if (dialog == NULL) {
		return G_SOURCE_CONTINUE;
	}

	run->seen_dialog = TRUE;
	/* The dialog's own loop runs this, on whichever thread the dialog is. */
	run->on_main_thread = g_thread_self () == main_thread;
	run->paused_while_asking = nemo_progress_info_get_is_paused (run->info);
	gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_CANCEL);

	return G_SOURCE_REMOVE;
}

static void
run_case (const char *path, gboolean user_paused, gboolean late_loop)
{
	Run *run = g_new0 (Run, 1);
	guint poll_id;

	check (nemo_job_queue_get_current_info () == NULL);

	run->info = nemo_progress_info_new ();
	run->file = g_file_new_for_path (path);
	run->user_paused = user_paused;

	poll_id = g_timeout_add (50, answer_guard, run);
	nemo_job_queue_add_new_job (nemo_job_queue_get (), guard_job, run, NULL, run->info, TRUE);
	if (late_loop) {
		gint64 end = test_deadline (20);

		while (!g_atomic_int_get (&run->asking) && g_get_monotonic_time () < end) {
			g_usleep (1000);
		}
		check (g_atomic_int_get (&run->asking));
		g_usleep (300 * 1000);
	}
	test_main_until (20, "the job");
	if (!run->seen_dialog) {
		g_source_remove (poll_id);
	}

	check (run->done);
	check (run->own_info);
	check (run->seen_dialog);
	check (run->on_main_thread);
	check (run->paused_while_asking);
	check (!run->go_ahead);
	/* The guard undoes its own pause and only that. */
	check (run->paused_after == user_paused);
	check (g_file_test (path, G_FILE_TEST_EXISTS));

	/* A job that's still there writes to it. */
	if (run->done) {
		g_object_unref (run->file);
		g_object_unref (run->info);
		g_free (run);
	}
}

/* Every job question resumes only a pause it made itself, which rests on
   pause saying whether it was the one that paused. */
static void
check_pause_says_who (void)
{
	NemoProgressInfo *info = nemo_progress_info_new ();

	check (nemo_progress_info_pause (info));
	check (!nemo_progress_info_pause (info));
	check (nemo_progress_info_get_is_paused (info));
	nemo_progress_info_resume (info);
	check (!nemo_progress_info_get_is_paused (info));
	check (nemo_progress_info_pause (info));
	nemo_progress_info_resume (info);

	g_object_unref (info);
}

int
main (int argc, char *argv[])
{
	NemoProgressInfoManager *manager;
	char *tmp, *path;

	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", "1", TRUE);

	tmp = test_scratch_config_home ("nemo-guard-pause-XXXXXX");
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		g_free (tmp);
		return 77;
	}

	main_thread = g_thread_self ();
	nemo_global_preferences_init ();

	/* Keeps each progress alive until its "finished" idle has run, so the
	   first job is off the queue's books before the second. See
	   test-nemo-link-copy-job.c. */
	manager = nemo_progress_info_manager_new ();

	path = g_build_filename (tmp, "doomed.txt", NULL);
	check (g_file_set_contents (path, "x", 1, NULL));

	check_pause_says_who ();
	run_case (path, FALSE, FALSE);
	run_case (path, TRUE, FALSE);
	run_case (path, FALSE, TRUE);

	g_object_unref (manager);
	g_free (path);
	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
