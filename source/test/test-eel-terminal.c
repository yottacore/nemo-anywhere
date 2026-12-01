/* With no terminal emulator anywhere on PATH, opening a terminal must
 * decline cleanly instead of crashing on a NULL prefix. Launching a terminal
 * app and "Open in Terminal" share one fallback scan of known terminals when
 * nothing is configured, so that scan has to find one that is on PATH. */

#include <config.h>

#include <stdlib.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <eel/eel-gnome-extensions.h>

#include "test-scratch.h"
#include "test-check.h"

static void
check_fallback_is (const char *want)
{
	char *got = eel_gnome_get_fallback_terminal_exec ();

	if (g_strcmp0 (got, want) != 0) {
		g_printerr ("FAIL: fallback terminal %s (wanted %s)\n",
			    got != NULL ? got : "(none)", want != NULL ? want : "(none)");
		failures++;
	}
	g_free (got);
}

#ifndef G_OS_WIN32
static void
fake_program (const char *dir, const char *name)
{
	char *path = g_build_filename (dir, name, NULL);

	check (g_file_set_contents (path, "#!/bin/sh\nexit 0\n", -1, NULL));
	check (g_chmod (path, 0755) == 0);
	g_free (path);
}

/* A fake terminal on an otherwise empty PATH. Windows finds programs by
   extension, so a script there wouldn't count. */
static void
test_fallback_scan (void)
{
	char *dir = test_scratch_dir ("eel-terminal-XXXXXX", NULL);

	check (dir != NULL);
	if (dir == NULL) {
		return;
	}

	g_setenv ("PATH", dir, TRUE);
	check_fallback_is (NULL);

	fake_program (dir, "xterm");
	check_fallback_is ("xterm");

	/* Earlier in the known list wins, whatever else is there. */
	fake_program (dir, "alacritty");
	check_fallback_is ("alacritty");

	g_setenv ("PATH", "/nonexistent", TRUE);
	g_free (dir);
}

/* Each known terminal, alone on PATH, gets the command as arguments of its
   own after its run switch. A backslash before each space reached the
   program as part of the path in a quoted line (2026112815520060). */
static void
test_terminal_argv (void)
{
	static const char *const terms[][2] = {
		{ "alacritty", "-e" }, { "color-xterm", "-e" }, { "dtterm", "-e" }, { "foot", "--" },
		{ "gnome-terminal", "--" }, { "kgx", "-e" }, { "kitty", "--" }, { "konsole", "-e" },
		{ "lxterminal", "-e" }, { "mate-terminal", "-x" }, { "nxterm", "-e" }, { "rxvt", "-e" },
		{ "sakura", "-x" }, { "st", "-e" }, { "terminator", "-x" }, { "terminology", "-e" },
		{ "tilix", "-e" }, { "wezterm", "--" }, { "xfce4-terminal", "-x" }, { "xterm", "-e" },
	};
	const char *cmd[] = { "/home/u/My Scripts/run.sh", "100%done.txt", "it's", "a\\ b", NULL };
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (terms); i++) {
		char *dir = test_scratch_dir ("eel-terminal-argv-XXXXXX", NULL);
		char **argv;
		guint n;

		check (dir != NULL);
		if (dir == NULL) {
			return;
		}
		fake_program (dir, terms[i][0]);
		g_setenv ("PATH", dir, TRUE);
		argv = eel_gnome_terminal_argv (cmd);
		check (argv != NULL);
		if (argv != NULL) {
			gboolean same = g_strcmp0 (argv[0], terms[i][0]) == 0 && g_strcmp0 (argv[1], terms[i][1]) == 0;

			for (n = 0; same && cmd[n] != NULL; n++) {
				same = g_strcmp0 (argv[n + 2], cmd[n]) == 0;
			}
			same = same && argv[n + 2] == NULL;
			if (!same) {
				char *got = g_strjoinv ("|", argv);

				g_printerr ("FAIL: %s gave %s\n", terms[i][0], got);
				failures++;
				g_free (got);
			}
		}
		g_strfreev (argv);
		g_free (dir);
	}
	g_setenv ("PATH", "/nonexistent", TRUE);
}
#endif

int
main (int argc, char *argv[])
{
	g_setenv ("PATH", "/nonexistent", TRUE);
	/* also hide any desktop schema that names a terminal - the box this
	 * runs on may have one installed */
	g_setenv ("XDG_DATA_DIRS", "/nonexistent", TRUE);
	g_setenv ("GSETTINGS_SCHEMA_DIR", "/nonexistent", TRUE);

	gtk_init_check (&argc, &argv);

	check_fallback_is (NULL);
	{
		const char *cmd[] = { "true", NULL };

		check (eel_gnome_terminal_argv (cmd) == NULL);
	}

#ifndef G_OS_WIN32
	test_fallback_scan ();
	test_terminal_argv ();
#endif

	if (failures > 0) {
		return EXIT_FAILURE;
	}

	g_print ("eel-terminal: all checks passed\n");
	return 0;
}
