/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-office.c - office thumbnails and text, read in the app.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu).

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; version 2 of the
   License.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public
   License along with this program; if not, write to the
   Free Software Foundation, Inc., 51 Franklin Street, Suite 500,
   Boston, MA 02110-1335, USA.
*/

/* A small file of each zip-based type, written here, has to give its own
 * thumbnail through the thumbnail factory and its text through a real
 * content search. A thumbnailer and a search helper for every one of these
 * types are installed, both this program run with --ran, which leaves a mark.
 * Nothing may leave one. Then damaged files, which must return nothing. */

#include <config.h>

#include <locale.h>
#include <string.h>

#include <archive.h>
#include <archive_entry.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-desktop-thumbnail.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-office.h>

#include "test-office.h"
#include "test-scratch.h"
#include "test-check.h"

typedef struct {
	const char *name;
	const char *body;	/* NULL: the picture */
} Member;

typedef struct {
	const char   *file;
	const char   *picture_type;	/* "png" or "jpeg" */
	guint32       rgb;
	int           width, height;
	const Member *members;
	const char   *word;		/* searched for, in no other file */
	const char   *present;
	const char   *absent;
} Sample;

static const char rels_thumb[] =
	"<?xml version=\"1.0\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
	"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/>"
	"<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/thumbnail\" Target=\"docProps/thumbnail.jpeg\"/>"
	"</Relationships>";

static const Member docx[] = {
	{ "[Content_Types].xml", "<Types><Default Extension=\"xml\" ContentType=\"TYPESTEXT\"/></Types>" },
	{ "_rels/.rels", rels_thumb },
	{ "docProps/thumbnail.jpeg", NULL },
	{ "docProps/core.xml", "<cp:coreProperties><dc:title>Docx title</dc:title></cp:coreProperties>" },
	{ "word/document.xml", "<w:document><w:body><w:p><w:r><w:t>Alpha bravo &amp; charlie</w:t></w:r></w:p></w:body></w:document>" },
	{ "word/settings.xml", "<w:settings><w:x>SETTINGSTEXT</w:x></w:settings>" },
	{ NULL, NULL }
};

static const Member xlsx[] = {
	{ "_rels/.rels", rels_thumb },
	{ "docProps/thumbnail.jpeg", NULL },
	{ "xl/sharedStrings.xml", "<sst><si><t>xray yankee</t></si></sst>" },
	{ "xl/worksheets/sheet1.xml", "<worksheet><c><v>WORKSHEETTEXT</v></c></worksheet>" },
	{ NULL, NULL }
};

/* Target with a leading slash and a part name in other case, both allowed. */
static const Member pptx[] = {
	{ "_rels/.rels", "<Relationships><Relationship Id=\"x\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/thumbnail\" Target=\"/docProps/Thumbnail.JPEG\"/></Relationships>" },
	{ "docProps/thumbnail.jpeg", NULL },
	{ "ppt/slides/slide1.xml", "<p:sld><a:t>papa quebec</a:t></p:sld>" },
	{ "ppt/slideLayouts/slideLayout1.xml", "<p:sldLayout><a:t>LAYOUTTEXT</a:t></p:sldLayout>" },
	{ NULL, NULL }
};

static const Member odt[] = {
	{ "mimetype", "application/vnd.oasis.opendocument.text" },
	{ "content.xml", "<office:document-content><office:body><office:text><text:p>Delta echo</text:p></office:text></office:body></office:document-content>" },
	{ "META-INF/manifest.xml", "<manifest:manifest><x>MANIFESTTEXT</x></manifest:manifest>" },
	{ "Thumbnails/thumbnail.png", NULL },
	{ NULL, NULL }
};

static const Member ods[] = {
	{ "mimetype", "application/vnd.oasis.opendocument.spreadsheet" },
	{ "content.xml", "<office:document-content><table:table-cell><text:p>sierra tango</text:p></table:table-cell></office:document-content>" },
	{ "styles.xml", "<office:document-styles>STYLESTEXT</office:document-styles>" },
	{ "Thumbnails/thumbnail.png", NULL },
	{ NULL, NULL }
};

static const Member odp[] = {
	{ "mimetype", "application/vnd.oasis.opendocument.presentation" },
	{ "content.xml", "<office:document-content><draw:page><text:p>uniform victor</text:p></draw:page></office:document-content>" },
	{ "Thumbnails/thumbnail.png", NULL },
	{ NULL, NULL }
};

