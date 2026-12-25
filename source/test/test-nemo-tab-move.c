/* A tab moves between windows that are separate processes by being handed
 * over on the session bus: each copy lists its windows, and one of them takes
 * the folder as a new tab and shows it. A tab moved out to a window of its own
 * starts a new copy with the view and selection on its command line.
 *
 * On Linux and FreeBSD every copy also has test-nemo-tab-move-probe (argv[2]) preloaded,
 * which reports the view and selection each window shows, so a move that kept
 * the folder but lost either one fails. The probe also drags a tab off to
 * empty screen: a second tab goes to a new copy, and the only tab stays put,
 * with the window in its own process or with every window in one process.
 * The only tab dropped on another copy's window, or closed from the tab menu,
 * takes its window with it, and that copy has to end cleanly.
 *
 * Needs the built program (argv[1]), a display and a session bus. Runs on an
 * X server of its own, since the probe moves the pointer, and starts a bus if
 * the environment has none.
 */

#include <config.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test-bus.h"
#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

#define COMPACT_VIEW "OAFIID:Nemo_File_Manager_Compact_View"

/* A started copy of the program, and its one window. */
typedef struct {
	GPid    pid;	/* 0 once it has ended */
	char   *name;	/* its unique one on the bus */
	guint32 id;	/* the window's */
	char   *log;	/* the file with what it prints on stderr, or NULL */
} Copy;

/* The copies that stay up from one case to the next, and what they show. */
typedef struct {
	Copy  alpha, beta;
	Copy  third;	/* beta's folder, moved out to a window of its own */
	Copy  torn;	/* started by beta's copy, for the tab dragged off it */
	char *alpha_dir, *beta_dir, *gamma_dir, *delta_dir, *epsilon_dir;
	char *picked;	/* the file selected in alpha */
	char *kept;	/* and in beta */
} Tabs;

static const char *exe;
static GDBusConnection *bus;
static char *probe_dir;	/* NULL when the copies have no probe */

static void
fail (const char *what)
{
	g_printerr ("FAIL %s\n", what);
	failures++;
}

static void
to_log (gpointer data)
{
	int fd = open (data, O_WRONLY | O_CREAT | O_TRUNC, 0644);

	if (fd >= 0) {
		dup2 (fd, STDERR_FILENO);
		close (fd);
	}
}

/* envp can be NULL, for this process's own. With a log_path, what the copy prints on stderr is kept there. */
static GPid
launch (char **argv, char **envp, const char *log_path)
{
	GPid pid = 0;
	GError *error = NULL;

	if (!g_spawn_async (NULL, argv, envp, G_SPAWN_DO_NOT_REAP_CHILD, log_path != NULL ? to_log : NULL, (gpointer) log_path, &pid, &error)) {
		g_printerr ("spawn: %s\n", error->message);
		g_error_free (error);
	}

	return pid;
}

/* On that folder. log is the name of its log file, or NULL for none. */
static void
start_copy (Copy *copy, const char *geometry, const char *folder, const char *log)
{
	g_autofree char *size = g_strconcat ("--geometry=", geometry, NULL);
	char *argv[] = { (char *) exe, size, (char *) folder, NULL };

	copy->log = log != NULL ? g_build_filename (probe_dir, log, NULL) : NULL;
	copy->pid = launch (argv, NULL, copy->log);
	check (copy->pid > 0);
}

static void
stop_copy (Copy *copy)
{
	test_stop (copy->pid);
	copy->pid = 0;
	g_clear_pointer (&copy->name, g_free);
	g_clear_pointer (&copy->log, g_free);
}

