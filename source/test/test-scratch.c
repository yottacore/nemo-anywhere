/* Scratch directories for the tests, removed when the test exits.
 *
 * Only a directory this process made through here is removed, and only while
 * it's still directly under the temp dir or the base it was made in, as a
 * real directory. The walk never goes through a link, a junction or onto
 * another filesystem. Home has been lost twice on the dev box; a test helper
 * isn't going to be the third. */

#include <config.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <pango/pangocairo.h>

#ifndef G_OS_WIN32
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#else
#include <windows.h>
#endif

#include <libnemo-private/nemo-cache-db.h>
#include <libnemo-private/nemo-dir-enum.h>
#include <libnemo-private/nemo-file-utilities.h>

#include "test-fence.h"
#include "test-scratch.h"
#include <eel/eel-analyzer.h>

#define WALK_ATTRIBUTES \
	G_FILE_ATTRIBUTE_STANDARD_NAME "," \
	G_FILE_ATTRIBUTE_STANDARD_TYPE "," \
	G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK "," \
	G_FILE_ATTRIBUTE_UNIX_DEVICE "," \
	G_FILE_ATTRIBUTE_UNIX_UID "," \
	G_FILE_ATTRIBUTE_DOS_REPARSE_POINT_TAG

static GPtrArray *made = NULL;
static GPtrArray *made_in = NULL;
static gboolean registered = FALSE;
#ifndef G_OS_WIN32
static pid_t made_by = 0;
#endif

static gboolean
is_real_dir (GFileInfo *info)
{
	return nemo_dir_enum_file_type (info) == G_FILE_TYPE_DIRECTORY &&
	       !g_file_info_get_attribute_boolean (info, G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK) &&
	       g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_DOS_REPARSE_POINT_TAG) == 0;
}

static guint32
device_of (GFileInfo *info)
{
	return g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_UNIX_DEVICE);
}

static void
remove_tree (GFile *dir, guint32 device)
{
	GFileEnumerator *children;
	GFileInfo *info;

	children = nemo_enumerate_children (dir, WALK_ATTRIBUTES,
					    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	if (children != NULL) {
		while ((info = g_file_enumerator_next_file (children, NULL, NULL)) != NULL) {
			GFile *child = g_file_get_child (dir, g_file_info_get_name (info));

			if (!is_real_dir (info)) {
				g_file_delete (child, NULL, NULL);
			} else if (device_of (info) == device) {
				remove_tree (child, device);
			}
			/* A directory on another device is a mount, and is left. */

			g_object_unref (child);
			g_object_unref (info);
		}
		g_object_unref (children);
	}

	g_file_delete (dir, NULL, NULL);
}

/* A virus scanner can hold open a new file for a moment, and Windows
   refuses the delete until it lets go. So there it is tried again for up to
   5 s. */
static void
remove_tree_waiting (GFile *dir, guint32 device)
{
	remove_tree (dir, device);
#ifdef G_OS_WIN32
	for (int tries = 0; tries < 50 && g_file_query_exists (dir, NULL); tries++) {
		g_usleep (100000);
		remove_tree (dir, device);
	}
#endif
}

static void
remove_made (const char *path, const char *base)
{
	GFile *file, *tmp;
	GFileInfo *info, *tmp_info;
	GError *error = NULL;
	char *parent, *tmp_path;
	gboolean owned;

	file = g_file_new_for_path (path);
	info = g_file_query_info (file, WALK_ATTRIBUTES,
				  G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, &error);
	if (info == NULL) {
		/* The test cleaned up after itself. */
		if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
			g_printerr ("scratch: left %s: %s\n", path, error->message);
		}
		g_error_free (error);
		g_object_unref (file);
		return;
	}

	tmp_path = g_canonicalize_filename (base, NULL);
	tmp = g_file_new_for_path (tmp_path);
	tmp_info = g_file_query_info (tmp, WALK_ATTRIBUTES, 0, NULL, NULL);
	parent = g_path_get_dirname (path);

	owned = g_path_is_absolute (path) &&
		strcmp (parent, tmp_path) == 0 &&
		is_real_dir (info) &&
		tmp_info != NULL &&
		device_of (info) == device_of (tmp_info);
#ifndef G_OS_WIN32
	owned = owned && g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_UNIX_UID) == getuid ();
