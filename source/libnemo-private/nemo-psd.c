/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-psd.c - thumbnails of Photoshop files.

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

#include <config.h>

#include "nemo-psd.h"
#include "nemo-file-utilities.h"
#include <eel/eel-analyzer.h>

#include <string.h>

#define MODE_GRAY     1
#define MODE_INDEXED  2
#define MODE_RGB      3
#define MODE_CMYK     4
#define MODE_DUOTONE  8

/* The limits the format itself sets, for .psd and .psb. */
#define PSD_MAX_SIDE  30000
#define PSB_MAX_SIDE  300000
#define MAX_CHANNELS  56
#define PALETTE_LEN   768
/* A cell's sum of 8-bit samples fits 32 bits up to this many pixels a side: 4104^2 * 255 < 2^32. */
#define FACTOR_MAX    4104u

typedef struct {
	GInputStream *in;
	GCancellable *cancellable;
	gboolean      big;	/* .psb: wider lengths and row counts */
} Reader;

typedef struct {
	guint    channels;
	guint32  width, height;
	guint    depth;
	guint    mode;
	guint    base;		/* channels the mode itself has */
	gboolean alpha;		/* the one after them is transparency */
	guint    compression;	/* 0 for none, 1 for PackBits */
} Header;

static gboolean
get (Reader *r, void *buf, gsize len)
{
	gsize got = 0;

	return g_input_stream_read_all (r->in, buf, len, &got, r->cancellable, NULL) &&
	       got == len;
}

static gboolean
skip (Reader *r, guint64 len)
{
	while (len > 0) {
		gssize n = g_input_stream_skip (r->in, MIN (len, G_MAXSSIZE), r->cancellable, NULL);

		if (n <= 0) {
			return FALSE;
		}
		len -= n;
	}

	return TRUE;
}

static gboolean
get_u16 (Reader *r, guint *value)
{
	guint8 b[2];

	if (!get (r, b, 2)) {
		return FALSE;
	}
	*value = (b[0] << 8) | b[1];

	return TRUE;
}

static gboolean
get_u32 (Reader *r, guint32 *value)
{
	guint8 b[4];

	if (!get (r, b, 4)) {
		return FALSE;
	}
	*value = ((guint32) b[0] << 24) | ((guint32) b[1] << 16) | ((guint32) b[2] << 8) | b[3];

	return TRUE;
}

/* A section length, which .psb doubles for the layer section only. */
static gboolean
get_len (Reader *r, gboolean wide, guint64 *value)
{
	guint32 hi = 0, lo;

	if (wide && !get_u32 (r, &hi)) {
		return FALSE;
	}
	if (!get_u32 (r, &lo)) {
		return FALSE;
	}
	*value = ((guint64) hi << 32) | lo;

	return TRUE;
}

/* PackBits. A row that runs out early is padded rather than refused, since a
 * thumbnail with one bad row still beats no thumbnail. One too short to ever
 * fill is refused before this, in read_row_lengths. */
static void
unpack_row (const guint8 *in, gsize in_len, guint8 *out, gsize out_len)
{
	gsize i = 0, o = 0;

	while (i < in_len && o < out_len) {
		gint8 n = (gint8) in[i++];

		if (n >= 0) {
			gsize run = MIN ((gsize) n + 1, MIN (in_len - i, out_len - o));

			memcpy (out + o, in + i, run);
			i += run;
			o += run;
		} else if (n != -128 && i < in_len) {
			gsize run = MIN ((gsize) (1 - n), out_len - o);

			memset (out + o, in[i++], run);
			o += run;
		}
	}

	memset (out + o, 0, out_len - o);
}

typedef struct {
	guint    width, height;
	guint    depth_bytes;
	guint    factor;	/* each cell averages factor x factor pixels */
	guint    cells_w, cells_h;
	gboolean nearest;	/* palette indexes can't be averaged */
	guint32 *sums;
} Shrink;

static void
shrink_row (Shrink *s, const guint8 *line, guint y, guint8 *plane)
{
	guint cy = y / s->factor;
	guint left = s->width;
	guint x, i;

	if (s->nearest) {
		if (y % s->factor == 0) {
			for (x = 0; x < s->cells_w; x++) {
				plane[cy * s->cells_w + x] = line[(gsize) x * s->factor * s->depth_bytes];
			}
		}
		return;
	}

	guint32 *row = s->sums + (gsize) cy * s->cells_w;

	/* The high byte of a 16 bit sample comes first. A division per sample took most of the load of a big file. */
	for (x = 0; x < s->cells_w; x++) {
		guint n = MIN (s->factor, left);
		guint32 sum = 0;

		for (i = 0; i < n; i++, line += s->depth_bytes) {
			sum += *line;
		}
		row[x] += sum;
		left -= n;
	}
}

