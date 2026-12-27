/* The read-only mark Windows keeps on a file. */

#ifndef TEST_READ_ONLY_H
#define TEST_READ_ONLY_H

#ifdef G_OS_WIN32

#include <glib.h>
#include <windows.h>

#include "test-check.h"
#include "test-wine.h"

static inline DWORD
test_attributes_of (const char *path)
{
	g_autofree gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);

	return GetFileAttributesW ((LPCWSTR) wide);
}

static inline gboolean
test_is_read_only (const char *path)
{
	DWORD attributes = test_attributes_of (path);

	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0;
}

static inline void
test_mark_read_only (const char *path)
{
	g_autofree gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);

	check (SetFileAttributesW ((LPCWSTR) wide, test_attributes_of (path) | FILE_ATTRIBUTE_READONLY));
	/* wine doesn't keep it on a folder */
	check (test_is_read_only (path) || (test_under_wine () && g_file_test (path, G_FILE_TEST_IS_DIR)));
}

/* Or the scratch folder can't go. */
static inline void
test_unmark_read_only (const char *path)
{
	g_autofree gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);
	DWORD attributes = test_attributes_of (path);

	if (attributes != INVALID_FILE_ATTRIBUTES) {
		check (SetFileAttributesW ((LPCWSTR) wide, attributes & ~(DWORD) FILE_ATTRIBUTE_READONLY));
	}
}

#endif /* G_OS_WIN32 */

#endif /* TEST_READ_ONLY_H */
