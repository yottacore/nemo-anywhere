/* Where a link leads, on Windows.
 *
 * GIO gives a link that leads nowhere the type the link has itself, a file or
 * a folder, so a broken link never read as broken there. The type now comes
 * from the links themselves, read without opening anything through one, so a
 * link to a share is never looked into. And Windows won't follow a
 * relative symlink spelled with /, so the app writes \ in the ones it makes.
 */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-private.h>
#include <libnemo-private/nemo-link-copy.h>
#include <libnemo-private/nemo-link-win32.h>

#include <windows.h>

#include "test-scratch.h"
#include "test-check.h"

#define WANTED "standard::*,unix::*,time::*,id::filesystem"

/* TEST-NET-1, where nothing responds. Opening through a link to it fails,
   so a check that went there would call the link broken. */
#define SHARE_TARGET "\\\\192.0.2.1\\share\\file.txt"

static char *root;

static char *
at (const char *name)
{
	return g_build_filename (root, name, NULL);
}

/* What the file list sees: the link itself, never its target. */
static GFileInfo *
query_link (const char *path)
{
	GFile *file = g_file_new_for_path (path);
	GFileInfo *info = g_file_query_info (file, WANTED,
					     G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
					     NULL, NULL);

	g_object_unref (file);
	return info;
}

static NemoFile *
loaded_file (const char *path)
{
	GFile *location = g_file_new_for_path (path);
	NemoFile *file = nemo_file_get (location);
	GFileInfo *info = query_link (path);

	g_object_unref (location);
	if (file != NULL && info != NULL) {
		nemo_file_update_info (file, info);
	}
	g_clear_object (&info);

	return file;
}

/* A symlink written the way another program might, with no say from us. */
static gboolean
raw_symlink (const char *link, const char *target, gboolean is_dir)
{
	gunichar2 *w_link = g_utf8_to_utf16 (link, -1, NULL, NULL, NULL);
	gunichar2 *w_target = g_utf8_to_utf16 (target, -1, NULL, NULL, NULL);
	DWORD flags = 0x2;	/* SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE */
	gboolean ok;

	if (is_dir) {
		flags |= SYMBOLIC_LINK_FLAG_DIRECTORY;
	}
	ok = CreateSymbolicLinkW ((LPCWSTR) w_link, (LPCWSTR) w_target, flags) != 0;
	g_free (w_link);
	g_free (w_target);

	return ok;
}

static void
expect_broken (const char *name, gboolean broken)
{
	char *path = at (name);
	NemoFile *file = loaded_file (path);
	gint64 started = g_get_monotonic_time ();
	gboolean answer;

	check (file != NULL);
	if (file == NULL) {
		g_free (path);
		return;
	}

	answer = nemo_file_is_broken_symbolic_link (file);
	if (answer != broken) {
		g_printerr ("FAIL: %s reads as %s\n", name, answer ? "broken" : "not broken");
		failures++;
	}
	/* Nothing it reads is more than a folder listing away. */
	check (g_get_monotonic_time () - started < (gint64) (test_slowness () * G_USEC_PER_SEC));

	if (broken) {
		char *type = nemo_file_get_type_as_string (file);

		check (g_strcmp0 (type, "link (broken)") == 0);
		g_free (type);
	}

	nemo_file_unref (file);
	g_free (path);
}

static char *
read_through (const char *name)
{
	char *path = at (name);
	/* A path through a mount point of the test's own volume has the test's folder in it twice, which goes past MAX_PATH in a deep temp folder, and this exe isn't long path aware. */
	char *long_path = g_strconcat ("\\\\?\\", path, NULL);
	char *contents = NULL;

	g_strdelimit (long_path, "/", '\\');
	/* NULL when it isn't there. */
	(void) g_file_get_contents (long_path, &contents, NULL, NULL);
	g_free (long_path);
	g_free (path);

	return contents;
}