static void
shrink_finish (Shrink *s, guint8 *plane)
{
	guint cx, cy;

	if (s->nearest) {
		return;
	}

	for (cy = 0; cy < s->cells_h; cy++) {
		guint rows = MIN (s->factor, s->height - cy * s->factor);

		for (cx = 0; cx < s->cells_w; cx++) {
			guint cols = MIN (s->factor, s->width - cx * s->factor);
			gsize at = (gsize) cy * s->cells_w + cx;

			plane[at] = s->sums[at] / (rows * cols);
			s->sums[at] = 0;
		}
	}
}

static GdkPixbuf *
to_pixbuf (guint mode, guint8 **planes, gboolean alpha, const guint8 *palette, Shrink *s)
{
	GdkPixbuf *pixbuf;
	guint8 *pixels;
	int stride;
	guint x, y;

	pixbuf = gdk_pixbuf_new (GDK_COLORSPACE_RGB, alpha, 8, s->cells_w, s->cells_h);
	if (pixbuf == NULL) {
		return NULL;
	}

	pixels = gdk_pixbuf_get_pixels (pixbuf);
	stride = gdk_pixbuf_get_rowstride (pixbuf);

	for (y = 0; y < s->cells_h; y++) {
		guint8 *p = pixels + (gsize) y * stride;

		for (x = 0; x < s->cells_w; x++) {
			gsize at = (gsize) y * s->cells_w + x;
			guint alpha_plane = 1;

			switch (mode) {
			case MODE_INDEXED:
				p[0] = palette[planes[0][at]];
				p[1] = palette[256 + planes[0][at]];
				p[2] = palette[512 + planes[0][at]];
				break;
			case MODE_RGB:
				p[0] = planes[0][at];
				p[1] = planes[1][at];
				p[2] = planes[2][at];
				alpha_plane = 3;
				break;
			case MODE_CMYK:
				/* Stored as 255 for no ink. */
				p[0] = planes[0][at] * planes[3][at] / 255;
				p[1] = planes[1][at] * planes[3][at] / 255;
				p[2] = planes[2][at] * planes[3][at] / 255;
				alpha_plane = 4;
				break;
			default:
				p[0] = p[1] = p[2] = planes[0][at];
				break;
			}

			if (alpha) {
				p[3] = planes[alpha_plane][at];
				p += 4;
			} else {
				p += 3;
			}
		}
	}

	return pixbuf;
}

/* Up to the mode. */
static gboolean
read_header (Reader *r, Header *h)
{
	guint8 sig[4], reserved[6];
	guint version;

	if (!get (r, sig, 4) || memcmp (sig, "8BPS", 4) != 0 ||
	    !get_u16 (r, &version) || (version != 1 && version != 2) ||
	    !get (r, reserved, 6) ||
	    !get_u16 (r, &h->channels) || !get_u32 (r, &h->height) || !get_u32 (r, &h->width) ||
	    !get_u16 (r, &h->depth) || !get_u16 (r, &h->mode)) {
		return FALSE;
	}
	r->big = version == 2;

	if (h->channels < 1 || h->channels > MAX_CHANNELS ||
	    h->width < 1 || h->height < 1 ||
	    h->width > (r->big ? PSB_MAX_SIDE : PSD_MAX_SIDE) ||
	    h->height > (r->big ? PSB_MAX_SIDE : PSD_MAX_SIDE) ||
	    (h->depth != 8 && h->depth != 16)) {
		return FALSE;
	}

	switch (h->mode) {
	case MODE_GRAY:
	case MODE_DUOTONE:
	case MODE_INDEXED:
		h->base = 1;
		break;
	case MODE_RGB:
		h->base = 3;
		break;
	case MODE_CMYK:
		h->base = 4;
		break;
	default:
		return FALSE;
	}

	return h->channels >= h->base;
}

