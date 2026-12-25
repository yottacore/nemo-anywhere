/* A drag out of nemo put nothing in it that another program could read: the
 * toolkit offers its own target names and no file format, and there is no way
 * to add one from outside it. The drag is ours now, and what matters is what's
 * in the object it hands over.
 *
 * The checks read that object the way a drop target does - enumerate the
 * formats, ask for one, parse it back - with no drag running and no second
 * window, which is the part of this that can be checked at all.
 */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <ole2.h>

#include <eel/eel-analyzer.h>
#include <libnemo-private/nemo-dnd-win32.h>

#include "test-scratch.h"
#include "test-check.h"

static FORMATETC
wanted (UINT format)
{
	FORMATETC fmt;

	memset (&fmt, 0, sizeof (fmt));
	fmt.cfFormat = (CLIPFORMAT) format;
	fmt.dwAspect = DVASPECT_CONTENT;
	fmt.lindex = -1;
	fmt.tymed = TYMED_HGLOBAL;

	return fmt;
}

/* Whether the object offers @format, read from its enumerator rather than by
 * asking - a target picks what to ask for out of that list. */
static gboolean
offers (IDataObject *data, UINT format)
{
	IEnumFORMATETC *e = NULL;
	FORMATETC one;
	gboolean found = FALSE;

	if (FAILED (IDataObject_EnumFormatEtc (data, DATADIR_GET, &e)) || e == NULL) {
		return FALSE;
	}

	while (IEnumFORMATETC_Next (e, 1, &one, NULL) == S_OK) {
		if (one.cfFormat == format) {
			found = TRUE;
		}
	}

	IEnumFORMATETC_Release (e);
	return found;
}

/* The paths in CF_HDROP, read with the same calls any other program uses. */
static char **
hdrop_paths (IDataObject *data)
{
	FORMATETC fmt = wanted (CF_HDROP);
	STGMEDIUM medium;
	GPtrArray *paths;
	UINT count, i;

	memset (&medium, 0, sizeof (medium));

	if (FAILED (IDataObject_GetData (data, &fmt, &medium))) {
		return NULL;
	}

	paths = g_ptr_array_new ();
	count = DragQueryFileW ((HDROP) medium.hGlobal, 0xFFFFFFFF, NULL, 0);

	for (i = 0; i < count; i++) {
		UINT chars = DragQueryFileW ((HDROP) medium.hGlobal, i, NULL, 0);
		gunichar2 *wide = g_new0 (gunichar2, chars + 1);

		DragQueryFileW ((HDROP) medium.hGlobal, i, (wchar_t *) wide, chars + 1);
		g_ptr_array_add (paths, g_utf16_to_utf8 (wide, -1, NULL, NULL, NULL));
		g_free (wide);
	}

	ReleaseStgMedium (&medium);

	g_ptr_array_add (paths, NULL);
	return (char **) g_ptr_array_free (paths, FALSE);
}

/* Whatever is in an hglobal format, as bytes plus its length. */
static char *
raw_format (IDataObject *data, UINT format, gsize *len)
{
	FORMATETC fmt = wanted (format);
	STGMEDIUM medium;
	char *out;
	gpointer from;

	memset (&medium, 0, sizeof (medium));

	if (FAILED (IDataObject_GetData (data, &fmt, &medium))) {
		return NULL;
	}

	*len = GlobalSize (medium.hGlobal);
	from = GlobalLock (medium.hGlobal);
	out = g_memdup2 (from, *len);
	GlobalUnlock (medium.hGlobal);

	ReleaseStgMedium (&medium);
	return out;
}