#endif

	if (owned) {
		remove_tree_waiting (file, device_of (info));
		if (g_file_query_exists (file, NULL)) {
			g_printerr ("scratch: could not remove all of %s\n", path);
		}
	} else {
		g_printerr ("scratch: left %s, it is no longer the directory made there\n", path);
	}

	g_free (parent);
	g_clear_object (&tmp_info);
	g_object_unref (tmp);
	g_free (tmp_path);
	g_object_unref (info);
	g_object_unref (file);
}

/* Newer GTK 3 starts pango's font map in gtk_init, and pango runs FcInit in a
   thread. With no usable system font cache that thread writes one under
   XDG_CACHE_HOME, which is usually a scratch dir, and fontconfig makes the
   dir again if it is gone. So it has to be done before anything is removed.
   A test that never made a font map isn't given one here. */
static void
wait_for_font_setup (void)
{
	PangoFontFamily **families = NULL;
	int count = 0;

	if (g_type_from_name ("PangoFcFontMap") == 0) {
		return;
	}
	pango_font_map_list_families (pango_cairo_font_map_get_default (), &families, &count);
	g_free (families);
}

/* Which made directory canon is, or is inside, or -1. */
static int
made_dir_holding (const char *canon)
{
	guint i;

	for (i = 0; made != NULL && i < made->len; i++) {
		const char *root = g_ptr_array_index (made, i);
		gsize len = strlen (root);

		if (strncmp (canon, root, len) == 0 &&
		    (canon[len] == '\0' || G_IS_DIR_SEPARATOR (canon[len]))) {
			return (int) i;
		}
	}
	return -1;
}

/* Windows removes neither an open file nor a process's current directory, and
   the file cache keeps its database open until the process ends. So both are
   let go of first, or the test leaves its scratch directory behind. */
static void
let_go_of_made_dirs (void)
{
	g_autofree char *cwd = g_get_current_dir ();
	g_autofree char *cwd_canon = g_canonicalize_filename (cwd, NULL);
	g_autofree char *cache_canon = g_canonicalize_filename (nemo_get_user_cache_root (), NULL);
	int holding = made_dir_holding (cwd_canon);

	if (holding >= 0) {
		g_chdir (g_ptr_array_index (made_in, holding));
	}

	/* Only a store inside a scratch directory. Elsewhere it is in nobody's
	   way, and a worker still busy at exit could be using it. */
	if (made_dir_holding (cache_canon) >= 0) {
		nemo_cache_db_close ();
	}
}

/* TRUE when each step from root down to canon is a real directory on root's
   device. canon is checked lexically against root, so a link part way down
   would otherwise lead the walk somewhere else. */
static gboolean
reached_without_links (const char *root, const char *canon, guint32 *device)
{
	GFile *step = g_file_new_for_path (root);
	gchar **parts = g_strsplit_set (canon + strlen (root), G_DIR_SEPARATOR_S "/", -1);
	gboolean ok = TRUE;
	guint i;

	*device = 0;
	for (i = 0; ok; i++) {
		GFileInfo *info = g_file_query_info (step, WALK_ATTRIBUTES,
						     G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);

		ok = info != NULL && is_real_dir (info) && (i == 0 || device_of (info) == *device);
		if (ok && i == 0) {
			*device = device_of (info);
		}
		g_clear_object (&info);

		while (parts[i] != NULL && parts[i][0] == '\0') {
			i++;
		}
		if (parts[i] == NULL) {
			break;
		}
		{
			GFile *next = g_file_get_child (step, parts[i]);

			g_object_unref (step);
			step = next;
		}
	}

	g_strfreev (parts);
	g_object_unref (step);
	return ok;
}

gboolean
test_scratch_remove_tree (const char *path)
{
	g_autofree char *canon = g_canonicalize_filename (path, NULL);
	g_autoptr (GFile) file = NULL;
	int holding = made_dir_holding (canon);
	const char *root = holding >= 0 ? g_ptr_array_index (made, holding) : NULL;
	GStatBuf st;
	guint32 device;

	/* The made directory itself is the exit cleanup's to take. */
	if (root == NULL || strcmp (canon, root) == 0) {
		g_printerr ("scratch: refused to remove %s, it is not in a scratch directory\n", path);
		return FALSE;
	}

	if (g_lstat (canon, &st) != 0) {
		return FALSE;
	}

	wait_for_font_setup ();
	if (!reached_without_links (root, canon, &device)) {
		g_printerr ("scratch: refused to remove %s, since the path to it isn't all plain directories\n", path);
		return FALSE;
	}

	file = g_file_new_for_path (canon);
	remove_tree_waiting (file, device);

	return !g_file_query_exists (file, NULL);
}