/* From the palette to the compression, which the picture follows. */
static gboolean
read_sections (Reader *r, Header *h, guint8 *palette)
{
	guint32 len32;
	guint64 len, info_len;
	gint16 layer_count = 0;

	/* Color mode data: the palette, for an indexed file. */
	if (!get_u32 (r, &len32)) {
		return FALSE;
	}
	if (h->mode == MODE_INDEXED) {
		if (len32 < PALETTE_LEN || !get (r, palette, PALETTE_LEN) || !skip (r, len32 - PALETTE_LEN)) {
			return FALSE;
		}
	} else if (!skip (r, len32)) {
		return FALSE;
	}

	/* Image resources. */
	if (!get_u32 (r, &len32) || !skip (r, len32)) {
		return FALSE;
	}

	/* Layers and masks. The layer count is read for its sign alone: negative means the first extra channel of the flattened copy is its transparency, rather than a saved selection. */
	if (!get_len (r, r->big, &len)) {
		return FALSE;
	}
	if (len > 0) {
		guint64 used_len = r->big ? 8 : 4;
		guint count;

		if (len < used_len || !get_len (r, r->big, &info_len)) {
			return FALSE;
		}
		if (info_len >= 2) {
			if (len < used_len + 2 || !get_u16 (r, &count)) {
				return FALSE;
			}
			layer_count = (gint16) count;
			used_len += 2;
		}
		if (!skip (r, len - used_len)) {
			return FALSE;
		}
	}
	h->alpha = layer_count < 0 && h->channels > h->base;

	return get_u16 (r, &h->compression) && h->compression <= 1;
}

/* The packed length of each row of the channels used, or NULL when one can't be right.
   Returns: (transfer full): free with g_free */
static guint32 *
read_row_lengths (Reader *r, const Header *h, guint used, gsize row_bytes, gsize *longest)
{
	g_autofree guint32 *counts = NULL;
	gsize entries = (gsize) used * h->height;
	/* PackBits gets at most 128 bytes out of 2. A row shorter than that can't be whole, and padding it out would let a small file cost as much work as its declared size. */
	gsize packed_min = (row_bytes + 127) / 128 * 2;
	gsize i;

	*longest = 0;
	/* Zeroed for clang, which can't see that the loop below sets every one or returns. */
	EEL_ANALYZER_SKIP ("malloc-leak") // g_autofree frees it, and clang doesn't run cleanup functions
	counts = g_new0 (guint32, entries);
	EEL_ANALYZER_END
	for (i = 0; i < entries; i++) {
		guint narrow;

		if (r->big) {
			if (!get_u32 (r, &counts[i])) {
				return NULL;
			}
		} else {
			if (!get_u16 (r, &narrow)) {
				return NULL;
			}
			counts[i] = narrow;
		}
		if (counts[i] < packed_min) {
			return NULL;
		}
		*longest = MAX (*longest, counts[i]);
	}
	/* Worst case PackBits grows a row by one byte in 128. */
	if (*longest > row_bytes + row_bytes / 64 + 16) {
		return NULL;
	}
	if (!skip (r, (guint64) (h->channels - used) * h->height * (r->big ? 4 : 2))) {
		return NULL;
	}

	return g_steal_pointer (&counts);
}

/* One channel, shrunk as it's read. counts are its own row lengths, and packed has room for the longest. FALSE on a cancel or a short read. */
static gboolean
read_plane (Reader *r, const Header *h, const guint32 *counts, guint8 *packed, guint8 *line, gsize row_bytes, Shrink *s, guint8 *plane)
{
	guint y;

	for (y = 0; y < h->height; y++) {
		/* A read off the buffer never looks at the cancel, and the decoding between reads is most of the time. */
		if (g_cancellable_is_cancelled (r->cancellable)) {
			return FALSE;
		}
		if (h->compression == 1) {
			// codeql[cpp/missing-null-test] counts and packed are set when compression is 1
			guint32 n = counts[y];

			if (!get (r, packed, n)) {
				return FALSE;
			}
			// codeql[cpp/missing-null-test] the same
			unpack_row (packed, n, line, row_bytes);
		} else if (!get (r, line, row_bytes)) {
			return FALSE;
		}
		shrink_row (s, line, y, plane);
	}
	shrink_finish (s, plane);

	return TRUE;
}

