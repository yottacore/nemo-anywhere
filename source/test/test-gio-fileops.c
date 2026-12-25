/* Probes the GIO operations the file-operations layer depends on, so
 * per-platform gaps show up here instead of in the GUI. Portable ops
 * assert; platform-divergent ops (symlink, unix::mode, invalid names,
 * trash) log their observed behavior and only fail on crashes. */

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

#include "test-check.h"
#include "test-scratch.h"

/* error is NULL where there isn't one to print, and cleared here either way. */
static void
expect (gboolean ok, const char *what, GError **error)
{
	if (ok) {
		g_print ("ok       %s\n", what);
	} else {
		failures++;
		g_print ("FAIL     %s: %s\n", what,
		         error != NULL && *error != NULL ? (*error)->message : "(no error set)");
	}
	g_clear_error (error);
}

static void
probe (gboolean ok, const char *what, GError **error)
{
	if (ok) {
		g_print ("ok       %s\n", what);
	} else {
		g_print ("probe    %s -> %s (%d)\n", what,
		         *error != NULL ? (*error)->message : "(no error)",
		         *error != NULL ? (*error)->code : -1);
	}
	g_clear_error (error);
}

static int monitor_events = 0;
static GMainLoop *monitor_loop = NULL;

static void
on_monitor_changed (G_GNUC_UNUSED GFileMonitor *monitor, G_GNUC_UNUSED GFile *file, G_GNUC_UNUSED GFile *other,
                    G_GNUC_UNUSED GFileMonitorEvent event, G_GNUC_UNUSED gpointer user_data)
{
	monitor_events++;
	if (monitor_loop)
		g_main_loop_quit (monitor_loop);
}

/* Clears the caller's id, since a source that ran is gone and removing it again is a critical. */
static gboolean
quit_loop_cb (gpointer id)
{
	*(guint *) id = 0;
	g_main_loop_quit (monitor_loop);
	return G_SOURCE_REMOVE;
}

static GFile *
child (GFile *dir, const char *name)
{
	return g_file_get_child (dir, name);
}

static gboolean
write_file (GFile *f, const char *contents)
{
	return g_file_replace_contents (f, contents, strlen (contents), NULL,
	                                FALSE, G_FILE_CREATE_NONE, NULL, NULL, NULL);
}

/* Leaves a.txt, moved.txt and the folder dirmoved in base for the probes after it. */
static void
probe_copy_and_move (GFile *base)
{
	GError *error = NULL;
	GFile *src = child (base, "a.txt");
	GFile *dst = child (base, "b.txt");
	GFile *dir = child (base, "dir");
	GFile *sub = child (dir, "sub");
	GFile *f;
	gboolean ok;

	/* plain file copy */
	expect (write_file (src, "hello"), "create file", NULL);
	ok = g_file_copy (src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, &error);
	expect (ok, "copy file", &error);

	/* copy onto existing without overwrite -> EXISTS, for the conflict dialog */
	ok = g_file_copy (src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, &error);
	expect (!ok && g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS), "copy-no-overwrite raises EXISTS", &error);

	/* overwrite copy */
	ok = g_file_copy (src, dst, G_FILE_COPY_OVERWRITE | G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, &error);
	expect (ok, "copy overwrite", &error);

	/* dir copy -> WOULD_RECURSE, and file-operations recurses itself on this */
	expect (g_file_make_directory (dir, NULL, NULL), "mkdir", NULL);
	expect (g_file_make_directory (sub, NULL, NULL), "mkdir nested", NULL);
	f = child (sub, "deep.txt");
	expect (write_file (f, "deep"), "create nested file", NULL);
	g_object_unref (f);
	f = child (base, "dircopy");
	ok = g_file_copy (dir, f, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, &error);
	expect (!ok && g_error_matches (error, G_IO_ERROR, G_IO_ERROR_WOULD_RECURSE), "dir copy raises WOULD_RECURSE", &error);
	g_object_unref (f);

	/* same-volume move */
	f = child (base, "moved.txt");
	ok = g_file_move (dst, f, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, &error);
	expect (ok, "move file", &error);
	g_object_unref (f);

	/* move dir over empty slot, same volume (plain rename) */
	f = child (base, "dirmoved");
	ok = g_file_move (dir, f, G_FILE_COPY_NOFOLLOW_SYMLINKS, NULL, NULL, NULL, &error);
	expect (ok, "move dir", &error);
	g_object_unref (f);

	g_object_unref (sub);
	g_object_unref (dir);
	g_object_unref (dst);
	g_object_unref (src);
}

