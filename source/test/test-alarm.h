/* Ends the test when a call blocks for good, such as on a FIFO nobody writes to. No main loop runs then, so it takes a signal. POSIX only. */

#ifndef TEST_ALARM_H
#define TEST_ALARM_H

#include <signal.h>
#include <string.h>
#include <unistd.h>

#include <glib.h>

#include "test-scratch.h"

/* Made ahead, since a signal handler can't format text. */
static char test_alarm_message[256];

static inline void
test_alarm_rang (G_GNUC_UNUSED int sig)
{
	ssize_t written = write (STDERR_FILENO, test_alarm_message, strlen (test_alarm_message));

	(void) written;
	_exit (1);
}

/* 10 seconds, or more on a slow box, until test_alarm_stop. what is what would have blocked. */
static inline void
test_alarm_start (const char *what)
{
	guint seconds = (guint) (10 * test_slowness ());

	g_snprintf (test_alarm_message, sizeof test_alarm_message, "FAIL: %s blocked\n", what);
	signal (SIGALRM, test_alarm_rang);
	alarm (seconds);
}

static inline void
test_alarm_stop (void)
{
	alarm (0);
	signal (SIGALRM, SIG_DFL);
}

#endif /* TEST_ALARM_H */
