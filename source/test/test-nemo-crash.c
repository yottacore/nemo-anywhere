/* Exercises the crash reporter: a child process is made to die both ways it
 * can, and the report it leaves behind is read back. */

#include <config.h>

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#ifdef G_OS_WIN32
#include <windows.h>
#else
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <libnemo-private/nemo-crash.h>

#include "test-scratch.h"
#include <eel/eel-analyzer.h>
#include "test-check.h"
#include "test-wine.h"

static volatile int *null_pointer = NULL;
static void (*volatile null_function) (void) = NULL;

static int recurse (int depth);
static int (*volatile recurse_again) (int) = recurse;

/* Not a tail call, and through a pointer, so nothing can turn it into a loop. */
static int
recurse (int depth)
{
	volatile char pad[512];

	pad[0] = (char) depth;
	return recurse_again (depth + 1) + pad[0];
}

#if defined (G_OS_WIN32) && defined (__x86_64__)

/* Functions made up at run time, so their unwind data can be exactly as broken
   as a check needs. Each one calls abort, whose handler then has to walk back
   out through it. Both bodies end in mov rax, imm64 / call rax / int3, and the
   imm64 is filled in with abort. */

/* Plants a return address back into itself and a stack pointer that doesn't
   move, where its unwind data says a machine frame is. */
static const unsigned char loop_body[] = {
	0x48, 0x83, 0xec, 0x48,				/* sub rsp, 0x48 */
	0x48, 0x8d, 0x05, 0x00, 0x00, 0x00, 0x00,	/* lea rax, [rip] */
	0x48, 0x89, 0x44, 0x24, 0x20,			/* mov [rsp+0x20], rax */
	0x48, 0x89, 0x64, 0x24, 0x38,			/* mov [rsp+0x38], rsp */
	0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0,		/* mov rax, abort */
	0xff, 0xd0,					/* call rax */
	0xcc,						/* int3 */
};

/* Version 1, 2 codes: alloc 32, then a machine frame. */
static const unsigned char loop_unwind[] = {
	0x01, 0x00, 0x02, 0x00, 0x00, 0x32, 0x00, 0x0a,
};

/* Uses rbp as its frame register, and points it at nothing. */
static const unsigned char shredded_body[] = {
	0x48, 0x83, 0xec, 0x28,				/* sub rsp, 0x28 */
	0x48, 0xc7, 0xc5, 0x10, 0x00, 0x00, 0x00,	/* mov rbp, 0x10 */
	0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0,		/* mov rax, abort */
	0xff, 0xd0,					/* call rax */
	0xcc,						/* int3 */
};

/* Version 1, frame register rbp at offset 0, one code: set the frame. */
static const unsigned char shredded_unwind[] = {
	0x01, 0x00, 0x01, 0x05, 0x00, 0x03, 0x00, 0x00,
};