static const Member odg[] = {
	{ "mimetype", "application/vnd.oasis.opendocument.graphics" },
	{ "content.xml", "<office:document-content><draw:page><text:p>whiskey zulu</text:p></draw:page></office:document-content>" },
	{ "Thumbnails/thumbnail.png", NULL },
	{ NULL, NULL }
};

/* EPUB 3: the cover by property, in a folder, with an escaped name. */
static const Member epub3[] = {
	{ "mimetype", "application/epub+zip" },
	{ "META-INF/container.xml", "<container><rootfiles><rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>" },
	{ "OEBPS/content.opf", "<package><metadata><dc:title>Hotel title</dc:title></metadata><manifest>"
	  "<item id=\"ch\" href=\"chapter.xhtml\" media-type=\"application/xhtml+xml\"/>"
	  "<item id=\"c\" href=\"images/cover%20art.png\" media-type=\"image/png\" properties=\"cover-image\"/>"
	  "</manifest></package>" },
	{ "OEBPS/chapter.xhtml", "<html><body><p>Foxtrot golf</p></body></html>" },
	{ "OEBPS/toc.ncx", "<ncx><x>NCXTEXT</x></ncx>" },
	{ "OEBPS/images/cover art.png", NULL },
	{ NULL, NULL }
};

/* EPUB 2: the cover named by a meta, one folder up from the package. */
static const Member epub2[] = {
	{ "mimetype", "application/epub+zip" },
	{ "META-INF/container.xml", "<container><rootfiles><rootfile media-type='application/oebps-package+xml' full-path='OPS/package.opf'/></rootfiles></container>" },
	{ "OPS/package.opf", "<opf:package><opf:metadata><opf:meta name=\"cover\" content=\"cov\"/></opf:metadata><opf:manifest>"
	  "<opf:item id=\"cov\" href=\"../cover.jpg\" media-type=\"image/jpeg\"/>"
	  "<opf:item id=\"t\" href=\"text.html\" media-type=\"text/html\"/>"
	  "</opf:manifest></opf:package>" },
	{ "OPS/text.html", "<html><body>kilo lima</body></html>" },
	{ "cover.jpg", NULL },
	{ NULL, NULL }
};

static const Sample samples[] = {
	{ "t.docx", "jpeg", 0xd02020, 40, 30, docx, "bravo", "Alpha bravo & charlie", "SETTINGSTEXT" },
	{ "t.xlsx", "jpeg", 0x20d020, 30, 40, xlsx, "yankee", "xray yankee", "WORKSHEETTEXT" },
	{ "t.pptx", "jpeg", 0x2020d0, 64, 48, pptx, "quebec", "papa quebec", "LAYOUTTEXT" },
	{ "t.odt", "png", 0xd02020, 5, 4, odt, "echo", "Delta echo", "MANIFESTTEXT" },
	{ "t.ods", "png", 0x20d020, 200, 256, ods, "tango", "sierra tango", "STYLESTEXT" },
	{ "t.odp", "png", 0x2020d0, 256, 192, odp, "victor", "uniform victor", NULL },
	{ "t.odg", "png", 0xd0d020, 100, 100, odg, "zulu", "whiskey zulu", NULL },
	{ "t.epub", "png", 0x20d0d0, 60, 90, epub3, "golf", "Foxtrot golf", "NCXTEXT" },
	{ "t2.epub", "jpeg", 0xd020d0, 90, 60, epub2, "lima", "kilo lima", NULL },
};

static GBytes *
picture (const char *type, guint32 rgb, int width, int height)
{
	GdkPixbuf *pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, width, height);
	gchar *buf = NULL;
	gsize len = 0;

	gdk_pixbuf_fill (pixbuf, (rgb << 8) | 0xff);
	check (gdk_pixbuf_save_to_buffer (pixbuf, &buf, &len, type, NULL, NULL));
	g_object_unref (pixbuf);

	return g_bytes_new_take (buf, len);
}

static void
add_member (struct archive *a, const char *name, const void *data, gsize len)
{
	struct archive_entry *entry = archive_entry_new ();

	archive_entry_set_pathname_utf8 (entry, name);
	archive_entry_set_filetype (entry, AE_IFREG);
	archive_entry_set_perm (entry, 0644);
	archive_entry_set_size (entry, (la_int64_t) len);
	archive_entry_set_mtime (entry, 1700000000, 0);
	check (archive_write_header (a, entry) == ARCHIVE_OK);
	check (archive_write_data (a, data, len) == (la_ssize_t) len);
	archive_entry_free (entry);
}