static GdkPixbuf *
load (Reader *r, int size)
{
	Header h = { 0 };
	Shrink s = { 0 };
	guint8 palette[PALETTE_LEN] = { 0 };
	g_autofree guint8 *line = NULL;
	g_autofree guint8 *packed = NULL;
	g_autofree guint32 *counts = NULL;
	guint8 *planes[5] = { NULL };
	gsize row_bytes, longest = 0;
	GdkPixbuf *pixbuf = NULL;
	gboolean ok = TRUE;
	guint used, c;

	if (!read_header (r, &h) || !read_sections (r, &h, palette)) {
		return NULL;
	}
	used = h.base + (h.alpha ? 1 : 0);

	size = CLAMP (size, 1, 4096);
	s.width = h.width;
	s.height = h.height;
	s.depth_bytes = h.depth / 8;
	/* Only a tiny size wants more, and the scale at the end does the rest. */
	s.factor = CLAMP (MAX (h.width, h.height) / (guint) size, 1, FACTOR_MAX);
	s.cells_w = (h.width + s.factor - 1) / s.factor;
	s.cells_h = (h.height + s.factor - 1) / s.factor;
	s.nearest = h.mode == MODE_INDEXED;

	row_bytes = (gsize) h.width * s.depth_bytes;
	EEL_ANALYZER_SKIP ("malloc-leak") // g_autofree frees it, and clang doesn't run cleanup functions
	line = g_malloc (row_bytes);
	EEL_ANALYZER_END

	if (h.compression == 1) {
		counts = read_row_lengths (r, &h, used, row_bytes, &longest);
		if (counts == NULL) {
			return NULL;
		}
		EEL_ANALYZER_SKIP ("malloc-leak") // g_autofree frees it, and clang doesn't run cleanup functions
		packed = g_malloc (MAX (longest, 1));
		EEL_ANALYZER_END
	}

	if (!s.nearest) {
		s.sums = g_new0 (guint32, (gsize) s.cells_w * s.cells_h);
	}

	for (c = 0; c < used && ok; c++) {
		planes[c] = g_malloc0 ((gsize) s.cells_w * s.cells_h);
		ok = read_plane (r, &h, counts != NULL ? counts + (gsize) c * h.height : NULL, packed, line, row_bytes, &s, planes[c]);
	}
	if (ok) {
		pixbuf = to_pixbuf (h.mode, planes, h.alpha, palette, &s);
	}

	if (pixbuf != NULL && (s.cells_w > (guint) size || s.cells_h > (guint) size)) {
		double scale = (double) size / MAX (s.cells_w, s.cells_h);
		GdkPixbuf *scaled;

		scaled = gdk_pixbuf_scale_simple (pixbuf,
						  CLAMP ((int) (s.cells_w * scale + 0.5), 1, size),
						  CLAMP ((int) (s.cells_h * scale + 0.5), 1, size),
						  GDK_INTERP_BILINEAR);
		g_object_unref (pixbuf);
		pixbuf = scaled;
	}

	for (c = 0; c < G_N_ELEMENTS (planes); c++) {
		g_free (planes[c]);
	}
	g_free (s.sums);

	return pixbuf;
}

/* Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_psd_load (GInputStream *stream, int size, GCancellable *cancellable)
{
	Reader r = { stream, cancellable, FALSE };

	g_return_val_if_fail (G_IS_INPUT_STREAM (stream), NULL);

	return load (&r, size);
}

/* Returns: (transfer full): unref with g_object_unref */
GdkPixbuf *
nemo_psd_load_uri (const char *uri, int size, GCancellable *cancellable)
{
	g_autoptr (GFile) file = g_file_new_for_uri (uri);
	g_autoptr (GFileInputStream) in = NULL;
	g_autoptr (GInputStream) buffered = NULL;

	in = g_file_read (file, cancellable, NULL);
	if (in == NULL) {
		return NULL;
	}

	buffered = g_buffered_input_stream_new_sized (G_INPUT_STREAM (in), 64 * 1024);

	return nemo_psd_load (buffered, size, cancellable);
}

gboolean
nemo_psd_type_ok (const char *mime_type)
{
	static const char *types[] = {
		"image/vnd.adobe.photoshop",
		"image/x-psd",
		"image/psd",
		"image/x-photoshop",
		"application/photoshop",
		"application/x-photoshop",
	};
	guint i;
#ifdef __APPLE__
	g_autofree char *mime = NULL;
#endif

	if (mime_type == NULL) {
		return FALSE;
	}

#ifdef __APPLE__
	/* A UTI there, and never an extension. */
	if (mime_type[0] != '.') {
		mime = nemo_content_type_get_mime_type (mime_type);
		mime_type = mime;
	}
#endif

	/* On Windows the type is the extension, and with no Photoshop installed
	 * nothing maps it to a mime type. */
	if (g_ascii_strcasecmp (mime_type, ".psd") == 0 ||
	    g_ascii_strcasecmp (mime_type, ".psb") == 0) {
		return TRUE;
	}

	for (i = 0; i < G_N_ELEMENTS (types); i++) {
		if (g_ascii_strcasecmp (mime_type, types[i]) == 0) {
			return TRUE;
		}
	}

	return FALSE;
}
