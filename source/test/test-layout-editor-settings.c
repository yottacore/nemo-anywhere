/* The action layout editor reads which actions are switched off out of the app's settings file with its own small reader, lesettings.py. Here the app's config store writes each list, and the reader has to give back what was set, and what the store's own SHCL reads, for short lists in brackets, long ones stacked, names that need quotes or escapes, and hand-written files. */

#include <config.h>

#include <string.h>
#include <gio/gio.h>
#include <json-glib/json-glib.h>

#include <libnemo-private/nemo-config.h>

#include "shcl.h"

#include "test-scratch.h"
#include "test-check.h"

#define KEY "plugins.disabled-actions"

static const char *python, *reader, *schema;

/* What the reader prints for the file at path, as a NULL-ended list, or NULL when it prints null. */
static char **
reader_says (const char *path)
{
	const char *argv[] = { python, "-I", reader, path, KEY, schema, NULL };
	char       *out = NULL, *err = NULL;
	int         status = 0;
	GError     *error = NULL;
	JsonParser *parser;
	JsonNode   *root;
	char      **got = NULL;

	if (!g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, &out, &err, &status, &error)) {
		g_printerr ("FAIL: can't run the reader: %s\n", error->message);
		failures++;
		g_error_free (error);
		return NULL;
	}
	if (!g_spawn_check_wait_status (status, NULL))
		g_printerr ("reader: %s\n", err);
	check (g_spawn_check_wait_status (status, NULL));

	parser = json_parser_new ();
	if (json_parser_load_from_data (parser, out, -1, NULL)) {
		root = json_parser_get_root (parser);
		if (JSON_NODE_HOLDS_ARRAY (root)) {
			JsonArray *array = json_node_get_array (root);
			guint      n = json_array_get_length (array);

			got = g_new0 (char *, n + 1);
			for (guint i = 0; i < n; i++)
				got[i] = g_strdup (json_array_get_string_element (array, i));
		}
	} else {
		g_printerr ("FAIL: the reader printed %s\n", out);
		failures++;
	}
	g_object_unref (parser);
	g_free (out);
	g_free (err);
	return got;
}

/* The list as SHCL itself reads it out of the file, or NULL when the file doesn't set it. */
static char **
shcl_says (const char *path)
{
	char             *text = NULL;
	gsize             len = 0;
	char            **got = NULL;
	shcl_doc         *doc;
	shcl_read_str_arr read;

	if (!g_file_get_contents (path, &text, &len, NULL))
		return NULL;
	doc = shcl_parse (text, len);
	if (doc != NULL) {
		read = shcl_read_string_array (doc, KEY, strlen (KEY));
		if (read.status == SHCL_GOOD || read.status == SHCL_EMPTY) {
			got = g_new0 (char *, read.n + 1);
			for (size_t i = 0; i < read.n; i++)
				got[i] = g_strndup (read.values[i].p, read.values[i].n);
		}
		shcl_free (doc);
	}
	g_free (text);
	return got;
}

static gboolean
same (char **a, const char *const *b)
{
	return a != NULL && b != NULL && g_strv_equal ((const char *const *) a, b);
}

static void
show (const char *label, char **v)
{
	char *joined = v != NULL ? g_strjoinv ("|", v) : g_strdup ("(null)");

	g_printerr ("  %s: %s\n", label, joined);
	g_free (joined);
}

enum { BRACKETS, STACKED, EITHER };

/* Set the list through the store, write the file, and read it back both ways. */
static void
set_and_read (NemoConfigGroup *plugins, const char *name, const char *const *set, int form)
{
	char  *path = nemo_config_get_path ();
	char  *text = NULL, *rule;
	char **got, **truth;

	nemo_config_set_strv (plugins, "disabled-actions", set);
	nemo_config_flush ();

	got   = reader_says (path);
	truth = shcl_says (path);
	if (!same (got, set) || !same (truth, set)) {
		g_printerr ("FAIL: %s\n", name);
		show ("set", (char **) set);
		show ("reader", got);
		show ("shcl", truth);
		failures++;
	}

	/* The stacked case has to have been written stacked, or it tested the bracket form twice. */
	g_file_get_contents (path, &text, NULL, NULL);
	/* Past this rule is a commented list of every key not set, defaults in brackets. */
	rule = text != NULL ? strstr (text, "\n# ------") : NULL;
	if (rule != NULL)
		*rule = '\0';
	if (text != NULL && form != EITHER && (strstr (text, "disabled-actions:\n") != NULL) != (form == STACKED)) {
		g_printerr ("FAIL: %s: expected the list %s, in\n%s\n", name, form == STACKED ? "stacked" : "in brackets", text);
		failures++;
	}

	g_strfreev (got);
	g_strfreev (truth);
	g_free (path);
	g_free (text);
}

