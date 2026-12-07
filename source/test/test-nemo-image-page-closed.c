/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-image-page-closed.c - closing Properties while the Image tab is still loading.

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

/* The Image tab opened and read the file with calls that didn't keep a ref on the page, and a canceled call still came back, so a load that ended after Properties closed wrote to the freed page (2026112815520066). A slowtest: address stands in for a slow disk. Its open and its reads wait until the test lets each one go, and a read writes into the page's own buffer, as a real one does. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>

#include <libnemo-extension/nemo-file-info.h>
#include <libnemo-extension/nemo-property-page.h>
#include <libnemo-extension/nemo-property-page-provider.h>
#include <libnemo-private/nemo-module.h>

#include "nemo-image-properties-page.h"

#include "test-scratch.h"
#include "test-check.h"

#define TEST_URI "slowtest:///photo.png"

static int logged;
static int logged_naming_uri;
static const char *fake_mime = "image/png";

static GLogWriterOutput
counting_writer (GLogLevelFlags   level,
		 const GLogField *fields,
		 gsize            n_fields,
		 gpointer         user_data)
{
	gsize i;

	if (level & (G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING)) {
		logged++;
		for (i = 0; i < n_fields; i++) {
			if (g_strcmp0 (fields[i].key, "MESSAGE") == 0 && fields[i].length < 0) {
				if (strstr (fields[i].value, TEST_URI) != NULL) {
					logged_naming_uri++;
				}
			}
		}
	}

	return g_log_writer_default (level, fields, n_fields, user_data);
}

static void
spin (int times)
{
	while (times-- > 0) {
		while (g_main_context_iteration (NULL, FALSE)) {
		}
		g_usleep (2000);
	}
}

/* The stream: each read waits in pending_read until released. */

typedef struct {
	GFileInputStream parent;
} SlowStream;

typedef struct {
	GFileInputStreamClass parent_class;
} SlowStreamClass;

static GType slow_stream_get_type (void);
G_DEFINE_TYPE (SlowStream, slow_stream, G_TYPE_FILE_INPUT_STREAM)

static GTask *pending_read;
static void  *pending_buffer;
static gsize  pending_count;

static gssize
slow_stream_read (G_GNUC_UNUSED GInputStream *stream, G_GNUC_UNUSED void *buffer, G_GNUC_UNUSED gsize count, G_GNUC_UNUSED GCancellable *cancellable, G_GNUC_UNUSED GError **error)
{
	return 0;
}

/* Like a read blocked on a slow disk, a cancel doesn't end it early. */
static void
slow_stream_read_async (GInputStream *stream, void *buffer, gsize count, G_GNUC_UNUSED int io_priority, GCancellable *cancellable, GAsyncReadyCallback callback, gpointer user_data)
{
	g_assert (pending_read == NULL);
	pending_read = g_task_new (stream, cancellable, callback, user_data);
	pending_buffer = buffer;
	pending_count = count;
}

static gssize
slow_stream_read_finish (G_GNUC_UNUSED GInputStream *stream, GAsyncResult *result, GError **error)
{
	return g_task_propagate_int (G_TASK (result), error);
}

static void
slow_stream_class_init (SlowStreamClass *klass)
{
	GInputStreamClass *stream_class = G_INPUT_STREAM_CLASS (klass);

	stream_class->read_fn = slow_stream_read;
	stream_class->read_async = slow_stream_read_async;
	stream_class->read_finish = slow_stream_read_finish;
}

static void
slow_stream_init (G_GNUC_UNUSED SlowStream *stream)
{
}

/* Lets the waiting read go with len bytes of data, written into the buffer it was handed. */
static void
release_read (const char *data, gsize len)
{
	GTask *task = pending_read;

	g_assert (task != NULL);
	g_assert (len <= pending_count);
	pending_read = NULL;
	if (len > 0) {
		memcpy (pending_buffer, data, len);
	}
	g_task_return_int (task, (gssize) len);
	g_object_unref (task);
}

static void
fail_read (void)
{
	GTask *task = pending_read;

	pending_read = NULL;
	g_task_return_new_error (task, G_IO_ERROR, G_IO_ERROR_FAILED, "disk went away");
	g_object_unref (task);
}

/* The file: its open waits in pending_open until released. */