/* Returns: (transfer full): the path */
static char *
write_zip (const char *file, const Member *members, GBytes *pic)
{
	gsize cap = 4 * 1024 * 1024, used = 0;
	guint8 *buf = g_malloc (cap);
	struct archive *a = archive_write_new ();
	char *path = g_build_filename (files_dir, file, NULL);
	guint i;

	archive_write_set_format_zip (a);
	check (archive_write_set_options (a, "hdrcharset=UTF-8") == ARCHIVE_OK);
	check (archive_write_open_memory (a, buf, cap, &used) == ARCHIVE_OK);

	for (i = 0; members[i].name != NULL; i++) {
		if (members[i].body != NULL) {
			add_member (a, members[i].name, members[i].body, strlen (members[i].body));
		} else {
			gsize len = 0;
			const void *data = g_bytes_get_data (pic, &len);

			add_member (a, members[i].name, data, len);
		}
	}

	check (archive_write_close (a) == ARCHIVE_OK);
	archive_write_free (a);

	check (g_file_set_contents (path, (const char *) buf, (gssize) used, NULL));
	g_free (buf);

	return path;
}

static void
test_sample (NemoDesktopThumbnailFactory *factory, const Sample *s)
{
	g_autoptr (GBytes) pic = picture (s->picture_type, s->rgb, s->width, s->height);
	g_autofree char *path = write_zip (s->file, s->members, pic);
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	g_autofree char *type = test_content_type_of (path);
	g_autofree char *text = NULL;
	g_autoptr (GFile) file = g_file_new_for_path (path);
	g_autoptr (GdkPixbuf) pixbuf = NULL;
	GError *error = NULL;

	g_print ("%s (%s)\n", s->file, type != NULL ? type : "no type");

	check (nemo_office_type_ok (type));
	check (nemo_desktop_thumbnail_factory_can_make (factory, uri, type));

	pixbuf = nemo_desktop_thumbnail_factory_generate_thumbnail_at_size (factory, uri, type, 128, NULL);
	check (test_office_picture_is (pixbuf, s->width, s->height, s->rgb, 48));

	text = nemo_office_text_file (file, 1024 * 1024, NULL, &error);
	check (text != NULL && error == NULL);
	g_clear_error (&error);
	if (text != NULL) {
		check (strstr (text, s->present) != NULL);
		check (s->absent == NULL || strstr (text, s->absent) == NULL);
	}

	check (!test_office_helper_ran ());
}

/* No picture the app can draw: none at all, or a metafile. */
static const Member odt_bare[] = {
	{ "mimetype", "application/vnd.oasis.opendocument.text" },
	{ "content.xml", "<office:document-content><office:body><office:text><text:p>bare text</text:p></office:text></office:body></office:document-content>" },
	{ NULL, NULL }
};

static const Member docx_wmf[] = {
	{ "_rels/.rels", "<Relationships><Relationship Id=\"t\" Type=\"http://schemas.openxmlformats.org/package/2006/relationships/metadata/thumbnail\" Target=\"docProps/thumbnail.wmf\"/></Relationships>" },
	{ "docProps/thumbnail.wmf", "\xd7\xcd\xc6\x9a\x00\x00 not drawn here" },
	{ "word/document.xml", "<w:document><w:body><w:p><w:r><w:t>wmf text</w:t></w:r></w:p></w:body></w:document>" },
	{ NULL, NULL }
};

static void
test_no_picture (NemoDesktopThumbnailFactory *factory)
{
	g_autofree char *bare = write_zip ("bare.odt", odt_bare, NULL);
	g_autofree char *wmf = write_zip ("wmf.docx", docx_wmf, NULL);

	g_print ("bare.odt and wmf.docx, no picture\n");
	test_office_no_picture (factory, bare);
	test_office_no_picture (factory, wmf);
	check (g_unlink (bare) == 0 && g_unlink (wmf) == 0);
	test_office_junk (factory, "junk.docx");
}

/* A member whose name the locale can't hold, ahead of the picture. */
static const Member odt_named[] = {
	{ "mimetype", "application/vnd.oasis.opendocument.text" },
	{ "Pictures/\xe5\x86\x99\xe7\x9c\x9f.txt", "x" },
	{ "content.xml", "<office:document-content><text:p>Delta echo</text:p></office:document-content>" },
	{ "Thumbnails/thumbnail.png", NULL },
	{ NULL, NULL }
};