void
test_scratch_cleanup (void)
{
	guint i;

	if (made == NULL) {
		return;
	}

#ifndef G_OS_WIN32
	/* A forked child inherits the exit handler, and must not take the parent's
	   directories out from under it. */
	if (getpid () != made_by) {
		return;
	}
#endif

	wait_for_font_setup ();
	let_go_of_made_dirs ();
	for (i = 0; i < made->len; i++) {
		remove_made (g_ptr_array_index (made, i), g_ptr_array_index (made_in, i));
	}

	g_ptr_array_free (made, TRUE);
	g_ptr_array_free (made_in, TRUE);
	made = NULL;
	made_in = NULL;
}

static char *
make_in (const char *base, const char *tmpl, GError **error)
{
	char *path;

	/* g_mkdtemp_full fills in the template where it stands. path is never
	   NULL, but the analyzer can't tell, and a caller given NULL reads error. */
	path = g_build_filename (base, tmpl, NULL);
	g_assert (path != NULL);
	if (g_mkdtemp_full (path, 0700) == NULL) {
		int saved = errno;

		g_set_error (error, G_FILE_ERROR, g_file_error_from_errno (saved),
			     "could not make a directory in %s: %s", base, g_strerror (saved));
		g_free (path);
		return NULL;
	}

	if (made == NULL) {
		made = g_ptr_array_new_with_free_func (g_free);
		made_in = g_ptr_array_new_with_free_func (g_free);
	}
	g_ptr_array_add (made, g_canonicalize_filename (path, NULL));
	g_ptr_array_add (made_in, g_canonicalize_filename (base, NULL));
	test_fence_allow (path);

	if (!registered) {
#ifndef G_OS_WIN32
		made_by = getpid ();
#endif
		atexit (test_scratch_cleanup);
		registered = TRUE;
	}

	return path;
}

/* Returns: (transfer full): free with g_free */
char *
test_scratch_dir (const char *tmpl, GError **error)
{
	return make_in (g_get_tmp_dir (), tmpl, error);
}

/* Returns: (transfer full): free with g_free */
char *
test_scratch_dir_in (const char *base, const char *tmpl, GError **error)
{
	return make_in (base, tmpl, error);
}

void
test_scratch_point_config_at (const char *dir)
{
	g_setenv ("HOME", dir, TRUE);
	g_setenv ("APPDATA", dir, TRUE);	/* the config root on Windows */
	g_setenv ("XDG_CONFIG_HOME", dir, TRUE);

	/* The cache root is picked separately from the config one, so a test that
	 * only pointed the config vars would still write a thumbnail database into
	 * the real cache dir. */
	g_setenv ("LOCALAPPDATA", dir, TRUE);
	g_setenv ("XDG_CACHE_HOME", dir, TRUE);

	/* The trash and the recent files list sit under the data dir. Windows
	   reads its real one from the shell unless this is set. */
	g_setenv ("XDG_DATA_HOME", dir, TRUE);
	g_setenv ("XDG_STATE_HOME", dir, TRUE);
}

/* Returns: (transfer full): free with g_free */
char *
test_scratch_config_home (const char *tmpl)
{
	GError *error = NULL;
	char *dir = make_in (g_get_tmp_dir (), tmpl, &error);

	/* Most callers don't check, and going on would run the test against
	   the real config. */
	if (dir == NULL) {
		EEL_ANALYZER_SKIP ("infinite-loop") // g_error's for (;;) after a fatal g_log
		g_error ("scratch: no config home: %s", error->message);
		EEL_ANALYZER_END
	}

	test_scratch_point_config_at (dir);

	return dir;
}

/* Returns: (transfer full): NULL when it couldn't be made */
static char *
make_tmp_in (const char *root)
{
	char *dir = g_build_filename (root, "tmp", NULL);

	if (g_mkdir_with_parents (dir, 0700) != 0) {
		g_printerr ("scratch: could not make %s: %s\n", dir, g_strerror (errno));
		g_free (dir);
		return NULL;
	}
	return dir;
}

/* GLib reads TMPDIR, and on Windows TMP then TEMP.
 * Returns: (transfer full): envp, which may have moved, as g_environ_setenv */