static void
probe_rename (GFile *base)
{
	GError *error = NULL;
	GFile *f = child (base, "moved.txt");
	GFile *renamed;

	/* rename via set_display_name, as nemo-file renames */
	renamed = g_file_set_display_name (f, "renamed.txt", NULL, &error);
	expect (renamed != NULL, "set_display_name", &error);
	g_clear_object (&renamed);
	g_object_unref (f);

	/* rename to a windows-reserved name; INVALID_FILENAME has a handler
	 * in the rename path, anything else would come back as a raw error */
	f = child (base, "renamed.txt");
	renamed = g_file_set_display_name (f, "bad:name.txt", NULL, &error);
	probe (renamed != NULL, "rename with ':' in name", &error);
	g_clear_object (&renamed);
	g_object_unref (f);
}

/* symlink creation ("Make Link" / paste-link) */
static void
probe_link (GFile *base)
{
	GError *error = NULL;
	GFile *f = child (base, "a.link");
	gboolean ok = g_file_make_symbolic_link (f, "a.txt", NULL, &error);

	probe (ok, "make_symbolic_link", &error);
	if (ok)
		g_file_delete (f, NULL, NULL);
	g_object_unref (f);
}

/* unix::mode attributes: is it settable, and does a set round-trip */
static void
probe_attributes (GFile *base)
{
	GError *error = NULL;
	GFile *src = child (base, "a.txt");
	GFileAttributeInfoList *settable;
	GFileInfo *info;
	gboolean mode_settable = FALSE;
	gboolean ok;

	info = g_file_query_info (src, "unix::mode,unix::uid,access::can-write,access::can-trash",
	                          G_FILE_QUERY_INFO_NONE, NULL, &error);
	expect (info != NULL, "query unix::mode", &error);
	if (info) {
		if (g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_UNIX_MODE))
			g_print ("info     unix::mode present, value %04o\n",
			         g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_UNIX_MODE));
		else
			g_print ("info     unix::mode ABSENT\n");
		if (g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_UNIX_UID))
			g_print ("info     unix::uid present, value %u\n",
			         g_file_info_get_attribute_uint32 (info, G_FILE_ATTRIBUTE_UNIX_UID));
		else
			g_print ("info     unix::uid ABSENT\n");
		if (g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH))
			g_print ("info     access::can-trash = %s\n",
			         g_file_info_get_attribute_boolean (info, G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH) ? "true" : "false");
		else
			g_print ("info     access::can-trash ABSENT\n");
		g_object_unref (info);
	}

	settable = g_file_query_settable_attributes (src, NULL, NULL);
	if (settable) {
		int i;
		for (i = 0; i < settable->n_infos; i++)
			if (g_str_equal (settable->infos[i].name, "unix::mode"))
				mode_settable = TRUE;
		g_file_attribute_info_list_unref (settable);
	}
	g_print ("info     unix::mode settable: %s\n", mode_settable ? "yes" : "no");

	ok = g_file_set_attribute_uint32 (src, G_FILE_ATTRIBUTE_UNIX_MODE, 0600,
	                                  G_FILE_QUERY_INFO_NONE, NULL, &error);
	probe (ok, "set unix::mode 0600", &error);
	g_object_unref (src);
}

