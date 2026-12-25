/* Exercises Windows .lnk shortcut creation through nemo_shortcut_win32_create: make a
 * shortcut to a real file, then load it back through the shell IShellLinkW to
 * confirm the stored target round-trips. Windows-only. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-shortcut-win32.h>
#include <libnemo-private/nemo-link-win32.h>
#include <libnemo-private/nemo-lnk.h>

#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <objidl.h>

#include "test-scratch.h"
#include "test-check.h"
#include "test-wine.h"

/* Which kind of reparse point a path is, or 0 if it isn't one. The find data
 * has the tag in dwReserved0 whenever the reparse attribute is set. */
static DWORD
reparse_tag_of (const char *path)
{
	gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);
	WIN32_FIND_DATAW data;
	HANDLE find;
	DWORD tag = 0;

	if (wide == NULL) {
		return 0;
	}

	find = FindFirstFileW ((LPCWSTR) wide, &data);
	if (find != INVALID_HANDLE_VALUE) {
		if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
			tag = data.dwReserved0;
		}
		FindClose (find);
	}

	g_free (wide);
	return tag;
}

/* The shell always reports canonical long paths, while TEMP on a stock Windows
 * box is often still the 8.3 short form, such as C:\Users\COLLIE~1\..., which is what
 * g_dir_make_tmp builds on. Compare both sides on the long form or a
 * good shortcut reads as a mismatch. Falls back to the input unchanged, so a
 * path the API won't expand still gets compared rather than dropped. */
static char *
long_path (const char *path)
{
	gunichar2 *w_in;
	wchar_t *buf;
	DWORD needed;
	char *ret;

	w_in = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);
	if (w_in == NULL) {
		return g_strdup (path);
	}

	needed = GetLongPathNameW ((LPCWSTR) w_in, NULL, 0);
	if (needed == 0) {
		g_free (w_in);
		return g_strdup (path);
	}

	buf = g_new (wchar_t, needed);
	if (GetLongPathNameW ((LPCWSTR) w_in, buf, needed) == 0) {
		ret = g_strdup (path);
	} else {
		ret = g_utf16_to_utf8 ((const gunichar2 *) buf, -1, NULL, NULL, NULL);
		if (ret == NULL) {
			ret = g_strdup (path);
		}
	}

	g_free (buf);
	g_free (w_in);
	return ret;
}

/* Has the shell load a .lnk. Whether it worked, close_link has to follow. */
static gboolean
open_link (const char *lnk_path, IShellLinkW **link, IPersistFile **pf)
{
	g_autofree gunichar2 *w_lnk = g_utf8_to_utf16 (lnk_path, -1, NULL, NULL, NULL);

	*link = NULL;
	*pf = NULL;
	CoInitializeEx (NULL, COINIT_APARTMENTTHREADED);

	return w_lnk != NULL &&
	       SUCCEEDED (CoCreateInstance (&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **) link)) &&
	       SUCCEEDED (IShellLinkW_QueryInterface (*link, &IID_IPersistFile, (void **) pf)) &&
	       SUCCEEDED (IPersistFile_Load (*pf, (LPCOLESTR) w_lnk, STGM_READ));
}

static void
close_link (IShellLinkW *link, IPersistFile *pf)
{
	if (pf != NULL) {
		IPersistFile_Release (pf);
	}
	if (link != NULL) {
		IShellLinkW_Release (link);
	}
	CoUninitialize ();
}

/* Read the target a .lnk points at, via the shell. That proves it's a loadable
 * shortcut rather than an arbitrary file we wrote. */
static char *
resolve_target (const char *lnk_path)
{
	IShellLinkW *link;
	IPersistFile *pf;
	wchar_t buf[MAX_PATH];
	char *ret = NULL;

	if (open_link (lnk_path, &link, &pf) && SUCCEEDED (IShellLinkW_GetPath (link, buf, MAX_PATH, NULL, 0))) {
		ret = g_utf16_to_utf8 ((const gunichar2 *) buf, -1, NULL, NULL, NULL);
	}
	close_link (link, pf);

	return ret;
}

/* The shell stores a target in its long form, so a temp folder reached by an
 * 8.3 name comes back spelled differently from what was handed in. */
