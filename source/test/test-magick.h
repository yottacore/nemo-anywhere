/* Pictures for the ImageMagick tests, made by ImageMagick itself. */

#ifndef TEST_MAGICK_H
#define TEST_MAGICK_H

#include <glib.h>

/* 200 by 100, all of it color, in the format coder names. FALSE when this ImageMagick can't write that. */
static inline gboolean
test_magick_picture (const char *program, const char *path, const char *coder, const char *color)
{
	g_autofree char *fill = g_strdup_printf ("xc:%s", color);
	g_autofree char *out = g_strdup_printf ("%s:%s", coder, path);
	const char *argv[] = { program, "-size", "200x100", fill, out, NULL };
	int status = 1;

	return g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL | G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL, NULL, NULL, &status, NULL) &&
	       status == 0 && g_file_test (path, G_FILE_TEST_EXISTS);
}

#endif /* TEST_MAGICK_H */
