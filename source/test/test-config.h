/* Reading and rewriting the settings file, for the tests of the settings store. */

#ifndef TEST_CONFIG_H
#define TEST_CONFIG_H

#include <string.h>

#include <gio/gio.h>

#include <libnemo-private/nemo-config.h>

#include "test-check.h"
#include "test-scratch.h"

/* The settings file, or "" when it can't be read. Returns: (transfer full): free with g_free */
static inline char *
test_config_text (void)
{
	char *path = nemo_config_get_path ();
	char *text = NULL;

	if (!g_file_get_contents (path, &text, NULL, NULL)) {
		text = NULL;
	}
	g_free (path);

	return text != NULL ? text : g_strdup ("");
}

/* The same, down to the commented list. That names every key there is, so a check for what was stored can't read it. Returns: (transfer full): free with g_free */
static inline char *
test_config_settings_text (void)
{
	char *text = test_config_text ();
	char *rule = strstr (text, "\n# ------");

	if (rule != NULL) {
		*rule = '\0';
	}

	return text;
}

static inline void
test_config_count_cb (G_GNUC_UNUSED NemoConfigGroup *group, G_GNUC_UNUSED const char *key, gpointer count)
{
	(*(int *) count)++;
}

/* Replaces the settings file as an editor would, and waits for group to say key changed, since the file monitor is async. It's a failure when that never comes, so text has to change key. len is -1 for all of text. */
static inline void
test_config_rewrite (NemoConfigGroup *group, const char *key, const char *text, gssize len)
{
	char *path = nemo_config_get_path ();
	char *detailed = g_strconcat ("changed::", key, NULL);
	gint64 end = test_deadline (10);
	int changes = 0;
	gulong id;

	id = g_signal_connect (group, detailed, G_CALLBACK (test_config_count_cb), &changes);
	check (g_file_set_contents (path, text, len, NULL));
	while (changes == 0 && g_get_monotonic_time () < end) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
	if (changes == 0) {
		g_printerr ("FAIL: the rewrite never changed %s\n", key);
		failures++;
	}
	g_signal_handler_disconnect (group, id);

	g_free (detailed);
	g_free (path);
}

/* g_ptr_array_sort hands over pointers to the elements. */
static inline int
test_config_compare_names (gconstpointer a, gconstpointer b)
{
	return g_strcmp0 (*(const char *const *) a, *(const char *const *) b);
}

/* The names of the backups in the config dir, sorted. Returns: (transfer full): free with g_ptr_array_unref */
static inline GPtrArray *
test_config_backups (const char *dir)
{
	GPtrArray *names = g_ptr_array_new_with_free_func (g_free);
	GDir *d = g_dir_open (dir, 0, NULL);
	const char *name;

	while (d != NULL && (name = g_dir_read_name (d)) != NULL) {
		if (g_str_has_prefix (name, "settings_backup_")) {
			g_ptr_array_add (names, g_strdup (name));
		}
	}
	if (d != NULL) {
		g_dir_close (d);
	}
	g_ptr_array_sort (names, test_config_compare_names);

	return names;
}

#endif /* TEST_CONFIG_H */
