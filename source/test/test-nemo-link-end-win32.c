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

#include "test-file.h"
#include "test-scratch.h"
#include "test-check.h"

/* TEST-NET-1, where nothing responds. Opening through a link to it fails,
   so a check that went there would call the link broken. */
#define SHARE_TARGET "\\\\192.0.2.1\\share\\file.txt"

static char *root;

static char *
at (const char *name)
{
	return g_build_filename (root, name, NULL);
}

/* Links name, in the test's folder, to target. */
static void
link_to (const char *name, const char *target, NemoLinkKind kind)
{
	g_autofree char *path = at (name);

	check (nemo_link_create (target, path, NULL, kind, NULL));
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
	NemoFile *file = test_link_file (path);
	/* First, since measuring takes time of its own. */
	gint64 allowed = (gint64) (test_slowness () * G_USEC_PER_SEC);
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
	check (g_get_monotonic_time () - started < allowed);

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

static gboolean
reads (const char *name, const char *want)
{
	g_autofree char *contents = read_through (name);

	return g_strcmp0 (contents, want) == 0;
}

/* The app's own symlinks with / in a relative target. */
static void
check_made_with_slash (void)
{
	char *rel_file = at ("rel-file");
	char *rel_dir = at ("rel-dir");
	char *target = NULL;

	link_to ("rel-file", "sub/target.txt", NEMO_LINK_FILE_SYMLINK);
	link_to ("rel-dir", "sub/dir", NEMO_LINK_DIR_SYMLINK);
	link_to ("other\\up-file", "../sub/target.txt", NEMO_LINK_FILE_SYMLINK);

	check (reads ("rel-file", "target"));
	check (reads ("rel-dir\\in.txt", "inside"));
	check (reads ("other\\up-file", "target"));

	check (nemo_win32_link_leads_somewhere (rel_file));
	check (nemo_win32_link_leads_somewhere (rel_dir));
	check (nemo_win32_link_read_target (rel_file, &target, NULL));
	check (g_strcmp0 (target, "sub\\target.txt") == 0);
	g_free (target);

	expect_broken ("rel-file", FALSE);
	expect_broken ("rel-dir", FALSE);
	expect_broken ("other\\up-file", FALSE);

	g_free (rel_dir);
	g_free (rel_file);
}

/* All made before any is looked at, since some lead through others. */
static const struct {
	const char  *name;
	const char  *target;
	NemoLinkKind kind;
	gboolean     broken;
} symlink_rows[] = {
	{ "gone-file", "nowhere", NEMO_LINK_FILE_SYMLINK, TRUE },
	{ "gone-dir", "nowhere", NEMO_LINK_DIR_SYMLINK, TRUE },
	{ "gone-abs", "C:\\no\\such\\place.txt", NEMO_LINK_FILE_SYMLINK, TRUE },
	/* Through other links. */
	{ "chain-1", "chain-2", NEMO_LINK_FILE_SYMLINK, FALSE },
	{ "chain-2", "good-abs", NEMO_LINK_FILE_SYMLINK, FALSE },
	{ "chain-gone", "gone-file", NEMO_LINK_FILE_SYMLINK, TRUE },
	{ "through-dir", "rel-dir\\in.txt", NEMO_LINK_FILE_SYMLINK, FALSE },
	{ "loop-1", "loop-2", NEMO_LINK_FILE_SYMLINK, TRUE },
	{ "loop-2", "loop-1", NEMO_LINK_FILE_SYMLINK, TRUE },
	/* On a share, directly or by way of another link: not looked into, so not called broken. */
	{ "share", SHARE_TARGET, NEMO_LINK_FILE_SYMLINK, FALSE },
	{ "to-share", "share", NEMO_LINK_FILE_SYMLINK, FALSE },
};

static void
check_symlinks (void)
{
	char *target = at ("sub\\target.txt");
	char *raw_slash = at ("raw-slash");
	char *raw_star = at ("raw-star");
	guint i;

	link_to ("good-abs", target, NEMO_LINK_FILE_SYMLINK);
	/* Windows follows neither of these, so neither may we. */
	check (raw_symlink (raw_slash, "sub/target.txt", FALSE));
	check (!nemo_win32_link_leads_somewhere (raw_slash));
	check (raw_symlink (raw_star, "sub\\*.txt", FALSE));
	for (i = 0; i < G_N_ELEMENTS (symlink_rows); i++) {
		link_to (symlink_rows[i].name, symlink_rows[i].target, symlink_rows[i].kind);
	}

	expect_broken ("good-abs", FALSE);
	expect_broken ("raw-slash", TRUE);
	expect_broken ("raw-star", TRUE);
	for (i = 0; i < G_N_ELEMENTS (symlink_rows); i++) {
		expect_broken (symlink_rows[i].name, symlink_rows[i].broken);
	}
	expect_broken ("sub\\target.txt", FALSE);

	g_free (raw_star);
	g_free (raw_slash);
	g_free (target);
}

/* No privilege needed, so this half runs on any box. */
static void
check_junctions (void)
{
	char *real = at ("sub\\dir");
	char *doomed = at ("doomed");

	g_mkdir (doomed, 0700);
	link_to ("junction-good", real, NEMO_LINK_JUNCTION);
	link_to ("junction-gone", doomed, NEMO_LINK_JUNCTION);
	check (g_rmdir (doomed) == 0);

	expect_broken ("junction-good", FALSE);
	expect_broken ("junction-gone", TRUE);

	/* Nothing takes the .. out of a mount point's path, so one made from a relative target has to have none. */
	{
		char *base = at ("sub");
		char *up = at ("sub\\junction-up");
		char *mark = at ("other\\mark.txt");
		char *target = NULL;

		check (g_file_set_contents (mark, "mark", -1, NULL));
		check (nemo_link_create ("..\\other", up, base, NEMO_LINK_JUNCTION, NULL));
		check (nemo_win32_link_leads_somewhere (up));
		check (reads ("sub\\junction-up\\mark.txt", "mark"));
		check (nemo_win32_link_read_target (up, &target, NULL));
		check (target != NULL && strstr (target, "..") == NULL && g_str_has_suffix (target, "\\other"));
		g_free (target);
		g_free (mark);
		g_free (up);
		g_free (base);
	}
	expect_broken ("sub", FALSE);

	g_free (doomed);
	g_free (real);
}

/* What a mount point's reparse data is, as ReparseBuffer in nemo-link-win32.c has it, with room for the names after it. */
typedef struct {
	DWORD tag;
	WORD  data_length;	/* from substitute_offset on */
	WORD  reserved;
	WORD  substitute_offset;
	WORD  substitute_length;
	WORD  print_offset;
	WORD  print_length;
	WCHAR names[1];
} MountPointBuffer;

/* The reparse point mountvol writes, a mount point whose only name is the volume's, with no print name. The mount manager isn't told, so nothing outside the folder changes. */
static gboolean
raw_volume_mount (const char *folder, const char *volume)
{
	gunichar2 *w_folder = g_utf8_to_utf16 (folder, -1, NULL, NULL, NULL);
	gunichar2 *w_volume = g_utf8_to_utf16 (volume, -1, NULL, NULL, NULL);
	gsize volume_bytes = wcslen ((const wchar_t *) w_volume) * sizeof (WCHAR);
	/* Both names have a 0 after them. */
	gsize total = G_STRUCT_OFFSET (MountPointBuffer, names) + volume_bytes + 2 * sizeof (WCHAR);
	MountPointBuffer *buffer = g_malloc0 (total);
	HANDLE handle;
	DWORD returned = 0;
	gboolean ok = FALSE;

	if (g_mkdir (folder, 0700) == 0) {
		handle = CreateFileW ((LPCWSTR) w_folder, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
		if (handle != INVALID_HANDLE_VALUE) {
			buffer->tag = 0xA0000003;	/* IO_REPARSE_TAG_MOUNT_POINT */
			buffer->data_length = (WORD) (total - G_STRUCT_OFFSET (MountPointBuffer, substitute_offset));
			buffer->substitute_length = (WORD) volume_bytes;
			buffer->print_offset = (WORD) (volume_bytes + sizeof (WCHAR));
			memcpy ((char *) buffer + G_STRUCT_OFFSET (MountPointBuffer, names), w_volume, volume_bytes);
			/* The \\?\ the volume came with is \??\ here. */
			buffer->names[1] = L'?';
			ok = DeviceIoControl (handle, FSCTL_SET_REPARSE_POINT, buffer, (DWORD) total, NULL, 0, &returned, NULL) != 0;
			if (!ok) {
				g_printerr ("couldn't mount %s at %s (error %lu)\n", volume, folder, (unsigned long) GetLastError ());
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

/* The volume is mounted at vol-mount, and below is the test's folder from its root. It opens as a folder, and its target is the volume, in the spelling the rest of Windows takes. */
static void
check_mounted_volume (const char *below, const char *volume)
{
	g_autofree char *mounted = at ("vol-mount");
	g_autofree char *path = g_strdup_printf ("vol-mount\\%s\\sub\\target.txt", below);
	char *target = NULL;

	expect_broken ("vol-mount", FALSE);
	check (reads (path, "target"));

	check (nemo_win32_link_read_target (mounted, &target, NULL));
	check (target != NULL && g_ascii_strcasecmp (target, volume) == 0);
	g_free (target);
}

/* A copy keeping links, as the copy job makes one: the target as read, placed from the folder the original is in. */
static void
check_volume_copy (const char *below)
{
	g_autofree char *mounted = at ("vol-mount");
	g_autofree char *copy = at ("vol-copy");
	g_autofree char *path = g_strdup_printf ("vol-copy\\%s\\sub\\target.txt", below);
	char *target = NULL;

	check (nemo_win32_link_read_target (mounted, &target, NULL));
	check (target != NULL && nemo_link_create (target, copy, root, NEMO_LINK_JUNCTION, NULL));
	g_free (target);
	expect_broken ("vol-copy", FALSE);
	check (reads (path, "target"));
}

/* A junction to a folder on the volume, spelled by the volume's name. And a volume that isn't there can't be placed, so it isn't called broken. */
static void
check_volume_folder (const char *below, const char *volume)
{
	g_autofree char *folder = g_strdup_printf ("%s%s\\sub\\dir", volume, below);
	g_autofree char *gone = at ("vol-gone");

	link_to ("vol-folder", folder, NEMO_LINK_JUNCTION);
	expect_broken ("vol-folder", FALSE);
	check (reads ("vol-folder\\in.txt", "inside"));

	check (raw_volume_mount (gone, "\\\\?\\Volume{00000000-0000-0000-0000-000000000000}\\"));
	expect_broken ("vol-gone", FALSE);
}

/* Names past the mount point are still read. */
static void
check_past_mount (const char *below)
{
	g_autofree char *there = g_strdup_printf ("vol-mount\\%s\\sub\\target.txt", below);
	g_autofree char *missing = g_strdup_printf ("vol-mount\\%s\\sub\\missing.txt", below);

	link_to ("through-vol", there, NEMO_LINK_FILE_SYMLINK);
	link_to ("through-vol-gone", missing, NEMO_LINK_FILE_SYMLINK);
	expect_broken ("through-vol", FALSE);
	expect_broken ("through-vol-gone", TRUE);
}

/* A folder with a volume mounted in it. The volume is the one the test's own folder is on, so where things are on it is known. Its name was read as one in the folder the mount point is in, so it read as broken, and a link copy of it led there. */
static void
check_volume_mount (gboolean symlinks)
{
	wchar_t w_mount[MAX_PATH], w_volume[64];
	gunichar2 *w_root = g_utf8_to_utf16 (root, -1, NULL, NULL, NULL);
	g_autofree char *mount = NULL;
	g_autofree char *volume = NULL;
	g_autofree char *mounted = at ("vol-mount");
	const char *below;

	check (GetVolumePathNameW ((LPCWSTR) w_root, w_mount, G_N_ELEMENTS (w_mount)));
	check (GetVolumeNameForVolumeMountPointW (w_mount, w_volume, G_N_ELEMENTS (w_volume)));
	g_free (w_root);
	mount = g_utf16_to_utf8 ((const gunichar2 *) w_mount, -1, NULL, NULL, NULL);
	volume = g_utf16_to_utf8 ((const gunichar2 *) w_volume, -1, NULL, NULL, NULL);
	check (mount != NULL && volume != NULL && g_str_has_suffix (mount, "\\"));
	if (mount == NULL || volume == NULL) {
		return;
	}

	/* The test's folder from the volume's root, such as Users\x\AppData\Local\Temp\nemo-link-end-test-1. */
	check (g_ascii_strncasecmp (root, mount, strlen (mount)) == 0);
	below = root + strlen (mount);

	if (!raw_volume_mount (mounted, volume)) {
		failures++;
		return;
	}

	check_mounted_volume (below, volume);
	check_volume_copy (below);
	check_volume_folder (below, volume);
	if (symlinks) {
		check_past_mount (below);
	}

	unmount ("vol-gone");
	unmount ("vol-folder");
	unmount ("vol-copy");
	unmount ("vol-mount");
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

	file = test_link_file (link);
	check (!nemo_file_is_broken_symbolic_link (file));
	check (g_remove (target) == 0);
	check (!nemo_file_is_broken_symbolic_link (file));

	info = test_link_info (link);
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
