/* A session bus for a test that needs one, since meson hands every test a bus address that goes nowhere. */

#ifndef TEST_BUS_H
#define TEST_BUS_H

#include <unistd.h>

#include <gio/gio.h>

/* TRUE when a session bus answers. Else it starts the test again under dbus-run-session, once, and returns FALSE only when that can't be done. Call it before any scratch dir is made, since the relaunch never removes one. */
static inline gboolean
test_session_bus (int argc, char *argv[])
{
	GDBusConnection *probe = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, NULL);
	char *dbus_run;
	char **relaunch;
	int i;

	if (probe != NULL) {
		g_object_unref (probe);
		return TRUE;
	}

	if (g_getenv ("NEMO_TEST_BUS_RELAUNCHED") != NULL) {
		return FALSE;
	}

	dbus_run = g_find_program_in_path ("dbus-run-session");
	if (dbus_run == NULL) {
		return FALSE;
	}

	g_setenv ("NEMO_TEST_BUS_RELAUNCHED", "1", TRUE);

	relaunch = g_new0 (char *, argc + 3);
	relaunch[0] = dbus_run;
	relaunch[1] = (char *) "--";
	for (i = 0; i < argc; i++) {
		relaunch[i + 2] = argv[i];
	}

	execv (dbus_run, relaunch);

	g_free (relaunch);
	g_free (dbus_run);

	return FALSE;
}

#endif /* TEST_BUS_H */
