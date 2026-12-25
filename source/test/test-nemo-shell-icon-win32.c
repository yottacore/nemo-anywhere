/* The shell's icon for a shortcut: a real picture at each size, its target's
 * rather than one generic icon, and cached. One whose target or icon is on a
 * share gets the icon for the target's name, and the views' lookup returns at
 * once and finds the icon off the main thread. */

#include <config.h>

#include <string.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <libnemo-private/nemo-lnk.h>
#include <libnemo-private/nemo-shell-icon-win32.h>
#include <libnemo-private/nemo-shortcut-win32.h>

#define COBJMACROS
#include <windows.h>
#include <shlobj.h>

#include "test-bytes.h"
#include "test-check.h"
#include "test-scratch.h"


/* Says each one, passed or not. */
static void
expect (gboolean ok, const char *what)
{
	g_print ("%s: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok) {
		failures++;
	}
}

static gboolean
has_visible_pixels (GdkPixbuf *pixbuf)
{
	const guchar *pixels = gdk_pixbuf_get_pixels (pixbuf);
	gint stride = gdk_pixbuf_get_rowstride (pixbuf);
	gint w = gdk_pixbuf_get_width (pixbuf);
	gint h = gdk_pixbuf_get_height (pixbuf);
	gint x, y, seen = 0;

	if (!gdk_pixbuf_get_has_alpha (pixbuf)) {
		return TRUE;
	}

	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			if (pixels[y * stride + x * 4 + 3] > 128) {
				seen++;
			}
		}
	}

	return seen > (w * h) / 10;
}

static gboolean
same_picture (GdkPixbuf *a, GdkPixbuf *b)
{
	gint h = gdk_pixbuf_get_height (a);
	gint stride = gdk_pixbuf_get_rowstride (a);

	return gdk_pixbuf_get_width (a) == gdk_pixbuf_get_width (b) &&
	       h == gdk_pixbuf_get_height (b) &&
	       stride == gdk_pixbuf_get_rowstride (b) &&
	       memcmp (gdk_pixbuf_get_pixels (a), gdk_pixbuf_get_pixels (b), (gsize) stride * h) == 0;
}

/* An address that fails at once, so nothing here waits on the network even
   where the old code would have gone there. */
#define DEAD_SHARE "\\\\10.255.255.1\\share\\"

static int ready_calls;
static int destroyed;

static void
on_ready (G_GNUC_UNUSED gpointer data)
{
	ready_calls++;
}

static void
on_destroy (G_GNUC_UNUSED gpointer data)
{
	destroyed++;
}

static char *
make_file (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	g_assert (g_file_set_contents (path, "", 0, NULL));

	return path;
}

/* Written by the shell, since the reader here doesn't write an icon. */
static gboolean
make_with_icon (const char *target, const char *icon_file, int icon_index, const char *lnk_path)
{
	IShellLinkW *link = NULL;
	IPersistFile *pf = NULL;
	gunichar2 *w_target = g_utf8_to_utf16 (target, -1, NULL, NULL, NULL);
	gunichar2 *w_icon = g_utf8_to_utf16 (icon_file, -1, NULL, NULL, NULL);
	gunichar2 *w_lnk = g_utf8_to_utf16 (lnk_path, -1, NULL, NULL, NULL);
	gboolean ok = FALSE;

	if (SUCCEEDED (CoCreateInstance (&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
					 &IID_IShellLinkW, (void **) &link)) &&
	    SUCCEEDED (IShellLinkW_SetPath (link, w_target)) &&
	    SUCCEEDED (IShellLinkW_SetIconLocation (link, w_icon, icon_index)) &&
	    SUCCEEDED (IShellLinkW_QueryInterface (link, &IID_IPersistFile, (void **) &pf))) {
		ok = SUCCEEDED (IPersistFile_Save (pf, w_lnk, TRUE));
	}

	if (pf != NULL) {
		IPersistFile_Release (pf);
	}
	if (link != NULL) {
		IShellLinkW_Release (link);
	}
	g_free (w_target);
	g_free (w_icon);
	g_free (w_lnk);

	return ok;
}

/* The shortcut is made to a local file and then moved onto the share, so the
   shell never sees the share while it writes it. */
static gboolean
move_to_share (const char *lnk_path, const char *name)
{
	char *absolute = g_strconcat (DEAD_SHARE, name, NULL);
	gboolean ok = nemo_lnk_set_paths (lnk_path, absolute, NULL, NULL, NULL);

	g_free (absolute);

	return ok;
}

static guint32
get32 (const guint8 *bytes)
{
	return bytes[0] | bytes[1] << 8 | bytes[2] << 16 | (guint32) bytes[3] << 24;
}

