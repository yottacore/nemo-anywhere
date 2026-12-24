/* Exercises the settings store: typed reads and writes, defaults, the
 * detailed changed signal, property binding, and the on-disk round trip.
 * Runs against a throwaway config root. */

#include <config.h>

#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-config.h>
#include <libnemo-private/nemo-config-keys.h>
#include <libnemo-private/nemo-global-preferences.h>

#include "test-heap.h"
#include "test-scratch.h"
#include "test-check.h"

static char *
read_file (void)
{
	char *path = nemo_config_get_path ();
	char *text = NULL;

	/* A read that fails leaves text NULL, which every caller already reads
	 * as "the file said nothing" - the point isn't to pretend otherwise. */
	if (!g_file_get_contents (path, &text, NULL, NULL)) {
		text = NULL;
	}
	g_free (path);

	return text ? text : g_strdup ("");
}

/* The file also has a commented list of everything not set, which names
   every key there is - so a check for what was stored has to read the settings
   alone. */
static char *
read_settings (void)
{
	char *text = read_file ();
	char *rule = strstr (text, "\n# ------");

	if (rule != NULL) {
		*rule = '\0';
	}

	return text;
}

/* change signal */

static int   changed_count;
static char *changed_key;

static void
on_changed (G_GNUC_UNUSED NemoConfigGroup *group, const char *key, G_GNUC_UNUSED gpointer data)
{
	changed_count++;
	g_free (changed_key);
	changed_key = g_strdup (key);
}

/* bind target */

/* Iterate the main context until @count moves past @from, or 10 s scaled to this box. The file monitor is async, and a loaded sanitizer run went past a fixed 2 s. */
static void
wait_for_change (int *count, int from)
{
	gint64 until = g_get_monotonic_time () + (gint64) (10 * G_USEC_PER_SEC * test_slowness ());

	while (*count == from && g_get_monotonic_time () < until) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
}

/* Replace the settings file as an editor would, and wait for @group to say
   @key changed. */
static void
rewrite_and_wait (NemoConfigGroup *group, const char *key, const char *text)
{
	char  *path = nemo_config_get_path ();
	char  *detailed = g_strconcat ("changed::", key, NULL);
	gulong id;

	changed_count = 0;
	id = g_signal_connect (group, detailed, G_CALLBACK (on_changed), NULL);
	check (g_file_set_contents (path, text, -1, NULL));
	wait_for_change (&changed_count, 0);
	check (changed_count >= 1);
	g_signal_handler_disconnect (group, id);

	g_free (detailed);
	g_free (path);
}

static void
test_defaults (NemoConfigGroup *prefs, NemoConfigGroup *list_view)
{
	char **cols;

	/* Straight from the table, with nothing on disk yet. */
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == FALSE);
	check (nemo_config_get_boolean (prefs, "always-use-browser") == TRUE);
	check (nemo_config_get_enum (prefs, "click-policy") == NEMO_CLICK_POLICY_DOUBLE);

	cols = nemo_config_get_strv (list_view, "default-visible-columns");
	check (g_strv_length (cols) > 0);
	check (g_strcmp0 (cols[0], "name") == 0);
	g_strfreev (cols);
}

/* Defaults chosen on purpose rather than inherited, so a change to the key
 * table that quietly puts one back is caught. Media handling all starts off;
 * a new install opens in list view with ISO dates, asks before a move to the
 * trash, and shows owner, group, and permissions where the platform has them.
 * Location stays out of the list, Ext is between Size and Type, folders
 * expand in place, sizes count in 1024s, thumbnails follow the parent folder,
 * and a folder of images gets 320 pixel icons, 500 percent of 64.
 * Reads the effective value on a root with nothing stored. */
static void
test_product_defaults (void)
{
	NemoConfigGroup *media = nemo_config_get_group ("media-handling");
	NemoConfigGroup *prefs = nemo_config_get_group ("preferences");
	NemoConfigGroup *list_view = nemo_config_get_group ("list-view");
	char           **cols;

	check (nemo_config_get_boolean (media, GNOME_DESKTOP_MEDIA_HANDLING_AUTOMOUNT) == FALSE);
	check (nemo_config_get_boolean (media, GNOME_DESKTOP_MEDIA_HANDLING_AUTOMOUNT_OPEN) == FALSE);
	check (nemo_config_get_boolean (prefs, NEMO_PREFERENCES_MEDIA_HANDLING_DETECT_CONTENT) == FALSE);

	check (nemo_config_get_enum (prefs, NEMO_PREFERENCES_DEFAULT_FOLDER_VIEWER) ==
	       NEMO_DEFAULT_FOLDER_VIEWER_LIST_VIEW);
	check (nemo_config_get_enum (prefs, NEMO_PREFERENCES_DATE_FORMAT) == NEMO_DATE_FORMAT_ISO);
	check (nemo_config_get_boolean (prefs, NEMO_PREFERENCES_CONFIRM_MOVE_TO_TRASH) == TRUE);

	cols = nemo_config_get_strv (list_view, NEMO_PREFERENCES_LIST_VIEW_DEFAULT_VISIBLE_COLUMNS);
#ifdef G_OS_WIN32
	/* Windows has no group or mode bits to show, and each owner name costs a
	   call to the local security service. */
	check (!g_strv_contains ((const char *const *) cols, "owner"));
#else
	check (g_strv_contains ((const char *const *) cols, "owner"));
	check (g_strv_contains ((const char *const *) cols, "group"));
	check (g_strv_contains ((const char *const *) cols, "permissions"));
#endif
	check (!g_strv_contains ((const char *const *) cols, "where"));
	g_strfreev (cols);

	cols = nemo_config_get_strv (list_view, NEMO_PREFERENCES_LIST_VIEW_DEFAULT_COLUMN_ORDER);
	for (guint i = 0; cols[i] != NULL; i++) {
		if (g_strcmp0 (cols[i], "extension") == 0) {
			check (i > 0 && g_strcmp0 (cols[i - 1], "size") == 0);
			check (g_strcmp0 (cols[i + 1], "type") == 0);
		}
	}
	check (g_strv_contains ((const char *const *) cols, "extension"));
	g_strfreev (cols);

	check (nemo_config_get_boolean (list_view, NEMO_PREFERENCES_LIST_VIEW_ENABLE_EXPANSION) == TRUE);
	check (nemo_config_get_enum (prefs, NEMO_PREFERENCES_SIZE_PREFIXES) == 2);	/* base-2 */
	check (nemo_config_get_boolean (prefs, NEMO_PREFERENCES_INHERIT_SHOW_THUMBNAILS) == TRUE);
	check (nemo_config_get_int (nemo_config_get_group ("icon-view"),
	                            NEMO_PREFERENCES_ICON_VIEW_DEFAULT_IMAGE_ICON_SIZE) == 500);
}