static void
run_generated (const unsigned char *body, gsize body_len,
	       const unsigned char *unwind, gsize unwind_len)
{
	static RUNTIME_FUNCTION table;
	DWORD64 abort_address = (DWORD64) (UINT_PTR) abort;
	unsigned char *base;
	void (*entry) (void);

	// codeql[cpp/memory-never-freed] the test crashes in this code on purpose
	base = VirtualAlloc (NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
	if (base == NULL) {
		return;
	}

	memcpy (base, body, body_len);
	memcpy (base + body_len - 11, &abort_address, sizeof abort_address);
	memcpy (base + 64, unwind, unwind_len);

	table.BeginAddress = 0;
	table.EndAddress = (DWORD) body_len;
	table.UnwindData = 64;
	RtlAddFunctionTable (&table, 1, (DWORD64) (UINT_PTR) base);

	entry = (void (*) (void)) base;
	entry ();
}

#endif

/* The child half. Prints where the report will go, then dies on purpose. */
static int
run_child (const char *how)
{
	const char *path;

#ifndef G_OS_WIN32
	/* Deliberate crashes would otherwise drop cores in the build directory. */
	struct rlimit no_core = { 0, 0 };

	setrlimit (RLIMIT_CORE, &no_core);
#endif

	nemo_crash_handler_install ();

	path = nemo_crash_report_path ();
	g_print ("%s\n", path != NULL ? path : "none");
	fflush (stdout);

	/* A start that goes on to run normally: only the startup sweep. */
	if (strcmp (how, "sweep") == 0) {
		return 0;
	}

	if (strcmp (how, "abort") == 0) {
		abort ();
	}

	/* A call through a pointer that is no longer there: the form a freed
	   object takes, and the one an unwinder is most likely to give up on. */
	if (strcmp (how, "nullcall") == 0) {
		EEL_ANALYZER_SKIP ("null-dereference") // the crash this case is for
		null_function ();
		EEL_ANALYZER_END
	}

	if (strcmp (how, "overflow") == 0) {
		return recurse (0);
	}

	/* Another run already wrote a report under this one's name. */
	if (strcmp (how, "collide") == 0 && path != NULL) {
		g_autofree char *dir = g_path_get_dirname (path);

		g_mkdir_with_parents (dir, 0700);
		if (!g_file_set_contents (path, "placeholder", -1, NULL)) {
			return 2;
		}
	}

#ifndef G_OS_WIN32
	/* The same signal a fault raises, sent instead. There is no fault to come
	   back to, so a handler that only returns lets this exit cleanly. */
	if (strcmp (how, "sent") == 0) {
		kill (getpid (), SIGSEGV);
		return 0;
	}
#endif

#if defined (G_OS_WIN32) && defined (__x86_64__)
	if (strcmp (how, "loop") == 0) {
		run_generated (loop_body, sizeof loop_body, loop_unwind, sizeof loop_unwind);
		return 0;
	}

	if (strcmp (how, "shredded") == 0) {
		run_generated (shredded_body, sizeof shredded_body,
			       shredded_unwind, sizeof shredded_unwind);
		return 0;
	}
#endif

	EEL_ANALYZER_SKIP ("null-dereference") // the crash this case is for
	*null_pointer = 1;
	EEL_ANALYZER_END

	return 0;
}

/* The point of the handler is that it hands the signal back, so the process
   still dies the way it would have without one. Reporting and then exiting
   normally would pass a plain "did not exit zero" check. */
static void
check_died_of (int status, G_GNUC_UNUSED int expect_signal, G_GNUC_UNUSED unsigned long expect_code)
{
#ifdef G_OS_WIN32
	check ((unsigned long) status == expect_code);
#else
	check (WIFSIGNALED (status));
	if (WIFSIGNALED (status)) {
		check (WTERMSIG (status) == expect_signal);
	}
#endif
}

typedef struct {
	char *report_path;
	char *stderr_text;
	int status;
	gboolean spawned;
} ChildResult;

static void
child_result_clear (ChildResult *result)
{
	g_free (result->report_path);
	g_free (result->stderr_text);
}

/* Later options win, so this overrides whatever the run set. */
static char **
append_option (char **envp, const char *name, const char *options)
{
	const char *was = g_environ_getenv (envp, name);
	g_autofree char *now = g_strconcat (was != NULL ? was : "", was != NULL ? ":" : "",
					    options, NULL);

	return g_environ_setenv (envp, name, now, TRUE);
}

static ChildResult
run_crashing_child (const char *self, const char *config_root, const char *how,
		    gboolean handler_on)
{
	ChildResult result = { NULL, NULL, 0, FALSE };
	g_autoptr (GError) error = NULL;
	g_auto (GStrv) envp = NULL;
	g_autofree char *output = NULL;
	char *argv[3];

	envp = g_get_environ ();
	envp = g_environ_setenv (envp, "XDG_CONFIG_HOME", config_root, TRUE);
	envp = g_environ_setenv (envp, "APPDATA", config_root, TRUE);
	envp = g_environ_setenv (envp, "HOME", config_root, TRUE);
	envp = g_environ_setenv (envp, "NEMO_NO_CRASH_DIALOG", "1", TRUE);

	/* In a sanitizer build the faults below are caught before they happen, or
	   taken by the sanitizer's own handler, so the reporter never sees them. */
	envp = append_option (envp, "ASAN_OPTIONS", "handle_segv=0:handle_abort=0");
	envp = append_option (envp, "UBSAN_OPTIONS", "halt_on_error=0");

	if (handler_on) {
		envp = g_environ_unsetenv (envp, "NEMO_NO_CRASH_HANDLER");
	} else {
		envp = g_environ_setenv (envp, "NEMO_NO_CRASH_HANDLER", "1", TRUE);
	}

	argv[0] = (char *) self;
	argv[1] = (char *) how;
	argv[2] = NULL;

	result.spawned = g_spawn_sync (NULL, argv, envp, G_SPAWN_DEFAULT, NULL, NULL,
				       &output, &result.stderr_text, &result.status,
				       &error);

	/* every case below sits under if (spawned), so count it here or it passes */
	if (!result.spawned) {
		g_printerr ("FAIL couldn't start the child: %s\n", error->message);
		failures++;
		return result;
	}

	/* A Windows child's stdout is text mode, so the line ends in \r\n. */
	result.report_path = g_strdup (output != NULL ? output : "");
	result.report_path[strcspn (result.report_path, "\r\n")] = '\0';

	return result;
}

/* Lines under the stack heading that have an address. Notes about where the
   walk stopped aren't frames. */
static int
count_frames (const char *text)
{
	g_auto (GStrv) lines = g_strsplit (text, "\n", -1);
	gboolean in_stack = FALSE;
	int n = 0;
	int i;

	for (i = 0; lines[i] != NULL; i++) {
		if (g_str_has_prefix (lines[i], "stack")) {
			in_stack = TRUE;
		} else if (in_stack && strstr (lines[i], "0x") != NULL &&
			   strstr (lines[i], "  (") == NULL) {
			n++;
		}
	}

	return n;
}

/* Hands back the report text, or NULL when there is none. */
static char *
check_report (const char *path, const char *expect_cause)
{
	char *text = NULL;

	if (!g_file_get_contents (path, &text, NULL, NULL)) {
		g_printerr ("FAIL no report at %s\n", path);
		failures++;
		return NULL;
	}

	check (strstr (text, "nemo-anywhere v") != NULL);
	check (strstr (text, "died on ") != NULL);
	check (strstr (text, expect_cause) != NULL);
	check (strstr (text, "\npid ") != NULL);

	/* Which frames show up depends on the build, so only their presence is
	   checked. A build with no unwinder says so instead, and that is the
	   whole contract there. */
	check (count_frames (text) > 0 || strstr (text, "not available in this build") != NULL);

	return text;
}

static guint
count_reports (const char *dir)
{
	g_autoptr (GDir) handle = g_dir_open (dir, 0, NULL);
	const char *entry;
	guint n = 0;

	if (handle == NULL) {
		return 0;
	}

	while ((entry = g_dir_read_name (handle)) != NULL) {
		if (g_str_has_prefix (entry, "crash-")) {
			n++;
		}
	}

	return n;
}

/* The path the child said it wrote to, off its stderr. */
static char *
written_to (const char *stderr_text)
{
	static const char lead[] = "Report written to ";
	const char *start = stderr_text != NULL ? strstr (stderr_text, lead) : NULL;
	const char *end;

	if (start == NULL) {
		return NULL;
	}

	start += sizeof lead - 1;
	end = strpbrk (start, "\r\n");

	return end != NULL ? g_strndup (start, (gsize) (end - start)) : g_strdup (start);
}

#define SWEEP_SEEDED 23
#define SWEEP_KEPT 20

static char *
seeded_name (int i)
{
	/* Named in the opposite order to their times, since the name has
	   when a run started and the file time is when it crashed. */
	return g_strdup_printf ("crash-20260101-000000-%d.txt", SWEEP_SEEDED - i);
}

/* A folder with more reports than are kept: at startup the oldest go, the
   newest is announced once, and never again for the same report. */
static void
check_sweep (const char *self)
{
	g_autofree char *root = NULL;
	g_autofree char *dir = NULL;
	g_autofree char *seen = NULL;
	g_autoptr (GError) error = NULL;
	ChildResult result;
	gint64 now = g_get_real_time () / G_USEC_PER_SEC;
	int i;

	root = test_scratch_dir ("nemo-crash-sweep-XXXXXX", &error);
	if (root == NULL) {
		g_printerr ("FAIL could not make a config root: %s\n", error->message);
		failures++;
		return;
	}

	/* The first start only says where reports go; there are none yet. */
	result = run_crashing_child (self, root, "sweep", TRUE);
	check (result.spawned && result.status == 0);
	if (result.spawned && result.report_path[0] != '\0' &&
	    strcmp (result.report_path, "none") != 0) {
		dir = g_path_get_dirname (result.report_path);
	}
	check (result.stderr_text == NULL || strstr (result.stderr_text, "stopped unexpectedly") == NULL);
	child_result_clear (&result);
	check (dir != NULL);
	if (dir == NULL) {
		return;
	}

	g_mkdir_with_parents (dir, 0700);
	for (i = 0; i < SWEEP_SEEDED; i++) {
		g_autofree char *name = seeded_name (i);
		g_autofree char *path = g_build_filename (dir, name, NULL);
		g_autoptr (GFile) file = g_file_new_for_path (path);

		check (g_file_set_contents (path, "report", -1, NULL));
		/* An hour apart, the first seeded the oldest. */
		check (g_file_set_attribute_uint64 (file, G_FILE_ATTRIBUTE_TIME_MODIFIED,
						    (guint64) (now - (SWEEP_SEEDED - i) * 3600),
						    G_FILE_QUERY_INFO_NONE, NULL, NULL));
	}

	result = run_crashing_child (self, root, "sweep", TRUE);
	check (result.spawned && result.status == 0);
	check (result.stderr_text != NULL && strstr (result.stderr_text, "stopped unexpectedly") != NULL);
	child_result_clear (&result);

	check (count_reports (dir) == SWEEP_KEPT);
	for (i = 0; i < SWEEP_SEEDED; i++) {
		g_autofree char *name = seeded_name (i);
		g_autofree char *path = g_build_filename (dir, name, NULL);
		gboolean kept = g_file_test (path, G_FILE_TEST_EXISTS);

		if (kept != (i >= SWEEP_SEEDED - SWEEP_KEPT)) {
			g_printerr ("FAIL %s was %s\n", name, kept ? "kept" : "dropped");
			failures++;
		}
	}

	/* The marker names the newest, which is the last seeded. */
	{
		g_autofree char *marker = g_build_filename (dir, "last-seen", NULL);
		g_autofree char *newest = seeded_name (SWEEP_SEEDED - 1);

		check (g_file_get_contents (marker, &seen, NULL, NULL));
		check (g_strcmp0 (seen, newest) == 0);
	}

	/* Nothing new since, so the next start says nothing. */
	result = run_crashing_child (self, root, "sweep", TRUE);
	check (result.spawned && result.status == 0);
	check (result.stderr_text == NULL || strstr (result.stderr_text, "stopped unexpectedly") == NULL);
	child_result_clear (&result);
	check (count_reports (dir) == SWEEP_KEPT);
}

#ifdef G_OS_WIN32
#define FAULT_CAUSE "access violation"
#define ABORT_CAUSE "aborted"
#define OVERFLOW_CAUSE "stack overflow"
#else
#define FAULT_CAUSE "SIGSEGV"
#define ABORT_CAUSE "SIGABRT"
#define OVERFLOW_CAUSE "SIGSEGV"
#endif

/* Runs a child that has to die that way and say where its report is. FALSE when there's no report to look at, which is a failure. Clear result either way. */
static gboolean
crash_child (const char *self, const char *root, const char *how, int expect_signal, unsigned long expect_code, ChildResult *result)
{
	*result = run_crashing_child (self, root, how, TRUE);
	if (!result->spawned) {
		return FALSE;
	}

	check_died_of (result->status, expect_signal, expect_code);
	if (result->report_path[0] == '\0' || strcmp (result->report_path, "none") == 0) {
		g_printerr ("FAIL %s: the child named no report\n", how);
		failures++;
		return FALSE;
	}

	return TRUE;
}

/* The same, for a case that needs only the report. Returns: (transfer full) (nullable): its text, free with g_free */
static char *
crash_report (const char *self, const char *root, const char *how, int expect_signal, unsigned long expect_code, const char *expect_cause)
{
	ChildResult result;
	char *text = NULL;

	if (crash_child (self, root, how, expect_signal, expect_code, &result)) {
		text = check_report (result.report_path, expect_cause);
	}
	child_result_clear (&result);

	return text;
}

/* A real fault: the unhandled-exception filter on Windows, SIGSEGV everywhere else. Returns: (transfer full) (nullable): the folder reports go in, learned from the child, so the test can't disagree with the code about it. Free with g_free */
static char *
check_fault (const char *self, const char *root)
{
	ChildResult result;
	char *dir = NULL;

	if (crash_child (self, root, "fault", SIGSEGV, 0xc0000005UL, &result)) {
		g_free (check_report (result.report_path, FAULT_CAUSE));

		/* The same report goes to stderr, which is where a launcher log picks it up. */
		check (strstr (result.stderr_text, "nemo-anywhere v") != NULL);
		check (strstr (result.stderr_text, result.report_path) != NULL);
		dir = g_path_get_dirname (result.report_path);
	}
	child_result_clear (&result);

	return dir;
}

/* Crashes with nothing to look at past the report itself. */
static void
check_plain_crashes (const char *self, const char *root)
{
	static const struct {
		const char   *how;
		int           signal;
		unsigned long code;
		const char   *cause;
	} crashes[] = {
		/* An assertion failure, which never calls a fault handler on Windows. */
		{ "abort", SIGABRT, 0x40000015UL, ABORT_CAUSE },
		/* Running out of stack, which leaves the handler very little to run on. */
		{ "overflow", SIGSEGV, 0xc00000fdUL, OVERFLOW_CAUSE },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (crashes); i++) {
		/* The emulator doesn't reserve the stack the handler needs, so there an overflow proves nothing either way. */
		if (strcmp (crashes[i].how, "overflow") == 0 && test_under_wine ()) {
			continue;
		}
		g_free (crash_report (self, root, crashes[i].how, crashes[i].signal, crashes[i].code, crashes[i].cause));
	}
}

/* A jump to nowhere. The stack has to be recovered from the return address, since there is no function at the address that faulted. The frames that matter are the caller's and everything above it, rather than only the reporter's own 2. */
static void
check_nullcall (const char *self, const char *root)
{
	g_autofree char *text = crash_report (self, root, "nullcall", SIGSEGV, 0xc0000005UL, FAULT_CAUSE);

	check (text == NULL || count_frames (text) >= 4 || strstr (text, "not available in this build") != NULL);
}

/* Two runs that got the same name. The earlier report stays as it was and the new one goes beside it, under the name the child says it used. */
static void
check_collide (const char *self, const char *root)
{
	ChildResult result;

	if (crash_child (self, root, "collide", SIGSEGV, 0xc0000005UL, &result)) {
		g_autofree char *earlier = NULL;
		g_autofree char *actual = written_to (result.stderr_text);

		check (g_file_get_contents (result.report_path, &earlier, NULL, NULL) && strcmp (earlier, "placeholder") == 0);
		check (actual != NULL && strcmp (actual, result.report_path) != 0);
		if (actual != NULL) {
			g_free (check_report (actual, FAULT_CAUSE));
		}
	}
	child_result_clear (&result);
}

#ifndef G_OS_WIN32
/* A fault the kernel raised is left to happen again, which only works because there is a fault to repeat. A sent one has to be raised again, or the child goes on and exits cleanly. */
static void
check_sent (const char *self, const char *root)
{
	g_autofree char *text = crash_report (self, root, "sent", SIGSEGV, 0, FAULT_CAUSE);

	/* Nothing faulted, so there is no address to give. */
	check (text == NULL || strstr (text, " at 0x") == NULL);
}

/* A config root that isn't there yet, such as a new account with no ~/.config. Windows always has roaming AppData. */
static void
check_fresh_root (const char *self, const char *root)
{
	g_autofree char *fresh = g_build_filename (root, "fresh", "home", NULL);
	ChildResult result;

	if (crash_child (self, fresh, "fault", SIGSEGV, 0, &result)) {
		check (g_str_has_prefix (result.report_path, fresh));
		g_free (check_report (result.report_path, FAULT_CAUSE));
	}
	child_result_clear (&result);
}
#endif

#if defined (G_OS_WIN32) && defined (__x86_64__)
static void
check_broken_unwind (const char *self, const char *root)
{
	/* Unwind data that leads a frame back to itself. The walk has to notice and stop, not fill the report with one frame over and over. */
	g_autofree char *loop = crash_report (self, root, "loop", SIGABRT, 0x40000015UL, ABORT_CAUSE);
	/* A frame whose saved registers point at nothing. The frames up to it still have to make it into the report. */
	g_autofree char *shredded = crash_report (self, root, "shredded", SIGABRT, 0x40000015UL, ABORT_CAUSE);

	check (loop == NULL || strstr (loop, "unwinds back into itself") != NULL);
	check (loop == NULL || count_frames (loop) < 32);
	check (shredded == NULL || strstr (shredded, "can't be read past here") != NULL);
}
#endif

/* Switched off, a real crash leaves nothing behind. dir has the reports of every run before this one. */
static void
check_switched_off (const char *self, const char *root, const char *dir)
{
	ChildResult result;
	guint before = dir != NULL ? count_reports (dir) : 0;

	check (before > 0);

	result = run_crashing_child (self, root, "fault", FALSE);
	if (result.spawned) {
		check (result.status != 0);
		check (strcmp (result.report_path, "none") == 0);
		check (dir != NULL && count_reports (dir) == before);
	}
	child_result_clear (&result);
}

int
main (int argc, char *argv[])
{
	g_autofree char *root = NULL;
	g_autofree char *crash_dir = NULL;
	g_autoptr (GError) error = NULL;

	if (argc == 2) {
		return run_child (argv[1]);
	}

	root = test_scratch_dir ("nemo-crash-XXXXXX", &error);
	if (root == NULL) {
		g_printerr ("FAIL could not make a config root: %s\n", error->message);
		return 1;
	}

	crash_dir = check_fault (argv[0], root);
	check_plain_crashes (argv[0], root);
	check_nullcall (argv[0], root);
	check_collide (argv[0], root);
#ifndef G_OS_WIN32
	check_sent (argv[0], root);
#endif
#if defined (G_OS_WIN32) && defined (__x86_64__)
	check_broken_unwind (argv[0], root);
#endif
#ifndef G_OS_WIN32
	check_fresh_root (argv[0], root);
#endif
	check_switched_off (argv[0], root, crash_dir);
	check_sweep (argv[0]);

	if (failures == 0) {
		g_print ("crash reporter: all checks passed\n");
	}

	return failures == 0 ? 0 : 1;
}