char **
test_scratch_tmp_environ (char **envp, const char *root)
{
	char *dir = make_tmp_in (root);

	if (dir != NULL) {
		envp = g_environ_setenv (envp, "TMPDIR", dir, TRUE);
		envp = g_environ_setenv (envp, "TMP", dir, TRUE);
		envp = g_environ_setenv (envp, "TEMP", dir, TRUE);
		g_free (dir);
	}
	return envp;
}

void
test_scratch_point_tmp_at (const char *root)
{
	char *dir = make_tmp_in (root);

	if (dir != NULL) {
		/* GLib caches its first result, so later scratch dirs still go in
		   the real temp dir. */
		(void) g_get_tmp_dir ();
		g_setenv ("TMPDIR", dir, TRUE);
		g_setenv ("TMP", dir, TRUE);
		g_setenv ("TEMP", dir, TRUE);
		g_free (dir);
	}
}

/* Returns: (transfer full): free with g_strfreev */
char **
test_scratch_environ (const char *root)
{
	static const char *const dirs[][2] = {
		{ "XDG_CONFIG_HOME", "config" }, { "XDG_DATA_HOME", "data" }, { "XDG_CACHE_HOME", "cache" }, { "XDG_STATE_HOME", "state" },
	};
	char slowness[G_ASCII_DTOSTR_BUF_SIZE];
	char **envp = g_environ_setenv (g_get_environ (), "HOME", root, TRUE);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (dirs); i++) {
		g_autofree char *dir = g_build_filename (root, dirs[i][1], NULL);

		envp = g_environ_setenv (envp, dirs[i][0], dir, TRUE);
	}
	envp = test_scratch_tmp_environ (envp, root);
	envp = g_environ_setenv (envp, "DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);

	return g_environ_setenv (envp, "NEMO_TEST_SLOWNESS", g_ascii_dtostr (slowness, sizeof slowness, test_slowness ()), TRUE);
}

/* Small seeks and reads through GIO are what the timed tests mostly wait on,
   and they are what an emulated box is slowest at: 50 to 100 times slower on
   an emulated arm64 box, where plain arithmetic is only 3 times slower. So
   they are the yardstick. The dev box takes about 2 ms; the reference sits a
   bit above that so a busy dev box keeps the limits as written. */
#define SLOWNESS_PAIRS             4000
#define SLOWNESS_REFERENCE_SECONDS 0.003

static int
compare_doubles (const void *a, const void *b)
{
	double x = *(const double *) a;
	double y = *(const double *) b;

	return (x > y) - (x < y);
}

double
test_slowness (void)
{
	static double slowness = 0;
	g_autofree char *dir = NULL;
	g_autofree char *path = NULL;
	g_autofree guint8 *bytes = NULL;
	g_autoptr (GFile) file = NULL;
	g_autoptr (GFileInputStream) in = NULL;
	const char *handed = g_getenv ("NEMO_TEST_SLOWNESS");
	double runs[3];
	guint32 next = 1;
	guint i, j;

	if (slowness > 0) {
		return slowness;
	}
	slowness = 1;

	if (handed != NULL) {
		slowness = MAX (1.0, g_ascii_strtod (handed, NULL));
		return slowness;
	}

	dir = test_scratch_dir ("nemo-slowness-XXXXXX", NULL);
	if (dir == NULL) {
		return slowness;
	}
	path = g_build_filename (dir, "yardstick", NULL);
	EEL_ANALYZER_SKIP ("malloc-leak") // g_autofree frees it, and clang doesn't run cleanup functions
	bytes = g_malloc0 (65536);
	EEL_ANALYZER_END
	file = g_file_new_for_path (path);
	if (!g_file_set_contents (path, (const char *) bytes, 65536, NULL) ||
	    (in = g_file_read (file, NULL, NULL)) == NULL) {
		return slowness;
	}

	/* The median, so one hiccup on a fast box doesn't loosen every limit. */
	for (i = 0; i < G_N_ELEMENTS (runs); i++) {
		gint64 start = g_get_monotonic_time ();

		for (j = 0; j < SLOWNESS_PAIRS; j++) {
			next = next * 1103515245 + 12345;
			g_seekable_seek (G_SEEKABLE (in), (next >> 8) % (65536 - 64), G_SEEK_SET, NULL, NULL);
			g_input_stream_read (G_INPUT_STREAM (in), bytes, 64, NULL, NULL);
		}
		runs[i] = (double) (g_get_monotonic_time () - start) / G_USEC_PER_SEC;
	}
	qsort (runs, G_N_ELEMENTS (runs), sizeof runs[0], compare_doubles);

	slowness = MAX (1.0, runs[1] / SLOWNESS_REFERENCE_SECONDS);
	if (slowness >= 2) {
		g_printerr ("  time limits scaled %.0f times for a slow box\n", slowness);
	}

	return slowness;
}

