/* An image nemo can decode itself must be recognized as one on Windows.
 *
 * The internal-thumbnail check asks whether gdk-pixbuf can load the file's mime
 * type. On win32 nemo's stored "mime type" is the extension (".png"), so
 * the question was being asked about a string that isn't a mime type at all and
 * the answer was always no. Losing that path isn't a missing thumbnail - the
 * external thumbnailer still draws one - it is a thumbnail frozen at the small
 * cached size, which is why images went blurry as the zoom went up.
 *
 * Windows-only. */

#include <config.h>

#include <stdlib.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-private.h>
#include <libnemo-private/nemo-thumbnails.h>

#include "test-file.h"
#include "test-pixbuf.h"
#include "test-scratch.h"
#include "test-check.h"

/* Has gdk-pixbuf write a real picture in that format, not a renamed blob, or writes text without one. */
static void
expect (const char *dir, const char *name, const char *format, gboolean want)
{
	g_autofree char *path = g_build_filename (dir, name, NULL);
	NemoFile *file;

	if (format != NULL) {
		test_picture_save (path, format, 4, 4, 0x336699ff);
	} else {
		check (g_file_set_contents (path, "not an image", -1, NULL));
	}

	file = test_link_file (path);
	/* The result depends on the stored type, so a file whose info never arrived would prove nothing. */
	check (file->details->mime_type != NULL);
	if (nemo_can_thumbnail_internally (file) != want) {
		g_autofree char *type = nemo_file_get_mime_type (file);

		g_printerr ("FAIL %s (type [%s]): can_thumbnail_internally %d, want %d\n", name, type, !want, want);
		failures++;
	}
	nemo_file_unref (file);
}

int
main (int argc, char *argv[])
{
	g_autofree char *dir = NULL;

	gtk_init_check (&argc, &argv);

	dir = test_scratch_dir ("nemo-thumb-XXXXXX", NULL);
	g_assert (dir != NULL);

	/* png and jpeg: the 2 formats gdk-pixbuf always has built in, so this
	 * can't fail for want of a loader module on the box running it. */
	expect (dir, "picture.png", "png", TRUE);
	expect (dir, "photo.jpeg", "jpeg", TRUE);

	/* The other side of the check. Without these a check that said
	 * yes to everything would pass, and nemo would try to decode text. */
	expect (dir, "notes.txt", NULL, FALSE);
	expect (dir, "mystery.zzz", NULL, FALSE);

	if (failures == 0) {
		g_print ("thumbnail-win32: all checks passed\n");
	}
	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