static void
test_scalars (NemoConfigGroup *prefs, NemoConfigGroup *window_state)
{
	char *s;

	nemo_config_set_boolean (prefs, "show-hidden-files", TRUE);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);

	nemo_config_set_int (window_state, "sidebar-width", 321);
	check (nemo_config_get_int (window_state, "sidebar-width") == 321);

	nemo_config_set_string (window_state, "geometry", "800x600+10+20");
	s = nemo_config_get_string (window_state, "geometry");
	check (g_strcmp0 (s, "800x600+10+20") == 0);
	g_free (s);

	/* Enums round-trip through their nick, not their number. */
	nemo_config_set_enum (prefs, "click-policy", NEMO_CLICK_POLICY_SINGLE);
	check (nemo_config_get_enum (prefs, "click-policy") == NEMO_CLICK_POLICY_SINGLE);
}

static void
test_strv (NemoConfigGroup *list_view)
{
	const char *set[] = { "name", "size", NULL };
	const char *none[] = { NULL };
	char      **got;

	nemo_config_set_strv (list_view, "default-visible-columns", set);
	got = nemo_config_get_strv (list_view, "default-visible-columns");
	check (g_strv_length (got) == 2);
	check (g_strcmp0 (got[1], "size") == 0);
	g_strfreev (got);

	/* An emptied list must stay empty, not spring back to the default. */
	nemo_config_set_strv (list_view, "default-visible-columns", none);
	got = nemo_config_get_strv (list_view, "default-visible-columns");
	check (g_strv_length (got) == 0);
	g_strfreev (got);
}

/* A long list is written one "- " item per line, a short one in brackets,
 * and a list stacked in the file stays stacked once it's short. */
static void
test_long_list_stacked (NemoConfigGroup *list_view)
{
	NemoConfigGroup *root     = nemo_config_get_group ("");
	const char      *longer[] = { "/home/someone/Documents/projects", "/home/someone/Pictures/2026 trip",
	                              "/b, c", "[x]", "- y", "#z", NULL };
	const char      *edited[] = { "/home/someone/Music", "/srv/share/a much longer folder name", "/q", NULL };
	const char      *one[]    = { "/a", NULL };
	const char      *cols[]   = { "name", "size", NULL };
	char           **got;
	char            *text, *at;

	nemo_config_set_strv (list_view, "default-visible-columns", cols);
	nemo_config_set_strv (root, "favorites", longer);
	nemo_config_flush ();

	text = read_settings ();
	check (strstr (text, "favorites:\n\t- /home/someone/Documents/projects\n") != NULL);
	check (strstr (text, "favorites: [") == NULL);
	check (strstr (text, "default-visible-columns: [name, size]\n") != NULL);
	got = nemo_config_get_strv (root, "favorites");
	check (g_strv_equal ((const char *const *) got, longer));
	g_strfreev (got);

	/* Read back from the file, as the next start would, with one item
	 * changed so the reload says so. */
	at = strstr (text, "/home/someone/Documents/projects");
	check (at != NULL);
	if (at != NULL)
		at[strlen ("/home/someone/Documents/project")] = 'Z';
	rewrite_and_wait (root, "favorites", text);
	got = nemo_config_get_strv (root, "favorites");
	check (got[0] != NULL && g_strcmp0 (got[0], "/home/someone/Documents/projectZ") == 0);
	check (g_strv_length (got) == g_strv_length ((char **) longer));
	check (g_strv_length (got) >= 4 && g_strcmp0 (got[2], "/b, c") == 0 && g_strcmp0 (got[3], "[x]") == 0);
	g_strfreev (got);
	g_free (text);

	nemo_config_set_strv (root, "favorites", edited);
	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "favorites:\n\t- /home/someone/Music\n") != NULL);
	g_free (text);

	nemo_config_set_strv (root, "favorites", one);
	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "favorites:\n\t- /a\n") != NULL);
	g_free (text);

	nemo_config_reset (root, "favorites");
	nemo_config_reset (list_view, "default-visible-columns");
	nemo_config_flush ();
}

/* A value equal to the default is dropped, so a later change to that
 * default still applies for the user, and the file stays small. */
static void
test_default_not_stored (NemoConfigGroup *prefs)
{
	char *text;

	nemo_config_set_boolean (prefs, "always-use-browser", TRUE);  /* == default */
	nemo_config_flush ();

	text = read_settings ();
	check (strstr (text, "always-use-browser") == NULL);
	g_free (text);

	nemo_config_set_boolean (prefs, "always-use-browser", FALSE); /* != default */
	nemo_config_flush ();

	text = read_settings ();
	check (strstr (text, "always-use-browser") != NULL);
	g_free (text);

	/* reset drops it again */
	nemo_config_reset (prefs, "always-use-browser");
	check (nemo_config_get_boolean (prefs, "always-use-browser") == TRUE);

	/* A decimal one put back to its default goes too. */
	{
		NemoConfigGroup *cache = nemo_config_get_group ("file-cache");

		nemo_config_set_double (cache, "max-size-gib", 3.0);
		nemo_config_flush ();
		text = read_settings ();
		check (strstr (text, "max-size-gib") != NULL);
		g_free (text);

		nemo_config_set_double (cache, "max-size-gib", 2.0);
		nemo_config_flush ();
		text = read_settings ();
		check (strstr (text, "max-size-gib") == NULL);
		g_free (text);
		check (!nemo_config_is_set (cache, "max-size-gib"));
	}
}

static void
test_changed_signal (NemoConfigGroup *prefs)
{
	gulong id;

	changed_count = 0;
	id = g_signal_connect (prefs, "changed::show-hidden-files",
	                       G_CALLBACK (on_changed), NULL);

	nemo_config_set_boolean (prefs, "show-hidden-files", FALSE);
	check (changed_count == 1);
	check (g_strcmp0 (changed_key, "show-hidden-files") == 0);

	/* A different key must not call a detailed handler. */
	nemo_config_set_boolean (prefs, "sort-directories-first", FALSE);
	check (changed_count == 1);

	g_signal_handler_disconnect (prefs, id);
	g_clear_pointer (&changed_key, g_free);
}

