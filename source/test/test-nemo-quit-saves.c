/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-quit-saves.c - what a quit finishes before the program ends.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu).

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; version 2 of the
   License.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public
   License along with this program; if not, write to the
   Free Software Foundation, Inc., 51 Franklin Street, Suite 500,
   Boston, MA 02110-1335, USA.
*/

/* A keyboard shortcut change waits 30 s before it is saved, so a quit inside
 * that time has to save it, and a "still unmounting" notice left up at quit
 * has to be taken down. The built program (argv[1]) runs with the hooks
 * (argv[2]) preloaded, which make the change and put the notice up once its
 * window is up. The window is then closed the way a user closes it. The
 * shortcut has to be in the saved file and back on the next start, and the
 * notice has to be withdrawn.
 *
 * This test stands in for the notification server, on a session bus of its
 * own. Without a bus the notice isn't checked. POSIX: the window is found and
 * closed through X.
 *
 * With "carry-over" as argv[3] it checks where the shortcut file is instead,
 * and the one-time read of upstream Nemo's file. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <X11/Xlib.h>

#include "test-bus.h"
#include "test-preload.h"
#include "test-scratch.h"
#include "test-x11-window.h"
#include "test-check.h"

#define PENDING_ID "unmount-pending"

static GMutex     seen_lock;
static GPtrArray *seen;	/* "add <id>" and "remove <id>", in order */

/* TRUE when it went away inside the time with a clean exit. */
static gboolean
wait_exit (GPid pid, int seconds)
{
	gint64 end = test_deadline (seconds);
	int status = 0;

	while (g_get_monotonic_time () < end) {
		pid_t got = waitpid (pid, &status, WNOHANG);

		if (got == pid) {
			return WIFEXITED (status) && WEXITSTATUS (status) == 0;
		}
		if (got < 0) {
			return FALSE;
		}
		g_usleep (100 * 1000);
	}

	return FALSE;
}

/* What the hooks wrote, once they have written it, or NULL. */
static char *
wait_hooks (const char *out, GPid pid, int seconds)
{
	gint64 end = test_deadline (seconds);

	while (test_alive (pid) && g_get_monotonic_time () < end) {
		char *text = NULL;

		if (g_file_get_contents (out, &text, NULL, NULL) && strchr (text, '\n') != NULL) {
			g_strstrip (text);
			return text;
		}
		g_free (text);
		g_usleep (100 * 1000);
	}

	return NULL;
}

static gboolean
was_seen (const char *what)
{
	gboolean found = FALSE;
	guint i;

	g_mutex_lock (&seen_lock);
	for (i = 0; i < seen->len && !found; i++) {
		found = strcmp (g_ptr_array_index (seen, i), what) == 0;
	}
	g_mutex_unlock (&seen_lock);

	return found;
}

static gboolean
wait_seen (const char *what, int seconds)
{
	gint64 end = test_deadline (seconds);

	while (g_get_monotonic_time () < end) {
		if (was_seen (what)) {
			return TRUE;
		}
		g_usleep (100 * 1000);
	}

	return FALSE;
}

static void
notification_call (G_GNUC_UNUSED GDBusConnection *connection, G_GNUC_UNUSED const char *sender, G_GNUC_UNUSED const char *path,
		   G_GNUC_UNUSED const char *interface, const char *method, GVariant *parameters,
		   GDBusMethodInvocation *invocation, G_GNUC_UNUSED gpointer user_data)
{
	const char *id = NULL;
	const char *what = strcmp (method, "AddNotification") == 0 ? "add" : "remove";

	g_variant_get_child (parameters, 1, "&s", &id);

	g_mutex_lock (&seen_lock);
	g_ptr_array_add (seen, g_strdup_printf ("%s %s", what, id));
	g_mutex_unlock (&seen_lock);

	g_dbus_method_invocation_return_value (invocation, NULL);
}

static const char notifications_xml[] =
	"<node>"
	"  <interface name='org.gtk.Notifications'>"
	"    <method name='AddNotification'>"
	"      <arg type='s' direction='in'/>"
	"      <arg type='s' direction='in'/>"
	"      <arg type='a{sv}' direction='in'/>"
	"    </method>"
	"    <method name='RemoveNotification'>"
	"      <arg type='s' direction='in'/>"
	"      <arg type='s' direction='in'/>"
	"    </method>"
	"  </interface>"
	"</node>";

/* The program's GLib looks for this server before any other, and talks to
 * it in plain method calls that are easy to record. */