static void
probe_ids (GFile *base)
{
	GError *error = NULL;
	GFileInfo *info;

	/* filesystem free space, for the status bar and the copy-space preflight */
	info = g_file_query_filesystem_info (base, G_FILE_ATTRIBUTE_FILESYSTEM_FREE, NULL, &error);
	expect (info != NULL && g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_FILESYSTEM_FREE), "filesystem::free", &error);
	g_clear_object (&info);

	/* filesystem id, which nemo compares to pick move or copy on dnd */
	info = g_file_query_info (base, G_FILE_ATTRIBUTE_ID_FILESYSTEM, G_FILE_QUERY_INFO_NONE, NULL, NULL);
	if (info != NULL && g_file_info_has_attribute (info, G_FILE_ATTRIBUTE_ID_FILESYSTEM)) {
		g_print ("ok       id::filesystem = %s\n",
		         g_file_info_get_attribute_string (info, G_FILE_ATTRIBUTE_ID_FILESYSTEM));
	} else {
		g_print ("probe    id::filesystem ABSENT\n");
	}
	g_clear_object (&info);
}

/* delete: non-empty dir must raise NOT_EMPTY, for the recursive delete */
static void
probe_delete (GFile *base)
{
	GError *error = NULL;
	GFile *dir = child (base, "dirmoved");
	gboolean ok = g_file_delete (dir, NULL, &error);

	expect (!ok && g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_EMPTY), "delete non-empty dir raises NOT_EMPTY", &error);
	g_object_unref (dir);
}

/* trash a file. On real Windows the shell puts up a modal confirmation and
 * waits for a click, which no unattended run can give it - set
 * NEMO_PROBE_TRASH to take that path with someone at the screen. */
static void
probe_trash (GFile *base)
{
	GError *error = NULL;
	GFile *f;
	gboolean ok;

#ifdef G_OS_WIN32
	if (g_getenv ("NEMO_PROBE_TRASH") == NULL) {
		g_print ("SKIP g_file_trash (prompts on Windows; set NEMO_PROBE_TRASH to run it)\n");
		return;
	}
#endif
	f = child (base, "trashme.txt");
	expect (write_file (f, "bye"), "create trash victim", NULL);
	ok = g_file_trash (f, NULL, &error);
	probe (ok, "g_file_trash", &error);
	if (!ok)
		g_file_delete (f, NULL, NULL);
	g_object_unref (f);
}

/* directory monitoring, for directory-async's change handling */
static void
probe_monitor (GFile *base)
{
	GError *error = NULL;
	GFileMonitor *monitor = g_file_monitor_directory (base, G_FILE_MONITOR_NONE, NULL, &error);
	GFile *touched;
	guint timeout_id = 0;

	expect (monitor != NULL, "monitor_directory create", &error);
	if (monitor == NULL) {
		return;
	}
	touched = child (base, "watched.txt");
	monitor_events = 0;
	monitor_loop = g_main_loop_new (NULL, FALSE);
	g_signal_connect (monitor, "changed", G_CALLBACK (on_monitor_changed), NULL);
	write_file (touched, "ping");
	timeout_id = g_timeout_add (3000, quit_loop_cb, &timeout_id);
	g_main_loop_run (monitor_loop);
	if (timeout_id != 0) {
		g_source_remove (timeout_id);
	}
	expect (monitor_events > 0, "monitor delivers change events", NULL);
	g_print ("info     monitor backend: %s\n", G_OBJECT_TYPE_NAME (monitor));
	g_file_monitor_cancel (monitor);
	g_file_delete (touched, NULL, NULL);
	g_object_unref (touched);
	g_object_unref (monitor);
	g_clear_pointer (&monitor_loop, g_main_loop_unref);
}

int
main (void)
{
	GError *error = NULL;
	gchar *base_path;
	GFile *base;

	/* The trash below goes to the home's trash, the real one unless this. */
	g_free (test_scratch_config_home ("nemo-fileops-home-XXXXXX"));
	base_path = test_scratch_dir ("nemo-fileops-XXXXXX", &error);
	if (base_path == NULL) {
		g_printerr ("cannot create temp dir: %s\n", error->message);
		return 1;
	}
	base = g_file_new_for_path (base_path);
	g_print ("base: %s\n", base_path);

	probe_copy_and_move (base);
	probe_rename (base);
	probe_link (base);
	probe_attributes (base);
	probe_ids (base);
	probe_delete (base);
	probe_trash (base);
	probe_monitor (base);

	g_object_unref (base);
	g_free (base_path);

	g_print (failures ? "FAILURES: %d\n" : "all checks passed\n", failures);
	return failures ? 1 : 0;
}