static gboolean
same_path (const char *a, const char *b)
{
	char *long_a, *long_b;
	gboolean same;

	if (a == NULL || b == NULL) {
		return FALSE;
	}

	long_a = long_path (a);
	long_b = long_path (b);
	same = g_ascii_strcasecmp (long_a, long_b) == 0;

	g_free (long_a);
	g_free (long_b);
	return same;
}

/* Through the public read helper. */
static gboolean
target_is (const char *lnk_path, const char *want)
{
	g_autofree char *target = NULL;
	g_autoptr (GError) error = NULL;

	return nemo_shortcut_win32_read (lnk_path, &target, &error) && error == NULL && same_path (target, want);
}

/* Whether the call that gave ok failed, and said why. The caller reads error->message straight off the failure path. */
static gboolean
refused (gboolean ok, GError **error)
{
	return !ok && *error != NULL && (*error)->message != NULL;
}

/* Not g_file_test: its symlink test always returns FALSE on
 * Windows. GIO reads the reparse point and doesn't. */
static gboolean
is_link (const char *path)
{
	g_autoptr (GFile) file = g_file_new_for_path (path);
	g_autoptr (GFileInfo) info = g_file_query_info (file, G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);

	return info != NULL && g_file_info_get_is_symlink (info);
}

/* NULL unsets it. Returns: (transfer full) (nullable): the old one */
static char *
set_local_app_data (const char *value)
{
	char *old = g_strdup (g_getenv ("LOCALAPPDATA"));

	if (value != NULL) {
		g_setenv ("LOCALAPPDATA", value, TRUE);
	} else {
		g_unsetenv ("LOCALAPPDATA");
	}

	return old;
}

/* Every field in a shortcut reads back as written, and an edit of the
 * target and the arguments is written to the file while the rest stays. */
static void
test_info_round_trip (const char *dir, const char *target)
{
	char *lnk = g_build_filename (dir, "edited.lnk", NULL);
	char *other = g_build_filename (dir, "other.txt", NULL);
	NemoShortcutInfo info;
	GError *error = NULL;

	check (g_file_set_contents (other, "other", -1, NULL));
	check (nemo_shortcut_win32_create (target, lnk, dir, "--flag one", "a comment", &error));
	check (error == NULL);

	check (nemo_shortcut_win32_read_info (lnk, &info, &error));
	check (error == NULL);
	check (same_path (info.target, target));
	check (g_strcmp0 (info.arguments, "--flag one") == 0);
	check (same_path (info.working_dir, dir));
	check (g_strcmp0 (info.description, "a comment") == 0);

	g_free (info.target);
	g_free (info.arguments);
	info.target = g_strdup (other);
	info.arguments = g_strdup ("");
	check (nemo_shortcut_win32_update (lnk, &info, NEMO_SHORTCUT_FIELD_TARGET | NEMO_SHORTCUT_FIELD_ARGUMENTS, &error));
	check (error == NULL);
	nemo_shortcut_info_clear (&info);

	check (nemo_shortcut_win32_read_info (lnk, &info, &error));
	check (same_path (info.target, other));
	check (g_strcmp0 (info.arguments, "") == 0);
	check (g_strcmp0 (info.description, "a comment") == 0);
	nemo_shortcut_info_clear (&info);

	/* a shortcut with no file target still opens */
	info.target = g_strdup ("");
	info.arguments = g_strdup ("");
	info.working_dir = g_strdup ("");
	info.description = g_strdup ("bare");
	check (nemo_shortcut_win32_update (lnk, &info, NEMO_SHORTCUT_FIELD_ALL, &error));
	nemo_shortcut_info_clear (&info);
	check (nemo_shortcut_win32_read_info (lnk, &info, &error));
	check (g_strcmp0 (info.target, "") == 0);
	check (g_strcmp0 (info.description, "bare") == 0);
	nemo_shortcut_info_clear (&info);

	g_clear_error (&error);
	g_free (other);
	g_free (lnk);
}

/* A shortcut the way one made off Windows is written: the header, then only a
   relative path. No item id list and no LinkInfo, so the shell finds nothing. */