static void
test_odd_name (void)
{
	g_autoptr (GBytes) pic = picture ("png", 0xd02020, 20, 20);
	g_autofree char *path = write_zip ("named.odt", odt_named, pic);
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	g_autofree char *locale = g_strdup (setlocale (LC_ALL, NULL));
	g_autofree char *text = NULL;
	g_autoptr (GFile) file = g_file_new_for_path (path);
	GdkPixbuf *pixbuf;

	check (setlocale (LC_ALL, "C") != NULL);
	pixbuf = nemo_office_thumbnail_uri (uri, 128, NULL);
	text = nemo_office_text_file (file, 1024, NULL, NULL);
	check (setlocale (LC_ALL, locale) != NULL);

	check (pixbuf != NULL);
	g_clear_object (&pixbuf);
	check (text != NULL && strstr (text, "Delta echo") != NULL);
	check (g_unlink (path) == 0);
}

/* Cut short, bit-flipped and not a zip. Cut short gives nothing, since the
   zip's directory is at its end, and nothing may crash. */
static void
test_damaged (void)
{
	g_autoptr (GBytes) pic = picture ("png", 0xd02020, 20, 20);
	g_autofree char *path = write_zip ("whole.odt", odt, pic);
	g_autofree char *bytes = NULL;
	gsize len = 0, cut;
	GError *error = NULL;

	check (g_file_get_contents (path, &bytes, &len, NULL));

	for (cut = 0; cut < len; cut += 7) {
		g_autoptr (GInputStream) in = g_memory_input_stream_new_from_data (bytes, (gssize) cut, NULL);
		g_autoptr (GInputStream) again = g_memory_input_stream_new_from_data (bytes, (gssize) cut, NULL);
		GdkPixbuf *pixbuf = nemo_office_thumbnail (in, 128, NULL);
		char *text = nemo_office_text (again, 1024, NULL, NULL);

		/* With the directory at the end cut off, nothing is there. */
		check (pixbuf == NULL);
		g_clear_object (&pixbuf);
		g_free (text);
	}

	for (cut = 0; cut < len; cut += 3) {
		g_autofree char *flipped = g_memdup2 (bytes, len);
		g_autoptr (GInputStream) in = NULL;
		g_autoptr (GInputStream) again = NULL;
		GdkPixbuf *pixbuf;

		flipped[cut] ^= 0x5a;
		in = g_memory_input_stream_new_from_data (flipped, (gssize) len, NULL);
		again = g_memory_input_stream_new_from_data (flipped, (gssize) len, NULL);
		pixbuf = nemo_office_thumbnail (in, 128, NULL);
		g_clear_object (&pixbuf);
		g_free (nemo_office_text (again, 1024, NULL, NULL));
	}

	{
		g_autoptr (GInputStream) in = g_memory_input_stream_new_from_data ("not a zip at all", 16, NULL);
		char *text = nemo_office_text (in, 1024, NULL, &error);

		check (text == NULL && error != NULL);
		g_clear_error (&error);
	}
}

int
main (int argc, char *argv[])
{
	g_autofree char *home = NULL;
	NemoDesktopThumbnailFactory *factory;
	int status;
	guint i;

	if (test_office_stand_in (argc, argv, &status)) {
		return status;
	}

	home = test_office_home ("nemo-office-test-XXXXXX", "application/epub+zip.xml");

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	if (!test_pixbuf_writes ("png") || !test_pixbuf_writes ("jpeg")) {
		g_print ("SKIP: no png or jpeg writer\n");
		return 77;
	}
	nemo_global_preferences_init ();

	test_office_install_helpers (home, argv[0],
				     "application/vnd.openxmlformats-officedocument.wordprocessingml.document;"
				     "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet;"
				     "application/vnd.openxmlformats-officedocument.presentationml.presentation;"
				     "application/vnd.oasis.opendocument.text;application/vnd.oasis.opendocument.spreadsheet;"
				     "application/vnd.oasis.opendocument.presentation;application/vnd.oasis.opendocument.graphics;"
				     "application/epub+zip;");
	factory = nemo_desktop_thumbnail_factory_new ();

	for (i = 0; i < G_N_ELEMENTS (samples); i++) {
		test_sample (factory, &samples[i]);
	}
	for (i = 0; i < G_N_ELEMENTS (samples); i++) {
		test_office_search (samples[i].word, samples[i].file, 1, FALSE);
	}

	test_no_picture (factory);
	test_odd_name ();
	test_damaged ();

	g_object_unref (factory);
	g_free (files_dir);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return 1;
	}

	g_print ("OK\n");
	return 0;
}
