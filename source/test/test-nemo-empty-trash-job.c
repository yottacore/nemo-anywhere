/* Emptying the trash says so when something in it wouldn't go, and stays quiet
 * when all of it went (2026122415400025). Runs the real job, on a folder of the
 * test's own standing in for trash:, so the real one is never touched.
 *
 * Argument: "stuck", with one file that can't be deleted among some that can, or
 * "read-only", where every file and folder has the read-only mark.
 */

#include "test.h"

#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-global-preferences.h>

#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef G_OS_WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
#ifdef __linux__
#include <linux/capability.h>
#include <sys/syscall.h>
#endif

#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"

#define STUCK_NAME "stuck.txt"

static char *bin;
static int complaints;
static int questions;

/* No folder mode stops root, which the tests run as in a container. Before any thread starts, since each has its own set. */
static gboolean
modes_hold (void)
{
#ifdef __linux__
	if (geteuid () == 0) {
		struct __user_cap_header_struct header = { _LINUX_CAPABILITY_VERSION_3, 0 };
		struct __user_cap_data_struct data[_LINUX_CAPABILITY_U32S_3] = { { 0 } };

		if (syscall (SYS_capget, &header, data) != 0) {
			return FALSE;
		}
		data[0].effective &= ~((1u << CAP_DAC_OVERRIDE) | (1u << CAP_DAC_READ_SEARCH));
		return syscall (SYS_capset, &header, data) == 0;
	}
	return TRUE;
#elif defined (G_OS_WIN32)
	return TRUE;
#else
	return geteuid () != 0;
#endif
}

static GFile *
stand_in_trash (G_GNUC_UNUSED GVfs *vfs, G_GNUC_UNUSED const char *identifier, G_GNUC_UNUSED gpointer data)
{
	return g_file_new_for_path (bin);
}

/* The last button is the go-ahead on the question, and the only one on the complaint. */
static gboolean
answer_dialogs (G_GNUC_UNUSED gpointer data)
{
	GList *windows, *l;

	windows = gtk_window_list_toplevels ();
	for (l = windows; l != NULL; l = l->next) {
		g_autofree char *text = NULL;
		g_autofree char *secondary = NULL;
		GtkWidget *area;
		GList *buttons;

		if (!GTK_IS_MESSAGE_DIALOG (l->data) || !gtk_widget_get_mapped (l->data)) {
			continue;
		}

		g_object_get (l->data, "text", &text, "secondary-text", &secondary, NULL);
		g_printerr ("answering: %s / %s\n", text, secondary);
		if (g_strcmp0 (text, _("The Trash couldn't be emptied completely.")) == 0) {
			complaints++;
			check (secondary != NULL && strstr (secondary, STUCK_NAME) != NULL);
		} else {
			questions++;
		}

		area = gtk_dialog_get_action_area (GTK_DIALOG (l->data));
		buttons = gtk_container_get_children (GTK_CONTAINER (area));
		if (buttons != NULL) {
			gtk_button_clicked (GTK_BUTTON (g_list_last (buttons)->data));
		}
		g_list_free (buttons);
	}
	g_list_free (windows);

	return G_SOURCE_CONTINUE;
}

static char *
bin_file (const char *folder, const char *name)
{
	g_autofree char *dir = g_build_filename (bin, folder, NULL);
	char *path = g_build_filename (dir, name, NULL);

	g_mkdir_with_parents (dir, 0700);
	check (g_file_set_contents (path, "x", -1, NULL));

	return path;
}

static void
mark_read_only (const char *path)
{
#ifdef G_OS_WIN32
	g_autofree gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);

	check (SetFileAttributesW ((LPCWSTR) wide, GetFileAttributesW ((LPCWSTR) wide) | FILE_ATTRIBUTE_READONLY));
#else
	/* A folder's mode does stop a delete here, unlike a file's, so it stays. */
	if (!g_file_test (path, G_FILE_TEST_IS_DIR)) {
		check (g_chmod (path, 0400) == 0);
	}