static void
write_foreign_lnk (const char *lnk_path, const char *relative, gboolean is_dir)
{
	GByteArray *bytes = g_byte_array_new ();
	static const guint8 clsid[16] = {
		0x01, 0x14, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
		0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46
	};
	guint8 header[0x4c] = { 0x4c };
	glong units = 0;
	gunichar2 *wide = g_utf8_to_utf16 (relative, -1, NULL, &units, NULL);
	guint8 count[2] = { units & 0xff, units >> 8 };

	memcpy (header + 4, clsid, sizeof clsid);
	header[20] = 0x08 | 0x80;              /* relative path, Unicode */
	header[24] = is_dir ? 0x10 : 0x20;     /* the target's attributes */
	header[60] = 1;                        /* SW_SHOWNORMAL */
	g_byte_array_append (bytes, header, sizeof header);
	g_byte_array_append (bytes, count, 2);
	g_byte_array_append (bytes, (const guint8 *) wide, units * 2);
	g_byte_array_append (bytes, (const guint8 *) "\0\0\0\0", 4);

	check (g_file_set_contents (lnk_path, (const char *) bytes->data, bytes->len, NULL));
	g_byte_array_unref (bytes);
	g_free (wide);
}

/* A shortcut to the Recycle Bin: an item id list and no path at all. */
static void
write_bin_lnk (const char *lnk_path)
{
	gunichar2 *w_lnk = g_utf8_to_utf16 (lnk_path, -1, NULL, NULL, NULL);
	IShellLinkW *link = NULL;
	IPersistFile *pf = NULL;
	PIDLIST_ABSOLUTE bin = NULL;

	CoInitializeEx (NULL, COINIT_APARTMENTTHREADED);
	check (SUCCEEDED (SHGetSpecialFolderLocation (NULL, CSIDL_BITBUCKET, &bin)) && bin != NULL);
	check (SUCCEEDED (CoCreateInstance (&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **) &link)));
	if (link != NULL && bin != NULL) {
		check (SUCCEEDED (IShellLinkW_SetIDList (link, bin)));
		IShellLinkW_SetDescription (link, L"bin");
		check (SUCCEEDED (IShellLinkW_QueryInterface (link, &IID_IPersistFile, (void **) &pf)));
		check (pf != NULL && SUCCEEDED (IPersistFile_Save (pf, (LPCOLESTR) w_lnk, TRUE)));
	}
	if (pf != NULL) {
		IPersistFile_Release (pf);
	}
	if (link != NULL) {
		IShellLinkW_Release (link);
	}
	CoTaskMemFree (bin);
	CoUninitialize ();
	g_free (w_lnk);
}

/* Whether the shortcut still points at the Recycle Bin. */
static gboolean
points_at_bin (const char *lnk_path)
{
	IShellLinkW *link;
	IPersistFile *pf;
	PIDLIST_ABSOLUTE bin = NULL, got = NULL;
	gboolean same = FALSE;

	if (open_link (lnk_path, &link, &pf) &&
	    SUCCEEDED (SHGetSpecialFolderLocation (NULL, CSIDL_BITBUCKET, &bin)) &&
	    IShellLinkW_GetIDList (link, &got) == S_OK && got != NULL) {
		same = ILIsEqual (bin, got);
	}
	CoTaskMemFree (got);
	CoTaskMemFree (bin);
	close_link (link, pf);

	return same;
}

static void
edit_comment (const char *lnk, const char *comment)
{
	NemoShortcutInfo info;
	GError *error = NULL;

	check (nemo_shortcut_win32_read_info (lnk, &info, &error));
	g_free (info.description);
	info.description = g_strdup (comment);
	check (nemo_shortcut_win32_update (lnk, &info, NEMO_SHORTCUT_FIELD_DESCRIPTION, &error));
	check (error == NULL);
	g_clear_error (&error);
	nemo_shortcut_info_clear (&info);
}

