/* Starts the built program with a probe preloaded, waits for what the probe writes, and stops the program again. POSIX only. */

#ifndef TEST_PRELOAD_H
#define TEST_PRELOAD_H

#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <glib.h>

#include "test-check.h"
#include "test-scratch.h"

static inline gboolean
test_alive (GPid pid)
{
	int status;

	return pid > 0 && waitpid (pid, &status, WNOHANG) == 0;
}

static inline void
test_stop (GPid pid)
{
	int i;

	if (pid <= 0) {
		return;
	}
	if (test_alive (pid)) {
		kill (pid, SIGTERM);
		for (i = 0; i < 50 && test_alive (pid); i++) {
			g_usleep (100 * 1000);
		}
		if (test_alive (pid)) {
			kill (pid, SIGKILL);
			waitpid (pid, NULL, 0);
		}
	}
	g_spawn_close_pid (pid);
}

/* A window manager hands the focus back the way it does on a desktop. The probes do without one, so 0 is fine. Only for a display of the test's own. */
static inline GPid
test_preload_window_manager (void)
{
	char *argv[] = { (char *) "openbox", NULL };
	GPid pid = 0;

	if (!g_spawn_async (NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &pid, NULL)) {
		return 0;
	}
	g_usleep (G_USEC_PER_SEC);

	return pid;
}

/* For a program run with test_scratch_environ (root). */
static inline void
test_preload_settings (const char *root, const char *text)
{
	g_autofree char *dir = g_build_filename (root, "config", "nemo-anywhere", NULL);
	g_autofree char *path = g_build_filename (dir, "settings.shcl", NULL);

	check (g_mkdir_with_parents (dir, 0700) == 0);
	check (g_file_set_contents (path, text, -1, NULL));
}

/* Takes envp, and puts the probe in it. 0, and a failure, when the program didn't start. */
static inline GPid
test_preload_start (const char *exe, const char *probe, const char *geometry, const char *folder, char **envp)
{
	g_autofree char *size = g_strconcat ("--geometry=", geometry, NULL);
	const char *argv[] = { exe, size, folder, NULL };
	GError *error = NULL;
	GPid pid = 0;

	envp = g_environ_setenv (envp, "LD_PRELOAD", probe, TRUE);
	if (!g_spawn_async (NULL, (char **) argv, envp, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pid, &error)) {
		g_printerr ("FAIL: spawn: %s\n", error->message);
		g_clear_error (&error);
		failures++;
		pid = 0;
	}
	g_strfreev (envp);

	return pid;
}

/* What the probe wrote to out, once it has said "done". After that many seconds, or more on a slow box, or when the program ends first, it's a failure and what there is so far. Returns: (transfer full) (nullable): free with g_free */
static inline char *
test_preload_wait (GPid pid, const char *out, guint seconds)
{
	int limit = (int) (seconds * 10 * test_slowness ());
	char *text = NULL;
	gboolean done = FALSE;
	int i;

	for (i = 0; i < limit && test_alive (pid) && !done; i++) {
		g_usleep (100 * 1000);
		g_free (text);
		text = NULL;
		done = g_file_get_contents (out, &text, NULL, NULL) && strstr (text, "done\n") != NULL;
	}
	/* The last lines can be written at exit, after the look above. */
	if (!done) {
		g_free (text);
		text = NULL;
		done = g_file_get_contents (out, &text, NULL, NULL) && strstr (text, "done\n") != NULL;
	}
	if (!done) {
		g_printerr ("FAIL the probe never finished (%s)\n", test_alive (pid) ? "still running" : "the program exited");
		failures++;
	}

	return text;
}

/* Prints the probe's "ok" and "FAIL" lines, and counts them once it's done. A "# " line is printed as well, and isn't a result. label can be NULL. */
static inline void
test_preload_results (const char *label, const char *text, int expected)
{
	g_autofree char *start = label != NULL ? g_strconcat (label, ": ", NULL) : g_strdup ("");
	char **lines;
	int i, results = 0;

	if (text == NULL) {
		return;
	}
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix (lines[i], "FAIL ")) {
			g_printerr ("%s%s\n", start, lines[i]);
			failures++;
			results++;
		} else if (g_str_has_prefix (lines[i], "# ")) {
			g_printerr ("%s%s\n", start, lines[i]);
		} else if (g_str_has_prefix (lines[i], "ok ")) {
			g_print ("%s%s\n", start, lines[i]);
			results++;
		}
	}
	g_strfreev (lines);
	if (strstr (text, "done\n") != NULL && results != expected) {
		g_printerr ("FAIL %s%d results, expected %d\n", start, results, expected);
		failures++;
	}
}

#endif /* TEST_PRELOAD_H */