static void
test_bind (NemoConfigGroup *prefs)
{
	GtkWidget *toggle = gtk_check_button_new ();

	g_object_ref_sink (toggle);

	nemo_config_set_boolean (prefs, "show-hidden-files", TRUE);
	nemo_config_bind (prefs, "show-hidden-files", toggle, "active",
	                  NEMO_CONFIG_BIND_DEFAULT);

	/* config -> widget, applied at bind time */
	check (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (toggle)) == TRUE);

	/* config -> widget, on change */
	nemo_config_set_boolean (prefs, "show-hidden-files", FALSE);
	check (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (toggle)) == FALSE);

	/* widget -> config */
	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (toggle), TRUE);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);

	/* the binding must not outlive the widget */
	g_object_unref (toggle);
	nemo_config_set_boolean (prefs, "show-hidden-files", FALSE);
}

/* The settings dialog binds every combo and radio through a mapping that
 * fills in the nick and leaves the number alone. Taking the number wrote the
 * zero-valued nick whatever was picked - for the executable-text setting that
 * meant "run it" no matter what the dialog showed. */
static gboolean
viewer_get_mapping (GValue *value, const NemoConfigValue *config_value, G_GNUC_UNUSED gpointer data)
{
	g_value_set_boolean (value, g_strcmp0 (config_value->s, "compact-view") == 0);
	return TRUE;
}

static gboolean
viewer_set_mapping (const GValue *value, NemoConfigValue *config_value, G_GNUC_UNUSED gpointer data)
{
	config_value->s = g_strdup (g_value_get_boolean (value) ? "compact-view"
	                                                        : "list-view");
	return TRUE;
}

static void
test_enum_bind_by_nick (NemoConfigGroup *prefs)
{
	GtkWidget *toggle = gtk_check_button_new ();
	char      *text;

	g_object_ref_sink (toggle);
	nemo_config_bind_with_mapping (prefs, "default-folder-viewer",
	                               toggle, "active", NEMO_CONFIG_BIND_DEFAULT,
	                               viewer_get_mapping, viewer_set_mapping,
	                               NULL, NULL);

	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (toggle), TRUE);
	nemo_config_flush ();

	text = read_settings ();
	check (strstr (text, "default-folder-viewer: compact-view") != NULL);
	/* icon-view is the zero-valued nick, i.e. what the bug stored */
	check (strstr (text, "icon-view") == NULL);
	g_free (text);

	g_object_unref (toggle);
	nemo_config_reset (prefs, "default-folder-viewer");
}

/* What Settings' revert arrows read. A key written out at its default still
 * counts as the default, and a control's default goes through its own
 * binding, so an inverted box gives what the box shows. */
static void
test_is_default (NemoConfigGroup *prefs, NemoConfigGroup *list_view)
{
	GtkWidget       *inverted = gtk_check_button_new ();
	GtkWidget       *mapped = gtk_check_button_new ();
	GtkWidget       *unbound = gtk_check_button_new ();
	GValue           value = G_VALUE_INIT;
	NemoConfigGroup *group = NULL;
	const char      *key = NULL;
	const char      *one[] = { "name", NULL };
	char           **def;

	g_object_ref_sink (inverted);
	g_object_ref_sink (mapped);
	g_object_ref_sink (unbound);

	nemo_config_reset (prefs, "always-use-browser");
	check (nemo_config_is_default (prefs, "always-use-browser"));
	nemo_config_set_boolean (prefs, "always-use-browser", FALSE);
	check (!nemo_config_is_default (prefs, "always-use-browser"));
	nemo_config_flush ();

	/* Written out in full by hand. */
	rewrite_and_wait (prefs, "always-use-browser", "preferences:\n\talways-use-browser: true\n");
	check (nemo_config_is_set (prefs, "always-use-browser"));
	check (nemo_config_is_default (prefs, "always-use-browser"));

	nemo_config_set_enum (prefs, "click-policy", 0);
	check (!nemo_config_is_default (prefs, "click-policy"));
	nemo_config_reset (prefs, "click-policy");
	check (nemo_config_is_default (prefs, "click-policy"));

	def = nemo_config_get_default_strv (list_view, "default-visible-columns");
	check (def[0] != NULL);
	nemo_config_set_strv (list_view, "default-visible-columns", one);
	check (!nemo_config_is_default (list_view, "default-visible-columns"));
	nemo_config_set_strv (list_view, "default-visible-columns", (const char *const *) def);
	check (nemo_config_is_default (list_view, "default-visible-columns"));
	g_strfreev (def);

	check (nemo_config_get_summary (prefs, "always-use-browser") != NULL);

	nemo_config_bind (prefs, "always-use-browser", inverted, "active",
	                  NEMO_CONFIG_BIND_INVERT_BOOLEAN);
	check (nemo_config_control_key (inverted, &group, &key));
	check (group == prefs && g_strcmp0 (key, "always-use-browser") == 0);
	check (nemo_config_control_default (inverted, &value));
	check (G_VALUE_HOLDS_BOOLEAN (&value) && !g_value_get_boolean (&value));
	g_value_unset (&value);

	nemo_config_bind_with_mapping (prefs, "default-folder-viewer", mapped, "active",
	                               NEMO_CONFIG_BIND_DEFAULT,
	                               viewer_get_mapping, viewer_set_mapping, NULL, NULL);
	gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (mapped), TRUE);
	check (!nemo_config_is_default (prefs, "default-folder-viewer"));
	check (nemo_config_control_default (mapped, &value));
	check (G_VALUE_HOLDS_BOOLEAN (&value) && !g_value_get_boolean (&value));
	g_value_unset (&value);
	nemo_config_reset (prefs, "default-folder-viewer");

	check (!nemo_config_control_key (unbound, NULL, NULL));
	check (!nemo_config_control_default (unbound, &value));

	g_object_unref (unbound);
	g_object_unref (mapped);
	g_object_unref (inverted);
}

/* Setting a comment appends a line rather than replacing one, so re-applying it on every write grew the same comment without bound. */
static void
test_comment_written_once (NemoConfigGroup *prefs)
{
	const char *summary = "# Widest a tab may get, as a percentage of the tab strip";
	char       *text, *at;
	int         seen = 0;

	nemo_config_set_int (prefs, "tab-width-max-percent", 21);
	nemo_config_set_int (prefs, "tab-width-max-percent", 22);
	nemo_config_set_int (prefs, "tab-width-max-percent", 23);
	nemo_config_flush ();

	text = read_file ();
	for (at = text; (at = strstr (at, summary)) != NULL; at++)
		seen++;
	check (seen == 1);
	g_free (text);
}