/* Editing one field writes only that one. A target with no path, a variable in the path, and one made off Windows each read back as they were after the comment changes. A changed target takes a new relative path with it. */
static void
test_edit_keeps_target (const char *dir)
{
	g_autofree char *bin_lnk = g_build_filename (dir, "bin.lnk", NULL);
	g_autofree char *foreign_lnk = g_build_filename (dir, "keep foreign.lnk", NULL);
	g_autofree char *env_lnk = g_build_filename (dir, "env.lnk", NULL);
	g_autofree char *doc = g_build_filename (dir, "keep.txt", NULL);
	g_autofree char *sub = g_build_filename (dir, "keep-sub", NULL);
	g_autofree char *moved = g_build_filename (sub, "moved.txt", NULL);
	g_autofree char *saved = NULL;
	g_autofree char *ours = NULL;
	g_autoptr (GError) error = NULL;
	NemoShortcutInfo info;
	NemoLnk lnk;

	check (g_file_set_contents (doc, "doc", -1, NULL));
	g_mkdir_with_parents (sub, 0700);
	check (g_file_set_contents (moved, "moved", -1, NULL));

	write_bin_lnk (bin_lnk);
	check (points_at_bin (bin_lnk));
	check (nemo_shortcut_win32_read_info (bin_lnk, &info, &error));
	check (g_strcmp0 (info.target, "") == 0);
	nemo_shortcut_info_clear (&info);
	edit_comment (bin_lnk, "still the bin");
	check (points_at_bin (bin_lnk));
	check (nemo_shortcut_win32_read_info (bin_lnk, &info, &error));
	check (g_strcmp0 (info.description, "still the bin") == 0);
	nemo_shortcut_info_clear (&info);

	/* One made off Windows, with only a relative path. */
	write_foreign_lnk (foreign_lnk, "keep.txt", FALSE);
	edit_comment (foreign_lnk, "foreign");
	/* Wine's shell writes the path it found in place of the relative one. */
	if (!test_under_wine ()) {
		check (nemo_lnk_read (foreign_lnk, &lnk));
		check (g_strcmp0 (lnk.relative_path, "keep.txt") == 0 || g_strcmp0 (lnk.relative_path, ".\\keep.txt") == 0);
		nemo_lnk_clear (&lnk);
	}
	check (target_is (foreign_lnk, doc));

	/* A variable stands for the folder, as in test_parts. Wine's shell writes no variable and no relative path. */
	saved = set_local_app_data (dir);
	check (nemo_shortcut_win32_create_paths (doc, env_lnk, TRUE, NULL));
	if (!test_under_wine ()) {
		check (nemo_shortcut_win32_read_info (env_lnk, &info, &error));
		check (info.target != NULL && strchr (info.target, '%') != NULL);
		nemo_shortcut_info_clear (&info);
		edit_comment (env_lnk, "kept");
		check (nemo_lnk_read (env_lnk, &lnk));
		check (lnk.env_path != NULL && strchr (lnk.env_path, '%') != NULL);
		nemo_lnk_clear (&lnk);
	}

	check (nemo_shortcut_win32_read_info (env_lnk, &info, &error));
	g_free (info.target);
	info.target = g_strdup (moved);
	check (nemo_shortcut_win32_update (env_lnk, &info, NEMO_SHORTCUT_FIELD_TARGET, &error));
	nemo_shortcut_info_clear (&info);
	check (target_is (env_lnk, moved));
	if (!test_under_wine ()) {
		check (nemo_lnk_read (env_lnk, &lnk));
		check (lnk.relative_path != NULL && strstr (lnk.relative_path, "moved.txt") != NULL);
		nemo_lnk_clear (&lnk);
	}

	ours = set_local_app_data (saved);
}

/* The shell can't place one of those, so the target comes from the relative
   path, and callers are told the shell couldn't. */
static void
test_foreign (const char *dir)
{
	char *sub = g_build_filename (dir, "foreign", "target", NULL);
	char *links = g_build_filename (dir, "foreign", "links", NULL);
	char *doc = g_build_filename (sub, "doc.txt", NULL);
	char *doc_lnk = g_build_filename (links, "doc.txt.lnk", NULL);
	char *dir_lnk = g_build_filename (links, "target.lnk", NULL);
	char *dead_lnk = g_build_filename (links, "dead.lnk", NULL);
	char *target = NULL;
	gboolean by_shell = TRUE;

	g_mkdir_with_parents (sub, 0700);
	g_mkdir_with_parents (links, 0700);
	check (g_file_set_contents (doc, "doc", -1, NULL));
	write_foreign_lnk (doc_lnk, "..\\target\\doc.txt", FALSE);
	write_foreign_lnk (dir_lnk, "..\\target", TRUE);
	write_foreign_lnk (dead_lnk, "..\\target\\gone.txt", FALSE);

	check (nemo_shortcut_win32_read_target (doc_lnk, &target, &by_shell, NULL));
	/* Wine's shell follows the relative path itself. */
	check (!by_shell || test_under_wine ());
	check (target != NULL && same_path (target, doc));
	g_clear_pointer (&target, g_free);

	check (target_is (dir_lnk, sub));
	check (nemo_shortcut_win32_target_is_dir (dir_lnk, 1));
	check (!nemo_shortcut_win32_target_is_dir (doc_lnk, 1));

	/* Nothing there: no target, not a guess. */
	check (!nemo_shortcut_win32_read (dead_lnk, &target, NULL));
	check (target == NULL);

	/* One the shell made says so. */
	g_unlink (dead_lnk);
	check (nemo_shortcut_win32_create (doc, dead_lnk, NULL, NULL, NULL, NULL));
	by_shell = FALSE;
	check (nemo_shortcut_win32_read_target (dead_lnk, &target, &by_shell, NULL));
	check (by_shell);
	g_free (target);

	g_free (doc);
	g_free (doc_lnk);
	g_free (dir_lnk);
	g_free (dead_lnk);
	g_free (sub);
	g_free (links);
}