static gpointer
serve_notifications (gpointer user_data)
{
	GAsyncQueue *ready = user_data;
	GMainContext *context = g_main_context_new ();
	GMainLoop *loop = g_main_loop_new (context, FALSE);
	GDBusConnection *bus;
	GDBusNodeInfo *info;
	GDBusInterfaceVTable vtable = { notification_call, NULL, NULL, { 0 } };
	GVariant *reply = NULL;
	guint answer = 0;

	g_main_context_push_thread_default (context);

	bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
	info = g_dbus_node_info_new_for_xml (notifications_xml, NULL);
	if (bus != NULL && info != NULL &&
	    g_dbus_connection_register_object (bus, "/org/gtk/Notifications", info->interfaces[0],
					       &vtable, NULL, NULL, NULL) != 0) {
		reply = g_dbus_connection_call_sync (bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
						     "org.freedesktop.DBus", "RequestName",
						     g_variant_new ("(su)", "org.gtk.Notifications", 4),
						     G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NONE, -1,
						     NULL, NULL);
	}
	if (reply != NULL) {
		g_variant_get (reply, "(u)", &answer);
		g_variant_unref (reply);
	}

	/* 1 is the primary owner. */
	g_async_queue_push (ready, GUINT_TO_POINTER (answer == 1 ? 1 : 2));
	if (answer == 1) {
		g_main_loop_run (loop);
	}

	g_main_context_pop_thread_default (context);
	if (info != NULL) {
		g_dbus_node_info_unref (info);
	}
	g_clear_object (&bus);
	g_main_loop_unref (loop);
	g_main_context_unref (context);

	return NULL;
}

/* An uncommented line for the probe shortcut with key in it. An empty key
 * matches any probe line. */
static gboolean
has_shortcut (const char *accel_file, const char *key)
{
	char *text = NULL;
	gboolean found = FALSE;
	char **lines;
	int i;

	if (!g_file_get_contents (accel_file, &text, NULL, NULL)) {
		return FALSE;
	}

	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL && !found; i++) {
		found = g_str_has_prefix (lines[i], "(gtk_accel_path \"<nemo-test>/Probe\"") &&
			strstr (lines[i], key) != NULL;
	}

	g_strfreev (lines);
	g_free (text);

	return found;
}

typedef struct {
	const char *hooks;
	char       *root;
	char       *folder;
	char       *out;	/* what the hooks write */
	char       *accel_file;
	char      **envp;
} Home;

/* The settings are right in the root, and the session bus stays, so not test_scratch_environ. No ~/.gnome2 is made, since the program must not need one. */
static void
make_home (Home *home, const char *tmpl, const char *hooks)
{
	home->hooks = hooks;
	home->root = test_scratch_dir (tmpl, NULL);
	g_assert_nonnull (home->root);
	home->folder = g_build_filename (home->root, "folder", NULL);
	check (g_mkdir_with_parents (home->folder, 0700) == 0);
	home->out = g_build_filename (home->root, "hooks.out", NULL);
	home->accel_file = g_build_filename (home->root, NEMO_APP_SLUG, "accels", NULL);

	test_scratch_point_config_at (home->root);
	home->envp = test_scratch_tmp_environ (g_get_environ (), home->root);
	home->envp = g_environ_setenv (home->envp, "NEMO_QUIT_OUT", home->out, TRUE);
	home->envp = g_environ_unsetenv (home->envp, "GNOME22_USER_DIR");
}

static void
clear_home (Home *home)
{
	g_strfreev (home->envp);
	g_free (home->accel_file);
	g_free (home->out);
	g_free (home->folder);
	g_free (home->root);
}

static GPid
start (const char *exe, const Home *home)
{
	g_unlink (home->out);

	return test_preload_start (exe, home->hooks, "800x600", home->folder, g_strdupv (home->envp));
}

/* One start: what the hooks wrote, then the window closed the way a user
 * closes it. NULL when either part failed. */
static char *
run_once (Display *display, const char *exe, const Home *home)
{
	GPid pid = start (exe, home);
	char *text;

	if (pid <= 0) {
		return NULL;
	}
	text = wait_hooks (home->out, pid, 30);
	if (!test_x11_close (display, pid) || !wait_exit (pid, 30)) {
		g_printerr ("the program did not quit cleanly\n");
		g_clear_pointer (&text, g_free);
	}
	test_stop (pid);

	return text;
}

static gboolean
run_reset (const char *exe, char **envp)
{
	char *argv[] = { (char *) exe, (char *) "--reset", NULL };
	int status = 0;

	return g_spawn_sync (NULL, argv, envp, G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL,
			     NULL, NULL, &status, NULL) &&
	       g_spawn_check_wait_status (status, NULL);
}

static gboolean
answer_has (char *text, const char *key)
{
	gboolean has = text != NULL && strstr (text, key) != NULL;

	if (!has) {
		g_printerr ("wanted %s, the shortcut was %s\n", key, text != NULL ? text : "(no answer)");
	}
	g_free (text);

	return has;
}