static void
test_persistence (void)
{
	char *text;

	nemo_config_set_boolean (nemo_config_get_group ("preferences"),
	                         "show-hidden-files", TRUE);
	nemo_config_set_boolean (nemo_config_get_group ("preferences"),
	                         "confirm-drag-move", FALSE);
	nemo_config_flush ();

	text = read_settings ();
	/* Written as SHCL, grouped, with the summary kept as a comment. */
	check (strstr (text, "preferences:") != NULL);
	check (strstr (text, "show-hidden-files: true") != NULL);
	check (strstr (text, "# Ask before a drop moves files") != NULL);
	g_free (text);
}

/* An external edit is picked up and reported as a per-key change. */
static void
test_external_edit (NemoConfigGroup *prefs)
{
	char  *path = nemo_config_get_path ();

	nemo_config_set_boolean (prefs, "show-hidden-files", FALSE);
	nemo_config_flush ();

	changed_count = 0;
	g_signal_connect (prefs, "changed::show-hidden-files",
	                  G_CALLBACK (on_changed), NULL);

	check (g_file_set_contents (path,
	                           "preferences:\n\tshow-hidden-files: true\n", -1, NULL));

	wait_for_change (&changed_count, 0);

	check (changed_count >= 1);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);

	/* A key that was already in the file, edited to a different value. The
	 * diff has to compare the values, rather than only notice a key appear or go. */
	changed_count = 0;
	check (g_file_set_contents (path,
	                           "preferences:\n\tshow-hidden-files: false\n", -1, NULL));
	wait_for_change (&changed_count, 0);

	check (changed_count >= 1);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == FALSE);

	g_free (path);
}

/* A file that exists but can't be read (share lock, or the delete half of a
 * non-atomic external save) must not swap defaults into memory - a queued
 * save would then wipe the real file. Simulated by putting a directory at
 * the config path, which fails the read on any platform and any uid. */
static void
test_unreadable_file_kept (NemoConfigGroup *prefs)
{
	char *path = nemo_config_get_path ();
	int   spins = 0;

	nemo_config_set_boolean (prefs, "show-hidden-files", TRUE);
	nemo_config_flush ();

	g_remove (path);
	g_mkdir (path, 0700);

	/* let the monitor's DELETED/CREATED events come through */
	while (spins++ < 100) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (10000);
	}

	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);

	g_rmdir (path);
	nemo_config_set_boolean (prefs, "show-hidden-files", FALSE);
	nemo_config_flush ();
	g_free (path);
}

/* strstr and even g_strstr_len stop at an embedded NUL, which is the very
 * byte under test - so search the raw buffer by hand. */
static gboolean
buf_contains (const char *buf, gsize len, const char *needle)
{
	gsize nlen = strlen (needle);
	gsize i;

	for (i = 0; nlen > 0 && i + nlen <= len; i++)
		if (memcmp (buf + i, needle, nlen) == 0)
			return TRUE;
	return FALSE;
}

/* A NUL that came in from the file must survive the next save instead of
 * truncating everything after it. SHCL writes it back as its NUL escape. */
static void
test_nul_survives_save (NemoConfigGroup *window_state)
{
	char        *path = nemo_config_get_path ();
	const char   before[] = "window-state:\n\tgeometry: \"a\0b\"\n\tsidebar-width: 444\n";
	char        *text = NULL;
	gsize        len = 0;

	changed_count = 0;
	g_signal_connect (window_state, "changed::sidebar-width",
	                  G_CALLBACK (on_changed), NULL);

	check (g_file_set_contents (path, before, sizeof (before) - 1, NULL));
	wait_for_change (&changed_count, 0);
	check (nemo_config_get_int (window_state, "sidebar-width") == 444);

	nemo_config_set_int (window_state, "sidebar-width", 445);
	nemo_config_flush ();

	check (g_file_get_contents (path, &text, &len, NULL));
	check (text != NULL && buf_contains (text, len, "\"a\xe2\x97\x89NUL\xe2\x97\x89" "b\""));
	check (text != NULL && buf_contains (text, len, "sidebar-width"));
	g_free (text);
	g_free (path);
}

/* An implausibly large file must be refused, not parsed. The in-memory
 * settings must survive the refusal. */
static void
test_oversized_file_refused (NemoConfigGroup *prefs)
{
	char  *path = nemo_config_get_path ();
	char  *blob;
	gsize  n = 9 * 1024 * 1024;   /* over the 8 MiB cap */
	int    spins = 0;

	nemo_config_set_boolean (prefs, "show-hidden-files", TRUE);
	nemo_config_flush ();

	blob = g_malloc (n);
	memset (blob, 'x', n);
	check (g_file_set_contents (path, blob, n, NULL));
	g_free (blob);

	/* let the monitor fire and hit load_locked's cap */
	while (spins++ < 100) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (10000);
	}

	/* value preserved, process still alive */
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);

	g_remove (path);
	nemo_config_set_boolean (prefs, "show-hidden-files", FALSE);
	nemo_config_flush ();
	g_free (path);
}

static void
count_up (G_GNUC_UNUSED NemoConfigGroup *group, G_GNUC_UNUSED const char *key, gpointer count)
{
	(*(int *) count)++;
}

/* A whole number and a list go back out at their default too, no list at all means an empty one, and a reset drops both copies of a key written twice. */
static void
test_default_not_stored_others (NemoConfigGroup *prefs, NemoConfigGroup *list_view, NemoConfigGroup *window_state)
{
	char **cols, **def;
	char  *text;
	int    count = 0;
	gulong id;

	nemo_config_set_int64 (window_state, "sidebar-width", 333);
	nemo_config_set_strv (list_view, "default-visible-columns", NULL);
	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "sidebar-width: 333") != NULL);
	check (strstr (text, "default-visible-columns") != NULL);
	g_free (text);
	cols = nemo_config_get_strv (list_view, "default-visible-columns");
	check (g_strv_length (cols) == 0);
	g_strfreev (cols);

	/* The default still says it changed, the second time too. */
	id = g_signal_connect (window_state, "changed::sidebar-width", G_CALLBACK (count_up), &count);
	nemo_config_set_int64 (window_state, "sidebar-width", 240);
	check (count == 1);
	nemo_config_set_int64 (window_state, "sidebar-width", 240);
	check (count == 2);
	g_signal_handler_disconnect (window_state, id);

	def = nemo_config_get_default_strv (list_view, "default-visible-columns");
	nemo_config_set_strv (list_view, "default-visible-columns", (const char *const *) def);
	g_strfreev (def);
	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "sidebar-width") == NULL);
	check (strstr (text, "default-visible-columns") == NULL);
	g_free (text);

	rewrite_and_wait (window_state, "sidebar-width", "preferences:\n\tshow-hidden-files: true\n\tshow-hidden-files: on\nwindow-state:\n\tsidebar-width: 444\n");
	nemo_config_reset (prefs, "show-hidden-files");
	check (!nemo_config_is_set (prefs, "show-hidden-files"));
	nemo_config_reset (window_state, "sidebar-width");
	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "show-hidden-files") == NULL);
	g_free (text);
}