/* With and without the portable path, read back the way the app reads a
 * shortcut, and the shell can follow it. */
static void
check_parts (const char *doc, const char *lnk, gboolean with_portable)
{
	NemoLnk info;
	char *target = NULL;
	gboolean by_shell = FALSE;

	g_unlink (lnk);
	check (nemo_shortcut_win32_create_paths (doc, lnk, with_portable, NULL));
	check (nemo_lnk_read (lnk, &info));
	check (info.local_path != NULL);
	/* Wine's shell writes neither the relative path nor the variable. */
	if (!test_under_wine ()) {
		check (info.relative_path != NULL);
		check ((info.env_path != NULL) == with_portable);
	}
	nemo_lnk_clear (&info);

	check (nemo_shortcut_win32_read_target (lnk, &target, &by_shell, NULL));
	check (by_shell);
	check (target != NULL && same_path (target, doc));
	g_free (target);
	g_unlink (lnk);
}

static void
test_parts (const char *dir)
{
	char *doc = g_build_filename (dir, "parts.txt", NULL);
	char *lnk = g_build_filename (dir, "parts.lnk", NULL);
	char *portable = nemo_lnk_portable_path (doc);
	g_autofree char *saved = NULL;
	g_autofree char *ours = NULL;
	NemoLnk info;

	check (g_file_set_contents (doc, "doc", -1, NULL));

	/* A shortcut with only the portable path, which was the only way a
	   plain path went in that block, can no longer be asked for since the
	   path choice went, per backlog 2026092813381440.

	check (nemo_shortcut_win32_create_parts (doc, lnk, NEMO_LNK_PORTABLE, NULL));
	check (nemo_lnk_read (lnk, &info));
	check (info.env_path != NULL &&
	       g_ascii_strcasecmp (info.env_path, portable != NULL ? portable : doc) == 0);
	nemo_lnk_clear (&info);
	by_shell = FALSE;
	check (nemo_shortcut_win32_read_target (lnk, &target, &by_shell, NULL));
	check (by_shell && target != NULL && same_path (target, doc));
	g_clear_pointer (&target, g_free);
	g_unlink (lnk);
	*/

	/* From here on a variable covers it, whatever the box. */
	saved = set_local_app_data (dir);
	g_free (portable);
	portable = nemo_lnk_portable_path (doc);
	check (g_strcmp0 (portable, "%LOCALAPPDATA%\\parts.txt") == 0);

	check_parts (doc, lnk, FALSE);
	check_parts (doc, lnk, TRUE);
	/* Shortcuts without the absolute or the relative path went with the
	   path choice, per backlog 2026092813381440.
	check_parts (doc, lnk, NEMO_LNK_ABSOLUTE, TRUE);
	check_parts (doc, lnk, NEMO_LNK_PORTABLE, TRUE);
	check_parts (doc, lnk, NEMO_LNK_PORTABLE | NEMO_LNK_RELATIVE, TRUE);
	check_parts (doc, lnk, NEMO_LNK_RELATIVE, FALSE);
	*/

	/* The variable is kept as written, not expanded. */
	check (nemo_shortcut_win32_create_paths (doc, lnk, TRUE, NULL));
	check (nemo_lnk_read (lnk, &info));
	if (test_under_wine ()) {
		g_print ("SKIP relative and portable paths (wine's shell writes neither)\n");
	} else {
		check (g_strcmp0 (info.env_path, portable) == 0);
	}
	nemo_lnk_clear (&info);

	ours = set_local_app_data (saved);
	g_free (portable);
	g_free (lnk);
	g_free (doc);
}