/* What a drop target reports with SetData once it's done, handing the block over or keeping it. */
static void
say_performed (IDataObject *data, DWORD effect, BOOL hand_over)
{
	FORMATETC fmt = wanted (RegisterClipboardFormatW (L"Performed DropEffect"));
	STGMEDIUM medium;
	DWORD *at;

	memset (&medium, 0, sizeof (medium));
	medium.tymed = TYMED_HGLOBAL;
	medium.hGlobal = GlobalAlloc (GMEM_MOVEABLE, sizeof (DWORD));
	g_assert (medium.hGlobal != NULL);
	at = GlobalLock (medium.hGlobal);
	*at = effect;
	GlobalUnlock (medium.hGlobal);

	check (SUCCEEDED (IDataObject_SetData (data, &fmt, &medium, hand_over)));

	if (!hand_over) {
		ReleaseStgMedium (&medium);
	}
}

/* Each row is one drop's end: what DoDragDrop gave back, what the target put in Performed DropEffect, if anything, and whether we remove the originals. Per Microsoft's "Handling Optimized Move Operations" only Move and Move means delete. */
typedef struct {
	const char *what;
	DWORD effect;
	gboolean said;
	DWORD performed;
	gboolean removes;
} RemoveCase;

static const RemoveCase remove_cases[] = {
	{ "unoptimized move, as a zip folder or a phone does", DROPEFFECT_MOVE, TRUE, DROPEFFECT_MOVE, TRUE },
	{ "optimized move with the effect left at Move", DROPEFFECT_MOVE, TRUE, DROPEFFECT_NONE, FALSE },
	{ "optimized move, effect Copy", DROPEFFECT_COPY, TRUE, DROPEFFECT_NONE, FALSE },
	{ "optimized move, effect None", DROPEFFECT_NONE, TRUE, DROPEFFECT_NONE, FALSE },
	{ "Performed Move with the effect Copy", DROPEFFECT_COPY, TRUE, DROPEFFECT_MOVE, FALSE },
	{ "Performed Copy with the effect Move", DROPEFFECT_MOVE, TRUE, DROPEFFECT_COPY, FALSE },
	{ "plain OLE target, Move", DROPEFFECT_MOVE, FALSE, 0, TRUE },
	{ "plain OLE target, Copy", DROPEFFECT_COPY, FALSE, 0, FALSE },
	{ "plain OLE target, nothing", DROPEFFECT_NONE, FALSE, 0, FALSE },
};

static void
check_source_removes (const char *uri_list)
{
	IDataObject *data;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (remove_cases); i++) {
		const RemoveCase *c = &remove_cases[i];
		gboolean got;

		data = nemo_dnd_win32_data_object (uri_list, NULL);
		check (data != NULL);
		if (data == NULL) {
			continue;
		}

		if (c->said) {
			say_performed (data, c->performed, (i % 2) == 0);
		}

		got = nemo_dnd_win32_source_removes (data, c->effect);
		if (got != c->removes) {
			g_printerr ("source removes: %s: got %d, want %d\n", c->what, got, c->removes);
			failures++;
		}

		IDataObject_Release (data);
	}

	/* The last word counts, and None after Move means the target moved them in the end. */
	data = nemo_dnd_win32_data_object (uri_list, NULL);
	check (data != NULL);
	if (data != NULL) {
		say_performed (data, DROPEFFECT_MOVE, TRUE);
		say_performed (data, DROPEFFECT_NONE, TRUE);
		check (!nemo_dnd_win32_source_removes (data, DROPEFFECT_MOVE));
		IDataObject_Release (data);
	}

	/* Another Nemo Anywhere read its own list and moved them itself, whatever it reported. */
	data = nemo_dnd_win32_data_object (uri_list, NULL);
	check (data != NULL);
	if (data != NULL) {
		gsize len = 0;

		g_free (raw_format (data, RegisterClipboardFormatW (L"text/uri-list"), &len));
		say_performed (data, DROPEFFECT_MOVE, TRUE);
		check (!nemo_dnd_win32_source_removes (data, DROPEFFECT_MOVE));
		IDataObject_Release (data);
	}

	check (!nemo_dnd_win32_source_removes (NULL, DROPEFFECT_MOVE));
}

static char *
uri_for (const char *path)
{
	return g_filename_to_uri (path, NULL, NULL);
}

