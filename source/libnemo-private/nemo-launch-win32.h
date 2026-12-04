/* nemo-launch-win32.h - starting a program that isn't ours
 *
 * Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2 as published
 * by the Free Software Foundation.
 */

#ifndef NEMO_LAUNCH_WIN32_H
#define NEMO_LAUNCH_WIN32_H

#include <gio/gio.h>

/* Default action on a path, the way a double-click in the shell would do it. */
gboolean nemo_launch_win32_open_path   (const gchar  *path,
					const gchar  *workdir,
					GError      **error);

/* A named program. @args is a command tail the program parses itself, or NULL. A bare name is looked up as nemo_find_program does, never in a current folder, and a relative path isn't started. */
gboolean nemo_launch_win32_run         (const gchar  *exe,
					const gchar  *args,
					const gchar  *workdir,
					GError      **error);

/* Same, from a whole command line with the program on the front. */
gboolean nemo_launch_win32_run_command (const gchar  *command_line,
					const gchar  *workdir,
					GError      **error);

/* The program at the front of a command line; *@args gets the rest, or NULL. */
gchar   *nemo_launch_win32_split_command (const gchar  *command_line,
					  gchar       **args);

/* Another copy of the app, for a new window or a tab moved out to one. It is
 * started from here, with the user's environment, and outlives the app. */
gboolean nemo_launch_win32_new_copy    (const gchar * const  *argv,
					GError              **error);

/* A link such as https: or help:, opened by whatever the user has set for its
 * scheme. G_IO_ERROR_NOT_SUPPORTED when nothing is. */
gboolean nemo_launch_win32_open_uri    (const gchar  *uri,
					GError      **error);

/* The user's environment in place of ours, around a call that starts a program
 * of theirs and takes no environment, such as ShellExecuteW. Our own settings
 * for this process are undone until the leave. Always paired, on one thread. */
void     nemo_launch_win32_user_environ_enter (void);
void     nemo_launch_win32_user_environ_leave (void);

/* The 2 brokers on their own. Exposed so a probe can tell which of them the
 * box allows, rather than watching one cover for the other. */
gboolean nemo_launch_win32_via_shell   (const gchar *exe,
					const gchar *args,
					const gchar *workdir);
gboolean nemo_launch_win32_via_service (const gchar *command_line,
					const gchar *workdir);

/* Runs @argv with no console window, with the file at @input_path as its stdin,
 * or NUL when that is NULL, and hands back what it wrote to stdout, or drops it
 * when @output is NULL. A bare program name is looked up beside our exe, then on
 * PATH, never in the current folder. Ends it after @timeout_seconds, setting *@timed_out, or once
 * @cancellable is canceled, or when the app ends. FALSE if it couldn't start,
 * was ended or didn't exit 0.
 * @output: (out) (optional) (transfer full): unref with g_bytes_unref */
gboolean nemo_launch_win32_pipe        (const gchar * const  *argv,
					const gchar          *input_path,
					guint                 timeout_seconds,
					GCancellable         *cancellable,
					GBytes              **output,
					gboolean             *timed_out);

/* A program named by the user, such as a custom action's command. A console
 * program runs with no window, started from here like a tool, unless
 * @in_console asks for a console window. Anything else goes the way
 * nemo_launch_win32_run does, from our folder. Either way it outlives the app. */
gboolean nemo_launch_win32_spawn       (const gchar * const  *argv,
					gboolean              in_console,
					GError              **error);

/* Told once per program that a helper couldn't be started. May be called
 * from any thread. */
typedef void (*NemoLaunchWin32FailedFunc) (const gchar *program,
					   const gchar *message);

void     nemo_launch_win32_set_failed_func (NemoLaunchWin32FailedFunc func);
void     nemo_launch_win32_report_failed   (const gchar  *program,
					    const GError *error);

/* A tool run with no console window whose output is read as it comes, for
 * nemo-tool-run.c. Of @flags only STDOUT_PIPE, STDERR_PIPE and STDERR_MERGE
 * mean anything. stdin and every stream not piped go to NUL. It ends when the
 * app does.
 * Returns: (transfer full): free with nemo_launch_win32_child_free */
typedef struct _NemoLaunchWin32Child NemoLaunchWin32Child;

NemoLaunchWin32Child *nemo_launch_win32_child_start (const gchar * const  *argv,
						     const gchar          *workdir,
						     GSubprocessFlags      flags,
						     GError              **error);
/* Returns: (transfer none): NULL when not piped. Reads take a cancellable. */
GInputStream *nemo_launch_win32_child_get_stdout (NemoLaunchWin32Child *child);
GInputStream *nemo_launch_win32_child_get_stderr (NemoLaunchWin32Child *child);
void          nemo_launch_win32_child_force_exit (NemoLaunchWin32Child *child);
/* Waits for it to end and gives its exit code. */
gint          nemo_launch_win32_child_wait       (NemoLaunchWin32Child *child);
void          nemo_launch_win32_child_free       (NemoLaunchWin32Child *child);

#endif /* NEMO_LAUNCH_WIN32_H */