typedef struct {
	GObject parent;
} SlowFile;

typedef struct {
	GObjectClass parent_class;
} SlowFileClass;

static void slow_file_iface_init (GFileIface *iface);
static GType slow_file_get_type (void);
G_DEFINE_TYPE_WITH_CODE (SlowFile, slow_file, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (G_TYPE_FILE, slow_file_iface_init))

static GTask *pending_open;
static gboolean stream_freed;

static GFile *
slow_file_dup (G_GNUC_UNUSED GFile *file)
{
	return g_object_new (slow_file_get_type (), NULL);
}

static guint
slow_file_hash (G_GNUC_UNUSED GFile *file)
{
	return 1;
}

static gboolean
slow_file_equal (G_GNUC_UNUSED GFile *a, G_GNUC_UNUSED GFile *b)
{
	return TRUE;
}

static gboolean
slow_file_is_native (G_GNUC_UNUSED GFile *file)
{
	return FALSE;
}

static char *
slow_file_get_uri (G_GNUC_UNUSED GFile *file)
{
	return g_strdup (TEST_URI);
}

static void
slow_file_read_async (GFile *file, G_GNUC_UNUSED int io_priority, GCancellable *cancellable, GAsyncReadyCallback callback, gpointer user_data)
{
	g_assert (pending_open == NULL);
	pending_open = g_task_new (file, cancellable, callback, user_data);
}

static GFileInputStream *
slow_file_read_finish (G_GNUC_UNUSED GFile *file, GAsyncResult *result, GError **error)
{
	return g_task_propagate_pointer (G_TASK (result), error);
}

static void
slow_file_iface_init (GFileIface *iface)
{
	iface->dup = slow_file_dup;
	iface->hash = slow_file_hash;
	iface->equal = slow_file_equal;
	iface->is_native = slow_file_is_native;
	iface->get_uri = slow_file_get_uri;
	iface->get_parse_name = slow_file_get_uri;
	iface->read_async = slow_file_read_async;
	iface->read_finish = slow_file_read_finish;
}

static void
slow_file_class_init (G_GNUC_UNUSED SlowFileClass *klass)
{
}

static void
slow_file_init (G_GNUC_UNUSED SlowFile *file)
{
}

static GFile *
lookup_slow_file (G_GNUC_UNUSED GVfs *vfs, G_GNUC_UNUSED const char *identifier, G_GNUC_UNUSED gpointer data)
{
	return g_object_new (slow_file_get_type (), NULL);
}

static void
note_stream_freed (G_GNUC_UNUSED gpointer data)
{
	stream_freed = TRUE;
}

static GFileInputStream *
new_file_stream (void)
{
	GObject *stream = g_object_new (slow_stream_get_type (), NULL);

	stream_freed = FALSE;
	g_object_set_data_full (stream, "test-freed", stream, note_stream_freed);
	return G_FILE_INPUT_STREAM (stream);
}

/* Lets the open go. With check_cancel off the stream comes back even after a cancel, as a call that finished first can. */
static void
release_open (gboolean check_cancel)
{
	GTask *task = pending_open;

	g_assert (task != NULL);
	pending_open = NULL;
	g_task_set_check_cancellable (task, check_cancel);
	g_task_return_pointer (task, new_file_stream (), g_object_unref);
	g_object_unref (task);
}

/* The file the page is asked about: only its address and type are read. */

typedef struct {
	GObject parent;
} FakeInfo;

typedef struct {
	GObjectClass parent_class;
} FakeInfoClass;

static void fake_info_iface_init (NemoFileInfoInterface *iface);
static GType fake_info_get_type (void);
G_DEFINE_TYPE_WITH_CODE (FakeInfo, fake_info, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (NEMO_TYPE_FILE_INFO, fake_info_iface_init))

static char *
fake_info_get_uri (G_GNUC_UNUSED NemoFileInfo *file)
{
	return g_strdup (TEST_URI);
}

static char *
fake_info_get_mime_type (G_GNUC_UNUSED NemoFileInfo *file)
{
	return g_strdup (fake_mime);
}

static void
fake_info_iface_init (NemoFileInfoInterface *iface)
{
	iface->get_uri = fake_info_get_uri;
	iface->get_mime_type = fake_info_get_mime_type;
}

static void
fake_info_class_init (G_GNUC_UNUSED FakeInfoClass *klass)
{
}