static guint32
volume_serial (const char *path)
{
	wchar_t root[4] = { (wchar_t) path[0], L':', L'\\', 0 };
	DWORD serial = 0;

	g_assert (GetVolumeInformationW (root, NULL, 0, &serial, NULL, NULL, NULL, 0));

	return serial;
}

/* Windows writes the share beside the drive path when the target's drive is
   shared, and wine never does, so the shell's own record is swapped for one
   with both. Everything else in the file is left as the shell wrote it. */
static gboolean
record_shared_drive (const char *lnk_path, const char *local, guint32 serial)
{
	const char *net = "\\\\10.255.255.1\\C";
	guint8 *bytes = NULL;
	gsize length = 0;
	GByteArray *out, *info;
	guint32 flags, at = 0x4c, old_size, net_start;
	gboolean ok;

	if (!g_file_get_contents (lnk_path, (char **) &bytes, &length, NULL) || length < 0x4c + 4) {
		g_free (bytes);
		return FALSE;
	}
	flags = get32 (bytes + 20);
	if (flags & 0x01) {
		at += 2 + (bytes[at] | bytes[at + 1] << 8);
	}
	if (!(flags & 0x02) || at + 4 > length) {
		g_free (bytes);
		return FALSE;
	}
	old_size = get32 (bytes + at);
	if (old_size > length - at || !g_str_is_ascii (local)) {
		g_free (bytes);
		return FALSE;
	}

	info = g_byte_array_new ();
	for (int i = 0; i < 7; i++) {
		test_put32 (info, 0);
	}
	test_set32 (info->data + 4, 0x1c);
	test_set32 (info->data + 8, 0x03);            /* drive path and share */
	test_set32 (info->data + 12, info->len);
	test_put32 (info, 0x11);
	test_put32 (info, 3);                  /* fixed drive */
	test_put32 (info, serial);
	test_put32 (info, 0x10);
	g_byte_array_append (info, (const guint8 *) "", 1);
	test_set32 (info->data + 16, info->len);
	g_byte_array_append (info, (const guint8 *) local, strlen (local) + 1);
	net_start = info->len;
	test_set32 (info->data + 20, net_start);
	test_put32 (info, 0);
	test_put32 (info, 0);
	test_put32 (info, 0x14);
	test_put32 (info, 0);
	test_put32 (info, 0);
	g_byte_array_append (info, (const guint8 *) net, strlen (net) + 1);
	test_set32 (info->data + net_start, info->len - net_start);
	test_set32 (info->data + 24, info->len);
	g_byte_array_append (info, (const guint8 *) "", 1);
	test_set32 (info->data, info->len);

	out = g_byte_array_new ();
	g_byte_array_append (out, bytes, at);
	g_byte_array_append (out, info->data, info->len);
	g_byte_array_append (out, bytes + at + old_size, length - at - old_size);
	ok = g_file_set_contents (lnk_path, (const char *) out->data, out->len, NULL);

	g_byte_array_free (out, TRUE);
	g_byte_array_free (info, TRUE);
	g_free (bytes);

	return ok;
}

typedef struct {
	char      *path;
	GdkPixbuf *picture;
} Shortcut;

static GdkPixbuf *
icon_of (Shortcut *shortcut)
{
	if (shortcut->picture == NULL) {
		shortcut->picture = nemo_shell_icon_win32_for_path (shortcut->path, 32, 1);
	}

	return shortcut->picture;
}

static gboolean
same_icon (Shortcut *a, Shortcut *b)
{
	return icon_of (a) != NULL && icon_of (b) != NULL && same_picture (icon_of (a), icon_of (b));
}

static gboolean
other_icon (Shortcut *a, Shortcut *b)
{
	return icon_of (a) != NULL && icon_of (b) != NULL && !same_picture (icon_of (a), icon_of (b));
}

/* The shell honors the icon a shortcut names before anything else, so one
   naming notepad's tells the 2 routes apart. */