/* Waits for the copy to end on its own. FALSE if it is still running. */
static gboolean
wait_exit (GPid pid, int seconds, int *status)
{
	gint64 end = test_deadline (seconds);

	while (g_get_monotonic_time () < end) {
		if (waitpid (pid, status, WNOHANG) == pid) {
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	return FALSE;
}

/* Every copy in the queue for the name, by its unique name. Returns: (transfer full): free with g_strfreev */
static char **
queued (void)
{
	GVariant *reply = test_bus_ask (bus, "ListQueuedOwners", "org.NemoAnywhere", "(as)");
	char **names = NULL;

	if (reply == NULL) {
		return g_new0 (char *, 1);
	}
	g_variant_get (reply, "(^as)", &names);
	g_variant_unref (reply);

	return names;
}

/* The unique name the process with this pid is queued under. */
static char *
name_of (GPid pid)
{
	char **names = queued ();
	char *found = NULL;
	int i;

	for (i = 0; names[i] != NULL && found == NULL; i++) {
		if (test_bus_pid (bus, names[i]) == pid) {
			found = g_strdup (names[i]);
		}
	}
	g_strfreev (names);

	return found;
}

/* Waits for the copy's name on the bus. */
static gboolean
copy_named (Copy *copy)
{
	gint64 end = test_deadline (20);

	while (copy->pid > 0 && copy->name == NULL && g_get_monotonic_time () < end) {
		copy->name = name_of (copy->pid);
		if (copy->name == NULL) {
			g_usleep (100 * 1000);
		}
	}
	check (copy->name != NULL);

	return copy->name != NULL;
}

/* The copy's one window: its id and its title, which names the folder showing. */
static gboolean
first_window (const char *name, guint32 *id, char **title)
{
	GVariant *reply, *windows;
	gboolean found = FALSE;

	reply = g_dbus_connection_call_sync (bus, name, "/org/NemoAnywhere",
	                                     "org.NemoAnywhere.Tabs", "ListWindows", NULL,
	                                     G_VARIANT_TYPE ("(a(uts))"),
	                                     G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL);
	if (reply == NULL) {
		return FALSE;
	}
	windows = g_variant_get_child_value (reply, 0);
	if (g_variant_n_children (windows) > 0) {
		guint64 handle;

		g_variant_get_child (windows, 0, "(uts)", id, &handle, title);
		found = TRUE;
	}
	g_variant_unref (windows);
	g_variant_unref (reply);

	return found;
}

/* The title starts with the folder's name; what follows is the program's. */
static gboolean
shows (const char *title, const char *folder)
{
	size_t len = strlen (folder);

	return title != NULL && strncmp (title, folder, len) == 0 &&
	       (title[len] == '\0' || title[len] == ' ');
}

/* Notes the window's id as well. */
static gboolean
wait_title (Copy *copy, const char *want)
{
	gint64 end = test_deadline (20);
	char *title = NULL;

	while (g_get_monotonic_time () < end) {
		g_clear_pointer (&title, g_free);
		if (first_window (copy->name, &copy->id, &title) && shows (title, want)) {
			g_free (title);
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	g_printerr ("wanted a window titled \"%s\", last saw %s%s%s\n", want,
	            title != NULL ? "\"" : "", title != NULL ? title : "none", title != NULL ? "\"" : "");
	g_free (title);

	return FALSE;
}

static gboolean
take_tab (const char *name, guint32 id, const char *uri, const char *view,
          const char * const *selected, GError **error)
{
	GVariant *reply;

	reply = g_dbus_connection_call_sync (bus, name, "/org/NemoAnywhere",
	                                     "org.NemoAnywhere.Tabs", "TakeTab",
	                                     g_variant_new ("(uss^asu)", id, uri, view, selected, 0),
	                                     NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, error);
	if (reply == NULL) {
		return FALSE;
	}
	g_variant_unref (reply);

	return TRUE;
}

/* A copy that isn't one of these, started by one of them. */
static char *
wait_new_copy (const char * const *known, int seconds)
{
	gint64 end = test_deadline (seconds);
	char *found = NULL;
	int i;

	while (found == NULL && g_get_monotonic_time () < end) {
		char **names = queued ();

		for (i = 0; names[i] != NULL && found == NULL; i++) {
			if (!g_strv_contains (known, names[i])) {
				found = g_strdup (names[i]);
			}
		}
		g_strfreev (names);
		if (found == NULL) {
			g_usleep (100 * 1000);
		}
	}

	return found;
}

static guint
count_queued (void)
{
	char **names = queued ();
	guint n = g_strv_length (names);

	g_strfreev (names);

	return n;
}

/* What the probe in that copy last wrote, or NULL before it has. */
static char *
probe_state (GPid pid)
{
	char *path = g_strdup_printf ("%s/%d", probe_dir, (int) pid);
	char *text = NULL;

	/* NULL until the probe has written it. */
	(void) g_file_get_contents (path, &text, NULL, NULL);
	g_free (path);

	return text;
}

static gboolean
state_says (const char *state, const char *key, const char *want)
{
	char *line = g_strdup_printf ("\n%s=%s\n", key, want);
	char *with_start = g_strconcat ("\n", state, NULL);
	gboolean says = strstr (with_start, line) != NULL;

	g_free (with_start);
	g_free (line);

	return says;
}

/* The window shows the folder, in the view, with these names selected. A
   NULL view or selection isn't looked at. */
static gboolean
wait_shows (GPid pid, const char *folder, const char *view, const char *selected)
{
	g_autofree char *title_line = g_strdup_printf ("\ntitle=%s", folder);
	gint64 end = test_deadline (20);
	g_autofree char *state = NULL;

	while (g_get_monotonic_time () < end) {
		g_free (state);
		state = probe_state (pid);
		if (state != NULL) {
			g_autofree char *with_start = g_strconcat ("\n", state, NULL);

			if (strstr (with_start, title_line) != NULL && (view == NULL || state_says (state, "view", view)) &&
			    (selected == NULL || state_says (state, "selected", selected))) {
				return TRUE;
			}
		}
		g_usleep (100 * 1000);
	}

	g_printerr ("wanted %s in the %s view with \"%s\" selected, last saw:\n%s", folder,
	            view != NULL ? view : "any", selected != NULL ? selected : "any",
	            state != NULL ? state : "nothing\n");

	return FALSE;
}

/* Has the probe drag the current tab off to empty screen, and waits for it. */
static gboolean
tear_off (GPid pid)
{
	gint64 end = test_deadline (10);

	if (kill (pid, SIGUSR1) != 0) {
		return FALSE;
	}
	while (g_get_monotonic_time () < end) {
		g_autofree char *state = probe_state (pid);

		if (state != NULL && state_says (state, "tore", "1")) {
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	return FALSE;
}

/* Has the probe run a command: "drop X Y" or "close". */
static gboolean
probe_do (GPid pid, const char *command)
{
	char *path = g_strdup_printf ("%s/%d.do", probe_dir, (int) pid);
	gboolean written = g_file_set_contents (path, command, -1, NULL);

	g_free (path);

	return written && kill (pid, SIGUSR2) == 0;
}

/* The copy, whose last tab just went, ends on its own with nothing logged
   against it and no crash report. Reaps it, so its pid is cleared. */
static void
check_closed_cleanly (Copy *copy, const char *what)
{
	g_autofree char *crash_end = g_strdup_printf ("-%d.txt", (int) copy->pid);
	g_autofree char *crash_dir = g_build_filename (g_getenv ("XDG_CONFIG_HOME"), "nemo-anywhere", "crash", NULL);
	g_autofree char *log = NULL;
	GDir *dir;
	int status = 0;

	if (!wait_exit (copy->pid, 20, &status)) {
		g_printerr ("FAIL the window %s did not close\n", what);
		failures++;
	} else {
		copy->pid = 0;
		if (!WIFEXITED (status) || WEXITSTATUS (status) != 0) {
			g_printerr ("FAIL the window %s ended badly (%s %d)\n", what,
			            WIFSIGNALED (status) ? "signal" : "exit",
			            WIFSIGNALED (status) ? WTERMSIG (status) : WEXITSTATUS (status));
			failures++;
		}
	}
	if (g_file_get_contents (copy->log, &log, NULL, NULL) && strstr (log, "CRITICAL") != NULL) {
		g_printerr ("FAIL the window %s logged criticals:\n%s", what, log);
		failures++;
	}
	dir = g_dir_open (crash_dir, 0, NULL);
	if (dir != NULL) {
		const char *name;

		while ((name = g_dir_read_name (dir)) != NULL) {
			if (g_str_has_suffix (name, crash_end)) {
				g_printerr ("FAIL the window %s left a crash report, %s\n", what, name);
				failures++;
			}
		}
		g_dir_close (dir);
	}
}

/* A copy some other copy started, so not ours to reap. */
static void
stop_other (GPid pid)
{
	int i;

	if (pid <= 0 || kill (pid, SIGTERM) != 0) {
		return;
	}
	for (i = 0; i < 50 && kill (pid, 0) == 0; i++) {
		g_usleep (100 * 1000);
	}
}

/* The hand-over: beta's window takes alpha's folder, and shows it in the
   view it had, with the same file selected. */
static void
check_hand_over (Tabs *tabs)
{
	g_autofree char *alpha_uri = g_filename_to_uri (tabs->alpha_dir, NULL, NULL);
	g_autofree char *picked_uri = g_filename_to_uri (tabs->picked, NULL, NULL);
	const char *selected[] = { picked_uri, NULL };

	check (take_tab (tabs->beta.name, tabs->beta.id, alpha_uri, COMPACT_VIEW, selected, NULL));
	if (!wait_title (&tabs->beta, "alpha")) {
		fail ("the window that took the tab does not show it");
	}
	if (probe_dir != NULL && !wait_shows (tabs->beta.pid, "alpha", "compact", "picked.txt")) {
		fail ("the tab taken lost its view or its selection");
	}
	check (test_alive (tabs->beta.pid));
}

/* A window that isn't there, or something that isn't a URI, is refused
   and changes nothing. */
static void
check_refused (Tabs *tabs)
{
	g_autofree char *beta_uri = g_filename_to_uri (tabs->beta_dir, NULL, NULL);
	const char *none[] = { NULL };
	GError *error = NULL;

	check (!take_tab (tabs->beta.name, tabs->beta.id + 1000, beta_uri, "", none, &error));
	check (error != NULL && g_dbus_error_is_remote_error (error));
	g_clear_error (&error);
	check (!take_tab (tabs->beta.name, tabs->beta.id, "not a uri", "", none, &error));
	check (error != NULL);
	g_clear_error (&error);
	check (wait_title (&tabs->beta, "alpha"));
}

/* A tab moved out to a window of its own. */
static void
check_moved_out (Tabs *tabs)
{
	g_autofree char *beta_uri = g_filename_to_uri (tabs->beta_dir, NULL, NULL);
	g_autofree char *kept_uri = g_filename_to_uri (tabs->kept, NULL, NULL);
	char *argv[] = { (char *) exe, (char *) "--geometry=600x400", (char *) "--tab-view", (char *) COMPACT_VIEW, (char *) "--tab-select", kept_uri, beta_uri, NULL };

	tabs->third.pid = launch (argv, NULL, NULL);
	check (tabs->third.pid > 0);
	if (!copy_named (&tabs->third)) {
		return;
	}
	check (wait_title (&tabs->third, "beta"));
	if (probe_dir != NULL && !wait_shows (tabs->third.pid, "beta", "compact", "kept.txt")) {
		fail ("the window of its own lost the view or the selection");
	}
}

/* The only tab dragged to empty screen stays where it is, rather than the
   window starting over in a new copy. */
static void
check_only_tab_stays (Tabs *tabs)
{
	guint before = count_queued ();

	check (tear_off (tabs->alpha.pid));
	/* waits for nothing to happen, so a slow box waits longer */
	g_usleep ((gulong) (3 * G_USEC_PER_SEC * test_slowness ()));
	if (count_queued () != before) {
		fail ("the only tab dragged off started another copy");
	}
	check (test_alive (tabs->alpha.pid));
	check (wait_title (&tabs->alpha, "alpha"));
}

/* One of 2 tabs dragged to empty screen goes to a new copy, view and
   selection with it, and the tab it was goes. */
static void
check_dragged_off (Tabs *tabs)
{
	const char *known[] = { tabs->alpha.name, tabs->beta.name, tabs->third.name, NULL };

	check (tear_off (tabs->beta.pid));
	tabs->torn.name = wait_new_copy (known, 20);
	check (tabs->torn.name != NULL);
	if (tabs->torn.name != NULL) {
		tabs->torn.pid = test_bus_pid (bus, tabs->torn.name);
		check (wait_title (&tabs->torn, "alpha"));
		if (!wait_shows (tabs->torn.pid, "alpha", "compact", "picked.txt")) {
			fail ("the tab dragged off lost its view or its selection");
		}
	}
	check (wait_title (&tabs->beta, "beta"));
}

/* The only tab dropped on another copy's window goes there, and the window
   it left closes cleanly. Its tab used to be freed after the window, and
   took its menus off a window that was gone. */
static void
check_dropped_on_copy (Tabs *tabs)
{
	Copy delta = { 0 };

	/* The copies from the 2 cases above can sit over beta's window, so they go first. */
	stop_other (tabs->torn.pid);
	tabs->torn.pid = 0;
	stop_copy (&tabs->third);

	start_copy (&delta, "600x400+0+460", tabs->delta_dir, "delta.log");
	if (copy_named (&delta) && wait_shows (delta.pid, "delta", NULL, NULL)) {
		check (wait_title (&tabs->beta, "beta"));
		/* The middle of beta's window. */
		check (probe_do (delta.pid, "drop 950 200"));
		if (!wait_title (&tabs->beta, "delta")) {
			fail ("the only tab dropped on another window did not go there");
		}
		check_closed_cleanly (&delta, "the only tab left");
	} else {
		fail ("the copy with the tab to drop never showed its folder");
	}
	stop_copy (&delta);
}

/* The only tab closed from the tab menu closes the window cleanly too. The
   menu's Move tab to items keep a ref on the tab as well. */
static void
check_closed_from_menu (Tabs *tabs)
{
	Copy epsilon = { 0 };

	start_copy (&epsilon, "600x400", tabs->epsilon_dir, "epsilon.log");
	if (epsilon.pid > 0 && wait_shows (epsilon.pid, "epsilon", NULL, NULL)) {
		check (probe_do (epsilon.pid, "close"));
		check_closed_cleanly (&epsilon, "whose only tab was closed");
	} else {
		fail ("the copy with the tab to close never showed its folder");
	}
	stop_copy (&epsilon);
}

/* With every window in one process, the only tab stays put as well, and no
   window is made for it. */
static void
check_one_process (Tabs *tabs)
{
	g_autofree char *home = test_scratch_dir ("nemo-tabmove-single-XXXXXX", NULL);
	g_autofree char *config = g_build_filename (home, "nemo-anywhere", NULL);
	g_autofree char *settings = g_build_filename (config, "settings.shcl", NULL);
	char *argv[] = { (char *) exe, (char *) "--geometry=600x400", tabs->gamma_dir, NULL };
	char **envp = g_environ_setenv (g_get_environ (), "XDG_CONFIG_HOME", home, TRUE);
	GPid pid;

	check (g_mkdir (config, 0755) == 0);
	check (g_file_set_contents (settings, "preferences.window-per-process: false\n", -1, NULL));
	pid = launch (argv, envp, NULL);
	g_strfreev (envp);
	check (pid > 0);
	if (pid > 0 && wait_shows (pid, "gamma", NULL, NULL)) {
		g_autofree char *state = NULL;

		check (tear_off (pid));
		g_usleep ((gulong) (2 * G_USEC_PER_SEC * test_slowness ()));
		state = probe_state (pid);
		if (state == NULL || !state_says (state, "windows", "1")) {
			g_printerr ("FAIL the only tab dragged off made a window:\n%s", state != NULL ? state : "nothing\n");
			failures++;
		}
		check (test_alive (pid));
	} else {
		fail ("the copy with every window in one process never showed its folder");
	}
	test_stop (pid);
}

/* Returns: (transfer full): free with g_free */
static char *
make_folder (const char *root, const char *name)
{
	char *path = g_build_filename (root, name, NULL);

	check (g_mkdir (path, 0755) == 0);
	return path;
}

static void
clear_tabs (Tabs *tabs)
{
	stop_other (tabs->torn.pid);
	tabs->torn.pid = 0;
	stop_copy (&tabs->torn);
	stop_copy (&tabs->third);
	stop_copy (&tabs->beta);
	stop_copy (&tabs->alpha);
	g_free (tabs->alpha_dir);
	g_free (tabs->beta_dir);
	g_free (tabs->gamma_dir);
	g_free (tabs->delta_dir);
	g_free (tabs->epsilon_dir);
	g_free (tabs->picked);
	g_free (tabs->kept);
}

int
main (int argc, char *argv[])
{
	g_autofree char *tmp = NULL;
	Tabs tabs = { 0 };
	gboolean named;

	if (argc < 2) {
		g_printerr ("usage: %s <nemo-anywhere> [probe module]\n", argv[0]);
		return 1;
	}
	exe = argv[1];

	test_own_display (argc, argv, "1280x900x24");

	if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	bus = test_session_bus (argc, argv) ? g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL) : NULL;
	if (bus == NULL) {
		g_print ("SKIP: no session bus\n");
		return 77;
	}

	g_free (test_scratch_config_home ("nemo-tabmove-home-XXXXXX"));
	tmp = test_scratch_dir ("nemo-tabmove-XXXXXX", NULL);
	g_assert_nonnull (tmp);
	/* The copies get this process's environment, and are killed. */
	test_scratch_point_tmp_at (tmp);
	tabs.alpha_dir = make_folder (tmp, "alpha");
	tabs.beta_dir = make_folder (tmp, "beta");
	tabs.gamma_dir = make_folder (tmp, "gamma");
	tabs.delta_dir = make_folder (tmp, "delta");
	tabs.epsilon_dir = make_folder (tmp, "epsilon");
	tabs.picked = g_build_filename (tabs.alpha_dir, "picked.txt", NULL);
	tabs.kept = g_build_filename (tabs.beta_dir, "kept.txt", NULL);
	check (g_file_set_contents (tabs.picked, "x\n", -1, NULL));
	check (g_file_set_contents (tabs.kept, "x\n", -1, NULL));

#if defined (__linux__) || defined (__FreeBSD__)
	/* Every copy from here on has the probe, and so does any copy it starts. */
	if (argc >= 3) {
		probe_dir = test_scratch_dir ("nemo-tabmove-probe-XXXXXX", NULL);
		g_assert_nonnull (probe_dir);
		g_setenv ("NEMO_TABMOVE_OUT", probe_dir, TRUE);
		g_setenv ("LD_PRELOAD", argv[2], TRUE);
	}
#endif
	if (probe_dir == NULL) {
		g_print ("no probe here, so view, selection and drags are not checked\n");
	}

	start_copy (&tabs.alpha, "600x400", tabs.alpha_dir, NULL);
	/* Off to the side, so a tab can be dropped on it. */
	start_copy (&tabs.beta, "600x400+650+0", tabs.beta_dir, NULL);
	named = copy_named (&tabs.alpha);
	named = copy_named (&tabs.beta) && named;

	/* Each case goes on from the windows the one before left. */
	if (named) {
		/* Each lists its one window, titled for the folder it shows. */
		check (wait_title (&tabs.alpha, "alpha"));
		check (wait_title (&tabs.beta, "beta"));

		check_hand_over (&tabs);
		check_refused (&tabs);
		check_moved_out (&tabs);
	}
	if (probe_dir != NULL && tabs.third.name != NULL) {
		check_only_tab_stays (&tabs);
		check_dragged_off (&tabs);
		check_dropped_on_copy (&tabs);
		check_closed_from_menu (&tabs);
		check_one_process (&tabs);
	}

	clear_tabs (&tabs);
	g_clear_object (&bus);
	g_free (probe_dir);

	if (failures == 0) {
		g_print ("nemo-tab-move: all checks passed\n");
	}

	return failures == 0 ? 0 : 1;
}