static NemoShortcutOpen
open_action (const char *path, char **target)
{
	NemoShortcutOpen action;

	g_free (*target);
	action = nemo_shortcut_win32_open_action (path, target);
	g_print ("  open %s -> %d %s\n", path, action, *target != NULL ? *target : "");
	return action;
}

/* What a double-click on a shortcut does, decided before anything is started:
 * a folder opens in the tab, anything the shell can place goes to the shell
 * with the shortcut itself, and a file only this program can place opens here. */
static void
test_open_action (const char *dir)
{
	g_autofree char *base = g_build_filename (dir, "open", NULL);
	g_autofree char *folder = g_build_filename (base, "folder", NULL);
	g_autofree char *doc = g_build_filename (base, "doc.txt", NULL);
	g_autofree char *gone = g_build_filename (base, "gone.txt", NULL);
	g_autofree char *folder_lnk = g_build_filename (base, "folder.lnk", NULL);
	g_autofree char *doc_lnk = g_build_filename (base, "doc.lnk", NULL);
	g_autofree char *gone_lnk = g_build_filename (base, "gone.lnk", NULL);
	g_autofree char *program_lnk = g_build_filename (base, "program.lnk", NULL);
	g_autofree char *chain_lnk = g_build_filename (base, "chain.lnk", NULL);
	g_autofree char *foreign_lnk = g_build_filename (base, "foreign.lnk", NULL);
	g_autofree char *loop_lnk = g_build_filename (base, "loop.lnk", NULL);
	g_autofree char *notepad = g_build_filename (g_getenv ("SystemRoot") != NULL ? g_getenv ("SystemRoot") : "C:\\Windows", "notepad.exe", NULL);
	g_autofree char *target = NULL;

	g_mkdir_with_parents (folder, 0700);
	check (g_file_set_contents (doc, "doc", -1, NULL));
	check (g_file_set_contents (gone, "gone", -1, NULL));

	check (nemo_shortcut_win32_create (folder, folder_lnk, NULL, NULL, NULL, NULL));
	check (nemo_shortcut_win32_create (doc, doc_lnk, NULL, NULL, NULL, NULL));
	check (nemo_shortcut_win32_create (gone, gone_lnk, NULL, NULL, NULL, NULL));
	check (nemo_shortcut_win32_create (notepad, program_lnk, base, doc, NULL, NULL));
	check (nemo_shortcut_win32_create (folder_lnk, chain_lnk, NULL, NULL, NULL, NULL));
	write_foreign_lnk (foreign_lnk, "doc.txt", FALSE);
	write_foreign_lnk (loop_lnk, "loop.lnk", FALSE);
	g_unlink (gone);

	check (open_action (doc, &target) == NEMO_SHORTCUT_OPEN_NOT_A_SHORTCUT);
	check (target == NULL);

	check (open_action (folder_lnk, &target) == NEMO_SHORTCUT_OPEN_HERE);
	check (target != NULL && same_path (target, folder));

	/* The shell reads the arguments, Start in and window state from the
	   shortcut; none of that survives being reduced to a path. */
	check (open_action (doc_lnk, &target) == NEMO_SHORTCUT_OPEN_BY_SHELL);
	check (target == NULL);
	check (open_action (program_lnk, &target) == NEMO_SHORTCUT_OPEN_BY_SHELL);
	check (target == NULL);

	/* Nothing to open here, so the shell is the one to say so. */
	check (open_action (gone_lnk, &target) == NEMO_SHORTCUT_OPEN_BY_SHELL);
	check (target == NULL);

	check (open_action (chain_lnk, &target) == NEMO_SHORTCUT_OPEN_HERE);
	check (target != NULL && same_path (target, folder));

	/* Made off Windows: the shell can't place it, so it opens here. Wine's
	   shell follows the relative path, so there it goes to the shell. */
	if (test_under_wine ()) {
		check (open_action (foreign_lnk, &target) == NEMO_SHORTCUT_OPEN_BY_SHELL);
	} else {
		check (open_action (foreign_lnk, &target) == NEMO_SHORTCUT_OPEN_HERE);
		check (target != NULL && same_path (target, doc));
	}

	/* A shortcut to itself ends, and never hands a shortcut back to be
	   opened again. */
	check (open_action (loop_lnk, &target) == NEMO_SHORTCUT_OPEN_BY_SHELL);
	check (target == NULL);
}