/* A key written twice by hand used to read as an empty list, which opened the
 * list view with no columns at all. It falls back to the default instead, and
 * so does a scalar. The warning it logs is expected. */
static void
test_duplicate_key_falls_back (NemoConfigGroup *prefs, NemoConfigGroup *list_view)
{
	char **cols;

	rewrite_and_wait (list_view, "default-visible-columns",
	                  "list-view:\n"
	                  "\tdefault-visible-columns: [name, size]\n"
	                  "\tdefault-visible-columns: type\n"
	                  "preferences:\n"
	                  "\tshow-hidden-files: true\n"
	                  "\tshow-hidden-files: on\n");

	cols = nemo_config_get_strv (list_view, "default-visible-columns");
	check (g_strv_length (cols) > 1);
	check (cols[0] != NULL && g_strcmp0 (cols[0], "name") == 0);
	check (g_strv_contains ((const char *const *) cols, "date_modified"));
	g_strfreev (cols);

	check (nemo_config_get_boolean (prefs, "show-hidden-files") == FALSE);

	/* A change made here takes, over both copies. SHCL sets neither. */
	{
		const char *const picked[] = { "name", "type", NULL };
		char             *text;

		nemo_config_set_boolean (prefs, "show-hidden-files", TRUE);
		nemo_config_set_strv (list_view, "default-visible-columns", picked);
		check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);
		cols = nemo_config_get_strv (list_view, "default-visible-columns");
		check (g_strv_equal ((const char *const *) cols, picked));
		g_strfreev (cols);

		nemo_config_flush ();
		text = read_settings ();
		check (strstr (text, "show-hidden-files: on") == NULL);
		check (strstr (text, "default-visible-columns: type") == NULL);
		g_free (text);
	}

	nemo_config_reset (list_view, "default-visible-columns");
	nemo_config_reset (prefs, "show-hidden-files");
	nemo_config_flush ();
}

/* SHCL refuses text that isn't UTF-8 and writes nothing, so the old value
 * stays, with a warning. */
static void
test_bad_utf8_refused (NemoConfigGroup *prefs)
{
	char *got;

	nemo_config_set_string (prefs, "bulk-rename-tool", "good.exe");
	nemo_config_set_string (prefs, "bulk-rename-tool", "bad\xff.exe");
	got = nemo_config_get_string (prefs, "bulk-rename-tool");
	check (g_strcmp0 (got, "good.exe") == 0);
	g_free (got);

	nemo_config_reset (prefs, "bulk-rename-tool");
	nemo_config_flush ();
}

/* A hand edit saved as Latin-1 isn't UTF-8, which SHCL's parser assumes: the byte for e-acute swallowed the escape after it, so the value changed, its line stopped reading on the next load, and the other keys read from the file anyway. The file is refused as SHCL's own reader refuses it, and isn't saved over until it reads. */
static void
test_not_utf8_file_kept (NemoConfigGroup *prefs, NemoConfigGroup *window_state)
{
	char       *path = nemo_config_get_path ();
	const char  latin1[] = "preferences:\n\tshow-hidden-files: false\n\tbulk-rename-tool: \"caf\xe9\xe2\x97\x89" "DOUBLE_QUOTE\xe2\x97\x89x\"\n";
	char       *text = NULL;
	gsize       len = 0;

	nemo_config_set_boolean (prefs, "show-hidden-files", TRUE);
	nemo_config_flush ();

	/* The flush reads the file first, since it isn't the last one written, so no wait on the monitor. */
	check (g_file_set_contents (path, latin1, sizeof (latin1) - 1, NULL));
	nemo_config_set_int (window_state, "sidebar-width", 446);
	nemo_config_flush ();

	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);
	check (g_file_get_contents (path, &text, &len, NULL));
	check (text != NULL && len == sizeof (latin1) - 1 && memcmp (text, latin1, len) == 0);
	g_free (text);

	/* Fixed by hand, it reads, and saves go on. */
	rewrite_and_wait (prefs, "show-hidden-files",
	                  "preferences:\n\tshow-hidden-files: false\n\tbulk-rename-tool: \"caf\xc3\xa9\xe2\x97\x89" "DOUBLE_QUOTE\xe2\x97\x89x\"\n");
	text = nemo_config_get_string (prefs, "bulk-rename-tool");
	check (g_strcmp0 (text, "caf\xc3\xa9\"x") == 0);
	g_free (text);
	nemo_config_set_int (window_state, "sidebar-width", 447);
	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "sidebar-width: 447") != NULL);
	g_free (text);

	nemo_config_reset (prefs, "bulk-rename-tool");
	nemo_config_reset (prefs, "show-hidden-files");
	nemo_config_reset (window_state, "sidebar-width");
	nemo_config_flush ();
	g_free (path);
}

static void
look_for_e026 (const char *domain, GLogLevelFlags level, const char *message, gpointer found)
{
	if (strstr (message, "E026") != NULL)
		*(gboolean *) found = TRUE;
	else
		g_log_default_handler (domain, level, message, NULL);
}

/* Hints don't use up the 10 lines the log gives to errors. */
static void
test_error_after_hints_logged (NemoConfigGroup *prefs)
{
	GString *text = g_string_new ("preferences:\n\tshow-hidden-files: true\n");
	gboolean found = FALSE;
	int      i;

	nemo_config_flush ();
	for (i = 0; i < 12; i++)
		g_string_append_printf (text, "k%d: a#b\n", i);
	g_string_append (text, "list-view:\n\tdefault-visible-columns: name, size\n");

	g_log_set_default_handler (look_for_e026, &found);
	rewrite_and_wait (prefs, "show-hidden-files", text->str);
	g_log_set_default_handler (g_log_default_handler, NULL);
	check (found);

	rewrite_and_wait (prefs, "show-hidden-files", "");
	g_string_free (text, TRUE);
}

/* A change is saved a couple of seconds after it is made. An external edit
 * arriving inside that window used to reload the file over it, so the change
 * was lost. It's kept across the reload and saved with the rest. */