static void
test_share (const char *dir)
{
	const char *notepad = "C:\\Windows\\notepad.exe";
	g_autofree char *doc = make_file (dir, "doc.nemoshare");
	g_autofree char *tool = make_file (dir, "tool.exe");
	Shortcut to_doc = { g_build_filename (dir, "doc.lnk", NULL), NULL };
	Shortcut named = { g_build_filename (dir, "named icon.lnk", NULL), NULL };
	Shortcut doc_on_share = { g_build_filename (dir, "doc on share.lnk", NULL), NULL };
	Shortcut tool_on_share = { g_build_filename (dir, "tool on share.lnk", NULL), NULL };
	Shortcut icon_on_share = { g_build_filename (dir, "icon on share.lnk", NULL), NULL };
	Shortcut shared_drive = { g_build_filename (dir, "shared drive.lnk", NULL), NULL };
	Shortcut made_elsewhere = { g_build_filename (dir, "made elsewhere.lnk", NULL), NULL };
	Shortcut *all[] = { &to_doc, &named, &doc_on_share, &tool_on_share, &icon_on_share, &shared_drive, &made_elsewhere };
	guint32 serial = volume_serial (doc);
	gsize i;

	expect (nemo_shortcut_win32_create (doc, to_doc.path, NULL, NULL, NULL, NULL),
		"a shortcut to a local document is made");
	expect (make_with_icon (doc, notepad, 0, named.path),
		"one naming notepad's icon is made");
	expect (make_with_icon (doc, notepad, 0, doc_on_share.path) &&
		move_to_share (doc_on_share.path, "doc.nemoshare"),
		"and the same one moved to a share");
	expect (nemo_shortcut_win32_create (tool, tool_on_share.path, NULL, NULL, NULL, NULL) &&
		move_to_share (tool_on_share.path, "tool.exe"),
		"a shortcut to a program on a share is made");
	expect (make_with_icon (notepad, DEAD_SHARE "app.ico", 0, icon_on_share.path),
		"a shortcut to notepad with its icon on a share is made");
	expect (make_with_icon (doc, notepad, 0, shared_drive.path) &&
		record_shared_drive (shared_drive.path, doc, serial),
		"one naming notepad's icon, on a drive that is shared, is made");
	expect (make_with_icon (doc, notepad, 0, made_elsewhere.path) &&
		record_shared_drive (made_elsewhere.path, doc, serial ^ 0x5a5a5a5a),
		"and one made on another machine's shared drive");

	expect (other_icon (&to_doc, &named), "a local shortcut wears the icon it names");
	expect (other_icon (&doc_on_share, &named),
		"a document on a share does not wear it, since its icon comes from its name");
	expect (same_icon (&doc_on_share, &to_doc), "a document on a share wears the icon for its name");
	expect (icon_of (&tool_on_share) != NULL && gdk_pixbuf_get_width (icon_of (&tool_on_share)) == 32,
		"a program on a share gets the plain program icon");
	expect (same_icon (&icon_on_share, &tool_on_share),
		"a shortcut whose icon is on a share wears the icon for its target's name");
	expect (same_icon (&shared_drive, &named) && other_icon (&shared_drive, &to_doc),
		"a local shortcut to a shared drive wears the icon it names");
	expect (same_icon (&made_elsewhere, &to_doc),
		"one whose drive is another machine's wears the icon for its name");

	for (i = 0; i < G_N_ELEMENTS (all); i++) {
		g_clear_object (&all[i]->picture);
		g_free (all[i]->path);
	}
}

static gboolean
wait_for (int *counter, int want)
{
	gint64 deadline = test_deadline (30);

	while (*counter < want && g_get_monotonic_time () < deadline) {
		if (!g_main_context_iteration (NULL, FALSE)) {
			g_usleep (10000);
		}
	}

	return *counter >= want;
}

/* What the views use: nothing waits on the shell. */
static void
test_lookup (const char *dir, const char *to_notepad)
{
	char *not_a_shortcut = g_build_filename (dir, "plain.lnk", NULL);
	GdkPixbuf *first, *second, *found, *direct, *none;

	g_assert (g_file_set_contents (not_a_shortcut, "not a shortcut", -1, NULL));

	first = nemo_shell_icon_win32_lookup (to_notepad, 40, 7, on_ready, NULL, on_destroy);
	expect (first == NULL && ready_calls == 0, "the first lookup answers at once, with nothing yet");
	second = nemo_shell_icon_win32_lookup (to_notepad, 40, 7, on_ready, NULL, on_destroy);
	expect (second == NULL && destroyed == 1, "a second one while the first is under way is not queued");

	expect (wait_for (&ready_calls, 1) && ready_calls == 1 && destroyed == 2,
		"the main thread is told once when the icon is found");

	found = nemo_shell_icon_win32_lookup (to_notepad, 40, 7, on_ready, NULL, on_destroy);
	expect (found != NULL && gdk_pixbuf_get_width (found) == 40 && destroyed == 3,
		"the next lookup returns it from the cache");
	direct = nemo_shell_icon_win32_for_path (to_notepad, 40, 7);
	expect (found != NULL && direct == found, "the same cache as the direct ask");

	none = nemo_shell_icon_win32_lookup (not_a_shortcut, 32, 1, on_ready, NULL, on_destroy);
	expect (none == NULL && wait_for (&destroyed, 4), "a file that is not a shortcut is finished with");
	expect (ready_calls == 1, "and nothing is redrawn for it");
	none = nemo_shell_icon_win32_lookup (not_a_shortcut, 32, 1, on_ready, NULL, on_destroy);
	expect (none == NULL && destroyed == 5, "and it is not asked again");

	g_clear_object (&found);
	g_clear_object (&direct);
	g_free (not_a_shortcut);
}

