/* Two launches are 2 processes that both stay up, a crash in one leaves the
 * others running, and --quit takes every one of them down. Nothing on the bus
 * may copy, move, trash, or delete, and an Open hint of any form is taken
 * without harm. --reset is refused while a copy runs, since that copy would
 * write its settings straight back, and once none does it takes the settings
 * file, bookmarks and their side file. Needs the built program (argv[1]) and a
 * display; without a display it skips. The crash, --quit and --reset halves
 * need a session bus, and start one if the environment has none. */

#include <config.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <string.h>

#include "test-bus.h"
#include "test-preload.h"
#include "test-scratch.h"
#include "test-check.h"

static const char *exe;
static char *folder;	/* the config home, and what the copies open */
static GDBusConnection *bus;
static GPid first, second, third;

static GPid
launch (const char *arg)
{
	char *argv[] = { (char *) exe, (char *) arg, NULL };
	GPid pid = 0;
	GError *error = NULL;

	if (!g_spawn_async (NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pid, &error)) {
		g_printerr ("spawn: %s\n", error->message);
		g_error_free (error);
	}

	return pid;
}

/* Runs to the end; the exit status, or -1 when it wouldn't start. */
static int
run (const char *arg)
{
	char *argv[] = { (char *) exe, (char *) arg, NULL };
	int status = -1;
	GError *error = NULL;

	if (!g_spawn_sync (NULL, argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, &status, &error)) {
		g_printerr ("spawn: %s\n", error->message);
		g_error_free (error);
		return -1;
	}

	return WIFEXITED (status) ? WEXITSTATUS (status) : -1;
}

/* TRUE when the process went away inside the time. */
static gboolean
wait_gone (GPid pid, int seconds)
{
	gint64 end = test_deadline (seconds);

	while (test_alive (pid)) {
		if (g_get_monotonic_time () > end) {
			return FALSE;
		}
		g_usleep (100 * 1000);
	}

	return TRUE;
}