gint64
test_deadline (double seconds)
{
	/* First, since measuring takes time of its own. */
	double slowness = test_slowness ();

	return g_get_monotonic_time () + (gint64) (seconds * slowness * G_USEC_PER_SEC);
}

/* Returns: (transfer none): owned by gdk-pixbuf */
static GdkPixbufFormat *
pixbuf_format (const char *name)
{
	GSList *formats = gdk_pixbuf_get_formats ();
	GdkPixbufFormat *found = NULL;
	GSList *l;

	for (l = formats; l != NULL && found == NULL; l = l->next) {
		g_autofree char *format_name = gdk_pixbuf_format_get_name (l->data);

		if (g_strcmp0 (format_name, name) == 0) {
			found = l->data;
		}
	}
	g_slist_free (formats);

	return found;
}

gboolean
test_pixbuf_reads (const char *name)
{
	return pixbuf_format (name) != NULL;
}

gboolean
test_pixbuf_writes (const char *name)
{
	GdkPixbufFormat *format = pixbuf_format (name);

	return format != NULL && gdk_pixbuf_format_is_writable (format);
}

gboolean
test_set_mtime (const char *path, gint64 secs)
{
	g_autoptr (GFile) file = g_file_new_for_path (path);

	return g_file_set_attribute_uint64 (file, G_FILE_ATTRIBUTE_TIME_MODIFIED, (guint64) secs,
					    G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
}

/* Returns: (transfer full) (nullable): free with g_free */
char *
test_other_volume (const char *root)
{
#ifdef G_OS_WIN32
	wchar_t *wide_root;
	DWORD drives, root_serial = 0;
	char letter;

	wide_root = g_utf8_to_utf16 (root, 3, NULL, NULL, NULL);
	if (wide_root == NULL ||
	    !GetVolumeInformationW (wide_root, NULL, 0, &root_serial, NULL, NULL, NULL, 0)) {
		g_free (wide_root);
		return NULL;
	}
	g_free (wide_root);

	drives = GetLogicalDrives ();
	for (letter = 'C'; letter <= 'Z'; letter++) {
		wchar_t drive[] = { (wchar_t) letter, L':', L'\\', 0 };
		DWORD serial = 0;

		if (!(drives & (1u << (letter - 'A'))) || GetDriveTypeW (drive) != DRIVE_FIXED) {
			continue;
		}
		if (GetVolumeInformationW (drive, NULL, 0, &serial, NULL, NULL, NULL, 0) &&
		    serial != root_serial) {
			return g_strdup_printf ("%c:\\", letter);
		}
	}
	return NULL;
#else
	GStatBuf root_st, other_st;

	if (g_stat (root, &root_st) == 0 && g_stat ("/dev/shm", &other_st) == 0 &&
	    root_st.st_dev != other_st.st_dev) {
		return g_strdup ("/dev/shm");
	}
	return NULL;
#endif
}

gboolean
test_reads_as (const char *path, const char *want)
{
	g_autofree char *contents = NULL;

	return g_file_get_contents (path, &contents, NULL, NULL) && strcmp (contents, want) == 0;
}

#ifndef G_OS_WIN32
static volatile pid_t kept_child = 0;

/* A test timed out is stopped through its keeper, so the test has to hear
   of it too, or it and the server are left running. */
static void
pass_on (int sig)
{
	if (kept_child > 0) {
		kill (kept_child, sig);
	}
}

/* Xvfb picks a free number itself through -displayfd. number_fd is the end of the pipe it writes that to. FALSE, with nothing left open, when it didn't start. */
static gboolean
start_xvfb (const char *screen, pid_t *server, int *number_fd)
{
	g_autofree char *xvfb = g_find_program_in_path ("Xvfb");
	int fds[2];

	if (xvfb == NULL || pipe (fds) != 0) {
		return FALSE;
	}

	*server = fork ();
	if (*server == 0) {
		char fd_text[16];
		int null_fd = open ("/dev/null", O_WRONLY);

		close (fds[0]);
		if (null_fd >= 0) {
			dup2 (null_fd, STDOUT_FILENO);
			dup2 (null_fd, STDERR_FILENO);
		}
		snprintf (fd_text, sizeof fd_text, "%d", fds[1]);
		execl (xvfb, "Xvfb", "-displayfd", fd_text, "-nolisten", "tcp", "-screen", "0", screen != NULL ? screen : "1280x1024x24", (char *) NULL);
		_exit (127);
	}
	close (fds[1]);
	if (*server < 0) {
		close (fds[0]);
		return FALSE;
	}
	*number_fd = fds[0];

	return TRUE;
}

static void
stop_server (pid_t server)
{
	kill (server, SIGTERM);
	waitpid (server, NULL, 0);
}

/* The number and a newline, written once the server is listening. FALSE when it never came. */
static gboolean
read_display_number (int fd, char *number, size_t size)
{
	size_t got = 0;
	ssize_t n;

	while (got < size - 1 && ((n = read (fd, number + got, size - 1 - got)) > 0 || (n < 0 && errno == EINTR))) {
		if (n > 0) {
			got += (size_t) n;
			if (memchr (number, '\n', got) != NULL) {
				break;
			}
		}
	}
	number[got] = '\0';
	if (got == 0 || number[0] < '0' || number[0] > '9') {
		return FALSE;
	}
	number[strcspn (number, "\n")] = '\0';

	return TRUE;
}

/* The keeper's part: waits for the test, takes the server down and ends the way the test did. */
G_GNUC_NORETURN static void
keep_until_done (pid_t child, pid_t server)
{
	int status;
	pid_t waited;

	kept_child = child;
	signal (SIGTERM, pass_on);
	signal (SIGINT, pass_on);
	signal (SIGHUP, pass_on);
	while ((waited = waitpid (child, &status, 0)) < 0 && errno == EINTR) {
	}
	stop_server (server);
	if (waited < 0) {
		_exit (1);
	}

	/* Die the way the test did, so a crash still reads as one. _exit, since the scratch dirs and the rest are the child's to clean up. */
	if (WIFSIGNALED (status)) {
		signal (WTERMSIG (status), SIG_DFL);
		raise (WTERMSIG (status));
	}
	_exit (WIFEXITED (status) ? WEXITSTATUS (status) : 1);
}

/* No xvfb-run, which is Debian's and not on the BSDs. This process stays behind as the server's keeper while a forked copy runs the test. Returns in that copy, or here on any failure. */
static void
own_display_by_hand (const char *screen)
{
	char number[32];
	g_autofree char *display = NULL;
	gboolean listening;
	pid_t server = -1, child;
	int fd = -1;

	if (!start_xvfb (screen, &server, &fd)) {
		return;
	}
	listening = read_display_number (fd, number, sizeof number);
	close (fd);
	child = listening ? fork () : -1;
	if (child < 0) {
		stop_server (server);
		return;
	}
	if (child > 0) {
		keep_until_done (child, server);
	}

	/* The keeper _exits, so dirs made before the fork are this copy's. */
	made_by = getpid ();
	display = g_strconcat (":", number, NULL);
	g_setenv ("DISPLAY", display, TRUE);
}
#endif

void
test_own_display (int argc, char **argv, const char *screen)
{
#ifndef G_OS_WIN32
	char *xvfb_run;
	char **relaunch;
	int i, n = 0;

	if (g_getenv ("NEMO_TEST_OWN_DISPLAY") != NULL) {
		return;
	}
	xvfb_run = g_find_program_in_path ("xvfb-run");
	if (xvfb_run == NULL) {
		g_setenv ("NEMO_TEST_OWN_DISPLAY", "1", TRUE);
		own_display_by_hand (screen);
		return;
	}
	g_setenv ("NEMO_TEST_OWN_DISPLAY", "1", TRUE);

	relaunch = g_new0 (char *, argc + 5);
	relaunch[n++] = xvfb_run;
	relaunch[n++] = (char *) "-a";
	if (screen != NULL) {
		relaunch[n++] = (char *) "-s";
		relaunch[n++] = g_strdup_printf ("-screen 0 %s", screen);
	}
	for (i = 0; i < argc; i++) {
		relaunch[n++] = argv[i];
	}

	execv (xvfb_run, relaunch);

	/* Only here if the exec failed; the shared display will have to do. */
	if (screen != NULL) {
		g_free (relaunch[3]);
	}
	g_free (relaunch);
	g_free (xvfb_run);
#else
	(void) argc;
	(void) argv;
	(void) screen;
#endif
}