/* A file written by hand: the reader gives what SHCL gives. */
static void
hand_written (const char *dir, const char *name, const char *text, const char *const *want)
{
	char  *path = g_build_filename (dir, "hand.shcl", NULL);
	char **got, **truth;

	g_file_set_contents (path, text, -1, NULL);
	got   = reader_says (path);
	truth = shcl_says (path);
	if (!same (got, want) || !same (truth, want)) {
		g_printerr ("FAIL: %s\n", name);
		show ("want", (char **) want);
		show ("reader", got);
		show ("shcl", truth);
		failures++;
	}
	g_strfreev (got);
	g_strfreev (truth);
	g_free (path);
}

int
main (int argc, char *argv[])
{
	static const char *const none[]  = { NULL };
	static const char *const one[]   = { "a.nemo_action", NULL };
	static const char *const quoted[] = { "a b.nemo_action", "it's.nemo_action", NULL };
	static const char *const longer[] = { "90_new-launcher.nemo_action", "90_new-workspace.nemo_action", "91_delete-workspace.nemo_action",
	                                      "92_show-expo.nemo_action", "my own.nemo_action", NULL };
	/* Every kind of name the writer quotes or escapes, and a few it leaves bare. */
	static const char *const odd[] = { "with space.nemo_action", "comma, too.nemo_action", "#hash.nemo_action", "it's.nemo_action",
	                                   "say \"hi\".nemo_action", "both ' and \".nemo_action", "tab\there.nemo_action",
	                                   "line\nbreak.nemo_action", "fish \xe2\x97\x89 eye.nemo_action", "- dash.nemo_action",
	                                   "[x].nemo_action", "colon:.nemo_action", "(paren).nemo_action", "`tick`.nemo_action",
	                                   "zero\xe2\x80\x8bwidth.nemo_action", "\xc3\xbcn\xc3\xaf" "code.nemo_action", " lead.nemo_action",
	                                   "trail .nemo_action", "plain.nemo_action", NULL };
	static const char *const two[] = { "a.nemo_action", "b.nemo_action", NULL };
	static const char *const grouped_want[] = { "one.nemo_action", "two words.nemo_action", NULL };
	static const char *const flat_want[] = { "x.nemo_action", "y, z.nemo_action", NULL };
	NemoConfigGroup *plugins;
	char            *tmp, **defaults, **got;

	if (argc != 4) {
		g_printerr ("usage: %s <python> <lesettings.py> <schema.shcl>\n", argv[0]);
		return 2;
	}
	python = argv[1];
	reader = argv[2];
	schema = argv[3];

	tmp = test_scratch_config_home ("layout-editor-settings-XXXXXX");
	nemo_config_init ();
	plugins = nemo_config_get_group ("plugins");

	set_and_read (plugins, "an empty list", none, BRACKETS);
	set_and_read (plugins, "one name", one, BRACKETS);
	set_and_read (plugins, "short, with quotes", quoted, BRACKETS);
	set_and_read (plugins, "a long list", longer, STACKED);
	set_and_read (plugins, "names that need quotes or escapes", odd, STACKED);
	/* A list stacked in the file is meant to stay stacked once short, but under a group line it goes back to brackets today (backlog 2026120316105467). The reader has to take either. */
	set_and_read (plugins, "short again", two, EITHER);
	set_and_read (plugins, "emptied after stacked", none, EITHER);

	/* No line at all: the schema's default, which has to be the store's. */
	nemo_config_reset (plugins, "disabled-actions");
	nemo_config_flush ();
	defaults = nemo_config_get_strv (plugins, "disabled-actions");
	{
		char *path = nemo_config_get_path ();

		got = reader_says (path);
		check (g_strv_length (defaults) > 0);
		check (same (got, (const char *const *) defaults));
		g_strfreev (got);
		g_free (path);
	}
	g_strfreev (defaults);

	hand_written (tmp, "stacked under a group line",
	              "plugins:\n\tdisabled-extensions: [q]\n\tdisabled-actions:  # mine\n\t\t- one.nemo_action\n\n\t\t# off for now\n\t\t- \"two words.nemo_action\"\n\tdisabled-scripts: []\n",
	              grouped_want);
	hand_written (tmp, "flat, in brackets with a comment after",
	              "plugins.disabled-actions: [x.nemo_action, 'y, z.nemo_action'] # two\nplugins.disabled-scripts:\n\t- s\n",
	              flat_want);
	hand_written (tmp, "stacked, then the next key",
	              "plugins.disabled-actions:\n\t- x.nemo_action\n\t- \"y, z.nemo_action\"\nplugins.disabled-scripts:\n\t- s\n",
	              flat_want);

	nemo_config_shutdown ();
	g_free (tmp);
	return failures == 0 ? 0 : 1;
}