/* What another program is handed. */
static void
check_offered (const char *uri_list, const char *one, const char *two)
{
	IDataObject *data = nemo_dnd_win32_data_object (uri_list, "icons here");
	char **paths;
	char *raw;
	gsize len = 0;

	check (data != NULL);
	if (data == NULL) {
		return;
	}

	check (offers (data, CF_HDROP));
	check (offers (data, RegisterClipboardFormatW (L"text/uri-list")));
	check (offers (data, RegisterClipboardFormatW (L"x-special/gnome-icon-list")));

	/* The one every program reads, with both names, spaces and all. */
	paths = hdrop_paths (data);
	check (paths != NULL);
	if (paths != NULL) {
		check (g_strv_length (paths) == 2);
		check (g_strcmp0 (paths[0], one) == 0);
		check (g_strcmp0 (paths[1], two) == 0);
		g_strfreev (paths);
	}

	/* Nemo's own payload has to come back byte for byte or our own
	 * windows read something else than they always have. */
	raw = raw_format (data, RegisterClipboardFormatW (L"x-special/gnome-icon-list"), &len);
	check (raw != NULL);
	check (len == strlen ("icons here"));
	check (raw != NULL && strncmp (raw, "icons here", len) == 0);
	g_free (raw);

	/* A preferred effect would be obeyed by the target, which turned a
	 * drag onto another folder on the same drive into a copy. */
	check (!offers (data, RegisterClipboardFormatW (L"Preferred DropEffect")));

	/* Asking twice has to work twice: a target may well do that, and
	 * a block handed away once is gone. */
	paths = hdrop_paths (data);
	check (paths != NULL && g_strv_length (paths) == 2);
	g_strfreev (paths);

	/* A format nobody put in is refused rather than returned empty. */
	check (!offers (data, CF_WAVE));

	IDataObject_Release (data);
}

/* With nothing passed for the icon list, it isn't offered at all. */
static void
check_no_icon_list (const char *uri_list)
{
	IDataObject *data = nemo_dnd_win32_data_object (uri_list, NULL);

	check (data != NULL);
	if (data == NULL) {
		return;
	}
	check (!offers (data, RegisterClipboardFormatW (L"x-special/gnome-icon-list")));
	check (offers (data, CF_HDROP));
	IDataObject_Release (data);
}

/* A place with no local path can't go to another program, and saying so is
 * what sends the caller back to the toolkit's own drag. */
static void
check_refused (void)
{
	EEL_ANALYZER_SKIP ("malloc-leak") // an object comes back only when the check fails, and the test fails with it
	check (nemo_dnd_win32_data_object ("trash:///\r\n", NULL) == NULL);
	EEL_ANALYZER_END
	EEL_ANALYZER_SKIP ("malloc-leak") // the same
	check (nemo_dnd_win32_data_object ("", NULL) == NULL);
	EEL_ANALYZER_END
	check (nemo_dnd_win32_data_object (NULL, NULL) == NULL);
}

int
main (void)
{
	g_autofree char *dir = test_scratch_dir ("nemo-dnd-XXXXXX", NULL);
	g_autofree char *one = NULL, *two = NULL, *uri_one = NULL, *uri_two = NULL, *uri_list = NULL;

	g_assert (dir != NULL);
	one = g_build_filename (dir, "one.txt", NULL);
	two = g_build_filename (dir, "two with space.txt", NULL);
	g_assert (g_file_set_contents (one, "1", -1, NULL));
	g_assert (g_file_set_contents (two, "2", -1, NULL));
	uri_one = uri_for (one);
	uri_two = uri_for (two);
	uri_list = g_strdup_printf ("%s\r\n%s\r\n", uri_one, uri_two);

	check_offered (uri_list, one, two);
	check_no_icon_list (uri_list);
	check_source_removes (uri_list);
	check_refused ();

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return 1;
	}

	g_print ("OK\n");
	return 0;
}