/* Asks the bus itself. Returns: (transfer full) (nullable): unref with g_variant_unref */
static GVariant *
ask_bus (const char *method, const char *argument, const char *reply_type)
{
	return g_dbus_connection_call_sync (bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", method, g_variant_new ("(s)", argument), G_VARIANT_TYPE (reply_type), G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL);
}

/* Pid behind a unique bus name, or 0. */
static GPid
owner_pid (const char *unique)
{
	GVariant *reply = ask_bus ("GetConnectionUnixProcessID", unique, "(u)");
	guint32 pid = 0;

	if (reply != NULL) {
		g_variant_get (reply, "(u)", &pid);
		g_variant_unref (reply);
	}

	return (GPid) pid;
}

/* Unique name owning org.NemoAnywhere, or NULL if nobody does. */
static char *
name_owner (void)
{
	GVariant *reply = ask_bus ("GetNameOwner", "org.NemoAnywhere", "(s)");
	char *owner = NULL;

	if (reply != NULL) {
		g_variant_get (reply, "(s)", &owner);
		g_variant_unref (reply);
	}

	return owner;
}

/* Poll for the name to move somewhere other than was, up to seconds. */
static char *
wait_owner_change (const char *was, int seconds)
{
	gint64 end = test_deadline (seconds);
	char *owner = name_owner ();

	while ((owner == NULL || g_strcmp0 (owner, was) == 0) && g_get_monotonic_time () < end) {
		g_usleep (100 * 1000);
		g_free (owner);
		owner = name_owner ();
	}

	return owner;
}

static char *
introspect (const char *unique, const char *path)
{
	GVariant *reply;
	char *xml = NULL;

	reply = g_dbus_connection_call_sync (bus, unique, path, "org.freedesktop.DBus.Introspectable", "Introspect", NULL, G_VARIANT_TYPE ("(s)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL);
	if (reply != NULL) {
		g_variant_get (reply, "(s)", &xml);
		g_variant_unref (reply);
	}
	return xml;
}

/* The Open hint used to be split on "=" with no check, so one without took the running copy down. */
static void
open_with_hint (const char *unique, const char *hint)
{
	char *uri = g_filename_to_uri (folder, NULL, NULL);
	const char *uris[] = { uri, NULL };
	GVariant *reply;
	GError *error = NULL;

	reply = g_dbus_connection_call_sync (bus, unique, "/org/NemoAnywhere",
					     "org.gtk.Application", "Open",
					     g_variant_new_parsed ("(%^as, %s, @a{sv} {})", uris, hint),
					     NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &error);
	if (reply == NULL) {
		g_printerr ("FAIL Open with hint \"%s\": %s\n", hint, error->message);
		failures++;
		g_error_free (error);
	} else {
		g_variant_unref (reply);
	}
	g_free (uri);
}

static void
write_config_file (const char *path, const char *text)
{
	char *dir = g_path_get_dirname (path);

	g_mkdir_with_parents (dir, 0700);
	check (g_file_set_contents (path, text, -1, NULL));
	g_free (dir);
}

/* The file operations interface left over from the Nemo desktop let any program copy, move or empty the trash. Only asked about, never called, so a build that still has it can't empty a trash here. */
static void
check_no_file_operations (const char *held)
{
	const char *paths[] = { "/org/Nemo", "/org/NemoAnywhere", "/", NULL };
	int i;

	for (i = 0; paths[i] != NULL; i++) {
		char *xml = introspect (held, paths[i]);

		check (xml == NULL || strstr (xml, "FileOperations") == NULL);
		check (xml == NULL || strstr (xml, "EmptyTrash") == NULL);
		check (xml == NULL || strstr (xml, "MoveURIs") == NULL);
		/* Open is called on it next. */
		if (g_str_equal (paths[i], "/org/NemoAnywhere")) {
			check (xml != NULL);
		}
		g_free (xml);
	}
}

static void
check_open_hints (const char *held)
{
	const char *hints[] = { "no-equals-sign", "", "=", "EXISTING_WINDOW", NULL };
	GPid holder = owner_pid (held);
	int i;

	for (i = 0; hints[i] != NULL; i++) {
		open_with_hint (held, hints[i]);
	}
	g_usleep (2 * G_USEC_PER_SEC);
	check (holder == first || holder == second);
	check (test_alive (holder));
}

/* Refused, and says so, while a copy has the settings in memory. */
static void
check_reset_refused (void)
{
	g_autofree char *settings = g_build_filename (folder, "nemo-anywhere", "settings.shcl", NULL);

	write_config_file (settings, "hand.written: yes\n");
	check (run ("--reset") != 0);
	check (g_file_test (settings, G_FILE_TEST_EXISTS));
}

/* Crashes the copy owning the bus name. It is the one the others have something to inherit from, and the crash handler runs in it either way. Returns the copy left, or 0 when there was nothing safe to signal. */
static GPid
check_crash_spares_the_other (const char *held)
{
	g_autofree char *owner = NULL;
	GPid doomed = owner_pid (held), survivor;

	/* Anything but one of ours has to stop here: pid 0 is the whole process group, this test included. */
	check (doomed == first || doomed == second);
	if (doomed <= 0 || (doomed != first && doomed != second)) {
		return 0;
	}
	survivor = (doomed == first) ? second : first;

	kill (doomed, SIGSEGV);
	check (wait_gone (doomed, 20));

	/* Long enough for a sibling to have followed it down. */
	g_usleep (5 * G_USEC_PER_SEC);
	check (test_alive (survivor));

	/* And the survivor picks up the name the dead one owned. */
	owner = wait_owner_change (held, 20);
	check (owner != NULL && owner_pid (owner) == survivor);

	return survivor;
}

static void
check_quit_ends_all (GPid survivor)
{
	GPid quitter;

	/* Back to 2, so --quit still has more than one to take down. */
	third = launch (folder);
	check (third > 0);
	g_usleep (4 * G_USEC_PER_SEC);
	check (test_alive (third));
	check (test_alive (survivor));

	quitter = launch ("--quit");
	check (quitter > 0 && wait_gone (quitter, 20));
	check (wait_gone (survivor, 20));
	check (wait_gone (third, 20));
}

/* With nothing running it goes ahead, hand-written lines and all. */
static void
check_reset_clears (void)
{
	g_autofree char *settings = g_build_filename (folder, "nemo-anywhere", "settings.shcl", NULL);
	g_autofree char *bookmarks = g_build_filename (folder, "gtk-3.0", "bookmarks", NULL);
	g_autofree char *bookmark_metadata = g_build_filename (folder, "nemo-anywhere", "bookmark-metadata", NULL);

	write_config_file (settings, "hand.written: yes\n");
	write_config_file (bookmarks, "file:///tmp\n");
	write_config_file (bookmark_metadata, "[file:///tmp]\nemblems=\n");
	check (run ("--reset") == 0);
	check (!g_file_test (settings, G_FILE_TEST_EXISTS));
	check (!g_file_test (bookmarks, G_FILE_TEST_EXISTS));
	check (!g_file_test (bookmark_metadata, G_FILE_TEST_EXISTS));
}

static void
check_over_the_bus (void)
{
	g_autofree char *held = name_owner ();
	GPid survivor;

	check (held != NULL);
	if (held == NULL) {
		return;
	}
	check_no_file_operations (held);
	check_open_hints (held);
	check_reset_refused ();
	survivor = check_crash_spares_the_other (held);
	if (survivor == 0) {
		return;
	}
	check_quit_ends_all (survivor);
	check_reset_clears ();
}

int
main (int argc, char *argv[])
{
	gboolean has_bus;

	if (argc < 2) {
		g_printerr ("usage: %s <nemo-anywhere>\n", argv[0]);
		return 1;
	}
	exe = argv[1];

	if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	has_bus = test_session_bus (argc, argv);

	folder = test_scratch_config_home ("nemo-instances-test-XXXXXX");
	test_scratch_point_tmp_at (folder);

	first = launch (folder);
	second = launch (folder);
	check (first > 0 && second > 0);

	/* A second copy that handed its arguments over would be gone well inside this; both are meant to stay. */
	g_usleep (4 * G_USEC_PER_SEC);
	check (test_alive (first));
	check (test_alive (second));

	if (has_bus) {
		bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
		check (bus != NULL);
	}
	if (bus != NULL) {
		check_over_the_bus ();
	}
	g_clear_object (&bus);

	test_stop (first);
	test_stop (second);
	test_stop (third);
	g_free (folder);

	/* most of the test is the bus halves, so without them it's a skip, not a pass */
	if (failures == 0 && !has_bus) {
		g_print ("SKIP: no session bus, so crash isolation and --quit weren't checked\n");
		return 77;
	}
	if (failures == 0) {
		g_print ("OK\n");
	}

	return failures == 0 ? 0 : 1;
}
