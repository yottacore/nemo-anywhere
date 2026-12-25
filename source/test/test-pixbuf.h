/* What a picture looks like, for the tests that load one. */

#ifndef TEST_PIXBUF_H
#define TEST_PIXBUF_H

#include <gdk-pixbuf/gdk-pixbuf.h>

/* Whether the pixel in the middle is that color, give or take slack in each part. It says what it is when not. */
static inline gboolean
test_center_is (GdkPixbuf *pixbuf, int r, int g, int b, int slack)
{
	const guint8 *p;

	if (pixbuf == NULL) {
		g_printerr ("  no picture\n");
		return FALSE;
	}
	p = gdk_pixbuf_read_pixels (pixbuf) +
	    (gdk_pixbuf_get_height (pixbuf) / 2) * gdk_pixbuf_get_rowstride (pixbuf) +
	    (gdk_pixbuf_get_width (pixbuf) / 2) * gdk_pixbuf_get_n_channels (pixbuf);
	if (ABS (p[0] - r) > slack || ABS (p[1] - g) > slack || ABS (p[2] - b) > slack) {
		g_printerr ("  center is %d %d %d\n", p[0], p[1], p[2]);
		return FALSE;
	}

	return TRUE;
}

#endif /* TEST_PIXBUF_H */