static void
fake_info_init (G_GNUC_UNUSED FakeInfo *info)
{
}

/* The page, in a window the way Properties shows it. */

typedef struct {
	GtkWidget *window;
	GtkWidget *page;
	GtkWidget *grid;
	gboolean   page_freed;
} Shown;

static void
note_page_freed (gpointer data)
{
	((Shown *) data)->page_freed = TRUE;
}

static GtkWidget *
find_grid (GtkWidget *widget)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (GTK_IS_GRID (widget)) {
		return widget;
	}
	if (!GTK_IS_CONTAINER (widget)) {
		return NULL;
	}
	children = gtk_container_get_children (GTK_CONTAINER (widget));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = find_grid (l->data);
	}
	g_list_free (children);
	return found;
}

static int
grid_rows (Shown *shown)
{
	GList *children = gtk_container_get_children (GTK_CONTAINER (shown->grid));
	int n = (int) g_list_length (children);

	g_list_free (children);
	return n;
}

static gboolean
grid_has_label (Shown *shown, const char *text)
{
	GList *children = gtk_container_get_children (GTK_CONTAINER (shown->grid));
	GList *l;
	gboolean found = FALSE;

	for (l = children; l != NULL; l = l->next) {
		if (GTK_IS_LABEL (l->data) && g_strcmp0 (gtk_label_get_text (l->data), text) == 0) {
			found = TRUE;
		}
	}
	g_list_free (children);
	return found;
}

static void
show_page (Shown *shown)
{
	GList *providers, *p, *pages, *l, *files;
	GObject *info = g_object_new (fake_info_get_type (), NULL);

	memset (shown, 0, sizeof (*shown));
	shown->window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	files = g_list_prepend (NULL, info);
	providers = nemo_module_get_extensions_for_type (NEMO_TYPE_PROPERTY_PAGE_PROVIDER);
	for (p = providers; p != NULL; p = p->next) {
		pages = nemo_property_page_provider_get_pages (NEMO_PROPERTY_PAGE_PROVIDER (p->data), files);
		for (l = pages; l != NULL; l = l->next) {
			GtkWidget *w = NULL;
			GtkWidget *label = NULL;

			g_object_get (l->data, "page", &w, "label", &label, NULL);
			if (NEMO_IS_IMAGE_PROPERTIES_PAGE (w) && shown->page == NULL) {
				shown->page = w;
				gtk_container_add (GTK_CONTAINER (shown->window), w);
			}
			g_object_unref (w);
			/* Properties puts only the label's text on its stack, and drops a floating label as here. */
			g_object_ref_sink (label);
			g_object_unref (label);
			g_object_unref (label);
			g_object_unref (l->data);
		}
		g_list_free (pages);
	}
	nemo_module_extension_list_free (providers);
	g_list_free (files);
	/* The page copies what it needs, so it doesn't use the file info after this. */
	g_object_unref (info);

	g_assert (shown->page != NULL);
	g_object_set_data_full (G_OBJECT (shown->page), "test-freed", shown, note_page_freed);
	shown->grid = g_object_ref (find_grid (shown->page));
	gtk_widget_show_all (shown->window);
	spin (5);
}

/* What every close case asks: the page outlives the call that's out, then goes, and nothing more is added to it. */
static gboolean
close_window (Shown *shown)
{
	gtk_widget_destroy (shown->window);
	check (!shown->page_freed);
	if (shown->page_freed) {
		/* Letting the call go would write to freed memory, so it's dropped. */
		pending_open = NULL;
		pending_read = NULL;
		return FALSE;
	}
	return TRUE;
}

/* The close of a stream runs on a worker thread, so give it time. */
static void
wait_until_freed (Shown *shown)
{
	gint64 end = g_get_monotonic_time () + 10 * G_USEC_PER_SEC;

	while ((!shown->page_freed || !stream_freed) && g_get_monotonic_time () < end) {
		spin (1);
	}
}

static void
after_close (Shown *shown, int rows_at_close)
{
	wait_until_freed (shown);
	check (shown->page_freed);
	check (grid_rows (shown) == rows_at_close);
	check (stream_freed);
	g_object_unref (shown->grid);
}

