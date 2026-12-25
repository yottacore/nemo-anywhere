/* Numbers and text the way Windows files store them, low byte first, for tests that build one byte by byte. */

#ifndef TEST_BYTES_H
#define TEST_BYTES_H

#include <glib.h>

static inline void
test_set16 (guint8 *at, guint v)
{
	at[0] = (guint8) (v & 0xff);
	at[1] = (guint8) ((v >> 8) & 0xff);
}

static inline void
test_set32 (guint8 *at, guint32 v)
{
	test_set16 (at, v & 0xffff);
	test_set16 (at + 2, v >> 16);
}

static inline void
test_put16 (GByteArray *out, guint v)
{
	guint8 bytes[2];

	test_set16 (bytes, v);
	g_byte_array_append (out, bytes, sizeof bytes);
}

static inline void
test_put32 (GByteArray *out, guint32 v)
{
	guint8 bytes[4];

	test_set32 (bytes, v);
	g_byte_array_append (out, bytes, sizeof bytes);
}

/* As UTF-16, with no end mark. */
static inline void
test_put_utf16 (GByteArray *out, const char *utf8)
{
	glong n = 0, i;
	g_autofree gunichar2 *units = g_utf8_to_utf16 (utf8, -1, NULL, &n, NULL);

	for (i = 0; i < n; i++) {
		test_put16 (out, units[i]);
	}
}

static inline void
test_put_zeros (GByteArray *out, gsize n)
{
	static const guint8 zeros[64] = { 0 };

	while (n > 0) {
		gsize take = MIN (n, sizeof zeros);

		g_byte_array_append (out, zeros, (guint) take);
		n -= take;
	}
}

#endif /* TEST_BYTES_H */