static void
test_pending_change_survives_reload (NemoConfigGroup *prefs, NemoConfigGroup *window_state)
{
	char *text;

	nemo_config_flush ();
	nemo_config_set_int (window_state, "sidebar-width", 555);

	/* No flush: the change is still only in memory. */
	rewrite_and_wait (prefs, "show-hidden-files",
	                  "preferences:\n\tshow-hidden-files: true\n");

	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);
	check (nemo_config_get_int (window_state, "sidebar-width") == 555);

	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "sidebar-width: 555") != NULL);
	check (strstr (text, "show-hidden-files: true") != NULL);
	g_free (text);

	nemo_config_reset (window_state, "sidebar-width");
	nemo_config_reset (prefs, "show-hidden-files");
	nemo_config_flush ();
}

/* The other direction: a hand edit saved while a change made here is waiting
 * to be written, and before the file monitor has said anything. No main loop
 * runs between the edit and the flush, so only the save itself can see it.
 * The edit keeps every key it changed, except one also changed here, where the
 * change made here wins, as it does when the monitor gets there first. */
static void
test_hand_edit_survives_save (NemoConfigGroup *prefs, NemoConfigGroup *window_state)
{
	char  *path = nemo_config_get_path ();
	char  *text;
	gulong id;
	int    spins = 0, seen;

	nemo_config_flush ();
	nemo_config_set_int (window_state, "sidebar-width", 556);

	changed_count = 0;
	id = g_signal_connect (prefs, "changed::show-hidden-files",
	                       G_CALLBACK (on_changed), NULL);
	check (g_file_set_contents (path,
	                           "preferences:\n"
	                           "\tshow-hidden-files: true\n"
	                           "window-state:\n"
	                           "\tsidebar-width: 300\n", -1, NULL));
	nemo_config_flush ();

	text = read_settings ();
	check (strstr (text, "show-hidden-files: true") != NULL);
	check (strstr (text, "sidebar-width: 556") != NULL);
	g_free (text);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);
	check (nemo_config_get_int (window_state, "sidebar-width") == 556);
	/* test_external_edit left a second handler on this key. */
	check (changed_count >= 1);
	seen = changed_count;

	/* The monitor's late events for the edit must change nothing now. */
	while (spins++ < 100) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (5000);
	}
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);
	check (nemo_config_get_int (window_state, "sidebar-width") == 556);
	check (changed_count == seen);
	g_signal_handler_disconnect (prefs, id);

	nemo_config_reset (window_state, "sidebar-width");
	nemo_config_reset (prefs, "show-hidden-files");
	nemo_config_flush ();
	g_free (path);
}

/* The save drops the lock between making its text and writing it, and says what the hand edit changed in that gap. A key set there isn't in the file yet, so the next hand edit mustn't lose it. */
static void
set_width_in_gap (G_GNUC_UNUSED NemoConfigGroup *group, G_GNUC_UNUSED const char *key, gpointer window_state)
{
	nemo_config_set_int (window_state, "sidebar-width", 561);
}

static void
test_set_while_saving_kept (NemoConfigGroup *prefs, NemoConfigGroup *window_state)
{
	char  *path = nemo_config_get_path ();
	char  *text;
	gulong id;

	nemo_config_flush ();
	nemo_config_set_boolean (prefs, "always-use-browser", FALSE);
	id = g_signal_connect (prefs, "changed::show-hidden-files", G_CALLBACK (set_width_in_gap), window_state);
	check (g_file_set_contents (path, "preferences:\n\tshow-hidden-files: true\n", -1, NULL));
	nemo_config_flush ();
	g_signal_handler_disconnect (prefs, id);
	check (nemo_config_get_int (window_state, "sidebar-width") == 561);

	check (g_file_set_contents (path, "preferences:\n\tshow-hidden-files: true\n\talways-use-browser: false\n", -1, NULL));
	nemo_config_flush ();
	check (nemo_config_get_int (window_state, "sidebar-width") == 561);
	text = read_settings ();
	check (strstr (text, "sidebar-width: 561") != NULL);
	g_free (text);

	nemo_config_reset (window_state, "sidebar-width");
	nemo_config_reset (prefs, "show-hidden-files");
	nemo_config_reset (prefs, "always-use-browser");
	nemo_config_flush ();
	g_free (path);
}

/* The same race, with the file removed by hand, then with one in a newer
 * format put in its place. Each is taken as the monitor would take it. */
static void
test_hand_delete_and_newer_before_save (NemoConfigGroup *prefs, NemoConfigGroup *window_state)
{
	static const char newer[] =
		"preferences.show-hidden-files: true\n"
		"\n"
		"##    Format   999\n";
	char *path = nemo_config_get_path ();
	char *text;
	int   spins = 0;

	nemo_config_set_boolean (prefs, "show-hidden-files", TRUE);
	nemo_config_flush ();

	/* Removing the file is going back to defaults, apart from the change made here. */
	nemo_config_set_int (window_state, "sidebar-width", 557);
	check (g_remove (path) == 0);
	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "show-hidden-files") == NULL);
	check (strstr (text, "sidebar-width: 557") != NULL);
	g_free (text);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == FALSE);

	/* A newer format is read, never saved over. */
	nemo_config_set_int (window_state, "sidebar-width", 558);
	check (g_file_set_contents (path, newer, -1, NULL));
	nemo_config_flush ();
	text = read_file ();
	check (strcmp (text, newer) == 0);
	g_free (text);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);
	check (nemo_config_get_int (window_state, "sidebar-width") == 558);

	/* A current file again, and the change made meanwhile goes out with it. */
	check (g_file_set_contents (path, "window-state.sidebar-width: 300\n", -1, NULL));
	nemo_config_set_int (window_state, "sidebar-width", 559);
	nemo_config_flush ();
	text = read_settings ();
	check (strstr (text, "sidebar-width: 559") != NULL);
	check (strstr (text, "show-hidden-files") == NULL);
	g_free (text);
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == FALSE);

	while (spins++ < 100) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (5000);
	}
	nemo_config_reset (window_state, "sidebar-width");
	nemo_config_flush ();
	g_free (path);
}

/* A count of its own: an earlier test leaves on_changed connected to the
   same key. */
static int      thread_changes;
static GThread *changed_on;

static void
on_changed_note_thread (G_GNUC_UNUSED NemoConfigGroup *group, G_GNUC_UNUSED const char *key, G_GNUC_UNUSED gpointer data)
{
	thread_changes++;
	changed_on = g_thread_self ();
}

