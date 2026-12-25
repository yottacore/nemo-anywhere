/* Properties' "Apply permissions to enclosed files". A selected link to a folder changes what's in the folder. A link inside is left alone, and so is its target. A warning names a subfolder that can't be read, and the rest still changes. Taking the owner's search off folders changes what's inside them too, and undo puts it all back. Root skips every permission check, so a run as root drops the capabilities for that first. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/capability.h>
#include <sys/syscall.h>
#endif
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-file-undo-manager.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-scratch.h"
#include "test-check.h"

static gboolean finished;
static gboolean last_success;
static GString *warnings;

static void
done (gboolean success, G_GNUC_UNUSED gpointer data)
{
	last_success = success;
	finished = TRUE;
}

/* Answers Skip, the third button, to each warning the job puts up. */
static gboolean
answer_warnings (G_GNUC_UNUSED gpointer data)
{
	GList *windows = gtk_window_list_toplevels ();

	for (GList *l = windows; l != NULL; l = l->next) {
		g_autofree char *text = NULL;

		if (!GTK_IS_MESSAGE_DIALOG (l->data) || !gtk_widget_get_visible (l->data) ||
		    g_object_get_data (l->data, "answered") != NULL) {
			continue;
		}
		g_object_get (l->data, "secondary-text", &text, NULL);
		g_string_append_printf (warnings, "%s\n", text != NULL ? text : "");
		g_object_set_data (l->data, "answered", GINT_TO_POINTER (1));
		gtk_dialog_response (GTK_DIALOG (l->data), 2);
	}
	g_list_free (windows);
	return G_SOURCE_CONTINUE;
}

static void
run (const char *base, const char *name, guint32 fperm, guint32 fmask, guint32 dperm, guint32 dmask)
{
	g_autofree char *path = g_build_filename (base, name, NULL);
	g_autoptr (GFile) location = g_file_new_for_path (path);
	g_autofree char *uri = g_file_get_uri (location);

	finished = FALSE;
	g_string_truncate (warnings, 0);
	nemo_file_set_permissions_recursive (uri, fperm, fmask, dperm, dmask, done, NULL);
	for (gint64 end = test_deadline (20); !finished && g_get_monotonic_time () < end;) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
	check (finished);
	while (g_main_context_iteration (NULL, FALSE)) {
	}
}

static guint
mode_of (const char *base, const char *name)
{
	g_autofree char *path = g_build_filename (base, name, NULL);
	GStatBuf st;

	if (g_lstat (path, &st) != 0) {
		return 0xffff;
	}
	return st.st_mode & 07777;
}

static void
expect_mode (const char *base, const char *name, guint want)
{
	guint got = mode_of (base, name);

	if (got != want) {
		g_printerr ("FAIL %s is %04o, expected %04o\n", name, got, want);
		failures++;
	}
}

static void
set_mode (const char *base, const char *name, guint mode)
{
	g_autofree char *path = g_build_filename (base, name, NULL);

	check (g_chmod (path, mode) == 0);
}

static void
make_dir (const char *base, const char *name, guint mode)
{
	g_autofree char *path = g_build_filename (base, name, NULL);

	check (g_mkdir (path, 0700) == 0);
	check (g_chmod (path, mode) == 0);
}

static void
make_file (const char *base, const char *name, guint mode)
{
	g_autofree char *path = g_build_filename (base, name, NULL);

	check (g_file_set_contents (path, "x", -1, NULL));
	check (g_chmod (path, mode) == 0);
}

static void
make_link (const char *base, const char *name, const char *target)
{
	g_autofree char *path = g_build_filename (base, name, NULL);

	check (symlink (target, path) == 0);
}

/* A selected link to a folder, Others to None. */
static void
check_link (const char *base)
{
	make_dir (base, "real", 0755);
	make_file (base, "real/inside.txt", 0644);
	make_file (base, "outside.txt", 0644);
	make_link (base, "real/out", "../outside.txt");
	make_link (base, "link", "real");
	run (base, "link", 0, S_IROTH, 0, S_IROTH | S_IXOTH);
	check (last_success);
	check (warnings->len == 0);
	expect_mode (base, "real", 0750);
	expect_mode (base, "real/inside.txt", 0640);
	expect_mode (base, "outside.txt", 0644);
	g_print ("ok link to a folder\n");
}

