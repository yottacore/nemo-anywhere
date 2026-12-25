/* A settings file from an older SHCL format is kept as a backup beside the
 * original and written again in the current one. A newer format is read and
 * never saved over. Conversion only happens when the store opens, so this is
 * its own program with the old file in place first. So is a dev build's file
 * from before SHCL 3.0.0-beta1, stamped format 3 with its lists bare. */

#include <config.h>

#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-config.h>
#include <libnemo-private/nemo-file-utilities.h>

#include "test-config.h"
#include "test-main-loop.h"
#include "test-scratch.h"
#include "test-check.h"

/* The 2.x spelling here reads as "-x\" under format 3. A key the app no longer
 * knows has to go from the new file and stay in the backup. */
static const char old_file[] =
	"preferences.show-hidden-files: true\n"
	"terminal.exec-arg: -x\\#y\n"
	"gone.removed-key: 42\n";

/* A list key's bare list gets brackets; a text key's comma stays text and is
 * refused as before; a list already in brackets is left as it is. */
static const char dev_file[] =
	"favorites: /home/a, \"/b, c\"  # pinned\r\n"
	"terminal.exec-arg: -x, -y\r\n"
	"list-view:\r\n"
	"\tdefault-visible-columns: [name, size]\r\n"
	"icon-view:\r\n"
	"\tcaptions: owner, group\r\n"
	"\r\n"
	"##    Format   3\r\n";

static gboolean
strv_is (char **got, const char *want0, const char *want1)
{
	gboolean same = got != NULL && g_strv_length (got) == 2 &&
	                strcmp (got[0], want0) == 0 && strcmp (got[1], want1) == 0;

	g_strfreev (got);
	return same;
}

static char *
read_path (const char *path)
{
	char *text = NULL;

	if (!g_file_get_contents (path, &text, NULL, NULL))
		return g_strdup ("");
	return text;
}

/* The backups once there are n, or what's there when the wait runs out. */
static GPtrArray *
wait_for_backups (const char *dir, guint n)
{
	gint64     until = test_deadline (10);
	GPtrArray *backups = test_config_backups (dir);

	while (backups->len < n && g_get_monotonic_time () < until) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
		g_ptr_array_unref (backups);
		backups = test_config_backups (dir);
	}
	return backups;
}

/* The file once a flush has put want in it, which a store still in its don't-save mode won't. Caller frees. */
static char *
wait_for_saved (const char *path, const char *want)
{
	gint64  until = test_deadline (10);
	char   *text = NULL;

	do {
		g_free (text);
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
		nemo_config_flush ();
		text = read_path (path);
	} while (strstr (text, want) == NULL && g_get_monotonic_time () < until);
	return text;
}

/* settings_backup_YYYYmmDD-HHMMSS_format-v<N>.shcl */
static gboolean
backup_name_ok (const char *name, const char *format)
{
	char       *tail = g_strdup_printf ("_format-v%s.shcl", format);
	const char *stamp = name + strlen ("settings_backup_");
	gboolean    ok = g_str_has_suffix (name, tail) && strlen (stamp) >= 15 &&
	                 stamp[8] == '-';
	int         i;

	for (i = 0; ok && i < 15; i++) {
		if (i != 8 && !g_ascii_isdigit (stamp[i]))
			ok = FALSE;
	}
	g_free (tail);
	return ok;
}

static char *dir, *path;
/* The one from the first start, by name. */
static char *first_backup;

static gboolean
backups_are (guint n)
{
	g_autoptr (GPtrArray) backups = test_config_backups (dir);

	if (backups->len != n) {
		g_printerr ("%u backups, not %u\n", backups->len, n);
	}
	return backups->len == n;
}

/* No format line at startup: converted, with the original kept as is. */
static void
check_old_file_at_start (void)
{
	g_autoptr (GPtrArray) backups = NULL;
	g_autofree char *opened = NULL, *kept = NULL, *text = NULL, *exec_arg = NULL, *kept_path = NULL;

	check (g_file_set_contents (path, old_file, -1, NULL));
	nemo_config_init ();
	opened = nemo_config_get_path ();
	check (g_strcmp0 (opened, path) == 0);

	backups = test_config_backups (dir);
	check (backups->len == 1);
	first_backup = g_strdup (backups->len > 0 ? backups->pdata[0] : "");
	g_assert (first_backup != NULL);
	check (backup_name_ok (first_backup, "2"));
	kept_path = g_build_filename (dir, first_backup, NULL);
	kept = read_path (kept_path);
	check (strcmp (kept, old_file) == 0);

	text = read_path (path);
	check (strstr (text, "##    Format   ") != NULL);
	check (strstr (text, "removed-key") == NULL);
	check (strstr (text, "# Argument that terminal takes before a command") != NULL);

	check (nemo_config_get_boolean (nemo_config_get_group ("preferences"), "show-hidden-files") == TRUE);
	exec_arg = nemo_config_get_string (nemo_config_get_group ("terminal"), "exec-arg");
	check (g_strcmp0 (exec_arg, "-x\\#y") == 0);
}