static gpointer
set_from_worker (gpointer data)
{
	nemo_config_set_boolean (data, "show-hidden-files", TRUE);
	return NULL;
}

/* File operations set favorites from worker threads, and every handler touches
 * widgets, so a change is always announced on the main thread. */
static void
test_changed_on_main_thread (NemoConfigGroup *prefs)
{
	GThread *worker;
	gulong   id;

	thread_changes = 0;
	changed_on = NULL;
	id = g_signal_connect (prefs, "changed::show-hidden-files",
	                       G_CALLBACK (on_changed_note_thread), NULL);

	worker = g_thread_new ("config-set", set_from_worker, prefs);
	g_thread_join (worker);

	/* Not delivered on the worker, and delivered once the main loop runs. */
	check (thread_changes == 0);
	wait_for_change (&thread_changes, 0);
	check (thread_changes == 1);
	check (changed_on == g_thread_self ());
	check (nemo_config_get_boolean (prefs, "show-hidden-files") == TRUE);

	g_signal_handler_disconnect (prefs, id);
	nemo_config_reset (prefs, "show-hidden-files");
	nemo_config_flush ();
}

/* Windows paths have backslashes and spaces. Before SHCL 3 a backslash in bare
 * text was an escape, so a UNC path read back doubled; each has to come back
 * byte for byte after a save and a reload from the file. */
static void
test_backslash_paths_round_trip (NemoConfigGroup *prefs, NemoConfigGroup *window_state)
{
	const char *paths[] = { "C:\\Users\\x\\a b", "\\\\srv\\share\\d", "C:\\", NULL };
	int         i;

	for (i = 0; paths[i] != NULL; i++) {
		char *text, *with_edit, *got, *want_width;

		nemo_config_set_string (prefs, "bulk-rename-tool", paths[i]);
		nemo_config_flush ();

		/* The same file with one more line, so it is reloaded from disk. */
		text = read_file ();
		want_width = g_strdup_printf ("%d", 600 + i);
		with_edit = g_strconcat (text, "\nwindow-state.sidebar-width: ", want_width, "\n", NULL);
		rewrite_and_wait (window_state, "sidebar-width", with_edit);
		check (nemo_config_get_int (window_state, "sidebar-width") == 600 + i);

		got = nemo_config_get_string (prefs, "bulk-rename-tool");
		if (g_strcmp0 (got, paths[i]) != 0) {
			g_printerr ("FAIL %s:%d: %s came back as %s\n",
			            __FILE__, __LINE__, paths[i], got);
			failures++;
		}

		g_free (got);
		g_free (with_edit);
		g_free (want_width);
		g_free (text);
		nemo_config_reset (window_state, "sidebar-width");
		nemo_config_flush ();
	}

	nemo_config_reset (prefs, "bulk-rename-tool");
	nemo_config_flush ();
}

/* About 3 KB of text, different for each n. */
static char *
long_value (int n)
{
	GString *text = g_string_new (NULL);

	while (text->len < 3000)
		g_string_append_printf (text, "part-%d-%zu/", n, text->len);

	return g_string_free (text, FALSE);
}

/* SHCL 2 handed every read out of an arena only a full reparse gave back, so
 * the store rebuilt itself past 256 KB. SHCL 3 lets each read go once it is
 * copied out. So reloads well past that size still read and still announce,
 * and a long run of reads doesn't grow the heap by what it read. There are 100
 * rewrites of 3 KB, since each one waits on the file monitor. */
static void
test_many_reloads (NemoConfigGroup *window_state)
{
	int i;
	int wrong = 0;

	for (i = 0; i < 100; i++) {
		char *value = long_value (i);
		char *text = g_strconcat ("window-state:\n\tgeometry: ", value, "\n", NULL);
		char *got;

		rewrite_and_wait (window_state, "geometry", text);
		got = nemo_config_get_string (window_state, "geometry");
		if (g_strcmp0 (got, value) != 0)
			wrong++;

		g_free (got);
		g_free (text);
		g_free (value);
	}
	check (wrong == 0);

	{
		NemoConfigGroup  *list_view = nemo_config_get_group ("list-view");
		const char       *names[101];
		char            **owned = g_new0 (char *, 101);
		gint64            used_before, used_after;

		/* A list read is where SHCL 3 still hands out arena memory. */
		for (i = 0; i < 100; i++) {
			owned[i] = g_strdup_printf ("column-%d", i);
			names[i] = owned[i];
		}
		names[100] = NULL;
		nemo_config_set_strv (list_view, "default-visible-columns", names);

		used_before = test_heap_in_use ();
		for (i = 0; i < 20000; i++)
			g_strfreev (nemo_config_get_strv (list_view, "default-visible-columns"));
		used_after = test_heap_in_use ();

		/* 20000 reads of 100 entries is about 32 MB if nothing is given back. */
		if (used_before >= 0 && used_after - used_before > 4 * 1024 * 1024) {
			g_printerr ("FAIL %s:%d: 20000 list reads grew the heap by %" G_GINT64_FORMAT " bytes\n",
			            __FILE__, __LINE__, used_after - used_before);
			failures++;
		}

		g_strfreev (owned);
		nemo_config_reset (list_view, "default-visible-columns");
	}

	nemo_config_reset (window_state, "geometry");
	nemo_config_flush ();
}

/* SHCL writes a float with a dot whatever the locale. Under a comma-decimal
 * locale every float read used to fail back to its default, and the file got
 * the comma. Needs such a locale installed; without one this case is skipped
 * and the rest of the test still runs. */
static void
test_float_under_comma_locale (void)
{
	static const char *const candidates[] = {
		"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "fr_FR.utf8",
		"nl_NL.UTF-8", "ru_RU.UTF-8", "German_Germany.1252", "de-DE", NULL
	};
	NemoConfigGroup *cache = nemo_config_get_group ("file-cache");
	char            *old = g_strdup (setlocale (LC_NUMERIC, NULL));
	char            *text;
	const char      *used = NULL;
	int              i;

	for (i = 0; candidates[i] != NULL && used == NULL; i++) {
		if (setlocale (LC_NUMERIC, candidates[i]) != NULL &&
		    strcmp (localeconv ()->decimal_point, ",") == 0)
			used = candidates[i];
	}

	if (used == NULL) {
		g_print ("SKIP: float under a comma-decimal locale: none installed\n");
		setlocale (LC_NUMERIC, old);
		g_free (old);
		return;
	}

	nemo_config_set_double (cache, "max-size-gib", 1.5);
	check (nemo_config_get_double (cache, "max-size-gib") == 1.5);
	nemo_config_flush ();

	text = read_settings ();
	check (strstr (text, "max-size-gib: 1.5") != NULL);
	g_free (text);

	rewrite_and_wait (cache, "max-size-gib", "file-cache:\n\tmax-size-gib: 2.25\n");
	check (nemo_config_get_double (cache, "max-size-gib") == 2.25);

	setlocale (LC_NUMERIC, old);
	g_free (old);
	nemo_config_reset (cache, "max-size-gib");
	nemo_config_flush ();
}