/* A subfolder nobody can read. */
static void
check_locked_folder (const char *base)
{
	make_dir (base, "tree", 0755);
	make_file (base, "tree/a.txt", 0644);
	make_dir (base, "tree/locked", 0755);
	make_file (base, "tree/locked/b.txt", 0644);
	make_file (base, "tree/z.txt", 0644);
	set_mode (base, "tree/locked", 0);
	run (base, "tree", 0, S_IROTH, 0, S_IROTH | S_IXOTH);
	check (!last_success);
	check (strstr (warnings->str, "locked") != NULL);
	expect_mode (base, "tree", 0750);
	expect_mode (base, "tree/a.txt", 0640);
	expect_mode (base, "tree/z.txt", 0640);
	g_print ("ok warning for the unreadable subfolder\n");
	set_mode (base, "tree/locked", 0755);
}

/* Owner: folders List files only, files Read-only. */
static void
check_owner_search (const char *base)
{
	make_dir (base, "own", 0755);
	make_dir (base, "own/sub", 0755);
	make_file (base, "own/f.txt", 0644);
	make_file (base, "own/sub/g.txt", 0644);
	nemo_file_undo_manager_set_action (NULL);
	run (base, "own", S_IRUSR, S_IRUSR | S_IWUSR, S_IRUSR, S_IRUSR | S_IWUSR | S_IXUSR);
	check (last_success);
	check (warnings->len == 0);
	expect_mode (base, "own", 0455);
	/* Let in for a look at what's inside. */
	set_mode (base, "own", 0755);
	expect_mode (base, "own/sub", 0455);
	set_mode (base, "own", 0455);
	g_print ("ok owner's search taken off\n");
}

/* Goes through the folders check_owner_search left. */
static void
check_undo (const char *base)
{
	if (nemo_file_undo_manager_get_state () == NEMO_FILE_UNDO_MANAGER_STATE_UNDO) {
		nemo_file_undo_manager_undo (NULL);
		while (g_main_context_iteration (NULL, FALSE)) {
		}
	} else {
		g_printerr ("FAIL no undo record\n");
		failures++;
	}
	expect_mode (base, "own", 0755);
	expect_mode (base, "own/sub", 0755);
	expect_mode (base, "own/f.txt", 0644);
	expect_mode (base, "own/sub/g.txt", 0644);
	g_print ("ok undo\n");

	/* So the exit cleanup can get in whatever failed. */
	set_mode (base, "own", 0755);
}

static int
checks_in (const char *base, int *argc, char ***argv)
{
	g_autofree char *config = g_build_filename (base, "config", NULL);

	check (g_mkdir (config, 0700) == 0);
	test_scratch_point_config_at (config);
	if (!gtk_init_check (argc, argv)) {
		g_printerr ("FAIL: no display\n");
		return EXIT_FAILURE;
	}
	nemo_global_preferences_init ();
	warnings = g_string_new (NULL);
	g_timeout_add (20, answer_warnings, NULL);

	check_link (base);
	check_locked_folder (base);
	check_owner_search (base);
	check_undo (base);
	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* Root keeps its uid, since a test jail maps no other, and gives up the capabilities that skip permission checks instead. It still owns the files, so the owner's bits are the ones that apply. */
static gboolean
drop_root_overrides (void)
{
#ifdef __linux__
	struct __user_cap_header_struct header = { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct data[_LINUX_CAPABILITY_U32S_3];
	guint32 drop = (1u << CAP_DAC_OVERRIDE) | (1u << CAP_DAC_READ_SEARCH) | (1u << CAP_FOWNER);

	if (syscall (SYS_capget, &header, data) != 0) {
		return FALSE;
	}
	data[0].effective &= ~drop;
	data[0].permitted &= ~drop;
	data[0].inheritable &= ~drop;
	return syscall (SYS_capset, &header, data) == 0;
#else
	return FALSE;
#endif
}

int
main (int argc, char **argv)
{
	g_autofree char *root = test_scratch_dir ("nemo-rec-perms-XXXXXX", NULL);

	if (root == NULL) {
		g_printerr ("FAIL: couldn't make a temp dir\n");
		return EXIT_FAILURE;
	}
	if (geteuid () == 0 && !drop_root_overrides ()) {
		g_print ("SKIP root here can't give up skipping permission checks\n");
		return 77;
	}
	return checks_in (root, &argc, &argv);
}