static void
check_create (const char *dir, const char *target)
{
	g_autofree char *lnk = g_build_filename (dir, "shortcut.lnk", NULL);
	g_autofree char *resolved = NULL;
	g_autoptr (GError) error = NULL;

	check (nemo_shortcut_win32_create (target, lnk, NULL, NULL, "test shortcut", &error));
	check (error == NULL);
	check (g_file_test (lnk, G_FILE_TEST_EXISTS));

	resolved = resolve_target (lnk);
	check (same_path (resolved, target));
	check (target_is (lnk, target));
}

/* Creating over something that already exists must report the clash rather
 * than overwrite it - the caller relies on G_IO_ERROR_EXISTS to retry under
 * a free name, and anything already at that path must survive untouched. */
static void
check_name_taken (const char *dir, const char *target)
{
	g_autofree char *occupied = g_build_filename (dir, "occupied.lnk", NULL);
	g_autofree char *contents = NULL;
	g_autoptr (GError) error = NULL;

	check (g_file_set_contents (occupied, "do not clobber", -1, NULL));

	check (refused (nemo_shortcut_win32_create (target, occupied, NULL, NULL, NULL, &error), &error));
	check (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS));

	check (g_file_get_contents (occupied, &contents, NULL, NULL));
	check (g_strcmp0 (contents, "do not clobber") == 0);
}

/* A target past MAX_PATH has to be refused, and refused with an error. The
 * shell won't store one, since SetPath rejects it, so a create that ignores
 * that result writes a .lnk pointing at nothing and reports success, which
 * is a dead shortcut the user was never told about. Long paths are enabled
 * on plenty of boxes, so the target itself is ordinary. */
static void
check_too_long (const char *dir)
{
	GString *deep = g_string_new (dir);
	g_autofree char *long_target = NULL;
	g_autofree char *lnk = g_build_filename (dir, "long.lnk", NULL);
	g_autoptr (GError) error = NULL;
	int i;

	for (i = 0; i < 12; i++) {
		g_string_append_printf (deep, "\\level-%02d-padded-out-to-length", i);
	}
	g_string_append (deep, "\\deep-target.txt");
	long_target = g_string_free (deep, FALSE);
	check (strlen (long_target) > MAX_PATH);

	check (refused (nemo_shortcut_win32_create (long_target, lnk, NULL, NULL, NULL, &error), &error));

	/* Nothing left behind to double-click. */
	check (!g_file_test (lnk, G_FILE_TEST_EXISTS));
}

static void
check_no_folder (const char *dir, const char *target)
{
	g_autofree char *nested = g_build_filename (dir, "no-such-dir", "x.lnk", NULL);
	g_autoptr (GError) error = NULL;

	check (refused (nemo_shortcut_win32_create (target, nested, NULL, NULL, NULL, &error), &error));
}

/* The point of handing the shortcut itself to the shell rather than its
 * target: the arguments and the working directory come along. Both are
 * checked at once by writing to a relative name - it can only be written in the
 * shortcut's working directory. */
static void
check_launch (const char *dir)
{
	const char *shell = g_getenv ("COMSPEC");
	g_autofree char *lnk = g_build_filename (dir, "run.lnk", NULL);
	g_autofree char *stamp = g_build_filename (dir, "stamp.txt", NULL);
	g_autoptr (GError) error = NULL;
	gint64 until;

	if (shell == NULL) {
		shell = "C:\\windows\\system32\\cmd.exe";
	}

	check (nemo_shortcut_win32_create (shell, lnk, dir, "/c echo carried > stamp.txt", NULL, &error));
	check (error == NULL);
	g_clear_error (&error);
	if (!g_file_test (lnk, G_FILE_TEST_EXISTS)) {
		return;
	}

	check (nemo_shortcut_win32_launch (lnk, &error));
	check (error == NULL);

	/* The shell returns as soon as it has started the process. */
	until = test_deadline (10);
	while (!g_file_test (stamp, G_FILE_TEST_EXISTS) && g_get_monotonic_time () < until) {
		g_usleep (250000);
	}
	check (g_file_test (stamp, G_FILE_TEST_EXISTS));
}

