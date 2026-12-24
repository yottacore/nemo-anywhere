/* Hiding the splash as soon as it's shown, before its thread has a window,
 * once left it up and made the caller wait out the full 2 seconds. A line
 * noted from another thread could also use the lock after hide deleted it.
 * Windows-only. */

#include <config.h>

#include <stdlib.h>
#include <glib.h>
#include <windows.h>

#include <src/nemo-splash.h>
#include "test-check.h"

#define ROUNDS 50

/* Ours only, since a copy of the program can be starting on the same desktop. */
static gboolean
splash_window_left (void)
{
	HWND window = NULL;

	while ((window = FindWindowExW (NULL, window, L"NemoAnywhereSplash", NULL)) != NULL) {
		DWORD process = 0;

		GetWindowThreadProcessId (window, &process);
		if (process == GetCurrentProcessId ()) {
			return TRUE;
		}
	}

	return FALSE;
}

/* pause is how long the splash is up, in microseconds. */
static void
show_and_hide (gulong pause)
{
	gint64 slowest = 0;
	int i;

	for (i = 0; i < ROUNDS; i++) {
		gint64 start = g_get_monotonic_time ();

		nemo_splash_show ();
		check (nemo_splash_is_up ());
		if (pause > 0) {
			g_usleep (pause);
		}
		nemo_splash_hide ();
		slowest = MAX (slowest, g_get_monotonic_time () - start);
		check (!nemo_splash_is_up ());
		check (!splash_window_left ());
	}

	g_print ("slowest of %d with %lu ms up: %d ms\n", ROUNDS, pause / 1000, (int) (slowest / 1000));
	check (slowest < 1500 * 1000);
}

/* That there is a window to find, or the checks above prove nothing. */
static void
check_shows (void)
{
	int waited;

	nemo_splash_show ();
	for (waited = 0; waited < 5000 && !splash_window_left (); waited += 10) {
		g_usleep (10000);
	}
	check (splash_window_left ());
	nemo_splash_hide ();
	check (!splash_window_left ());
}

static int stop_noting;

static gpointer
keep_noting (G_GNUC_UNUSED gpointer data)
{
	int count = 0;

	while (!g_atomic_int_get (&stop_noting)) {
		nemo_splash_note ("Reading the settings");
		count++;
	}

	return GINT_TO_POINTER (count);
}

int
main (void)
{
	GThread *noting;

	/* Nothing is up yet, so these do nothing. */
	nemo_splash_note ("Early");
	nemo_splash_hide ();
	check (!nemo_splash_is_up ());

	check_shows ();
	show_and_hide (0);

	noting = g_thread_new ("noting", keep_noting, NULL);
	show_and_hide (0);
	show_and_hide (5000);
	g_atomic_int_set (&stop_noting, 1);
	check (GPOINTER_TO_INT (g_thread_join (noting)) > 0);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("PASS\n");
	return EXIT_SUCCESS;
}