/* The app's own symlinks with / in a relative target. */
static void
check_made_with_slash (void)
{
	char *rel_file = at ("rel-file");
	char *rel_dir = at ("rel-dir");
	char *up_link = at ("other\\up-file");
	char *contents, *target = NULL;

	check (nemo_link_create ("sub/target.txt", rel_file, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	check (nemo_link_create ("sub/dir", rel_dir, NULL, NEMO_LINK_DIR_SYMLINK, NULL));
	check (nemo_link_create ("../sub/target.txt", up_link, NULL, NEMO_LINK_FILE_SYMLINK, NULL));

	contents = read_through ("rel-file");
	check (g_strcmp0 (contents, "target") == 0);
	g_free (contents);
	contents = read_through ("rel-dir\\in.txt");
	check (g_strcmp0 (contents, "inside") == 0);
	g_free (contents);
	contents = read_through ("other\\up-file");
	check (g_strcmp0 (contents, "target") == 0);
	g_free (contents);

	check (nemo_win32_link_leads_somewhere (rel_file));
	check (nemo_win32_link_leads_somewhere (rel_dir));
	check (nemo_win32_link_read_target (rel_file, &target, NULL));
	check (g_strcmp0 (target, "sub\\target.txt") == 0);
	g_free (target);

	expect_broken ("rel-file", FALSE);
	expect_broken ("rel-dir", FALSE);
	expect_broken ("other\\up-file", FALSE);

	g_free (up_link);
	g_free (rel_dir);
	g_free (rel_file);
}

static void
check_symlinks (void)
{
	char *target = at ("sub\\target.txt");
	char *path;

	/* Leads nowhere. */
	path = at ("gone-file");
	check (nemo_link_create ("nowhere", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);
	path = at ("gone-dir");
	check (nemo_link_create ("nowhere", path, NULL, NEMO_LINK_DIR_SYMLINK, NULL));
	g_free (path);
	path = at ("gone-abs");
	check (nemo_link_create ("C:\\no\\such\\place.txt", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);

	/* Somewhere. */
	path = at ("good-abs");
	check (nemo_link_create (target, path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);

	/* Windows follows none of these, so neither may we. */
	path = at ("raw-slash");
	check (raw_symlink (path, "sub/target.txt", FALSE));
	check (!nemo_win32_link_leads_somewhere (path));
	g_free (path);
	path = at ("raw-star");
	check (raw_symlink (path, "sub\\*.txt", FALSE));
	g_free (path);

	/* Through other links. */
	path = at ("chain-1");
	check (nemo_link_create ("chain-2", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);
	path = at ("chain-2");
	check (nemo_link_create ("good-abs", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);
	path = at ("chain-gone");
	check (nemo_link_create ("gone-file", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);
	path = at ("through-dir");
	check (nemo_link_create ("rel-dir\\in.txt", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);
	path = at ("loop-1");
	check (nemo_link_create ("loop-2", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);
	path = at ("loop-2");
	check (nemo_link_create ("loop-1", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);

	/* On a share, directly or by way of another link: not looked into, so
	   not called broken. */
	path = at ("share");
	check (nemo_link_create (SHARE_TARGET, path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);
	path = at ("to-share");
	check (nemo_link_create ("share", path, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
	g_free (path);

	expect_broken ("gone-file", TRUE);
	expect_broken ("gone-dir", TRUE);
	expect_broken ("gone-abs", TRUE);
	expect_broken ("good-abs", FALSE);
	expect_broken ("raw-slash", TRUE);
	expect_broken ("raw-star", TRUE);
	expect_broken ("chain-1", FALSE);
	expect_broken ("chain-gone", TRUE);
	expect_broken ("through-dir", FALSE);
	expect_broken ("loop-1", TRUE);
	expect_broken ("share", FALSE);
	expect_broken ("to-share", FALSE);
	expect_broken ("sub\\target.txt", FALSE);

	g_free (target);
}

/* No privilege needed, so this half runs on any box. */
static void
check_junctions (void)
{
	char *real = at ("sub\\dir");
	char *doomed = at ("doomed");
	char *good = at ("junction-good");
	char *gone = at ("junction-gone");

	g_mkdir (doomed, 0700);
	check (nemo_link_create (real, good, NULL, NEMO_LINK_JUNCTION, NULL));
	check (nemo_link_create (doomed, gone, NULL, NEMO_LINK_JUNCTION, NULL));
	check (g_rmdir (doomed) == 0);

	expect_broken ("junction-good", FALSE);
	expect_broken ("junction-gone", TRUE);

	/* Nothing takes the .. out of a mount point's path, so one made from a relative target has to have none. */
	{
		char *base = at ("sub");
		char *up = at ("sub\\junction-up");
		char *mark = at ("other\\mark.txt");
		char *contents, *target = NULL;

		check (g_file_set_contents (mark, "mark", -1, NULL));
		check (nemo_link_create ("..\\other", up, base, NEMO_LINK_JUNCTION, NULL));
		check (nemo_win32_link_leads_somewhere (up));
		contents = read_through ("sub\\junction-up\\mark.txt");
		check (g_strcmp0 (contents, "mark") == 0);
		g_free (contents);
		check (nemo_win32_link_read_target (up, &target, NULL));
		check (target != NULL && strstr (target, "..") == NULL && g_str_has_suffix (target, "\\other"));
		g_free (target);
		g_free (mark);
		g_free (up);
		g_free (base);
	}
	expect_broken ("sub", FALSE);

	g_free (gone);
	g_free (good);
	g_free (doomed);
	g_free (real);
}

/* The reparse point mountvol writes, a mount point whose only name is the volume's, with no print name. The mount manager isn't told, so nothing outside the folder changes. */
static gboolean
raw_volume_mount (const char *folder, const char *volume)
{
	gunichar2 *w_folder = g_utf8_to_utf16 (folder, -1, NULL, NULL, NULL);
	gunichar2 *w_volume = g_utf8_to_utf16 (volume, -1, NULL, NULL, NULL);
	gsize volume_bytes = wcslen ((const wchar_t *) w_volume) * sizeof (WCHAR);
	gsize total = 16 + volume_bytes + 2 * sizeof (WCHAR);
	guint8 *buffer = g_malloc0 (total);
	HANDLE handle;
	DWORD returned = 0;
	gboolean ok = FALSE;

	if (g_mkdir (folder, 0700) == 0) {
		handle = CreateFileW ((LPCWSTR) w_folder, GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
				      FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
		if (handle != INVALID_HANDLE_VALUE) {
			*(DWORD *) buffer = 0xA0000003;	/* IO_REPARSE_TAG_MOUNT_POINT */
			*(WORD *) (buffer + 4) = (WORD) (total - 8);
			*(WORD *) (buffer + 10) = (WORD) volume_bytes;
			*(WORD *) (buffer + 12) = (WORD) (volume_bytes + sizeof (WCHAR));
			/* The \\?\ the volume came with is \??\ here. */
			memcpy (buffer + 16, w_volume, volume_bytes);
			((WCHAR *) (buffer + 16))[1] = L'?';
			ok = DeviceIoControl (handle, FSCTL_SET_REPARSE_POINT, buffer, (DWORD) total,
					      NULL, 0, &returned, NULL) != 0;
			if (!ok) {
				g_printerr ("couldn't mount %s at %s (error %lu)\n", volume, folder,
					    (unsigned long) GetLastError ());
			}
			CloseHandle (handle);
		}
	}

	g_free (buffer);
	g_free (w_volume);
	g_free (w_folder);

	return ok;
}

/* Removes the mount point, never what's on the volume. */
static void
unmount (const char *name)
{
	char *path = at (name);
	gunichar2 *w_path = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);

	check (RemoveDirectoryW ((LPCWSTR) w_path));
	g_free (w_path);
	g_free (path);
}

/* A folder with a volume mounted in it. The volume is the one the test's own folder is on, so where things are on it is known. Its name was read as one in the folder the mount point is in, so it read as broken, and a link copy of it led there. */
static void
check_volume_mount (gboolean symlinks)
{
	wchar_t w_mount[MAX_PATH], w_volume[64];
	gunichar2 *w_root = g_utf8_to_utf16 (root, -1, NULL, NULL, NULL);
	char *mount, *volume, *below, *mounted, *target = NULL, *path;
	gsize mount_length;

	check (GetVolumePathNameW ((LPCWSTR) w_root, w_mount, G_N_ELEMENTS (w_mount)));
	check (GetVolumeNameForVolumeMountPointW (w_mount, w_volume, G_N_ELEMENTS (w_volume)));
	g_free (w_root);
	mount = g_utf16_to_utf8 ((const gunichar2 *) w_mount, -1, NULL, NULL, NULL);
	volume = g_utf16_to_utf8 ((const gunichar2 *) w_volume, -1, NULL, NULL, NULL);
	check (mount != NULL && volume != NULL && g_str_has_suffix (mount, "\\"));
	if (mount == NULL || volume == NULL) {
		g_free (mount);
		g_free (volume);
		return;
	}

	/* The test's folder from the volume's root, such as Users\x\AppData\Local\Temp\nemo-link-end-test-1. */
	mount_length = strlen (mount);
	check (g_ascii_strncasecmp (root, mount, mount_length) == 0);
	below = g_strdup (root + mount_length);

	mounted = at ("vol-mount");
	if (!raw_volume_mount (mounted, volume)) {
		failures++;
		g_free (mounted);
		g_free (below);
		g_free (volume);
		g_free (mount);
		return;
	}

	/* It opens as a folder. */
	expect_broken ("vol-mount", FALSE);
	path = g_strdup_printf ("vol-mount\\%s\\sub\\target.txt", below);
	target = read_through (path);
	check (g_strcmp0 (target, "target") == 0);
	g_clear_pointer (&target, g_free);
	g_free (path);

	/* Its target is the volume, in the spelling the rest of Windows takes. */
	check (nemo_win32_link_read_target (mounted, &target, NULL));
	check (target != NULL && g_ascii_strcasecmp (target, volume) == 0);

	/* A copy keeping links, as the copy job makes one: the target as read, placed from the folder the original is in. */
	path = at ("vol-copy");
	check (target != NULL && nemo_link_create (target, path, root, NEMO_LINK_JUNCTION, NULL));
	g_free (path);
	g_clear_pointer (&target, g_free);
	expect_broken ("vol-copy", FALSE);
	path = g_strdup_printf ("vol-copy\\%s\\sub\\target.txt", below);
	target = read_through (path);
	check (g_strcmp0 (target, "target") == 0);
	g_clear_pointer (&target, g_free);
	g_free (path);

	/* A junction to a folder on the volume, spelled by the volume's name. */
	path = g_strdup_printf ("%s%s\\sub\\dir", volume, below);
	{
		char *link = at ("vol-folder");

		check (nemo_link_create (path, link, NULL, NEMO_LINK_JUNCTION, NULL));
		g_free (link);
	}
	g_free (path);
	expect_broken ("vol-folder", FALSE);
	target = read_through ("vol-folder\\in.txt");
	check (g_strcmp0 (target, "inside") == 0);
	g_clear_pointer (&target, g_free);

	/* A volume that isn't there can't be placed, so it isn't called broken. */
	path = at ("vol-gone");
	check (raw_volume_mount (path, "\\\\?\\Volume{00000000-0000-0000-0000-000000000000}\\"));
	g_free (path);
	expect_broken ("vol-gone", FALSE);

	/* Names past the mount point are still read. */
	if (symlinks) {
		char *link;

		path = g_strdup_printf ("vol-mount\\%s\\sub\\target.txt", below);
		link = at ("through-vol");
		check (nemo_link_create (path, link, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
		g_free (link);
		g_free (path);
		path = g_strdup_printf ("vol-mount\\%s\\sub\\missing.txt", below);
		link = at ("through-vol-gone");
		check (nemo_link_create (path, link, NULL, NEMO_LINK_FILE_SYMLINK, NULL));
		g_free (link);
		g_free (path);

		expect_broken ("through-vol", FALSE);
		expect_broken ("through-vol-gone", TRUE);
	}

	unmount ("vol-gone");
	unmount ("vol-folder");
	unmount ("vol-copy");
	unmount ("vol-mount");

	g_free (mounted);
	g_free (below);
	g_free (volume);
	g_free (mount);
}

/* The result is kept, since the type column asks on every draw, and asked
   again once fresh info comes in. */
static void
check_kept_until_reload (void)
{
	char *target = at ("fleeting.txt");
	char *link = at ("fleeting-link");
	NemoFile *file;
	GFileInfo *info;

	check (g_file_set_contents (target, "x", 1, NULL));
	check (nemo_link_create (target, link, NULL, NEMO_LINK_FILE_SYMLINK, NULL));

	file = loaded_file (link);
	check (!nemo_file_is_broken_symbolic_link (file));
	check (g_remove (target) == 0);
	check (!nemo_file_is_broken_symbolic_link (file));

	info = query_link (link);
	nemo_file_update_info (file, info);
	g_object_unref (info);
	check (nemo_file_is_broken_symbolic_link (file));

	nemo_file_unref (file);
	g_free (link);
	g_free (target);
}

int
main (int argc, char *argv[])
{
	char *sub, *dir, *other;
	gboolean symlinks;

	gtk_init_check (&argc, &argv);

	root = test_scratch_dir ("nemo-link-end-test-XXXXXX", NULL);
	if (root == NULL) {
		g_printerr ("could not make a temporary directory\n");
		return EXIT_FAILURE;
	}

	sub = at ("sub");
	dir = at ("sub\\dir");
	other = at ("other");
	g_mkdir (sub, 0700);
	g_mkdir (dir, 0700);
	g_mkdir (other, 0700);
	{
		char *target = at ("sub\\target.txt");
		char *inside = at ("sub\\dir\\in.txt");

		check (g_file_set_contents (target, "target", -1, NULL));
		check (g_file_set_contents (inside, "inside", -1, NULL));
		g_free (inside);
		g_free (target);
	}

	check_junctions ();

	symlinks = nemo_win32_link_symlinks_allowed ();
	check_volume_mount (symlinks);
	if (symlinks) {
		check_made_with_slash ();
		check_symlinks ();
		check_kept_until_reload ();
	} else {
		/* Developer Mode or an elevated run */
		g_print ("SKIP: this machine will not make a symlink, so only junctions ran\n");
	}

	g_free (other);
	g_free (dir);
	g_free (sub);
	g_free (root);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}
	if (!symlinks) {
		return 77;
	}

	g_print ("link end: all checks passed\n");
	return EXIT_SUCCESS;
}
