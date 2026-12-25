/* The box's shared mime database, for a test that points the data folders at a home of its own to hide the box's thumbnailers. */

#ifndef TEST_MIME_H
#define TEST_MIME_H

#include <gio/gio.h>

/* Links the database into home. Typing a file by name needs it, and so does gdk-pixbuf, which sniffs image types through GIO. probe is a file in it for a type the test needs, such as "image/png.xml", rather than the database as a whole: installing anything from source leaves half of one under /usr/local/share. Call it before XDG_DATA_DIRS is changed. Windows has no such database and doesn't want one. */
static inline void
test_mime_link (G_GNUC_UNUSED const char *home, G_GNUC_UNUSED const char *probe)
{
#ifndef G_OS_WIN32
	const char *set = g_getenv ("XDG_DATA_DIRS");
	g_autofree char *search = g_strjoin (G_SEARCHPATH_SEPARATOR_S, set != NULL ? set : "", "/usr/local/share", "/usr/share", NULL);
	g_auto (GStrv) dirs = g_strsplit (search, G_SEARCHPATH_SEPARATOR_S, -1);
	g_autoptr (GFile) link = g_file_new_build_filename (home, "mime", NULL);
	guint i;

	for (i = 0; dirs[i] != NULL; i++) {
		g_autofree char *from = g_build_filename (dirs[i], "mime", NULL);
		g_autofree char *wanted = g_build_filename (from, probe, NULL);

		if (dirs[i][0] != '\0' && g_file_test (wanted, G_FILE_TEST_EXISTS) && g_file_make_symbolic_link (link, from, NULL, NULL)) {
			return;
		}
	}

	g_printerr ("no shared mime database found\n");
#endif
}

#endif /* TEST_MIME_H */