static void
check_sizes (const char *to_notepad)
{
	const int sizes[] = { 16, 32, 48, 256 };
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		GdkPixbuf *pixbuf = nemo_shell_icon_win32_for_path (to_notepad, sizes[i], 1);
		char *what = g_strdup_printf ("an icon comes back at %d", sizes[i]);

		expect (pixbuf != NULL, what);
		g_free (what);

		if (pixbuf != NULL) {
			what = g_strdup_printf ("and it is %dx%d with something drawn in it (got %dx%d)",
						sizes[i], sizes[i], gdk_pixbuf_get_width (pixbuf), gdk_pixbuf_get_height (pixbuf));
			expect (gdk_pixbuf_get_width (pixbuf) == sizes[i] && has_visible_pixels (pixbuf), what);
			g_free (what);
			g_object_unref (pixbuf);
		}
	}
}

int
main (int argc, char *argv[])
{
	char *dir, *to_notepad, *to_folder, *folder;
	GdkPixbuf *small, *large, *jumbo, *again, *folder_icon, *program_icon, *missing;

	gtk_init_check (&argc, &argv);
	/* With no Explorer in the session, as in session 0 over ssh, the shell
	   keeps its icon cache from in here, and moves files in the real
	   profile. */
	if (GetShellWindow () == NULL) {
		g_print ("SKIP: no shell running in this session\n");
		return 77;
	}

	dir = test_scratch_dir ("nemo-shell-icon-XXXXXX", NULL);
	g_assert (dir != NULL);

	folder = g_build_filename (dir, "a folder", NULL);
	g_mkdir (folder, 0700);
	to_notepad = g_build_filename (dir, "notepad.lnk", NULL);
	to_folder = g_build_filename (dir, "folder.lnk", NULL);

	expect (nemo_shortcut_win32_create ("C:\\Windows\\notepad.exe", to_notepad, NULL, NULL, NULL, NULL),
		"a shortcut to notepad is made");
	expect (nemo_shortcut_win32_create (folder, to_folder, NULL, NULL, NULL, NULL),
		"a shortcut to a folder is made");

	check_sizes (to_notepad);

	small = nemo_shell_icon_win32_for_path (to_notepad, 16, 1);
	again = nemo_shell_icon_win32_for_path (to_notepad, 16, 1);
	expect (small != NULL && small == again, "the second ask is answered from the cache");

	large = nemo_shell_icon_win32_for_path (to_notepad, 24, 1);
	expect (large != NULL && gdk_pixbuf_get_width (large) == 24, "24 is scaled down from the 32 list");

	jumbo = nemo_shell_icon_win32_for_path (to_notepad, 128, 1);
	expect (jumbo != NULL && gdk_pixbuf_get_width (jumbo) == 128 && has_visible_pixels (jumbo),
		"128 is scaled down from the jumbo list and still has a picture in it");

	/* Same size on both sides, or the widths alone tell them apart. */
	folder_icon = nemo_shell_icon_win32_for_path (to_folder, 32, 1);
	program_icon = nemo_shell_icon_win32_for_path (to_notepad, 32, 1);
	expect (folder_icon != NULL && program_icon != NULL && !same_picture (folder_icon, program_icon),
		"a shortcut to a folder gets a different picture from one to a program");

	/* For a path that isn't there the shell may return nothing, or the
	   generic unknown-file icon, and both are fine. What it may not do is hand
	   back something that is neither, or an icon at the wrong size. */
	missing = nemo_shell_icon_win32_for_path ("Q:\\no\\such\\thing.lnk", 32, 1);
	expect (missing == NULL ||
		(GDK_IS_PIXBUF (missing) && gdk_pixbuf_get_width (missing) == 32),
		"a missing file gets nothing, or a 32-wide icon");

	CoInitializeEx (NULL, COINIT_APARTMENTTHREADED);
	test_share (dir);
	test_lookup (dir, to_notepad);

	g_clear_object (&small);
	g_clear_object (&again);
	g_clear_object (&large);
	g_clear_object (&jumbo);
	g_clear_object (&folder_icon);
	g_clear_object (&program_icon);
	g_clear_object (&missing);

	g_free (to_folder);
	g_free (to_notepad);
	g_free (folder);
	g_free (dir);

	return failures == 0 ? 0 : 1;
}
