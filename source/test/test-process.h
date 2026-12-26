/* A program the test starts by running itself again, which says who it is and then hangs, and whether it's gone. */

#ifndef TEST_PROCESS_H
#define TEST_PROCESS_H

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

#include <glib.h>

#ifdef G_OS_WIN32
#include <windows.h>
#endif

/* Says who it is, then never finishes. */
static inline int
test_process_hang (const char *pid_file)
{
	g_autofree char *pid = g_strdup_printf ("%d", (int) getpid ());

	if (!g_file_set_contents (pid_file, pid, -1, NULL)) {
		g_printerr ("could not write %s\n", pid_file);
	}
	g_usleep (60 * G_USEC_PER_SEC);

	return 0;
}

/* Whether the one that wrote pid_file has ended, given a couple of seconds for it. One that hasn't is ended here. */
static inline gboolean
test_process_gone (const char *pid_file)
{
	g_autofree char *text = NULL;
	int pid;

	if (!g_file_get_contents (pid_file, &text, NULL, NULL)) {
		return FALSE;
	}
	pid = atoi (text);
	if (pid <= 1) {
		return FALSE;
	}

#ifdef G_OS_WIN32
	{
		HANDLE process = OpenProcess (SYNCHRONIZE | PROCESS_TERMINATE, FALSE, (DWORD) pid);
		gboolean gone;

		if (process == NULL) {
			return TRUE;
		}
		gone = WaitForSingleObject (process, 2000) == WAIT_OBJECT_0;
		if (!gone) {
			TerminateProcess (process, 1);
		}
		CloseHandle (process);

		return gone;
	}
#else
	{
		int spins;

		for (spins = 0; spins < 2000; spins++) {
			if (kill ((pid_t) pid, 0) == -1 && errno == ESRCH) {
				return TRUE;
			}
			g_usleep (1000);
		}
		kill ((pid_t) pid, SIGKILL);

		return FALSE;
	}
#endif
}

#endif /* TEST_PROCESS_H */