/* Opening a shortcut that isn't there must fail with something to show,
 * not report success into a void. Nothing is launched: the shell has
 * nothing to open and returns before it starts anything. */
static void
check_launch_missing (const char *dir)
{
	g_autofree char *missing = g_build_filename (dir, "not-here.lnk", NULL);
	g_autoptr (GError) error = NULL;

	check (refused (nemo_shortcut_win32_launch (missing, &error), &error));
}

/* The other kind of link. Windows wants Developer Mode or an elevated run
 * for this, so on a box that has neither there is nothing to check but the
 * refusal itself. */
static void
check_symlink (const char *dir, const char *target)
{
	g_autofree char *sym = g_build_filename (dir, "symlink-to-target", NULL);
	g_autofree char *back = NULL;
	g_autoptr (GError) error = NULL;
	gboolean made = nemo_win32_link_create_default (target, sym, &error);

	check (made == nemo_win32_link_symlinks_allowed ());
	if (!made) {
		check (error != NULL);
		g_print ("SKIP symlink contents (this box does not allow symlinks)\n");
		return;
	}

	check (is_link (sym));
	check (g_file_get_contents (sym, &back, NULL, NULL));
	check (back != NULL);

	/* A name already taken has to read as a clash, or the caller
	 * can't uniquify it and gives up. */
	g_clear_error (&error);
	check (refused (nemo_win32_link_create_default (target, sym, &error), &error));
	check (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS));
}

/* A link to a folder is a junction, which Windows allows with no privilege
 * at all - so this one has to work whatever the box is set to. Wine has
 * no junctions. */
static void
check_junction (const char *dir)
{
	g_autofree char *folder = g_build_filename (dir, "folder", NULL);
	g_autofree char *inside = g_build_filename (folder, "inside.txt", NULL);
	g_autofree char *link = g_build_filename (dir, "link-to-folder", NULL);
	g_autofree char *through = g_build_filename (link, "inside.txt", NULL);
	g_autofree char *back = NULL;
	g_autoptr (GError) error = NULL;

	if (test_under_wine ()) {
		g_print ("SKIP junction (wine refuses one)\n");
		return;
	}

	check (g_mkdir (folder, 0755) == 0);
	check (g_file_set_contents (inside, "junction", -1, NULL));

	check (nemo_win32_link_create_default (folder, link, &error));
	check (error == NULL);

	/* Reads through to the target, and is a reparse point rather than a
	 * second copy of the folder. */
	check (g_file_get_contents (through, &back, NULL, NULL));
	check (g_strcmp0 (back, "junction") == 0);
	check (is_link (link));

	/* And a junction specifically, not a symlink. This box runs elevated,
	 * so a symlink would have worked too and every other check here would
	 * still pass - the tag is the only thing that tells them apart. */
	check (reparse_tag_of (link) == IO_REPARSE_TAG_MOUNT_POINT);

	/* A taken name still has to read as a clash so the caller can
	 * uniquify it. */
	g_clear_error (&error);
	check (refused (nemo_win32_link_create_default (folder, link, &error), &error));
	check (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS));

	/* Removing the link must not take the target's contents with it. */
	check (g_rmdir (link) == 0);
	check (g_file_test (inside, G_FILE_TEST_EXISTS));
}

int
main (void)
{
	g_autofree char *dir = test_scratch_dir ("nemo-lnk-XXXXXX", NULL);
	g_autofree char *target = NULL;

	g_assert (dir != NULL);
	target = g_build_filename (dir, "target.txt", NULL);
	check (g_file_set_contents (target, "hello", -1, NULL));

	test_info_round_trip (dir, target);
	test_edit_keeps_target (dir);
	test_foreign (dir);
	test_parts (dir);
	test_open_action (dir);
	check_create (dir, target);
	check_name_taken (dir, target);
	check_too_long (dir);
	check_no_folder (dir, target);
	check_launch (dir);
	check_launch_missing (dir);
	check_symlink (dir, target);
	check_junction (dir);

	if (failures == 0) {
		g_print ("shortcut-win32: all checks passed\n");
	}
	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