/* The shortcut file is the program's own, beside the settings. A change is
 * saved with no ~/.gnome2 at all. Upstream Nemo's file there is read on the
 * first start only, and never written. --reset empties ours, so it doesn't
 * send the next start back to upstream's. */
static void
carry_over (Display *display, const char *exe, const char *hooks)
{
	const char *upstream = "(gtk_accel_path \"<nemo-test>/Probe\" \"<Control>F11\")\n";
	char *legacy, *legacy_dir, *gnome2, *text;
	Home home;

	make_home (&home, "nemo-accels-new-XXXXXX", hooks);
	gnome2 = g_build_filename (home.root, ".gnome2", NULL);

	text = run_once (display, exe, &home);
	check (g_strcmp0 (text, "changed") == 0);
	g_free (text);
	check (has_shortcut (home.accel_file, "F12"));
	check (!g_file_test (gnome2, G_FILE_TEST_EXISTS));

	g_free (gnome2);
	clear_home (&home);

	make_home (&home, "nemo-accels-old-XXXXXX", hooks);
	legacy = g_build_filename (home.root, ".gnome2", "accels", "nemo", NULL);
	legacy_dir = g_path_get_dirname (legacy);
	g_mkdir_with_parents (legacy_dir, 0700);
	check (g_file_set_contents (legacy, upstream, -1, NULL));
	home.envp = g_environ_setenv (home.envp, "NEMO_QUIT_CHECK", "1", TRUE);

	/* First start: upstream's shortcut is used and copied into ours. */
	check (answer_has (run_once (display, exe, &home), "F11"));
	check (has_shortcut (home.accel_file, "F11"));
	check (test_reads_as (legacy, upstream));

	/* Ours is there now, so a later change to upstream's isn't read. */
	check (g_file_set_contents (legacy, "(gtk_accel_path \"<nemo-test>/Probe\" \"<Control>F10\")\n", -1, NULL));
	check (answer_has (run_once (display, exe, &home), "F11"));

	check (run_reset (exe, home.envp));
	check (g_file_test (home.accel_file, G_FILE_TEST_IS_REGULAR));
	check (!has_shortcut (home.accel_file, ""));
	check (answer_has (run_once (display, exe, &home), "none"));

	g_free (legacy_dir);
	g_free (legacy);
	clear_home (&home);
}

static void
quit_saves (Display *display, const char *exe, const char *hooks, gboolean with_bus)
{
	Home home;
	char *text;
	gboolean serving = FALSE;
	GPid pid;

	make_home (&home, "nemo-quit-saves-XXXXXX", hooks);

	seen = g_ptr_array_new_with_free_func (g_free);
	if (with_bus) {
		GAsyncQueue *ready = g_async_queue_new ();

		g_thread_unref (g_thread_new ("notifications", serve_notifications, ready));
		serving = GPOINTER_TO_UINT (g_async_queue_pop (ready)) == 1;
		g_async_queue_unref (ready);
		check (serving);
	}

	/* First start: the hooks change the shortcut and put the notice up, and
	 * the window is closed well inside the 30 s. */
	pid = start (exe, &home);
	text = wait_hooks (home.out, pid, 30);
	check (g_strcmp0 (text, "changed") == 0);
	g_free (text);
	check (!has_shortcut (home.accel_file, "F12"));
	if (serving) {
		check (wait_seen ("add " PENDING_ID, 10));
	}

	check (test_x11_close (display, pid));
	check (wait_exit (pid, 30));
	test_stop (pid);

	if (!has_shortcut (home.accel_file, "F12")) {
		g_printerr ("%s has no line for the changed shortcut\n", home.accel_file);
		failures++;
	}
	if (serving) {
		check (wait_seen ("remove " PENDING_ID, 10));
	} else {
		g_print ("no session bus: the notice was not checked\n");
	}

	/* Second start: the shortcut is the changed one. */
	home.envp = g_environ_setenv (home.envp, "NEMO_QUIT_CHECK", "1", TRUE);
	check (answer_has (run_once (display, exe, &home), "F12"));

	clear_home (&home);
}

int
main (int argc, char *argv[])
{
	const char *exe, *hooks;
	gboolean with_bus, carry;
	Display *display;

	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <hooks.so> [carry-over]\n", argv[0]);
		return 1;
	}
	exe = argv[1];
	hooks = argv[2];
	carry = argc > 3 && strcmp (argv[3], "carry-over") == 0;

	test_own_display (argc, argv, NULL);
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	with_bus = test_session_bus (argc, argv);

	XSetErrorHandler (test_x11_ignore_error);
	display = XOpenDisplay (NULL);
	if (display == NULL) {
		g_print ("SKIP: display will not open\n");
		return 77;
	}

	if (carry) {
		carry_over (display, exe, hooks);
	} else {
		quit_saves (display, exe, hooks, with_bus);
	}

	XCloseDisplay (display);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
}
