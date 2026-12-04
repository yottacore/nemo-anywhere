/* Open as Root through pkexec has to reach our own program with the display named (2026112815520061). pkexec clears the environment and keeps DISPLAY and XAUTHORITY only for an action whose policy allows a GUI, and the packages install no policy. Each case runs the command pkexec would run, through the real env, with pkexec's cleared environment, and a fake of our program reports what it got. */

#include <config.h>

#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <libnemo-private/nemo-file-utilities.h>

#include "test-scratch.h"
#include "test-check.h"

static const char *const policy_tmpl =
	"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<policyconfig>\n <action id=\"org.nemo-anywhere.root\">\n"
	"   <annotate key=\"org.freedesktop.policykit.exec.path\">%s</annotate>\n"
	"   <annotate key=\"org.freedesktop.policykit.exec.allow_gui\">true</annotate>\n </action>\n</policyconfig>\n";

/* What pkexec hands the program: the variables only when a policy with allow_gui names argv[1] exactly. */
static char *
run_as_pkexec (char **argv, gboolean policy_matches, const char *display, const char *xauth)
{
	char *envp_gui[3] = { NULL, NULL, NULL };
	char *envp_none[] = { NULL };
	char *out = NULL;
	int status = -1;

	check (g_strcmp0 (argv[0], "pkexec") == 0);
	if (policy_matches) {
		envp_gui[0] = g_strconcat ("DISPLAY=", display, NULL);
		envp_gui[1] = xauth != NULL ? g_strconcat ("XAUTHORITY=", xauth, NULL) : NULL;
	}
	check (g_spawn_sync (NULL, argv + 1, policy_matches ? envp_gui : envp_none, G_SPAWN_DEFAULT, NULL, NULL, &out, NULL, &status, NULL));
	check (status == 0);
	g_free (envp_gui[0]);
	g_free (envp_gui[1]);
	return out;
}

static void
expect (const char *label, char **argv, gboolean policy_matches, const char *display, const char *xauth, const char *want)
{
	char *got;

	check (argv != NULL);
	if (argv == NULL) {
		g_printerr ("FAIL: %s: no command\n", label);
		return;
	}
	got = run_as_pkexec (argv, policy_matches, display, xauth);
	if (g_strcmp0 (got, want) != 0) {
		char *line = g_strjoinv ("|", argv);

		g_printerr ("FAIL: %s: program got [%s], wanted [%s], from %s\n", label, got != NULL ? got : "(null)", want, line);
		failures++;
		g_free (line);
	}
	g_free (got);
}

static void
write_policy (const char *dir, const char *exe_path)
{
	char *path = g_build_filename (dir, "org.nemo-anywhere.root.policy", NULL);
	char *text = g_strdup_printf (policy_tmpl, exe_path);

	check (g_file_set_contents (path, text, -1, NULL));
	g_free (text);
	g_free (path);
}

int
main (void)
{
	char *root = test_scratch_dir ("nemo-open-as-root-XXXXXX", NULL);
	char *bin, *exe, *eq_dir, *eq_exe, *policies, *empty, *home, *home_xauth, *want;
	char **argv;

	check (root != NULL);
	if (root == NULL) {
		return 1;
	}
	bin = g_build_filename (root, "opt", "bin", NULL);
	exe = g_build_filename (bin, "nemo-anywhere", NULL);
	eq_dir = g_build_filename (root, "a=b", NULL);
	eq_exe = g_build_filename (eq_dir, "nemo-anywhere", NULL);
	policies = g_build_filename (root, "actions", NULL);
	empty = g_build_filename (root, "no-actions", NULL);
	home = g_build_filename (root, "home", NULL);
	home_xauth = g_build_filename (home, ".Xauthority", NULL);
	check (g_mkdir_with_parents (bin, 0700) == 0);
	check (g_mkdir_with_parents (eq_dir, 0700) == 0);
	check (g_mkdir_with_parents (policies, 0700) == 0);
	check (g_mkdir_with_parents (empty, 0700) == 0);
	check (g_mkdir_with_parents (home, 0700) == 0);
	check (g_file_set_contents (exe, "#!/bin/sh\nprintf '%s|%s|%s' \"$DISPLAY\" \"$XAUTHORITY\" \"$*\"\n", -1, NULL));
	check (g_chmod (exe, 0755) == 0);

	g_setenv ("XAUTHORITY", "/run/user/1000/xauth_x", TRUE);

	/* No policy anywhere, as in every package: the display has to go through env. */
	argv = nemo_open_as_root_argv (exe, "/srv/My Folder", ":7.0", empty);
	expect ("no policy", argv, FALSE, ":7.0", "/run/user/1000/xauth_x", ":7.0|/run/user/1000/xauth_x|/srv/My Folder");
	g_strfreev (argv);

	/* A policy for some other path, as a /usr install's beside a copy under /opt, covers nothing here. */
	write_policy (policies, "/usr/bin/nemo-anywhere");
	argv = nemo_open_as_root_argv (exe, "/srv", ":7.0", policies);
	expect ("other path's policy", argv, FALSE, ":7.0", "/run/user/1000/xauth_x", ":7.0|/run/user/1000/xauth_x|/srv");
	g_strfreev (argv);

	/* Our own policy for this exact path: pkexec keeps the display itself, and the prompt names the program. */
	write_policy (policies, exe);
	argv = nemo_open_as_root_argv (exe, "/srv", ":7.0", policies);
	check (argv != NULL && g_strcmp0 (argv[1], exe) == 0 && g_strv_length (argv) == 3);
	expect ("own policy", argv, TRUE, ":7.0", "/run/user/1000/xauth_x", ":7.0|/run/user/1000/xauth_x|/srv");
	g_strfreev (argv);

	/* No XAUTHORITY: X falls back to the home's file, which as root would be root's. */
	g_unsetenv ("XAUTHORITY");
	g_setenv ("HOME", home, TRUE);
	check (g_file_set_contents (home_xauth, "", 0, NULL));
	argv = nemo_open_as_root_argv (exe, "/srv", ":7.0", empty);
	want = g_strdup_printf (":7.0|%s|/srv", home_xauth);
	expect ("home xauthority", argv, FALSE, ":7.0", NULL, want);
	g_free (want);
	g_strfreev (argv);
	check (g_unlink (home_xauth) == 0);
	argv = nemo_open_as_root_argv (exe, "/srv", ":7.0", empty);
	expect ("no xauthority", argv, FALSE, ":7.0", NULL, ":7.0||/srv");
	g_strfreev (argv);

	/* Nothing that can't reach our program, or can't name a display. */
	check (nemo_open_as_root_argv (eq_exe, "/srv", ":7.0", empty) == NULL);
	check (nemo_open_as_root_argv ("nemo-anywhere", "/srv", ":7.0", empty) == NULL);
	check (nemo_open_as_root_argv (NULL, "/srv", ":7.0", empty) == NULL);
	check (nemo_open_as_root_argv (exe, "/srv", NULL, empty) == NULL);
	check (nemo_open_as_root_argv (exe, "/srv", "", empty) == NULL);

	/* root itself goes at exit; test_scratch_remove_tree takes only what's inside a scratch folder */
	g_free (root);
	g_free (bin);
	g_free (exe);
	g_free (eq_dir);
	g_free (eq_exe);
	g_free (policies);
	g_free (empty);
	g_free (home);
	g_free (home_xauth);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return 1;
	}
	return 0;
}