static void
check_edits_while_running (NemoConfigGroup *prefs)
{
	g_autoptr (GPtrArray) backups = NULL;
	g_autofree char *text = NULL;

	/* A file with no format line that turns up while running is a hand
	 * edit, read by today's rules and left alone. */
	test_config_rewrite (prefs, "show-hidden-files", "preferences.show-hidden-files: false\n", -1);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == FALSE);
	check (backups_are (1));

	/* A format line naming an older major is converted while running too. */
	test_config_rewrite (prefs, "show-hidden-files", "preferences.show-hidden-files: true\n\n##    Format   2\n", -1);
	backups = wait_for_backups (dir, 2);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);
	check (backups->len == 2);
	if (backups->len == 2) {
		check (backup_name_ok (backups->pdata[g_strcmp0 (backups->pdata[0], first_backup) == 0 ? 1 : 0], "2"));
	}
	text = read_path (path);
	check (strstr (text, "##    Format   2") == NULL);
	check (strstr (text, "##    Format   ") != NULL);
}

/* Newer than this build: read, adn a change made here isn't saved until the file is current again. */
static void
check_newer_kept (NemoConfigGroup *prefs)
{
	static const char newer[] = "preferences.show-hidden-files: false\n\n##    Format   999\n";
	g_autofree char *before = NULL, *text = NULL;

	test_config_rewrite (prefs, "show-hidden-files", newer, -1);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == FALSE);

	nemo_config_set_boolean (prefs, "show-hidden-files", TRUE);
	nemo_config_flush ();
	before = read_path (path);
	check (strcmp (before, newer) == 0);
	check (backups_are (2));

	check (g_file_set_contents (path, "preferences.show-hidden-files: false\n", -1, NULL));
	text = wait_for_saved (path, "show-hidden-files: true");
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);
	check (strstr (text, "show-hidden-files: true") != NULL);
}

/* A bare list typed into a current file while running is a hand edit by today's rules: refused, and nothing converts. */
static void
check_bare_list_refused (NemoConfigGroup *prefs)
{
	test_config_rewrite (prefs, "show-hidden-files", "preferences.show-hidden-files: false\nfavorites: /x, /y\n\n##    Format   3\n", -1);
	/* Whatever the monitor still has, since no other change is due. */
	test_main_run_for (2000);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == FALSE);
	check (!strv_is (nemo_config_get_strv (nemo_config_get_group (""), "favorites"), "/x", "/y"));
	check (backups_are (2));
}

/* The same spelling at startup is a dev build's file: backed up as format 3 and rewritten with brackets. */
static void
check_dev_file_at_start (void)
{
	g_autoptr (GPtrArray) backups = NULL;
	g_autofree char *exec_arg = NULL, *text = NULL;
	gboolean found = FALSE;
	guint i;

	check (g_file_set_contents (path, dev_file, -1, NULL));
	nemo_config_init ();
	check (strv_is (nemo_config_get_strv (nemo_config_get_group (""), "favorites"), "/home/a", "/b, c"));
	check (strv_is (nemo_config_get_strv (nemo_config_get_group ("icon-view"), "captions"), "owner", "group"));
	check (strv_is (nemo_config_get_strv (nemo_config_get_group ("list-view"), "default-visible-columns"), "name", "size"));
	exec_arg = nemo_config_get_string (nemo_config_get_group ("terminal"), "exec-arg");
	check (g_strcmp0 (exec_arg, "-e") == 0);

	backups = test_config_backups (dir);
	check (backups->len == 3);
	for (i = 0; i < backups->len; i++) {
		g_autofree char *full = g_build_filename (dir, backups->pdata[i], NULL);
		g_autofree char *kept = read_path (full);

		if (strcmp (kept, dev_file) == 0) {
			found = TRUE;
			check (backup_name_ok (backups->pdata[i], "3"));
		}
	}
	check (found);

	text = read_path (path);
	check (strstr (text, "captions: [owner, group]") != NULL);
	check (strstr (text, "-x, -y") == NULL);
	nemo_config_shutdown ();
}

/* What it wrote is current and reads cleanly. */
static void
check_nothing_converts_again (void)
{
	nemo_config_init ();
	check (strv_is (nemo_config_get_strv (nemo_config_get_group (""), "favorites"), "/home/a", "/b, c"));
	check (backups_are (3));
	nemo_config_shutdown ();
}

int
main (void)
{
	char *tmp;
	NemoConfigGroup *prefs;

	tmp = test_scratch_config_home ("nemo-config-format-XXXXXX");

	/* The store only knows its path once it is open. */
	dir = nemo_get_user_directory ();
	path = g_build_filename (dir, "settings.shcl", NULL);
	g_mkdir_with_parents (dir, 0700);

	/* In this order, since each counts on the backups of the one before. */
	check_old_file_at_start ();
	prefs = nemo_config_get_group ("preferences");
	check_edits_while_running (prefs);
	check_newer_kept (prefs);
	check_bare_list_refused (prefs);
	nemo_config_shutdown ();
	check_dev_file_at_start ();
	check_nothing_converts_again ();

	g_free (first_backup);
	g_free (dir);
	g_free (path);
	g_free (tmp);

	if (failures == 0)
		g_print ("nemo-config-format: all checks passed\n");

	return failures == 0 ? 0 : 1;
}