#endif
}

static gboolean
bin_is_empty (void)
{
	GDir *dir = g_dir_open (bin, 0, NULL);
	gboolean empty = dir != NULL && g_dir_read_name (dir) == NULL;

	if (dir != NULL) {
		g_dir_close (dir);
	}
	return empty;
}

int
main (int argc, char *argv[])
{
	char *config;
	g_autofree char *first = NULL;
	g_autofree char *stuck = NULL;
	g_autofree char *last = NULL;
	g_autofree char *dir = NULL;
	gboolean want_stuck = argc < 2 || strcmp (argv[1], "stuck") == 0;
	GtkWidget *window;
	gint64 end;
	guint answer_id;
#ifdef G_OS_WIN32
	HANDLE handle = INVALID_HANDLE_VALUE;
#endif

	if (want_stuck && !modes_hold ()) {
		g_printerr ("SKIP: root can delete anything here\n");
		return 77;
	}

	/* The job's own question, rather than the guard's. */
	g_setenv ("NEMO_TESTGUARD_ALL_DELETES", "0", TRUE);
	config = test_scratch_config_home ("nemo-empty-trash-home-XXXXXX");
	test_init (&argc, &argv);
	nemo_global_preferences_init ();

	bin = test_scratch_dir ("nemo-empty-trash-XXXXXX", NULL);
	/* Without it the job would empty a real trash. */
	if (!g_vfs_register_uri_scheme (g_vfs_get_default (), "trash", stand_in_trash, NULL, NULL, NULL, NULL, NULL)) {
		g_printerr ("FAIL: no stand-in for the trash\n");
		return EXIT_FAILURE;
	}
	{
		g_autoptr (GFile) trash = g_file_new_for_uri ("trash:");
		g_autofree char *path = g_file_get_path (trash);

		if (g_strcmp0 (path, bin) != 0) {
			g_printerr ("FAIL: trash: is %s\n", path != NULL ? path : "not the stand-in");
			return EXIT_FAILURE;
		}
	}

	first = bin_file ("checkout", "a.txt");
	stuck = bin_file ("locked", want_stuck ? STUCK_NAME : "object");
	last = bin_file ("other", "z.txt");
	dir = g_path_get_dirname (stuck);
	if (want_stuck) {
#ifdef G_OS_WIN32
		g_autofree gunichar2 *wide = g_utf8_to_utf16 (stuck, -1, NULL, NULL, NULL);

		handle = CreateFileW ((LPCWSTR) wide, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
		check (handle != INVALID_HANDLE_VALUE);
#else
		check (g_chmod (dir, 0500) == 0);
#endif
	} else {
		mark_read_only (first);
		mark_read_only (stuck);
		mark_read_only (last);
		mark_read_only (dir);
	}

	window = test_window_new ("empty trash job test", 5);
	gtk_widget_show (window);
	answer_id = g_timeout_add (100, answer_dialogs, NULL);
	nemo_file_operations_empty_trash_by_user (window);

	/* The command has no callback to wait on. */
	end = test_deadline (30);
	while (g_get_monotonic_time () < end && (want_stuck ? complaints == 0 : !bin_is_empty ())) {
		test_main_run_for (50);
	}
	/* for a complaint that shouldn't come, or a second one */
	test_main_run_for (1000);
	g_source_remove (answer_id);

	check (questions == 1);
	check (complaints == (want_stuck ? 1 : 0));
	check (!g_file_test (first, G_FILE_TEST_EXISTS));
	check (!g_file_test (last, G_FILE_TEST_EXISTS));
	check (g_file_test (stuck, G_FILE_TEST_EXISTS) == want_stuck);

#ifdef G_OS_WIN32
	if (handle != INVALID_HANDLE_VALUE) {
		CloseHandle (handle);
	}
#else
	if (want_stuck) {
		check (g_chmod (dir, 0700) == 0);
	}
#endif
	g_free (bin);
	g_free (config);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