/* The accessors take an interned "group.key" stored in key-table order rather
   than building the string per read, so a key added or moved out of step with
   that table would quietly read and write a neighbor's value. Give every key
   a value of its own, then read the lot back. Runs last: it leaves the whole
   table set. */
static void
test_keys_keep_their_own_values (void)
{
	guint i;

	for (i = 0; nemo_config_keys[i].key != NULL; i++) {
		const NemoConfigKey *k = &nemo_config_keys[i];
		NemoConfigGroup     *g = nemo_config_get_group (k->group);
		char                *marker;

		switch (k->type) {
		case NEMO_CONFIG_BOOL:
			nemo_config_set_boolean (g, k->key, g_strcmp0 (k->def, "true") != 0);
			break;
		case NEMO_CONFIG_INT:
			nemo_config_set_int64 (g, k->key, 100000 + i);
			break;
		case NEMO_CONFIG_FLOAT:
			nemo_config_set_double (g, k->key, 100000.0 + i);
			break;
		case NEMO_CONFIG_STRING:
			marker = g_strdup_printf ("marker-%u", i);
			nemo_config_set_string (g, k->key, marker);
			g_free (marker);
			break;
		case NEMO_CONFIG_STRING_LIST: {
			const char *one[2];

			marker = g_strdup_printf ("marker-%u", i);
			one[0] = marker;
			one[1] = NULL;
			nemo_config_set_strv (g, k->key, one);
			g_free (marker);
			break;
		}
		case NEMO_CONFIG_ENUM:
			/* The last nick, so a key whose default is the first one moves. */
			if (k->enum_values != NULL) {
				const NemoConfigEnumValue *v;

				for (v = k->enum_values; v[1].nick != NULL; v++)
					;
				nemo_config_set_enum (g, k->key, v->value);
			}
			break;
		}
	}

	nemo_config_flush ();

	for (i = 0; nemo_config_keys[i].key != NULL; i++) {
		const NemoConfigKey *k = &nemo_config_keys[i];
		NemoConfigGroup     *g = nemo_config_get_group (k->group);
		char                *want, *got;
		char               **list;

		switch (k->type) {
		case NEMO_CONFIG_BOOL:
			check (nemo_config_get_boolean (g, k->key) ==
			       (g_strcmp0 (k->def, "true") != 0));
			break;
		case NEMO_CONFIG_INT:
			check (nemo_config_get_int64 (g, k->key) == (gint64) (100000 + i));
			break;
		case NEMO_CONFIG_FLOAT:
			// codeql[cpp/equality-on-floats] an exact round trip is what's tested
			check (nemo_config_get_double (g, k->key) == 100000.0 + i);
			break;
		case NEMO_CONFIG_STRING:
			want = g_strdup_printf ("marker-%u", i);
			got  = nemo_config_get_string (g, k->key);
			check (g_strcmp0 (got, want) == 0);
			g_free (got);
			g_free (want);
			break;
		case NEMO_CONFIG_STRING_LIST:
			want = g_strdup_printf ("marker-%u", i);
			list = nemo_config_get_strv (g, k->key);
			check (g_strv_length (list) == 1 && g_strcmp0 (list[0], want) == 0);
			g_strfreev (list);
			g_free (want);
			break;
		case NEMO_CONFIG_ENUM:
			if (k->enum_values != NULL) {
				const NemoConfigEnumValue *v;

				for (v = k->enum_values; v[1].nick != NULL; v++)
					;
				check (nemo_config_get_enum (g, k->key) == v->value);
			}
			break;
		}
	}
}

int
main (int argc, char *argv[])
{
	char            *tmp;
	NemoConfigGroup *prefs, *list_view, *window_state;

	tmp = test_scratch_config_home ("nemo-config-test-XXXXXX");

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		g_free (tmp);
		return 77;
	}

	/* GDK itself logs criticals with no monitor, and those would be fatal. */
	if (gdk_display_get_n_monitors (gdk_display_get_default ()) == 0) {
		g_print ("SKIP: no monitor\n");
		g_free (tmp);
		return 77;
	}

	/* Several checks below assert that a misuse is refused. Without this a
	   critical is only printed and the test goes on to report a pass. */
	g_log_set_always_fatal (G_LOG_LEVEL_CRITICAL);

	nemo_config_init ();

	prefs        = nemo_config_get_group ("preferences");
	list_view    = nemo_config_get_group ("list-view");
	window_state = nemo_config_get_group ("window-state");

	test_defaults (prefs, list_view);
	test_product_defaults ();
	test_scalars (prefs, window_state);
	test_strv (list_view);
	test_long_list_stacked (list_view);
	test_default_not_stored (prefs);
	test_changed_signal (prefs);
	test_bind (prefs);
	test_enum_bind_by_nick (prefs);
	test_is_default (prefs, list_view);
	test_comment_written_once (prefs);
	test_persistence ();
	test_external_edit (prefs);
	test_nul_survives_save (window_state);
	test_oversized_file_refused (prefs);
	test_duplicate_key_falls_back (prefs, list_view);
	test_default_not_stored_others (prefs, list_view, window_state);
	test_bad_utf8_refused (prefs);
	test_not_utf8_file_kept (prefs, window_state);
	test_error_after_hints_logged (prefs);
	test_pending_change_survives_reload (prefs, window_state);
	test_hand_edit_survives_save (prefs, window_state);
	test_set_while_saving_kept (prefs, window_state);
	test_hand_delete_and_newer_before_save (prefs, window_state);
	test_changed_on_main_thread (prefs);
	test_backslash_paths_round_trip (prefs, window_state);
	test_many_reloads (window_state);
	test_float_under_comma_locale ();
	test_keys_keep_their_own_values ();
	/* After every check that waits on the monitor, which macOS stops once the path was a folder. */
	test_unreadable_file_kept (prefs);

	nemo_config_shutdown ();
	g_free (tmp);

	if (failures == 0)
		g_print ("nemo-config: all checks passed\n");

	return failures == 0 ? 0 : 1;
}