static void
test_close_during_open (gboolean check_cancel)
{
	Shown shown;
	int rows;

	logged = 0;
	show_page (&shown);
	check (pending_open != NULL);
	if (!close_window (&shown)) {
		return;
	}
	rows = grid_rows (&shown);
	release_open (check_cancel);
	after_close (&shown, rows);
	check (pending_read == NULL);
	check (logged == 0);
}

static void
test_close_during_read (void)
{
	Shown shown;
	int rows;
	static const char png_magic[] = "\x89PNG\r\n\x1a\n";

	logged = 0;
	show_page (&shown);
	release_open (TRUE);
	spin (5);
	check (pending_read != NULL);
	if (pending_read == NULL) {
		return;
	}
	if (!close_window (&shown)) {
		return;
	}
	rows = grid_rows (&shown);
	release_read (png_magic, 8);
	after_close (&shown, rows);
	check (pending_read == NULL);
	check (logged == 0);
}

/* The stand-in drives the real load: a picture fed through it fills the tab. A PNG whose type says it is a JPEG is read by its bytes. */
static void
test_load_fills_tab (const char *mime)
{
	Shown shown;
	GdkPixbuf *pixbuf;
	gchar *png = NULL;
	gsize png_len = 0, at = 0;
	int reads = 0;

	logged = 0;
	pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, FALSE, 8, 64, 48);
	gdk_pixbuf_fill (pixbuf, 0x336699ff);
	check (gdk_pixbuf_save_to_buffer (pixbuf, &png, &png_len, "png", NULL, NULL));
	g_object_unref (pixbuf);

	fake_mime = mime;
	show_page (&shown);
	check (grid_has_label (&shown, "Loading..."));
	release_open (TRUE);
	spin (5);
	while (pending_read != NULL && reads++ < 100) {
		gsize len = MIN (pending_count, png_len - at);

		release_read (png + at, len);
		at += len;
		spin (3);
	}
	check (pending_read == NULL);
	if (!grid_has_label (&shown, "Width"))
		g_printerr ("no size read under %s\n", mime);
	check (grid_has_label (&shown, "Width"));
	check (grid_has_label (&shown, "64 pixels"));
	check (grid_has_label (&shown, "48 pixels"));
	check (!grid_has_label (&shown, "Loading..."));
	check (logged == 0);

	gtk_widget_destroy (shown.window);
	wait_until_freed (&shown);
	check (shown.page_freed);
	check (stream_freed);
	g_object_unref (shown.grid);
	g_free (png);
	fake_mime = "image/png";
}

/* A read that fails with the page still open says so, naming the file. */
static void
test_read_error (void)
{
	Shown shown;

	logged = 0;
	logged_naming_uri = 0;
	show_page (&shown);
	release_open (TRUE);
	spin (5);
	check (pending_read != NULL);
	if (pending_read == NULL) {
		return;
	}
	fail_read ();
	spin (10);
	check (grid_has_label (&shown, "Failed to load image information"));
	check (logged == 1);
	check (logged_naming_uri == 1);

	gtk_widget_destroy (shown.window);
	wait_until_freed (&shown);
	check (shown.page_freed);
	check (stream_freed);
	g_object_unref (shown.grid);
}

int
main (int argc, char **argv)
{
	char *tmp;

	tmp = test_scratch_config_home ("nemo-image-page-closed-XXXXXX");
	g_setenv ("LANGUAGE", "C", TRUE);
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		g_free (tmp);
		return 77;
	}
	/* GDK and the Windows backend log messages of their own when there's no monitor, as in a service session, and this test counts log messages. The run in a desktop session checks it instead. */
	if (gdk_display_get_n_monitors (gdk_display_get_default ()) == 0) {
		g_print ("SKIP: no monitor\n");
		g_free (tmp);
		return 77;
	}
	g_log_set_writer_func (counting_writer, NULL, NULL);
	check (g_vfs_register_uri_scheme (g_vfs_get_default (), "slowtest", lookup_slow_file, NULL, NULL, NULL, NULL, NULL));
	nemo_image_properties_page_register ();

	test_close_during_open (TRUE);
	test_close_during_open (FALSE);
	test_close_during_read ();
	test_load_fills_tab ("image/png");
	test_load_fills_tab ("image/jpeg");
	test_read_error ();

	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("PASS\n");
	return EXIT_SUCCESS;
}
