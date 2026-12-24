/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-config.c - app-owned settings store.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu).

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; version 2 of the
   License.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public
   License along with this program; if not, write to the
   Free Software Foundation, Inc., 51 Franklin Street, Suite 500,
   Boston, MA 02110-1335, USA.
*/

#include <config.h>

#include "nemo-config.h"

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <string.h>

/* SHCL's file tier is in, for its writer: a temp file beside the target, synced
 * before it is published, and on Windows a replace that keeps the old file's
 * permissions, attributes and alternate streams onto the new one - none of
 * which g_file_set_contents does.
 *
 * Only the writer. Reading stays on GLib, the same read the own-write check in
 * config_file_changed makes, so the two compare like with like. */

/* A parse that runs out of memory returns NULL and is handled below. Anywhere
 * else SHCL would print and exit 70; fail the way g_malloc does instead. */
#define SHCL_OOM() g_error ("nemo-config: out of memory in the settings store")
#define SHCL_IMPLEMENTATION
#include "shcl.h"

#include "nemo-config-keys.h"
#include "nemo-bulk-rename.h"
#include "nemo-file-utilities.h"

#define CONFIG_FILE_NAME      "settings.shcl"
#define SAVE_DEBOUNCE_SECONDS 2
/* A failing write retries, but not every couple of seconds forever. */
#define SAVE_RETRY_SECONDS    30
/* Settings have ~168 keys - a few KB. Cap the read well above that: the parsed
 * document costs many times the file size, and an oversized or corrupt file
 * has no business taking that much of the process. */
#define CONFIG_MAX_BYTES      (8 * 1024 * 1024)

struct _NemoConfigGroup {
	GObject  parent_instance;
	char    *name;
};

G_DEFINE_TYPE (NemoConfigGroup, nemo_config_group, G_TYPE_OBJECT)

enum {
	CHANGED,
	LAST_SIGNAL
};

static guint signals[LAST_SIGNAL];

/* One document for the whole app. The lock isn't decoration: file
 * operations write favorites and view state from worker threads. */
static GMutex      config_lock;
static shcl_doc   *config_doc;
static char       *config_path;
static guint       save_timeout_id;
static GFileMonitor *config_monitor;
static char       *last_written;       /* what we last put on disk, to ignore our own event */
static gsize       last_written_len;   /* byte length - the file may legally contain a NUL */
static GHashTable *config_groups;      /* name -> NemoConfigGroup (owned) */
static gboolean    config_ready;
static gboolean    config_stopped;     /* shut down; the next init starts over */
static GHashTable *pending_keys;       /* set of const NemoConfigKey*, changed but not yet on disk */
static gboolean    save_failing;
static GThread    *config_thread;      /* whoever called init - the UI thread */
static gboolean    hands_off;          /* the file is read but never saved over */
static gboolean    rewrite_due;        /* converted from an older format, not saved yet */
static gboolean    still_old;          /* on disk as converted at startup, not saved over */
static gboolean    start_unread;       /* there at startup but not read yet, so not saved over */
static guint       load_count;         /* bumped each time load_locked replaces the doc */

/* Sharing with the other copies. A change is stamped, so 2 copies that set
 * one key at the same moment both keep the same one of the 2: the later
 * stamp, then the larger origin. The monotonic clock is the one clock every
 * process on the machine reads alike. */
typedef struct {
	gint64  when;
	guint64 origin;
} Stamp;

static Stamp      *key_stamps;         /* by key table index; 0 is never changed */
static gsize       key_count;
static gint64      clock_seen;         /* newest stamp made or taken */
static guint64     own_origin;
static GHashTable *outgoing;           /* set of const NemoConfigKey*, changed here, not sent yet */
static guint       share_idle_id;
static NemoConfigShareFunc share_func;
static gpointer    share_data;
static GDestroyNotify share_destroy;
static GHashTable *held_keys;          /* const NemoConfigKey* -> what the file had, for a value taken from another copy */
static GHashTable *beaten_keys;        /* const NemoConfigKey* -> a value another copy sent that lost to ours */
static GHashTable *set_here;           /* const NemoConfigKey* -> what we set, while our stamp is the newest */

static void schedule_save (const NemoConfigKey *k);
static void emit_changed  (const char *group, const char *key);
static gboolean reload_locked (gboolean queue_save, GHashTable **before,
                               GHashTable **after);
static void announce_changes (GHashTable *before, GHashTable *after);
static void send_outgoing (void);
static char *stack_long_lists (const char *text, gsize len, gsize *out_len);

/* Key table */

/* "group.key", or bare "key" for the file root. Caller frees. */
static char *
key_path (const NemoConfigKey *k)
{
	if (k->group == NULL || *k->group == '\0')
		return g_strdup (k->key);
	return g_strdup_printf ("%s.%s", k->group, k->key);
}

/* The same path, built once per key and measured once, in key-table order.
 * Reads happen per icon hover, so the accessors take this instead. */
typedef struct {
	const char *s;
	gsize       len;
} KeyPath;

static KeyPath *key_paths;

/* Every accessor comes through here, so a linear walk of 168 keys with 2
 * string compares each was on the way into every read. */
static const NemoConfigKey *
find_key (const char *group, const char *key)
{
	static GHashTable *index;
	static gsize       index_once;
	char               buf[128];
	char              *path = buf;
	gint               n;
	const NemoConfigKey *found;

	if (g_once_init_enter (&index_once)) {
		const NemoConfigKey *k;
		GHashTable *t = g_hash_table_new_full (g_str_hash, g_str_equal,
		                                       g_free, NULL);
		gsize count = 0, i = 0;

		for (k = nemo_config_keys; k->key != NULL; k++)
			count++;
		key_paths = g_new0 (KeyPath, count);

		/* The table owns the string; key_paths borrows it. Neither is ever
		 * freed, since the key table can't change at runtime. */
		for (k = nemo_config_keys; k->key != NULL; k++, i++) {
			char *p = key_path (k);

			key_paths[i].s   = p;
			key_paths[i].len = strlen (p);
			g_hash_table_insert (t, p, (gpointer) k);
		}

		index = t;
		g_once_init_leave (&index_once, 1);
	}

	n = (group == NULL || *group == '\0')
		? g_snprintf (buf, sizeof buf, "%s", key)
		: g_snprintf (buf, sizeof buf, "%s.%s", group, key);

	/* No declared key comes close to the buffer, but a caller could hand in
	 * anything, and a truncated path would look up the wrong entry. */
	if (n >= (gint) sizeof buf)
		path = (group == NULL || *group == '\0')
			? g_strdup (key)
			: g_strdup_printf ("%s.%s", group, key);

	found = g_hash_table_lookup (index, path);
	if (path != buf)
		g_free (path);
	return found;
}

/* Only valid once find_key() has built the table, which every accessor does
 * before it has a key to ask about. */
static const KeyPath *
key_path_of (const NemoConfigKey *k)
{
	return &key_paths[k - nemo_config_keys];
}

static gint
key_index (const NemoConfigKey *k)
{
	return (gint) (k - nemo_config_keys);
}

/* Defaults that depend on what's installed, found once on first use. The key
 * table keeps the plain one, which is what the schema shows. Never stored
 * unless changed, like any other default. */
static const struct {
	const char *group;
	const char *key;
	char     *(*find) (void);
} found_defaults[] = {
	{ "preferences", "bulk-rename-tool", nemo_bulk_rename_find_default },
};
static char *found_values[G_N_ELEMENTS (found_defaults)];

static const char *
default_text (const NemoConfigKey *k)
{
	gsize i;

	for (i = 0; i < G_N_ELEMENTS (found_defaults); i++) {
		if (strcmp (k->key, found_defaults[i].key) != 0 ||
		    strcmp (k->group, found_defaults[i].group) != 0)
			continue;
		if (g_once_init_enter (&found_values[i]))
			g_once_init_leave (&found_values[i], found_defaults[i].find ());
		return found_values[i];
	}
	return k->def;
}

static const NemoConfigKey *
require_key (NemoConfigGroup *group, const char *key, NemoConfigType type)
{
	const NemoConfigKey *k;

	/* Almost always means nemo_global_preferences_init() hasn't run, so
	 * say that rather than blaming the key. */
	if (group == NULL) {
		g_critical ("nemo-config: '%s' read before the config store was opened", key);
		return NULL;
	}

	k = find_key (group->name, key);
	if (k == NULL) {
		g_critical ("nemo-config: no such key '%s' in group '%s'",
		            key, group->name);
		return NULL;
	}
	/* An enum is stored as its nick, so reading one as a string is fine. */
	if (k->type != type && !(k->type == NEMO_CONFIG_ENUM && type == NEMO_CONFIG_STRING)) {
		g_critical ("nemo-config: key '%s.%s' read as the wrong type",
		            k->group, k->key);
		return NULL;
	}
	return k;
}

/* Load / save */

static char *
build_config_path (void)
{
	char *dir  = nemo_get_user_directory ();
	char *path = g_build_filename (dir, CONFIG_FILE_NAME, NULL);

	g_free (dir);
	return path;
}

static shcl_doc *
new_empty_doc (void)
{
	shcl_doc *d = shcl_new ();

	if (d == NULL)
		SHCL_OOM ();
	return d;
}

/* The file as it was, beside it, before a format change rewrites it. Same
 * bytes, so putting it back is a rename. Returns the name, or NULL when it
 * couldn't be written, and then the old file must stay as it is.
 *
 * shcl_upgrade_file and shcl_write_backup don't fit: the first keeps keys we
 * drop, and both refuse a backup name that's taken, where 2 copies started
 * in the same second each need one. */
static char *
backup_old_format (const char *text, gsize len, gint64 format)
{
	GDateTime *now   = g_date_time_new_now_local ();
	char      *stamp = g_date_time_format (now, "%Y%m%d-%H%M%S");
	char      *dir   = g_path_get_dirname (config_path);
	char      *stem  = g_path_get_basename (config_path);
	char      *dot   = strrchr (stem, '.');
	char      *path  = NULL;
	int        tries;

	g_date_time_unref (now);
	if (dot != NULL)
		*dot = '\0';

	/* A pair of copies starting in the same second can both get here. */
	for (tries = 1; tries < 10; tries++) {
		char  *name, *had = NULL;
		gsize  had_len = 0;

		name = tries == 1
			? g_strdup_printf ("%s_backup_%s_format-v%" G_GINT64_FORMAT ".shcl",
			                   stem, stamp, format)
			: g_strdup_printf ("%s_backup_%s-%d_format-v%" G_GINT64_FORMAT ".shcl",
			                   stem, stamp, tries, format);
		path = g_build_filename (dir, name, NULL);
		g_free (name);

		if (!g_file_get_contents (path, &had, &had_len, NULL)) {
			if (!g_file_set_contents (path, text, (gssize) len, NULL))
				g_clear_pointer (&path, g_free);
			break;
		}
		if (had_len == len && memcmp (had, text, len) == 0) {
			g_free (had);
			break;
		}
		g_free (had);
		g_clear_pointer (&path, g_free);
	}

	g_free (stamp);
	g_free (dir);
	g_free (stem);
	return path;
}

/* A converted file is written fresh, the way this release would have written
 * it: only the keys it knows, each with its comment. Anything else stays in
 * the backup. */
static shcl_doc *
known_keys_only (shcl_doc *from)
{
	shcl_doc            *to = new_empty_doc ();
	const NemoConfigKey *k;

	for (k = nemo_config_keys; k->key != NULL; k++) {
		char     *path = key_path (k);
		gsize     plen = strlen (path);
		gboolean  set  = FALSE;

		if (k->type == NEMO_CONFIG_STRING_LIST) {
			shcl_read_str_arr r = shcl_read_string_array (from, path, plen);

			if (r.status == SHCL_GOOD || r.status == SHCL_EMPTY) {
				const char **values = g_new0 (const char *, r.n + 1);
				size_t      *lens   = g_new0 (size_t, r.n + 1);
				size_t       i;

				for (i = 0; i < r.n; i++) {
					values[i] = r.values[i].p;
					lens[i]   = r.values[i].n;
				}
				set = shcl_set_string_array (to, path, plen, values, lens, r.n) == SHCL_SET_OK;
				g_free (values);
				g_free (lens);
			}
		} else {
			shcl_read_str r = shcl_read_string (from, path, plen);

			if (r.status == SHCL_GOOD || r.status == SHCL_EMPTY)
				set = shcl_set_string (to, path, plen, r.value.p, r.value.n) == SHCL_SET_OK;
		}
		if (set && k->summary != NULL)
			shcl_set_comment (to, path, plen, k->summary, strlen (k->summary));

		shcl_reads_release (from);
		g_free (path);
	}
	return to;
}

/* A value as a dev build before SHCL 3.0.0-beta1 read it, where today's
 * rules read it another way. */
typedef struct {
	const NemoConfigKey *key;
	GPtrArray           *items;  /* GString each, one for a text key */
	gsize                line;
	gboolean             set;
} DevValue;

static void
dev_value_free (gpointer data)
{
	DevValue *v = data;

	g_ptr_array_unref (v->items);
	g_free (v);
}

static void
gstring_free_whole (gpointer data)
{
	g_string_free (data, TRUE);
}

/* Those builds read \t \n \\ \" \' in double quotes as escapes, and any
 * other backslash as text. */
static void
append_dev_unescaped (GString *out, const char *s, gsize n)
{
	gsize i;

	for (i = 0; i < n; i++) {
		char c = s[i];

		if (c == '\\' && i + 1 < n) {
			switch (s[i + 1]) {
			case 't':
				c = '\t';
				i++;
				break;
			case 'n':
				c = '\n';
				i++;
				break;
			case '\\':
			case '"':
			case '\'':
				c = s[++i];
				break;
			default:
				break;
			}
		}
		g_string_append_c (out, c);
	}
}

/* The items of a value as those builds read it: every comma outside quotes
 * splits, a # outside quotes starts a comment, and a quote pairs up only
 * when the item ends right after it closes. Today's rules read it the same
 * unless a double-quoted item has a backslash, so any other value gives
 * NULL. */
static GPtrArray *
dev_items (const char *s, gsize n)
{
	GPtrArray *items = g_ptr_array_new_with_free_func (gstring_free_whole);
	gboolean   escaped = FALSE;
	gsize      pos = 0;

	for (;;) {
		gsize    start, end;
		gboolean quoted = FALSE;

		while (pos < n && (s[pos] == ' ' || s[pos] == '\t'))
			pos++;
		start = pos;
		if (pos < n && (s[pos] == '"' || s[pos] == '\'')) {
			char  q = s[pos];
			gsize close = pos + 1, after;

			for (; close < n && s[close] != q; close++) {
				if (q == '"' && s[close] == '\\' && close + 1 < n)
					close++;
			}
			for (after = close + 1; after < n && (s[after] == ' ' || s[after] == '\t'); after++)
				;
			if (close < n && (after >= n || s[after] == ',' || s[after] == '#')) {
				GString *item = g_string_new (NULL);

				if (q == '"') {
					append_dev_unescaped (item, s + start + 1, close - start - 1);
					escaped = escaped || memchr (s + start + 1, '\\', close - start - 1) != NULL;
				} else {
					g_string_append_len (item, s + start + 1, (gssize) (close - start - 1));
				}
				g_ptr_array_add (items, item);
				pos = after;
				quoted = TRUE;
			}
		}
		if (!quoted) {
			for (end = start; pos < n && s[pos] != ',' && s[pos] != '#'; pos++) {
				if (s[pos] != ' ' && s[pos] != '\t')
					end = pos + 1;
			}
			if (end > start)
				g_ptr_array_add (items, g_string_new_len (s + start, (gssize) (end - start)));
		}
		if (pos >= n || s[pos] == '#')
			break;
		pos++;
	}
	if (!escaped)
		g_clear_pointer (&items, g_ptr_array_unref);
	return items;
}

/* A dev build from 20260925 to 20261105 stamped its file format 3 but wrote
 * a list bare, `a, b`, which format 3 refuses (E026), so the key reads as its
 * default. Those builds split such a value on every unquoted comma, as format
 * 3 does inside brackets, so brackets around it read the same items. Only a
 * line SHCL refuses that way and whose key is a list is changed: text with a
 * comma in it stays text, and a file today's rules read cleanly is left
 * alone. Returns the changed text, malloc'd, or NULL when nothing changed.
 *
 * Those builds also read a backslash in double quotes as an escape, which
 * today's rules read as text. A file in format 3 that today's rules also
 * read can't say which rules it was written for, so only a file with a bare
 * list is taken as from such a build. Then each text or list key that reads
 * another way goes to *dev_values, to be set as that build read it, and the
 * text comes back even with no bracket added. */
static char *
bracket_bare_lists (const char *text, gsize len, size_t *out_len, GPtrArray **dev_values)
{
	shcl_doc    *doc = shcl_parse (text, len);
	shcl_tokens  tok, val;
	GHashTable  *refused;
	GPtrArray   *groups;       /* path of each open group, by depth */
	GArray      *depths;       /* its indent */
	GString     *out = NULL;
	gsize        at = 0, line = 0, i, copied = 0;
	char        *result = NULL;
	GPtrArray   *found;
	gboolean     bare_list = FALSE;

	*dev_values = NULL;
	if (doc == NULL)
		return NULL;

	refused = g_hash_table_new (NULL, NULL);
	for (i = 0; i < shcl_diag_count (doc); i++) {
		if (strcmp (shcl_diag_code (doc, i), "E026") == 0)
			g_hash_table_add (refused, GSIZE_TO_POINTER (shcl_diag_line (doc, i)));
	}
	if (g_hash_table_size (refused) == 0) {
		g_hash_table_destroy (refused);
		shcl_free (doc);
		return NULL;
	}

	groups = g_ptr_array_new_with_free_func (g_free);
	depths = g_array_new (FALSE, FALSE, sizeof (gsize));
	found = g_ptr_array_new_with_free_func (dev_value_free);
	memset (&tok, 0, sizeof tok);
	memset (&val, 0, sizeof val);

	if (len >= 3 && memcmp (text, "\xEF\xBB\xBF", 3) == 0)
		at = 3;
	while (at < len) {
		const char          *p = text + at;
		const char          *nl = memchr (p, '\n', len - at);
		gsize                whole = nl != NULL ? (gsize) (nl - p) + 1 : len - at;
		gsize                n = nl != NULL ? (gsize) (nl - p) : whole;
		gsize                indent, s;
		GString             *path;
		const NemoConfigKey *k;
		GString             *br;

		line++;
		at += whole;
		if (n > 0 && p[n - 1] == '\r')
			n--;
		for (indent = 0; indent < n && (p[indent] == '\t' || p[indent] == ' '); indent++)
			;
		/* Blank, a comment, or a stacked item: none opens or closes a group. */
		if (indent == n || p[indent] == '#' || p[indent] == '-')
			continue;
		while (depths->len > 0 &&
		       g_array_index (depths, gsize, depths->len - 1) >= indent) {
			g_array_set_size (depths, depths->len - 1);
			g_ptr_array_set_size (groups, (gint) groups->len - 1);
		}

		shcl_tokenize (doc, p + indent, n - indent, ':', 0, SHCL_RULES_CURRENT, &tok);
		if (!tok.has_sep || tok.has_fault || tok.nseg == 0)
			continue;
		path = g_string_new (groups->len > 0 ? groups->pdata[groups->len - 1] : NULL);
		for (s = 0; s < tok.nseg; s++) {
			const shcl_piece *name = &tok.segments[s].name;

			if (path->len > 0)
				g_string_append_c (path, '.');
			g_string_append_len (path, p + indent + name->start,
			                     (gssize) (name->end - name->start));
		}

		if (tok.value_start == tok.value_end) {
			g_array_append_val (depths, indent);
			g_ptr_array_add (groups, g_string_free (path, FALSE));
			continue;
		}
		k = find_key (NULL, path->str);
		g_string_free (path, TRUE);
		/* From the value on to the line end, since today's rules can take
		 * a # inside those quotes for a comment. */
		if (k != NULL && (k->type == NEMO_CONFIG_STRING || k->type == NEMO_CONFIG_STRING_LIST) &&
		    memchr (p + indent + tok.value_start, '"', n - indent - tok.value_start) != NULL) {
			GPtrArray *items = dev_items (p + indent + tok.value_start,
			                              n - indent - tok.value_start);

			if (items != NULL && (k->type == NEMO_CONFIG_STRING_LIST || items->len == 1)) {
				DevValue *v = g_new (DevValue, 1);

				v->key   = k;
				v->items = items;
				v->line  = line;
				v->set   = FALSE;
				g_ptr_array_add (found, v);
			} else if (items != NULL) {
				g_ptr_array_unref (items);
			}
		}
		if (k == NULL || k->type != NEMO_CONFIG_STRING_LIST ||
		    !g_hash_table_contains (refused, GSIZE_TO_POINTER (line)) ||
		    tok.has_array)
			continue;
		bare_list = TRUE;

		/* Brackets that don't make a well formed list leave it as it was. */
		br = g_string_new ("[");
		g_string_append_len (br, p + indent + tok.value_start,
		                     (gssize) (tok.value_end - tok.value_start));
		g_string_append_c (br, ']');
		shcl_tokenize_value (doc, br->str, br->len, 0, SHCL_RULES_CURRENT, &val);
		g_string_free (br, TRUE);
		if (!val.has_array || val.has_array_fault)
			continue;

		if (out == NULL)
			out = g_string_sized_new (len + 64);
		g_string_append_len (out, text + copied,
		                     (gssize) (p + indent + tok.value_start - (text + copied)));
		g_string_append_c (out, '[');
		g_string_append_len (out, p + indent + tok.value_start,
		                     (gssize) (tok.value_end - tok.value_start));
		g_string_append_c (out, ']');
		copied = (gsize) (p + indent + tok.value_end - text);
	}

	if (out != NULL) {
		g_string_append_len (out, text + copied, (gssize) (len - copied));
		result = malloc (out->len + 1);
		if (result == NULL)
			SHCL_OOM ();
		memcpy (result, out->str, out->len + 1);
		*out_len = out->len;
		g_string_free (out, TRUE);
	} else if (bare_list && found->len > 0) {
		result = malloc (len + 1);
		if (result == NULL)
			SHCL_OOM ();
		memcpy (result, text, len);
		result[len] = '\0';
		*out_len = len;
	}
	if (result != NULL && found->len > 0)
		*dev_values = g_steal_pointer (&found);
	else
		g_ptr_array_unref (found);

	g_ptr_array_unref (groups);
	g_array_unref (depths);
	g_hash_table_destroy (refused);
	shcl_free (doc);
	return result;
}

/* Each value in @values as the dev build that wrote it read it. One SHCL
 * won't write keeps today's reading. */
static void
set_dev_values (shcl_doc *doc, GPtrArray *values)
{
	guint i, j;

	for (i = 0; i < values->len; i++) {
		DevValue *v    = values->pdata[i];
		char     *path = key_path (v->key);
		gsize     plen = strlen (path);
		gboolean  set;

		if (v->key->type == NEMO_CONFIG_STRING_LIST) {
			const char **items = g_new0 (const char *, v->items->len + 1);
			size_t      *lens  = g_new0 (size_t, v->items->len + 1);

			for (j = 0; j < v->items->len; j++) {
				GString *item = v->items->pdata[j];

				items[j] = item->str;
				lens[j]  = item->len;
			}
			set = shcl_set_string_array (doc, path, plen, items, lens,
			                             v->items->len) == SHCL_SET_OK;
			g_free (items);
			g_free (lens);
		} else {
			GString *item = v->items->pdata[0];

			set = shcl_set_string (doc, path, plen, item->str, item->len) == SHCL_SET_OK;
		}
		if (!set)
			g_warning ("nemo-config: %s couldn't be set as the build that wrote %s "
			           "read it", path, config_path);
		v->set = set;
		g_free (path);
	}
}

/* Whether @line's value was set by set_dev_values, so what today's rules
 * found wrong with it no longer applies. */
static gboolean
dev_value_on_line (GPtrArray *values, gsize line)
{
	guint i;

	for (i = 0; values != NULL && i < values->len; i++) {
		DevValue *v = values->pdata[i];

		if (v->set && v->line == line)
			return TRUE;
	}
	return FALSE;
}

/* Startup couldn't read a file that's there, so the doc doesn't have its
 * settings and a save would write defaults over them. Saves wait until a
 * load reads the file. */
static void
hold_unread_locked (void)
{
	hands_off = TRUE;
	start_unread = TRUE;
	rewrite_due = FALSE;
	/* Nothing on disk is ours, so the next save or event reads it again. */
	g_clear_pointer (&last_written, g_free);
	last_written_len = 0;
}

/* First line of @text that isn't UTF-8, from 1, or 0 when it all is. SHCL's own check, so it refuses what SHCL's file reader refuses, NUL included as text. A newline can't be part of a multibyte sequence, so checking a line at a time comes out the same. */
static gsize
first_line_not_utf8 (const char *text, gsize len)
{
	gsize at = 0, line = 1;

	while (at < len) {
		const char *nl  = memchr (text + at, '\n', len - at);
		gsize       end = nl != NULL ? (gsize) (nl - text) : len;

		if (!shcl_utf8_valid (text + at, end - at))
			return line;
		at = end + 1;
		line++;
	}
	return 0;
}

/* @at_start: a file with no format line is read as 2.x only at startup. One
 * that turns up while running is a hand edit in progress, by today's rules,
 * unless it is still the 2.x file startup read and couldn't save over, or the
 * one startup couldn't read. */
static void
load_locked (gboolean at_start)
{
	char     *text = NULL;
	gsize     len  = 0;
	GError   *error = NULL;
	shcl_doc *fresh;

	if (start_unread)
		at_start = TRUE;

	/* Refuse an implausibly large file. Keep the in-memory doc so a pending
	 * save can't then overwrite the real file with defaults. */
	{
		GStatBuf st;
		if (g_stat (config_path, &st) == 0 && st.st_size > CONFIG_MAX_BYTES) {
			g_warning ("nemo-config: %s is %" G_GOFFSET_FORMAT
			           " bytes (cap %d); refusing to load%s",
			           config_path, (goffset) st.st_size, CONFIG_MAX_BYTES,
			           at_start ? " or save over it" : "");
			if (at_start)
				hold_unread_locked ();
			if (config_doc == NULL)
				config_doc = new_empty_doc ();
			return;
		}
	}

	if (g_file_get_contents (config_path, &text, &len, &error)) {
		size_t          i, n, shown = 0;
		gint64          format;
		shcl_migration  conv = { NULL, 0, 0, 0, 0 };
		gboolean        was_hands_off = hands_off;
		gboolean        bare_lists = FALSE;
		GPtrArray      *dev_values = NULL;
		gsize           bad_line = first_line_not_utf8 (text, len);

		/* SHCL's parser trusts its input to be UTF-8, and a stray Latin-1 byte swallows what follows it, an escape included, so a save would write a changed value. It's refused as SHCL's file reader refuses it, and never saved over until it can be read, even while running, since a save would drop the whole hand edit. */
		if (bad_line > 0) {
			g_warning ("nemo-config: %s line %" G_GSIZE_FORMAT " isn't UTF-8 text, so the file "
			           "isn't read, and settings changed here won't be saved "
			           "until it's fixed", config_path, bad_line);
			g_free (text);
			if (at_start) {
				hold_unread_locked ();
			} else {
				hands_off = TRUE;
				rewrite_due = FALSE;
				/* An edit back to our own last write still has to be read, to let saves go on. */
				g_clear_pointer (&last_written, g_free);
				last_written_len = 0;
			}
			if (config_doc == NULL)
				config_doc = new_empty_doc ();
			return;
		}

		format = shcl_format_version (text, len);
		hands_off = FALSE;
		rewrite_due = FALSE;

		/* An older release would write over a newer format and lose what it
		 * can't read, and the newer one would then convert it back with a
		 * fresh backup every time. Read it, never save over it. */
		if (format > SHCL_FORMAT_MAJOR) {
			hands_off = TRUE;
			if (!was_hands_off)
				g_warning ("nemo-config: %s is SHCL format %" G_GINT64_FORMAT
				           ", newer than this release reads (%d); "
				           "settings changed here won't be saved",
				           config_path, format, SHCL_FORMAT_MAJOR);
		} else if (format == SHCL_FORMAT_MAJOR) {
			/* Only at startup, as for a file with no format line: a bare
			 * list typed while running is a hand edit by today's rules. */
			if (at_start || still_old)
				conv.text = bracket_bare_lists (text, len, &conv.len, &dev_values);
			bare_lists = conv.text != NULL;
		} else if (format >= 0 ? format < SHCL_FORMAT_MAJOR : at_start || still_old) {
			/* No format line: every file a 2.x release wrote, or a hand edit
			 * that dropped the line. Taken as 2.x, since the app's own files
			 * are the common case. If both rules read it the same, the next
			 * save adds the line and that is all. */
			conv = shcl_migrate_unstamped (text, len, TRUE);
			if (format < 0 && conv.lost == 0 && conv.len == len &&
			    memcmp (conv.text, text, len) == 0)
				g_clear_pointer (&conv.text, free);
		}
		still_old = bare_lists || (format < 0 && conv.text != NULL);

		if (conv.text != NULL) {
			gint64  was    = format >= 0 ? format : 2;
			char   *backup = backup_old_format (text, len, was);

			if (backup == NULL) {
				g_warning ("nemo-config: %s %s and no backup could be written "
				           "beside it; it won't be saved over", config_path,
				           bare_lists ? "has lists without brackets"
				                      : "is in an older SHCL format");
				hands_off = TRUE;
			} else {
				if (bare_lists)
					g_message ("nemo-config: %s has lists without brackets, as "
					           "builds before SHCL 3.0.0-beta1 wrote them, and is "
					           "rewritten with them; the old file is %s",
					           config_path, backup);
				else
					g_message ("nemo-config: %s was SHCL format %" G_GINT64_FORMAT
					           " and is rewritten for format %d; the old file is %s",
					           config_path, was, SHCL_FORMAT_MAJOR, backup);
				if (conv.ambiguous > 0 || conv.lost > 0)
					g_warning ("nemo-config: %zu value(s) could be read two "
					           "ways and %zu line(s) couldn't be converted; "
					           "check them against %s",
					           conv.ambiguous, conv.lost, backup);
				rewrite_due = TRUE;
			}
			g_free (backup);
		}

		/* Out of memory, and the one case SHCL hands back. Same answer as an
		 * unreadable file: keep what we have. */
		fresh = conv.text != NULL ? shcl_parse (conv.text, conv.len)
		                          : shcl_parse (text, len);
		free (conv.text);
		if (fresh != NULL && dev_values != NULL)
			set_dev_values (fresh, dev_values);
		if (fresh == NULL) {
			g_clear_pointer (&dev_values, g_ptr_array_unref);
			g_warning ("nemo-config: out of memory reading %s", config_path);
			g_free (text);
			rewrite_due = FALSE;
			/* hands_off was cleared above for a doc that isn't loaded */
			if (at_start)
				hold_unread_locked ();
			else if (was_hands_off)
				hands_off = TRUE;
			if (config_doc == NULL)
				config_doc = new_empty_doc ();
			return;
		}
		shcl_free (config_doc);
		config_doc = fresh;
		start_unread = FALSE;
		load_count++;

		/* A broken line is skipped, not fatal - say which, once, so a hand-edit that lost a value isn't a silent mystery. */
		n = shcl_diag_count (config_doc);
		for (i = 0; i < n && shown < 10; i++) {
			shcl_str m = shcl_diag_message (config_doc, i);
			if (shcl_diag_severity (config_doc, i) != SHCL_SEV_ERROR ||
			    dev_value_on_line (dev_values, shcl_diag_line (config_doc, i)))
				continue;
			shown++;
			g_warning ("nemo-config: %s line %zu [%s] %.*s",
			           config_path, shcl_diag_line (config_doc, i),
			           shcl_diag_code (config_doc, i), (int) m.n, m.p);
		}
		g_clear_pointer (&dev_values, g_ptr_array_unref);

		/* Anything the parse couldn't keep is gone from the next save, so say
		 * so rather than let a hand-edited line disappear without a word. */
		if (shcl_lost_count (config_doc) > 0) {
			g_warning ("nemo-config: %s has %zu line(s) that couldn't be kept; "
			           "the next save won't carry them",
			           config_path, shcl_lost_count (config_doc));
		}

		if (rewrite_due) {
			shcl_doc *known = known_keys_only (config_doc);

			shcl_free (config_doc);
			config_doc = known;
		}

		g_free (last_written);
		last_written = g_memdup2 (text, len);
		last_written_len = len;
		g_free (text);
	} else {
		gboolean gone = g_error_matches (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);

		if (!gone)
			g_warning ("nemo-config: can't read %s: %s%s",
			           config_path, error->message,
			           at_start ? "; settings changed here won't be saved "
			                      "until it can be read" : "");
		g_clear_error (&error);

		/* At startup there's nothing to keep, so that empty doc would be
		 * saved over the file. */
		if (!gone && at_start)
			hold_unread_locked ();

		/* A transient failure (AV/sync/editor lock, the delete half of a
		 * non-atomic external save) must not swap defaults into memory: a
		 * queued save would then write that near-empty doc over the real
		 * file. Keep what we have; only a missing file resets. */
		if (!gone && config_doc != NULL)
			return;

		if (gone) {
			hands_off = FALSE;
			rewrite_due = FALSE;
			still_old = FALSE;
			start_unread = FALSE;
			g_clear_pointer (&last_written, g_free);
			last_written_len = 0;
		}
		shcl_free (config_doc);
		config_doc = new_empty_doc ();
		load_count++;
	}
}

/* Called with the lock held, once a read's result has been copied out. String
 * and list reads, and shcl_to_canonical, are handed out of a per-document arena
 * that only this or shcl_free gives back. Reads happen per icon hover, so left
 * alone it grows for the life of the process. */
static void
release_reads_locked (void)
{
	shcl_reads_release (config_doc);
}

/* Catalog of defaults */

/* Only changed values are stored, so nothing in the file says what else there
 * is. Everything not set is listed at the end, commented out, with the value
 * used instead. Uncommenting a line is the same as changing it in the dialog.
 * Keys the app writes back itself are left out - a size, a position, the last
 * state of a toggle. */

static const char *const catalog_header[] = {
	"# --------------------------------------------------------------------------",
	"# Anything not set above, with the value used instead.",
	"# Uncomment a line to change one.",
	"# --------------------------------------------------------------------------",
	NULL
};

typedef struct {
	const NemoConfigKey *key;
	char                *path;
	char                *desc;   /* "# <summary>", or NULL */
	char                *line;   /* "#<path>: <default>" */
} CatalogEntry;

static gboolean
in_catalog (const NemoConfigKey *k)
{
	return (k->flags & NEMO_CONFIG_KEY_STATE) == 0;
}

/* SHCL's own writer decides how a value is spelled - the quoting, the list
 * separator, the empty list - so ask it rather than keep a second opinion
 * here. One throwaway document has every default at a numbered top-level
 * name, and its canonical form is one line per key in table order. */
static char **
default_texts (guint *n_out)
{
	shcl_doc            *scratch = new_empty_doc ();
	const NemoConfigKey *k;
	GPtrArray           *out = g_ptr_array_new ();
	shcl_str             canon;
	char               **lines;
	guint                n = 0, i;

	for (k = nemo_config_keys; k->key != NULL; k++) {
		char  path[24];
		gsize plen;

		if (!in_catalog (k))
			continue;
		plen = g_snprintf (path, sizeof path, "k%u", n++);

		switch (k->type) {
		case NEMO_CONFIG_BOOL:
			shcl_set_bool (scratch, path, plen, g_strcmp0 (k->def, "true") == 0);
			break;
		case NEMO_CONFIG_INT:
			shcl_set_int (scratch, path, plen, g_ascii_strtoll (k->def, NULL, 10));
			break;
		case NEMO_CONFIG_FLOAT:
			shcl_set_float (scratch, path, plen, g_ascii_strtod (k->def, NULL));
			break;
		case NEMO_CONFIG_STRING_LIST: {
			gsize  count = 0, j;
			gsize *lens;

			while (k->def_list != NULL && k->def_list[count] != NULL)
				count++;
			lens = g_new0 (gsize, count + 1);
			for (j = 0; j < count; j++)
				lens[j] = strlen (k->def_list[j]);
			shcl_set_string_array (scratch, path, plen,
			                       (const char *const *) k->def_list, lens, count);
			g_free (lens);
			break;
		}
		default: {
			/* A string, and an enum, which is stored as its nick. */
			const char *def = default_text (k);

			shcl_set_string (scratch, path, plen, def, strlen (def));
			break;
		}
		}
	}

	canon = shcl_to_canonical (scratch);
	{
		char *copy = g_strndup (canon.p, canon.n);

		lines = g_strsplit (copy, "\n", -1);
		g_free (copy);
	}

	for (i = 0; lines[i] != NULL; i++) {
		const char *colon = strchr (lines[i], ':');

		if (lines[i][0] != 'k' || colon == NULL)
			continue;
		colon++;
		if (*colon == ' ')
			colon++;
		g_ptr_array_add (out, g_strdup (colon));
	}
	g_strfreev (lines);
	shcl_free (scratch);

	*n_out = out->len;
	if (out->len != n)
		g_warning ("nemo-config: catalog wrote %u keys but read back %u",
		           n, out->len);

	g_ptr_array_add (out, NULL);
	return (char **) g_ptr_array_free (out, FALSE);
}

/* Built once - the key table and the defaults never move at runtime. */
static const GPtrArray *
catalog_entries (void)
{
	static GPtrArray *entries;
	static gsize      once;

	if (g_once_init_enter (&once)) {
		GPtrArray           *list = g_ptr_array_new ();
		guint                n_values = 0;
		char               **values = default_texts (&n_values);
		const NemoConfigKey *k;
		guint                n = 0;

		for (k = nemo_config_keys; k->key != NULL && n < n_values; k++) {
			CatalogEntry *e;

			if (!in_catalog (k))
				continue;
			e = g_new0 (CatalogEntry, 1);
			e->key  = k;
			e->path = key_path (k);
			e->desc = k->summary != NULL ? g_strdup_printf ("# %s", k->summary) : NULL;
			e->line = *values[n] == '\0'
				? g_strdup_printf ("#%s:", e->path)
				: g_strdup_printf ("#%s: %s", e->path, values[n]);
			g_ptr_array_add (list, e);
			n++;
		}

		g_strfreev (values);
		entries = list;
		g_once_init_leave (&once, 1);
	}

	return entries;
}

/* The lines the catalog can produce, for recognizing a copy already in the
 * file. Built from every key, not from the block about to be written: a key
 * set since the last save drops out of the block and its old line still has to
 * come off. Kept in 2 sets because a description alone isn't evidence - the
 * same text sits above the key once it is live. */
static void
catalog_line_sets (GHashTable **keys, GHashTable **descs)
{
	static GHashTable *key_set;
	static GHashTable *desc_set;
	static gsize       once;

	if (g_once_init_enter (&once)) {
		GHashTable      *k = g_hash_table_new (g_str_hash, g_str_equal);
		GHashTable      *d = g_hash_table_new (g_str_hash, g_str_equal);
		const GPtrArray *entries = catalog_entries ();
		guint            i;

		for (i = 0; catalog_header[i] != NULL; i++)
			g_hash_table_add (k, (gpointer) catalog_header[i]);
		for (i = 0; i < entries->len; i++) {
			CatalogEntry *e = g_ptr_array_index (entries, i);

			g_hash_table_add (k, e->line);
			if (e->desc != NULL)
				g_hash_table_add (d, e->desc);
		}
		key_set  = k;
		desc_set = d;
		g_once_init_leave (&once, 1);
	}

	*keys  = key_set;
	*descs = desc_set;
}

/* The block to write: the header, then every key @doc doesn't already have.
 * Listing one that is set would invite uncommenting it, and 2 bindings of
 * one key read as ambiguous and fall back to the default. */
static char *
catalog_body (shcl_doc *doc)
{
	GString         *text = g_string_new (NULL);
	const GPtrArray *entries = catalog_entries ();
	const char      *group = NULL;
	guint            i;

	for (i = 0; catalog_header[i] != NULL; i++)
		g_string_append_printf (text, "%s\n", catalog_header[i]);

	for (i = 0; i < entries->len; i++) {
		CatalogEntry *e = g_ptr_array_index (entries, i);

		if (shcl_exists (doc, e->path, strlen (e->path)))
			continue;
		if (group == NULL || strcmp (group, e->key->group) != 0) {
			g_string_append_c (text, '\n');
			group = e->key->group;
		}
		if (e->desc != NULL)
			g_string_append_printf (text, "%s\n", e->desc);
		g_string_append_printf (text, "%s\n", e->line);
	}

	return g_string_free (text, FALSE);
}

/* SHCL's info block goes last, so a later release can tell which format a file
 * was written in before it converts one (shcl_format_version). It comes back
 * through the parser as ordinary comments, like the catalog, and comes off the
 * same way. Lines are matched as written, plus any "##    Field" line, so a
 * newer SHCL that changes a URL or the legal line still replaces the old
 * block instead of stacking a second one. */
static gboolean
is_banner_line (const char *bare)
{
	static char **lines;
	static gsize  once;
	guint         i;

	if (g_once_init_enter (&once)) {
		lines = g_strsplit (SHCL_GEN_BANNER, "\n", -1);
		g_once_init_leave (&once, 1);
	}
	/* The first caller set it, and the rest waited for that in g_once_init_enter. */
	g_assert (lines != NULL);

	if (g_str_has_prefix (bare, "##    ") || strcmp (bare, "##") == 0)
		return TRUE;
	for (i = 0; lines[i] != NULL; i++) {
		if (strlen (lines[i]) > 2 && strcmp (lines[i], bare) == 0)
			return TRUE;
	}
	return FALSE;
}

/* Which lines are the info block. Only a run of "##" lines that names the
 * format counts, found the way shcl_set_banner finds one: by its SHCL line or
 * its version line, never its links. Inside the run, a line that isn't one of
 * the block's own is somebody's note and stays. */
static gboolean *
find_banner_lines (GPtrArray *lines)
{
	gboolean *banner = g_new0 (gboolean, lines->len + 1);
	guint     start = 0;
	guint     i;

	for (i = 0; i <= lines->len; i++) {
		const char *line = i < lines->len ? g_ptr_array_index (lines, i) : "";
		const char *bare = line + strspn (line, " \t");
		gboolean    named = FALSE;
		guint       j;

		if (g_str_has_prefix (bare, "##"))
			continue;

		for (j = start; j < i && !named; j++) {
			const char *in_run = g_ptr_array_index (lines, j);

			in_run += strspn (in_run, " \t");
			named = g_str_has_prefix (in_run, "## This config file format is SHCL.") ||
			        g_str_has_prefix (in_run, SHCL_FORMAT_LINE_HEAD);
		}
		for (j = start; named && j < i; j++) {
			const char *in_run = g_ptr_array_index (lines, j);

			banner[j] = is_banner_line (in_run + strspn (in_run, " \t"));
		}
		start = i + 1;
	}
	return banner;
}

/* Take any catalog already in the text out and put a fresh one on the end. An
 * external edit puts the old copy back into the document as ordinary comments,
 * which SHCL then writes out again - indented under whatever group it decided
 * they belong to, if a line was uncommented in the middle of them, so the
 * match ignores leading whitespace. Byte length throughout: the file may
 * legally contain a NUL. */
static char *
apply_catalog (shcl_doc *doc, const char *text, gsize len, gsize *out_len)
{
	GHashTable  *key_lines, *desc_lines;
	GByteArray  *body = g_byte_array_new ();
	GPtrArray   *lines = g_ptr_array_new_with_free_func (g_free);
	GArray      *keeps = g_array_new (FALSE, FALSE, sizeof (gsize));
	const char  *p = text;
	const char  *end = text + len;
	char        *catalog;
	gboolean    *banner;
	gboolean     dropped_last = FALSE;
	guint        i;

	catalog_line_sets (&key_lines, &desc_lines);

	/* Split first: whether a description goes depends on the line after it. */
	while (p < end) {
		const char *nl = memchr (p, '\n', (gsize) (end - p));
		gsize       n  = nl != NULL ? (gsize) (nl - p) : (gsize) (end - p);
		gsize       whole = nl != NULL ? n + 1 : n;

		g_ptr_array_add (lines, g_strndup (p, n));
		g_array_append_val (keeps, whole);
		p = nl != NULL ? nl + 1 : end;
	}

	banner = find_banner_lines (lines);
	p = text;
	for (i = 0; i < lines->len; i++) {
		const char *line = g_ptr_array_index (lines, i);
		const char *bare = line + strspn (line, " \t");
		gsize       whole = g_array_index (keeps, gsize, i);
		gboolean    drop  = g_hash_table_contains (key_lines, bare) || banner[i];

		if (!drop && g_hash_table_contains (desc_lines, bare) && i + 1 < lines->len) {
			const char *next = g_ptr_array_index (lines, i + 1);

			drop = g_hash_table_contains (key_lines, next + strspn (next, " \t"));
		}
		/* A blank that only sat between 2 stripped lines goes with them. */
		if (!drop && *bare == '\0' && dropped_last)
			drop = TRUE;
		if (!drop)
			g_byte_array_append (body, (const guint8 *) p, whole);
		dropped_last = drop;
		p += whole;
	}
	g_ptr_array_free (lines, TRUE);
	g_array_free (keeps, TRUE);
	g_free (banner);

	/* Whatever blank lines taking those out left behind. */
	while (body->len > 0 && (body->data[body->len - 1] == '\n' ||
	                         body->data[body->len - 1] == '\r'))
		g_byte_array_set_size (body, body->len - 1);
	if (body->len > 0)
		g_byte_array_append (body, (const guint8 *) "\n\n", 2);

	catalog = catalog_body (doc);
	g_byte_array_append (body, (const guint8 *) catalog, strlen (catalog));
	g_free (catalog);
	g_byte_array_append (body, (const guint8 *) "\n" SHCL_GEN_BANNER,
	                     strlen ("\n" SHCL_GEN_BANNER));

	*out_len = body->len;
	g_byte_array_append (body, (const guint8 *) "", 1);   /* NUL, for anything that prints it */
	return (char *) g_byte_array_free (body, FALSE);
}

/* A key set after the text was made isn't in the file, so it stays pending. */
static gboolean
was_written (gpointer key, G_GNUC_UNUSED gpointer value, gpointer written_at)
{
	return key_stamps[key_index (key)].when <= *(const gint64 *) written_at;
}

static gboolean
save_now (G_GNUC_UNUSED gpointer data)
{
	char       *text = NULL;
	char       *stacked;
	char       *dir;
	char       *on_disk = NULL;
	gsize       text_len, stacked_len = 0, disk_len = 0;
	GError     *error = NULL;
	GHashTable *before = NULL, *after = NULL;
	shcl_str    canon;
	shcl_write_status why = SHCL_WRITE_OK;
	gboolean    ok, have, gone, foreign;
	gint64      written_at;

	/* The other copies hear of a change before the file has it, so a stale value in the file is one they already know lost. */
	send_outgoing ();

	have = g_file_get_contents (config_path, &on_disk, &disk_len, &error);
	gone = !have && g_error_matches (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	g_clear_error (&error);

	g_mutex_lock (&config_lock);
	save_timeout_id = 0;

	/* A hand edit saved since the last read, and not yet reported by the
	 * monitor, would be written over here, and its late event then looks like
	 * our own write. Take it in first; the keys changed here still win. */
	if (have)
		foreign = last_written == NULL || last_written_len != disk_len ||
		          memcmp (last_written, on_disk, disk_len) != 0;
	else
		foreign = gone && last_written != NULL;
	g_free (on_disk);
	if (foreign)
		reload_locked (FALSE, &before, &after);

	/* Load already said why. Changes stay in memory for this run. */
	if (hands_off) {
		g_mutex_unlock (&config_lock);
		if (before != NULL)
			announce_changes (before, after);
		return G_SOURCE_REMOVE;
	}

	written_at = clock_seen;
	canon = shcl_to_canonical (config_doc);
	/* By length throughout: SHCL is NUL-transparent, so a NUL that came in from the file must not truncate the write or the own-write check. */
	stacked = stack_long_lists (canon.p, canon.n, &stacked_len);
	if (stacked != NULL)
		text = apply_catalog (config_doc, stacked, stacked_len, &text_len);
	else
		text = apply_catalog (config_doc, canon.p, canon.n, &text_len);
	g_free (stacked);

	/* Every value a write replaced is still in the document's arena, and the
	 * canonical text is in the read one. Both go here, once the text above
	 * has been copied out. */
	shcl_compact (config_doc);
	g_mutex_unlock (&config_lock);

	if (before != NULL)
		announce_changes (before, after);

	dir = g_path_get_dirname (config_path);
	g_mkdir_with_parents (dir, 0700);
	g_free (dir);

	ok = shcl_write_file_atomic (config_path, text != NULL ? text : "", text_len, &why) != 0;
	if (!ok && why == SHCL_WRITE_NOT_REGULAR) {
		/* errno is whatever was left over here */
		g_set_error (&error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
		             "not a regular file");
	} else if (!ok) {
		g_set_error (&error, G_FILE_ERROR, g_file_error_from_errno (errno),
		             "%s", g_strerror (errno));
	}

	g_mutex_lock (&config_lock);
	if (ok) {
		/* Only now: last_written is the "is this event our own write?" test, so claiming a write that failed would make the untouched file on disk look foreign and reload it over the live settings. */
		g_free (last_written);
		last_written = g_memdup2 (text, text_len);
		last_written_len = text_len;
		g_hash_table_foreach_remove (pending_keys, was_written, &written_at);
		/* What other copies sent is in the file now too, written as theirs would have it. */
		g_hash_table_remove_all (held_keys);
		save_failing = FALSE;
		rewrite_due = FALSE;
		still_old = FALSE;
	} else {
		if (!save_failing) {
			g_warning ("nemo-config: can't write %s: %s",
			           config_path, error->message);
			save_failing = TRUE;
		}
		if (save_timeout_id == 0)
			save_timeout_id = g_timeout_add_seconds (SAVE_RETRY_SECONDS,
			                                         save_now, NULL);
	}
	g_mutex_unlock (&config_lock);

	g_clear_error (&error);
	g_free (text);
	return G_SOURCE_REMOVE;
}

/* Called with the lock held. @k is the key just changed, remembered so an
 * external edit arriving inside the debounce window doesn't discard it. */
static void
schedule_save (const NemoConfigKey *k)
{
	if (k != NULL)
		g_hash_table_add (pending_keys, (gpointer) k);

	if (save_timeout_id != 0)
		return;
	save_timeout_id = g_timeout_add_seconds (SAVE_DEBOUNCE_SECONDS, save_now, NULL);
}

/* Reload on external edit */

/* Snapshot every declared key as text, so an external edit can be turned
 * into the same per-key change signals a set() would have produced. */
static GHashTable *
snapshot_locked (void)
{
	GHashTable          *out = g_hash_table_new_full (g_str_hash, g_str_equal,
	                                                  g_free, g_free);
	const NemoConfigKey *k;

	for (k = nemo_config_keys; k->key != NULL; k++) {
		char          *path = key_path (k);
		/* read_string, not read_raw: raw only works for fenced blocks and
		 * reports every ordinary value as empty, which made the whole diff
		 * blind to a changed value and only able to see a key appear or go. */
		shcl_read_str  r    = shcl_read_string (config_doc, path, strlen (path));

		if (r.status == SHCL_NOT_FOUND) {
			g_free (path);
			continue;
		}
		g_hash_table_insert (out, path, g_strndup (r.value.p, r.value.n));
		release_reads_locked ();
	}
	return out;
}

/* One not-yet-saved key, held across a reload. Everything in the file is text,
 * so a list of strings covers scalars and lists alike; absent means the key was
 * reset or dropped for matching its default. */
typedef struct {
	const NemoConfigKey *key;
	gboolean             present;
	char               **values;
} PendingValue;

static void
pending_value_free (gpointer data)
{
	PendingValue *p = data;

	g_strfreev (p->values);
	g_free (p);
}

/* The key's value in @doc. Called with the lock held, as is everything down to
 * reload_locked. */
static PendingValue *
read_value_locked (shcl_doc *doc, const NemoConfigKey *k)
{
	PendingValue *p    = g_new0 (PendingValue, 1);
	char         *path = key_path (k);

	p->key = k;
	p->present = shcl_exists (doc, path, strlen (path)) != 0;

	if (p->present) {
		shcl_read_str_arr r = shcl_read_string_array (doc, path, strlen (path));
		size_t            i;

		p->values = g_new0 (char *, r.n + 1);
		for (i = 0; i < r.n; i++)
			p->values[i] = g_strndup (r.values[i].p, r.values[i].n);
		shcl_reads_release (doc);
	}

	g_free (path);
	return p;
}

static gboolean
same_value (const PendingValue *a, const PendingValue *b)
{
	if (a->present != b->present)
		return FALSE;
	return !a->present || g_strv_equal ((const char *const *) a->values,
	                                    (const char *const *) b->values);
}

/* Past this many bytes, name and all, a list's line is written one "- " item
 * per line instead (2026110911301888). */
#define LIST_LINE_MAX 80

typedef struct {
	const NemoConfigKey *key;
	gsize                line;     /* 0-based, in the canonical text */
	gsize                colon;    /* offset of the ": " before the brackets */
	gsize                indent;   /* bytes */
	gsize                n;
} LongList;

static gint
by_line (gconstpointer a, gconstpointer b)
{
	gsize la = ((const LongList *) a)->line, lb = ((const LongList *) b)->line;

	return la < lb ? -1 : la > lb;
}

static gsize
list_line_end (const char *text, gsize len, const GArray *starts, gsize i)
{
	if (i + 1 < starts->len)
		return g_array_index (starts, gsize, i + 1) - 1;
	return len > 0 && text[len - 1] == '\n' ? len - 1 : len;
}

/* SHCL writes a list it made in brackets however long it is, and keeps one
 * stacked only when the file had it that way. So each long list in @text gets
 * a stacked stand-in, the real items are set over it, and SHCL writes them.
 * Kept only when every key reads as before and no other line moved; else NULL,
 * as when there's nothing to do. Called with the lock held. */
static char *
stack_long_lists (const char *text, gsize len, gsize *out_len)
{
	const NemoConfigKey *k;
	shcl_doc            *before = NULL, *after = NULL;
	GArray              *starts = g_array_new (FALSE, FALSE, sizeof (gsize));
	GArray              *longs = g_array_new (FALSE, FALSE, sizeof (LongList));
	GArray              *is_item = g_array_new (FALSE, FALSE, sizeof (gboolean));
	GString             *draft = NULL;
	shcl_str             again;
	char                *out = NULL;
	gsize                at, i, j, d;
	gboolean             wide = FALSE, ok = TRUE;

	for (at = 0; at < len;) {
		const char *nl = memchr (text + at, '\n', len - at);

		g_array_append_val (starts, at);
		at = nl != NULL ? (gsize) (nl - text) + 1 : len;
	}
	/* Most saves have no long line at all, and skip the parse. */
	for (i = 0; i < starts->len && !wide; i++)
		wide = list_line_end (text, len, starts, i) - g_array_index (starts, gsize, i) > LIST_LINE_MAX;
	if (!wide)
		goto out;

	before = shcl_parse (text, len);
	if (before == NULL)
		goto out;

	for (k = nemo_config_keys; k->key != NULL; k++) {
		char     *path;
		gsize     plen, line, s, e;
		shcl_str  raw;
		LongList  ll;

		if (k->type != NEMO_CONFIG_STRING_LIST)
			continue;
		path = key_path (k);
		plen = strlen (path);
		line = shcl_line (before, path, plen);
		raw  = shcl_raw_text (before, path, plen);
		if (line == 0 || line > starts->len || raw.n == 0 || raw.p[0] != '[') {
			g_free (path);
			continue;
		}
		s = g_array_index (starts, gsize, line - 1);
		e = list_line_end (text, len, starts, line - 1);
		/* Only a line that's just the name and the brackets, so a comment
		 * after them stays where it is. */
		if (e - s < raw.n + 2 || memcmp (text + e - raw.n, raw.p, raw.n) != 0 ||
		    memcmp (text + e - raw.n - 2, ": ", 2) != 0) {
			g_free (path);
			continue;
		}
		ll.key    = k;
		ll.line   = line - 1;
		ll.colon  = e - raw.n - 2;
		ll.indent = 0;
		while (s + ll.indent < e && (text[s + ll.indent] == '\t' || text[s + ll.indent] == ' '))
			ll.indent++;
		ll.n = shcl_read_string_array (before, path, plen).n;
		if (e - s - ll.indent > LIST_LINE_MAX && ll.n > 0)
			g_array_append_val (longs, ll);
		g_free (path);
	}
	if (longs->len == 0)
		goto out;
	/* The key table isn't in file order. */
	g_array_sort (longs, by_line);

	/* The stand-in: the name alone, then one placeholder item per item. */
	draft = g_string_sized_new (len + 64);
	for (i = 0, j = 0; i < starts->len; i++) {
		gsize    s = g_array_index (starts, gsize, i);
		gsize    e = list_line_end (text, len, starts, i);
		gboolean no = FALSE;

		while (j < longs->len && g_array_index (longs, LongList, j).line < i)
			j++;
		if (j < longs->len && g_array_index (longs, LongList, j).line == i) {
			const LongList *ll = &g_array_index (longs, LongList, j);
			gboolean        yes = TRUE;
			gsize           n;

			g_string_append_len (draft, text + s, (gssize) (ll->colon - s));
			g_string_append_c (draft, ':');
			g_array_append_val (is_item, no);
			for (n = 0; n < ll->n; n++) {
				g_string_append_c (draft, '\n');
				g_string_append_len (draft, text + s, (gssize) ll->indent);
				g_string_append (draft, "\t- x");
				g_array_append_val (is_item, yes);
			}
		} else {
			g_string_append_len (draft, text + s, (gssize) (e - s));
			g_array_append_val (is_item, no);
		}
		if (e < len)
			g_string_append_c (draft, '\n');
	}

	after = shcl_parse (draft->str, draft->len);
	if (after == NULL)
		goto out;

	for (i = 0; i < longs->len && ok; i++) {
		const LongList *ll   = &g_array_index (longs, LongList, i);
		PendingValue   *want = read_value_locked (before, ll->key);
		char           *path = key_path (ll->key);
		gsize           n    = g_strv_length (want->values);
		size_t         *lens = g_new0 (size_t, n + 1);

		for (j = 0; j < n; j++)
			lens[j] = strlen (want->values[j]);
		ok = shcl_set_string_array (after, path, strlen (path),
		                            (const char *const *) want->values, lens, n) == SHCL_SET_OK;
		g_free (lens);
		g_free (path);
		pending_value_free (want);
	}

	for (k = nemo_config_keys; k->key != NULL && ok; k++) {
		PendingValue *was = read_value_locked (before, k);
		PendingValue *now = read_value_locked (after, k);

		ok = same_value (was, now);
		pending_value_free (was);
		pending_value_free (now);
	}
	if (!ok)
		goto out;

	/* Line for line the stand-in, but for the items SHCL filled in. */
	again = shcl_to_canonical (after);
	for (at = 0, d = 0, i = 0; ok && i < is_item->len; i++) {
		const char *nl_a, *nl_d;
		gsize       ea, ed;

		if (at > again.n) {
			ok = FALSE;
			break;
		}
		nl_a = memchr (again.p + at, '\n', again.n - at);
		nl_d = memchr (draft->str + d, '\n', draft->len - d);
		ea   = nl_a != NULL ? (gsize) (nl_a - again.p) : again.n;
		ed   = nl_d != NULL ? (gsize) (nl_d - draft->str) : draft->len;
		if ((nl_a == NULL) != (nl_d == NULL))
			ok = FALSE;
		else if (!g_array_index (is_item, gboolean, i))
			ok = ea - at == ed - d && memcmp (again.p + at, draft->str + d, ea - at) == 0;
		at = ea + 1;
		d  = ed + 1;
	}
	if (ok && at < again.n)
		ok = FALSE;
	if (ok) {
		out = g_malloc (again.n + 1);
		memcpy (out, again.p, again.n);
		out[again.n] = '\0';
		*out_len = again.n;
	} else {
		g_debug ("nemo-config: long lists left in brackets");
	}

out:
	if (before != NULL)
		shcl_free (before);
	if (after != NULL)
		shcl_free (after);
	if (draft != NULL)
		g_string_free (draft, TRUE);
	g_array_free (starts, TRUE);
	g_array_free (longs, TRUE);
	g_array_free (is_item, TRUE);
	return out;
}

/* A key written twice by hand reads as its default, and SHCL sets neither
 * copy, so a change made here replaces both. */
static gboolean
key_existed_locked (const char *path)
{
	gsize plen = strlen (path);

	if (shcl_check_set_path (config_doc, path, plen) == SHCL_SET_MULTIPLE) {
		shcl_remove (config_doc, path, plen);
		return FALSE;
	}
	return shcl_exists (config_doc, path, plen) != 0;
}

/* A refused write leaves the old value, such as text that isn't UTF-8. */
static void
note_refused (const NemoConfigKey *k, shcl_set_status st)
{
	if (st != SHCL_SET_OK)
		g_warning ("nemo-config: %s.%s wasn't saved: %s",
		           k->group, k->key, shcl_set_status_name (st));
}

static void
apply_value_locked (const PendingValue *p)
{
	char  *path = key_path (p->key);
	gsize  n    = 0;

	if (!p->present) {
		shcl_remove (config_doc, path, strlen (path));
		g_free (path);
		return;
	}
	key_existed_locked (path);

	while (p->values[n] != NULL)
		n++;

	if (p->key->type == NEMO_CONFIG_STRING_LIST) {
		size_t *lens = g_new0 (size_t, n + 1);
		gsize   i;

		for (i = 0; i < n; i++)
			lens[i] = strlen (p->values[i]);
		note_refused (p->key, shcl_set_string_array (config_doc, path, strlen (path),
		                                             (const char *const *) p->values, lens, n));
		g_free (lens);
	} else {
		/* Every scalar is stored as its text form and SHCL writes strings
		 * unquoted, so this reproduces the bool/int/enum spelling exactly. */
		const char *v = n > 0 ? p->values[0] : "";

		note_refused (p->key, shcl_set_string (config_doc, path, strlen (path), v, strlen (v)));
	}

	g_free (path);
}

static GList *
capture_keys_locked (GHashTable *keys)
{
	GHashTableIter  iter;
	gpointer        k;
	GList          *out = NULL;

	g_hash_table_iter_init (&iter, keys);
	while (g_hash_table_iter_next (&iter, &k, NULL))
		out = g_list_prepend (out, read_value_locked (config_doc, k));
	return out;
}

static void
restore_pending_locked (GList *pending)
{
	GList *l;

	for (l = pending; l != NULL; l = l->next)
		apply_value_locked (l->data);
}

/* A value from another copy stays in memory until the file has it, since the
 * copy that made it saves it, not this one. Its hold keeps what the file had
 * for the key when it was taken. Once the file says something else, somebody
 * wrote it there since, and the file is newer than the hold. */
static void
settle_held_locked (GList *held)
{
	GList *l;

	for (l = held; l != NULL; l = l->next) {
		PendingValue *mine = l->data;
		PendingValue *was  = g_hash_table_lookup (held_keys, mine->key);
		PendingValue *now  = read_value_locked (config_doc, mine->key);

		if (was == NULL || !same_value (now, was) || same_value (now, mine))
			g_hash_table_remove (held_keys, mine->key);
		else
			apply_value_locked (mine);
		pending_value_free (now);
	}
}

/* 2 copies that set one key at once can each save before they hear from the
 * other, so the file can end with the value that lost. That one is known here,
 * and the copy whose value won writes it again. Any other value in the file is
 * a hand edit, and it stands. */
static void
settle_beaten_locked (GList *beaten)
{
	GList *l;

	for (l = beaten; l != NULL; l = l->next) {
		PendingValue *mine  = l->data;
		PendingValue *loser = g_hash_table_lookup (beaten_keys, mine->key);
		PendingValue *now   = read_value_locked (config_doc, mine->key);

		if (loser != NULL && same_value (now, loser) && !same_value (now, mine)) {
			apply_value_locked (mine);
			if (key_stamps[key_index (mine->key)].origin == own_origin)
				g_hash_table_add (pending_keys, (gpointer) mine->key);
		} else {
			g_hash_table_remove (beaten_keys, mine->key);
		}
		pending_value_free (now);
	}
}

/* Called with the lock held. Reads the file again and puts back what was
 * changed here and not saved yet. @queue_save is FALSE when the caller is
 * the save. Returns whether the file wants rewriting into this format. */
static gboolean
reload_locked (gboolean queue_save, GHashTable **before, GHashTable **after)
{
	GList *pending, *held, *beaten;
	guint  loads = load_count;

	*before = snapshot_locked ();
	pending = capture_keys_locked (pending_keys);
	held = capture_keys_locked (held_keys);
	beaten = capture_keys_locked (beaten_keys);
	load_locked (FALSE);
	/* A failed read kept the doc, and what's in it with it. */
	if (load_count != loads) {
		settle_held_locked (held);
		settle_beaten_locked (beaten);
	}
	/* An in-app change made inside the debounce window isn't on disk yet, so
	 * the file we just read doesn't have it. Put those keys back, or the
	 * queued save would write the reloaded document and lose them. */
	restore_pending_locked (pending);
	/* A save skipped while the file was hands off left nothing queued, and a
	 * value that lost above needs writing over. */
	if (queue_save && g_hash_table_size (pending_keys) > 0 && !hands_off &&
	    save_timeout_id == 0)
		schedule_save (NULL);
	*after = snapshot_locked ();
	g_list_free_full (pending, pending_value_free);
	g_list_free_full (held, pending_value_free);
	g_list_free_full (beaten, pending_value_free);
	return rewrite_due;
}

/* Without the lock: a handler may well set something. Frees both. */
static void
announce_changes (GHashTable *before, GHashTable *after)
{
	const NemoConfigKey *k;

	for (k = nemo_config_keys; k->key != NULL; k++) {
		char       *path = key_path (k);
		const char *a = g_hash_table_lookup (before, path);
		const char *b = g_hash_table_lookup (after, path);

		if (g_strcmp0 (a, b) != 0)
			emit_changed (k->group, k->key);
		g_free (path);
	}

	g_hash_table_destroy (before);
	g_hash_table_destroy (after);
}

static void
config_file_changed (G_GNUC_UNUSED GFileMonitor      *monitor,
                     G_GNUC_UNUSED GFile             *file,
                     G_GNUC_UNUSED GFile             *other,
                     GFileMonitorEvent  event,
                     G_GNUC_UNUSED gpointer           data)
{
	GHashTable *before, *after;
	char       *text = NULL;
	gsize       len = 0;
	gboolean    rewrite;

	if (event != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT &&
	    event != G_FILE_MONITOR_EVENT_CREATED &&
	    event != G_FILE_MONITOR_EVENT_DELETED)
		return;

	/* Our own write comes back as an event; ignore it. */
	if (g_file_get_contents (config_path, &text, &len, NULL)) {
		gboolean ours;
		g_mutex_lock (&config_lock);
		ours = (last_written != NULL && last_written_len == len &&
		        memcmp (last_written, text, len) == 0);
		g_mutex_unlock (&config_lock);
		g_free (text);
		if (ours)
			return;
	}

	g_mutex_lock (&config_lock);
	rewrite = reload_locked (TRUE, &before, &after);
	g_mutex_unlock (&config_lock);

	if (rewrite)
		save_now (NULL);
	announce_changes (before, after);
}

/* Sharing with the other copies */

static gint64
next_stamp_locked (void)
{
	gint64 now = g_get_monotonic_time ();

	clock_seen = MAX (now, clock_seen + 1);
	return clock_seen;
}

static gboolean
stamp_beats (gint64 when, guint64 origin, const Stamp *than)
{
	return when > than->when || (when == than->when && origin > than->origin);
}

/* Returns: (transfer full): the batch to send, or NULL for none */
static GVariant *
take_outgoing_locked (void)
{
	GVariantBuilder changes;
	GHashTableIter  iter;
	gpointer        k;

	if (g_hash_table_size (outgoing) == 0)
		return NULL;

	g_variant_builder_init (&changes, G_VARIANT_TYPE ("a(sxbaay)"));
	g_hash_table_iter_init (&iter, outgoing);
	while (g_hash_table_iter_next (&iter, &k, NULL)) {
		PendingValue *v    = read_value_locked (config_doc, k);
		char         *path = key_path (k);

		g_variant_builder_add (&changes, "(sxb@aay)", path, key_stamps[key_index (k)].when,
		                       v->present,
		                       /* cppcheck-suppress leakNoVarFunctionCall ; the builder sinks the floating array */
		                       g_variant_new_bytestring_array ((const char *const *) v->values,
		                                                       v->present ? -1 : 0));
		g_free (path);
		pending_value_free (v);
	}
	g_hash_table_remove_all (outgoing);

	return g_variant_ref_sink (g_variant_new ("(t@a(sxbaay))", own_origin,
	                                          g_variant_builder_end (&changes)));
}

static void
send_outgoing (void)
{
	NemoConfigShareFunc func;
	gpointer            data;
	GVariant           *changes;

	g_mutex_lock (&config_lock);
	if (share_idle_id != 0) {
		g_source_remove (share_idle_id);
		share_idle_id = 0;
	}
	func = share_func;
	data = share_data;
	changes = func != NULL ? take_outgoing_locked () : NULL;
	g_mutex_unlock (&config_lock);

	if (changes != NULL) {
		func (changes, data);
		g_variant_unref (changes);
	}
}

static gboolean
send_outgoing_idle (G_GNUC_UNUSED gpointer data)
{
	g_mutex_lock (&config_lock);
	share_idle_id = 0;
	g_mutex_unlock (&config_lock);
	send_outgoing ();
	return G_SOURCE_REMOVE;
}

/* With the lock held, after a setter has changed @k. @was is its value before,
 * and is freed. A set to what it already was tells nobody. */
static void
changed_here_locked (const NemoConfigKey *k, PendingValue *was)
{
	PendingValue *now = read_value_locked (config_doc, k);

	schedule_save (k);
	if (!same_value (was, now)) {
		Stamp *stamp = &key_stamps[key_index (k)];

		stamp->when = next_stamp_locked ();
		stamp->origin = own_origin;
		/* Ours now, and saved by us. */
		g_hash_table_remove (held_keys, k);
		g_hash_table_remove (beaten_keys, k);
		g_hash_table_replace (set_here, (gpointer) k, now);
		now = NULL;
		if (share_func != NULL) {
			g_hash_table_add (outgoing, (gpointer) k);
			/* Batched, so a burst of sets is one message, and on the main
			 * thread wherever the set came from. */
			if (share_idle_id == 0)
				share_idle_id = g_idle_add (send_outgoing_idle, NULL);
		}
	}
	pending_value_free (was);
	if (now != NULL)
		pending_value_free (now);
}

void
nemo_config_set_share_func (NemoConfigShareFunc func,
                            gpointer            user_data,
                            GDestroyNotify      destroy)
{
	gpointer       old_data;
	GDestroyNotify old_destroy;

	if (config_ready)
		send_outgoing ();

	g_mutex_lock (&config_lock);
	old_data = share_data;
	old_destroy = share_destroy;
	share_func = func;
	share_data = user_data;
	share_destroy = destroy;
	g_mutex_unlock (&config_lock);

	if (old_destroy != NULL)
		old_destroy (old_data);
}

void
nemo_config_take_shared (GVariant *changes)
{
	GVariantIter *iter;
	GPtrArray    *changed = g_ptr_array_new ();
	const char   *path;
	gint64        when;
	gboolean      present;
	GVariant     *values;
	guint64       origin;
	shcl_doc     *disk = NULL;
	guint         i;

	g_return_if_fail (g_variant_is_of_type (changes, G_VARIANT_TYPE (NEMO_CONFIG_SHARED_TYPE)));

	/* A copy is listed before it reads the file only if this is reached
	 * first; after that its file watch has whatever was saved. */
	if (!config_ready) {
		g_ptr_array_free (changed, TRUE);
		return;
	}

	g_variant_get (changes, "(ta(sxbaay))", &origin, &iter);
	g_mutex_lock (&config_lock);
	while (g_variant_iter_next (iter, "(&sxb@aay)", &path, &when, &present, &values)) {
		const NemoConfigKey *k = find_key (NULL, path);
		PendingValue        *theirs, *mine;
		Stamp               *stamp;

		clock_seen = MAX (clock_seen, when);
		if (k == NULL || origin == own_origin) {
			g_variant_unref (values);
			continue;
		}

		theirs = g_new0 (PendingValue, 1);
		theirs->key = k;
		theirs->present = present;
		theirs->values = g_variant_dup_bytestring_array (values, NULL);
		g_variant_unref (values);
		mine = read_value_locked (config_doc, k);
		stamp = &key_stamps[key_index (k)];

		if (!stamp_beats (when, origin, stamp)) {
			PendingValue *ours = g_hash_table_lookup (set_here, k);

			/* Set at the same moment as ours, and ours won. */
			if (!same_value (theirs, mine)) {
				g_hash_table_replace (beaten_keys, (gpointer) k, theirs);
				theirs = NULL;
			} else if (ours != NULL && !same_value (ours, mine)) {
				/* Their save reached us before this did, and we read theirs
				 * from the file. Ours still wins, and is ours to write. */
				apply_value_locked (ours);
				schedule_save (k);
				g_ptr_array_add (changed, (gpointer) k);
			}
		} else if (!same_value (theirs, mine)) {
			stamp->when = when;
			stamp->origin = origin;
			g_hash_table_remove (set_here, k);
			/* Theirs is newer than whatever was set here, so it is theirs to
			 * save and to tell about. */
			g_hash_table_remove (pending_keys, k);
			g_hash_table_remove (outgoing, k);
			if (!g_hash_table_contains (held_keys, k)) {
				if (disk == NULL)
					disk = last_written != NULL
						? shcl_parse (last_written, last_written_len)
						: NULL;
				g_hash_table_insert (held_keys, (gpointer) k,
				                     disk != NULL ? read_value_locked (disk, k)
				                                  : g_new0 (PendingValue, 1));
			}
			g_hash_table_remove (beaten_keys, k);
			apply_value_locked (theirs);
			g_ptr_array_add (changed, (gpointer) k);
		} else {
			stamp->when = when;
			stamp->origin = origin;
			g_hash_table_remove (set_here, k);
		}
		if (theirs != NULL)
			pending_value_free (theirs);
		pending_value_free (mine);
	}
	g_mutex_unlock (&config_lock);
	g_variant_iter_free (iter);
	shcl_free (disk);

	for (i = 0; i < changed->len; i++) {
		const NemoConfigKey *k = g_ptr_array_index (changed, i);

		emit_changed (k->group, k->key);
	}
	g_ptr_array_free (changed, TRUE);
}

/* Lifecycle */

static void
watch_file (void)
{
	GFile *file = g_file_new_for_path (config_path);

	config_monitor = g_file_monitor_file (file, G_FILE_MONITOR_NONE, NULL, NULL);
	if (config_monitor != NULL)
		g_signal_connect (config_monitor, "changed",
		                  G_CALLBACK (config_file_changed), NULL);
	g_object_unref (file);
}

/* Init after shutdown in one process. Everything but the groups is as a new
 * process would have it, so the file is read and watched again. The groups
 * stay, since callers keep them and their handlers for the life of the
 * process, and they hear of every value the file changed. */
static void
restart (void)
{
	GHashTable *before, *after;
	gboolean    rewrite;
	guint       retry;

	/* A set made since the shutdown is saved like any other. */
	nemo_config_flush ();

	g_mutex_lock (&config_lock);
	retry = save_timeout_id;
	save_timeout_id = 0;
	g_hash_table_remove_all (pending_keys);
	g_hash_table_remove_all (outgoing);
	g_hash_table_remove_all (held_keys);
	g_hash_table_remove_all (beaten_keys);
	g_hash_table_remove_all (set_here);
	memset (key_stamps, 0, key_count * sizeof *key_stamps);
	save_failing = FALSE;
	before = snapshot_locked ();
	load_locked (TRUE);
	rewrite = rewrite_due;
	after = snapshot_locked ();
	g_mutex_unlock (&config_lock);

	if (retry != 0)
		g_source_remove (retry);
	if (rewrite)
		save_now (NULL);
	announce_changes (before, after);

	watch_file ();
	config_stopped = FALSE;
}

void
nemo_config_init (void)
{
	gboolean  rewrite;

	if (config_ready) {
		if (config_stopped)
			restart ();
		return;
	}

	g_mutex_init (&config_lock);
	config_thread = g_thread_self ();
	config_path   = build_config_path ();
	config_groups = g_hash_table_new_full (g_str_hash, g_str_equal,
	                                       g_free, g_object_unref);
	/* Keys live in a static table, so the set borrows the pointers. */
	pending_keys  = g_hash_table_new (g_direct_hash, g_direct_equal);
	outgoing      = g_hash_table_new (g_direct_hash, g_direct_equal);
	held_keys     = g_hash_table_new_full (g_direct_hash, g_direct_equal,
	                                       NULL, pending_value_free);
	beaten_keys   = g_hash_table_new_full (g_direct_hash, g_direct_equal,
	                                       NULL, pending_value_free);
	set_here      = g_hash_table_new_full (g_direct_hash, g_direct_equal,
	                                       NULL, pending_value_free);
	{
		const NemoConfigKey *k;
		gsize                count = 0;

		for (k = nemo_config_keys; k->key != NULL; k++)
			count++;
		key_stamps = g_new0 (Stamp, count);
		key_count = count;
	}
	own_origin = ((guint64) g_random_int () << 32) | g_random_int ();

	g_mutex_lock (&config_lock);
	load_locked (TRUE);
	rewrite = rewrite_due;
	g_mutex_unlock (&config_lock);

	if (rewrite)
		save_now (NULL);

	/* Hand-editing the file is the point, so pick edits up while we run. */
	watch_file ();

	config_ready = TRUE;
}

void
nemo_config_flush (void)
{
	guint id;

	if (!config_ready)
		return;

	/* A copy on its way out tells the others before it saves, though they
	 * would see the save as well. */
	send_outgoing ();

	/* Under the lock: a worker thread can arm this timer at any moment. */
	g_mutex_lock (&config_lock);
	id = save_timeout_id;
	save_timeout_id = 0;
	g_mutex_unlock (&config_lock);

	if (id == 0)
		return;

	g_source_remove (id);
	save_now (NULL);
}

void
nemo_config_shutdown (void)
{
	if (!config_ready)
		return;

	nemo_config_flush ();
	g_clear_object (&config_monitor);
	config_stopped = TRUE;
}

gboolean
nemo_config_is_ready (void)
{
	return config_ready;
}

gboolean
nemo_config_get_default_boolean (const char *group, const char *key)
{
	const NemoConfigKey *k = find_key (group, key);

	g_return_val_if_fail (k != NULL && k->type == NEMO_CONFIG_BOOL, FALSE);

	return g_strcmp0 (k->def, "true") == 0;
}

/* Returns: (transfer full): free with g_free */
char *
nemo_config_get_path (void)
{
	return g_strdup (config_path);
}

/* Returns: (transfer none): kept for the life of the process */
NemoConfigGroup *
nemo_config_get_group (const char *group)
{
	NemoConfigGroup *g;

	if (group == NULL)
		group = "";

	g_return_val_if_fail (config_ready, NULL);

	/* config_lock guards the table itself: a lazy insert here can race a
	 * worker-thread emit_changed lookup. Groups are never removed, so the
	 * returned pointer stays valid once unlocked. */
	g_mutex_lock (&config_lock);
	g = g_hash_table_lookup (config_groups, group);
	if (g == NULL) {
		g = g_object_new (NEMO_TYPE_CONFIG_GROUP, NULL);
		g->name = g_strdup (group);
		g_hash_table_insert (config_groups, g_strdup (group), g);
	}
	g_mutex_unlock (&config_lock);
	return g;
}

typedef struct {
	char *group;
	char *key;
} ChangedIdle;

static void
emit_changed_now (const char *group, const char *key)
{
	NemoConfigGroup *g;

	/* Look the group up under the lock (get_group may be inserting), but emit
	 * outside it: handlers run synchronously and can re-enter config. */
	g_mutex_lock (&config_lock);
	g = g_hash_table_lookup (config_groups, group);
	g_mutex_unlock (&config_lock);
	if (g != NULL)
		g_signal_emit (g, signals[CHANGED], g_quark_from_string (key), key);
}

static gboolean
emit_changed_idle (gpointer data)
{
	ChangedIdle *c = data;

	emit_changed_now (c->group, c->key);
	return G_SOURCE_REMOVE;
}

static void
emit_changed_idle_free (gpointer data)
{
	ChangedIdle *c = data;

	g_free (c->group);
	g_free (c->key);
	g_free (c);
}

static void
emit_changed (const char *group, const char *key)
{
	if (group == NULL)
		group = "";

	/* GSettings delivered "changed" on the main context and all 84 ported
	 * handlers assume it - they touch widgets. File operations reach a set()
	 * from worker threads (delete -> favorites -> set_strv), so hop when we
	 * aren't already there. Always queued: g_main_context_invoke would run
	 * the handler on the worker itself whenever the main thread is outside
	 * the loop at that moment. */
	if (config_thread == NULL || g_thread_self () == config_thread) {
		emit_changed_now (group, key);
		return;
	}

	{
		ChangedIdle *c = g_new0 (ChangedIdle, 1);

		c->group = g_strdup (group);
		c->key   = g_strdup (key);
		g_idle_add_full (G_PRIORITY_DEFAULT, emit_changed_idle, c,
		                 emit_changed_idle_free);
		/* cppcheck-suppress memleak ; the idle owns c, and emit_changed_idle_free frees it */
	}
}

static void
nemo_config_group_finalize (GObject *object)
{
	NemoConfigGroup *self = NEMO_CONFIG_GROUP (object);

	g_free (self->name);
	G_OBJECT_CLASS (nemo_config_group_parent_class)->finalize (object);
}

static void
nemo_config_group_class_init (NemoConfigGroupClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = nemo_config_group_finalize;

	/* Detailed, so "changed::some-key" works exactly as it used to. */
	signals[CHANGED] =
		g_signal_new ("changed", NEMO_TYPE_CONFIG_GROUP,
		              G_SIGNAL_RUN_LAST | G_SIGNAL_DETAILED,
		              0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
nemo_config_group_init (G_GNUC_UNUSED NemoConfigGroup *self)
{
}

/* Reads */

/* A missing key falls back to the declared default. An empty one doesn't:
 * "set to nothing" is a real value, and conflating the two would make an
 * emptied list spring back to its default. */
gboolean
nemo_config_get_boolean (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_BOOL);
	const KeyPath       *p;
	gboolean             fallback, out;

	if (k == NULL)
		return FALSE;

	fallback = (g_strcmp0 (k->def, "true") == 0);
	p = key_path_of (k);

	g_mutex_lock (&config_lock);
	out = shcl_get_bool_or (config_doc, p->s, p->len, fallback) ? TRUE : FALSE;
	g_mutex_unlock (&config_lock);

	return out;
}

gint64
nemo_config_get_int64 (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_INT);
	const KeyPath       *p;
	gint64               out;

	if (k == NULL)
		return 0;

	p = key_path_of (k);
	g_mutex_lock (&config_lock);
	out = shcl_get_int_or (config_doc, p->s, p->len,
	                       k->def ? g_ascii_strtoll (k->def, NULL, 10) : 0);
	g_mutex_unlock (&config_lock);

	return out;
}

gint
nemo_config_get_int (NemoConfigGroup *group, const char *key)
{
	return (gint) nemo_config_get_int64 (group, key);
}

gdouble
nemo_config_get_double (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_FLOAT);
	const KeyPath       *p;
	gdouble              out;

	if (k == NULL)
		return 0.0;

	p = key_path_of (k);
	g_mutex_lock (&config_lock);
	out = shcl_get_float_or (config_doc, p->s, p->len,
	                         k->def ? g_ascii_strtod (k->def, NULL) : 0.0);
	g_mutex_unlock (&config_lock);

	return out;
}

/* Returns: (transfer full): free with g_free */
char *
nemo_config_get_string (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_STRING);
	const KeyPath       *p;
	char                *out;
	shcl_read_str        r;

	if (k == NULL)
		return g_strdup ("");

	p = key_path_of (k);
	g_mutex_lock (&config_lock);
	r = shcl_read_string (config_doc, p->s, p->len);
	if (r.status == SHCL_GOOD)
		out = g_strndup (r.value.p, r.value.n);
	else if (r.status == SHCL_EMPTY)
		out = g_strdup ("");
	else
		out = g_strdup (default_text (k) != NULL ? default_text (k) : "");
	release_reads_locked ();
	g_mutex_unlock (&config_lock);

	return out;
}

/* Returns: (transfer full): free with g_strfreev */
char **
nemo_config_get_strv (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_STRING_LIST);
	const KeyPath       *p;
	char               **out;
	shcl_read_str_arr    r;

	if (k == NULL)
		return g_new0 (char *, 1);

	p = key_path_of (k);
	g_mutex_lock (&config_lock);
	r = shcl_read_string_array (config_doc, p->s, p->len);

	/* SHCL_EMPTY is a real value ("set to nothing"), so only a missing or
	 * unusable key falls back. MULTIPLE means the key is written twice - easy
	 * to do by hand, and it used to open the list view with no columns at all. */
	if (r.status == SHCL_MULTIPLE || r.status == SHCL_BAD_TYPE)
		g_warning ("nemo-config: '%s' is %s in %s; using the default",
		           p->s,
		           r.status == SHCL_MULTIPLE ? "listed more than once" : "not a list",
		           config_path);

	if (r.status == SHCL_NOT_FOUND || r.status == SHCL_MULTIPLE ||
	    r.status == SHCL_BAD_TYPE) {
		out = k->def_list ? g_strdupv ((char **) k->def_list)
		                  : g_new0 (char *, 1);
	} else {
		size_t i;

		out = g_new0 (char *, r.n + 1);
		for (i = 0; i < r.n; i++)
			out[i] = g_strndup (r.values[i].p, r.values[i].n);
	}
	release_reads_locked ();
	g_mutex_unlock (&config_lock);

	return out;
}

gint
nemo_config_get_enum (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey       *k = require_key (group, key, NEMO_CONFIG_ENUM);
	const NemoConfigEnumValue *v;
	const KeyPath             *p;
	char                      *nick = NULL;
	shcl_read_str              r;
	gint                       out = 0;

	if (k == NULL)
		return 0;

	p = key_path_of (k);
	g_mutex_lock (&config_lock);
	r = shcl_read_string (config_doc, p->s, p->len);
	if (r.status == SHCL_GOOD)
		nick = g_strndup (r.value.p, r.value.n);
	release_reads_locked ();
	g_mutex_unlock (&config_lock);

	if (nick == NULL)
		nick = g_strdup (k->def);

	for (v = k->enum_values; v != NULL && v->nick != NULL; v++) {
		if (g_strcmp0 (v->nick, nick) == 0) {
			g_free (nick);
			return v->value;
		}
	}

	/* An unrecognized nick is a hand-edit typo - fall back to the default
	 * rather than to whatever 0 happens to mean. */
	g_warning ("nemo-config: '%s' isn't a valid value for '%s.%s'",
	           nick, k->group, k->key);
	g_free (nick);
	for (v = k->enum_values; v != NULL && v->nick != NULL; v++) {
		if (g_strcmp0 (v->nick, k->def) == 0)
			out = v->value;
	}
	return out;
}

/* Writes */

/* Storing a value that equals the default would pin the key: a later change
 * to that default could no longer reach the user. Drop it instead, which
 * also keeps the file down to what was chosen. */
static gboolean
drop_if_default (const NemoConfigKey *k, const char *as_text, char *path)
{
	const char *def = default_text (k);

	if (def == NULL || g_strcmp0 (def, as_text) != 0)
		return FALSE;

	shcl_remove (config_doc, path, strlen (path));
	return TRUE;
}

/* Only for a key that wasn't in the file yet: set_comment pushes another
 * leading line each time it's called, so re-commenting on every write would
 * grow the same line forever. An existing key already has its comment. */
static void
apply_comment_if_new (const NemoConfigKey *k, const char *path, gboolean existed)
{
	if (k->summary == NULL || existed)
		return;
	shcl_set_comment (config_doc, path, strlen (path),
	                  k->summary, strlen (k->summary));
}

void
nemo_config_set_boolean (NemoConfigGroup *group, const char *key, gboolean value)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_BOOL);
	char                *path;
	PendingValue        *was;
	gboolean             existed;

	if (k == NULL)
		return;

	path = key_path (k);
	g_mutex_lock (&config_lock);
	was = read_value_locked (config_doc, k);
	existed = key_existed_locked (path);
	if (!drop_if_default (k, value ? "true" : "false", path)) {
		note_refused (k, shcl_set_bool (config_doc, path, strlen (path), value ? 1 : 0));
		apply_comment_if_new (k, path, existed);
	}
	changed_here_locked (k, was);
	g_mutex_unlock (&config_lock);
	g_free (path);

	emit_changed (k->group, k->key);
}

void
nemo_config_set_int (NemoConfigGroup *group, const char *key, gint value)
{
	nemo_config_set_int64 (group, key, value);
}

void
nemo_config_set_int64 (NemoConfigGroup *group, const char *key, gint64 value)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_INT);
	char                *path, *text;
	PendingValue        *was;
	gboolean             existed;

	if (k == NULL)
		return;

	path = key_path (k);
	text = g_strdup_printf ("%" G_GINT64_FORMAT, value);
	g_mutex_lock (&config_lock);
	was = read_value_locked (config_doc, k);
	existed = key_existed_locked (path);
	if (!drop_if_default (k, text, path)) {
		note_refused (k, shcl_set_int (config_doc, path, strlen (path), value));
		apply_comment_if_new (k, path, existed);
	}
	changed_here_locked (k, was);
	g_mutex_unlock (&config_lock);
	g_free (text);
	g_free (path);

	emit_changed (k->group, k->key);
}

void
nemo_config_set_double (NemoConfigGroup *group, const char *key, gdouble value)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_FLOAT);
	char                *path;
	gboolean             existed;
	PendingValue        *was;

	if (k == NULL)
		return;

	path = key_path (k);
	g_mutex_lock (&config_lock);
	was = read_value_locked (config_doc, k);
	existed = key_existed_locked (path);
	/* By value, since "2" and 2.0 are one default however they're spelled. */
	if (value == (k->def != NULL ? g_ascii_strtod (k->def, NULL) : 0.0)) {
		shcl_remove (config_doc, path, strlen (path));
	} else {
		note_refused (k, shcl_set_float (config_doc, path, strlen (path), value));
		apply_comment_if_new (k, path, existed);
	}
	changed_here_locked (k, was);
	g_mutex_unlock (&config_lock);
	g_free (path);

	emit_changed (k->group, k->key);
}

void
nemo_config_set_string (NemoConfigGroup *group, const char *key, const char *value)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_STRING);
	char                *path;
	gboolean             existed;
	PendingValue        *was;

	if (k == NULL)
		return;
	if (value == NULL)
		value = "";

	path = key_path (k);
	g_mutex_lock (&config_lock);
	was = read_value_locked (config_doc, k);
	existed = key_existed_locked (path);
	if (!drop_if_default (k, value, path)) {
		note_refused (k, shcl_set_string (config_doc, path, strlen (path), value, strlen (value)));
		apply_comment_if_new (k, path, existed);
	}
	changed_here_locked (k, was);
	g_mutex_unlock (&config_lock);
	g_free (path);

	emit_changed (k->group, k->key);
}

void
nemo_config_set_strv (NemoConfigGroup *group, const char *key, const char *const *value)
{
	const NemoConfigKey *k = require_key (group, key, NEMO_CONFIG_STRING_LIST);
	char                *path;
	PendingValue        *was;
	gsize                n = 0, i;
	size_t              *lens;
	gboolean             existed;

	if (k == NULL)
		return;

	while (value != NULL && value[n] != NULL)
		n++;

	/* Same as the scalars: a list matching the default isn't stored. */
	if (k->def_list != NULL) {
		gsize dn = 0;
		while (k->def_list[dn] != NULL)
			dn++;
		if (dn == n) {
			gboolean same = TRUE;
			for (i = 0; i < n; i++) {
				if (g_strcmp0 (k->def_list[i], value[i]) != 0) {
					same = FALSE;
					break;
				}
			}
			if (same) {
				path = key_path (k);
				g_mutex_lock (&config_lock);
				was = read_value_locked (config_doc, k);
				shcl_remove (config_doc, path, strlen (path));
				changed_here_locked (k, was);
				g_mutex_unlock (&config_lock);
				g_free (path);
				emit_changed (k->group, k->key);
				return;
			}
		}
	}

	lens = g_new0 (size_t, n + 1);
	for (i = 0; i < n; i++)
		lens[i] = strlen (value[i]);

	path = key_path (k);
	g_mutex_lock (&config_lock);
	was = read_value_locked (config_doc, k);
	existed = key_existed_locked (path);
	note_refused (k, shcl_set_string_array (config_doc, path, strlen (path),
	                                        (const char *const *) value, lens, n));
	apply_comment_if_new (k, path, existed);
	changed_here_locked (k, was);
	g_mutex_unlock (&config_lock);
	g_free (lens);
	g_free (path);

	emit_changed (k->group, k->key);
}

/* The file stores the nick, so both entry points below end up here. */
static void
store_enum_nick (const NemoConfigKey *k, const char *nick)
{
	char         *path = key_path (k);
	gboolean      existed;
	PendingValue *was;

	g_mutex_lock (&config_lock);
	was = read_value_locked (config_doc, k);
	existed = key_existed_locked (path);
	if (!drop_if_default (k, nick, path)) {
		note_refused (k, shcl_set_string (config_doc, path, strlen (path), nick, strlen (nick)));
		apply_comment_if_new (k, path, existed);
	}
	changed_here_locked (k, was);
	g_mutex_unlock (&config_lock);
	g_free (path);

	emit_changed (k->group, k->key);
}

/* Set by nick rather than by number, for callers that already have the nick
 * (the bind set-mappings all do). Unknown nicks are refused, not stored. */
static void
set_enum_by_nick (NemoConfigGroup *group, const char *key, const char *nick)
{
	const NemoConfigKey       *k = require_key (group, key, NEMO_CONFIG_ENUM);
	const NemoConfigEnumValue *v;

	if (k == NULL)
		return;

	for (v = k->enum_values; v != NULL && v->nick != NULL; v++) {
		if (g_strcmp0 (v->nick, nick) == 0) {
			store_enum_nick (k, v->nick);
			return;
		}
	}

	g_critical ("nemo-config: '%s' isn't a valid value for '%s.%s'",
	            nick != NULL ? nick : "(null)", k->group, k->key);
}

void
nemo_config_set_enum (NemoConfigGroup *group, const char *key, gint value)
{
	const NemoConfigKey       *k = require_key (group, key, NEMO_CONFIG_ENUM);
	const NemoConfigEnumValue *v;

	if (k == NULL)
		return;

	for (v = k->enum_values; v != NULL && v->nick != NULL; v++) {
		if (v->value == value) {
			store_enum_nick (k, v->nick);
			return;
		}
	}

	g_critical ("nemo-config: %d isn't a valid value for '%s.%s'",
	            value, k->group, k->key);
}

void
nemo_config_reset (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k;
	char                *path;
	PendingValue        *was;

	if (group == NULL) {
		g_critical ("nemo-config: '%s' reset before the config store was opened", key);
		return;
	}

	k = find_key (group->name, key);
	if (k == NULL) {
		g_critical ("nemo-config: no such key '%s' in group '%s'",
		            key, group->name);
		return;
	}

	path = key_path (k);
	g_mutex_lock (&config_lock);
	was = read_value_locked (config_doc, k);
	shcl_remove (config_doc, path, strlen (path));
	changed_here_locked (k, was);
	g_mutex_unlock (&config_lock);
	g_free (path);

	emit_changed (k->group, k->key);
}

/* How the key stands in the file. Only stored keys are worth touching - a
 * default was never written, so resetting one would emit a change nobody made. */
static int
key_status (const NemoConfigKey *k)
{
	char          *path = key_path (k);
	shcl_read_str  r;

	g_mutex_lock (&config_lock);
	r = shcl_read_string (config_doc, path, strlen (path));
	release_reads_locked ();
	g_mutex_unlock (&config_lock);
	g_free (path);

	return r.status;
}

static gboolean
key_is_stored (const NemoConfigKey *k)
{
	return key_status (k) != SHCL_NOT_FOUND;
}

gboolean
nemo_config_is_set (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k;

	if (group == NULL) {
		g_critical ("nemo-config: '%s' read before the config store was opened", key);
		return FALSE;
	}

	k = find_key (group->name, key);
	if (k == NULL) {
		g_critical ("nemo-config: no such key '%s' in group '%s'",
		            key, group->name);
		return FALSE;
	}
	return key_is_stored (k);
}

static const NemoConfigKey *
lookup_key (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k;

	if (group == NULL) {
		g_critical ("nemo-config: '%s' read before the config store was opened", key);
		return NULL;
	}
	k = find_key (group->name, key);
	if (k == NULL)
		g_critical ("nemo-config: no such key '%s' in group '%s'",
		            key, group->name);
	return k;
}

static gint
enum_value_of (const NemoConfigKey *k, const char *nick)
{
	const NemoConfigEnumValue *v;

	for (v = k->enum_values; v != NULL && v->nick != NULL; v++) {
		if (g_strcmp0 (v->nick, nick) == 0)
			return v->value;
	}
	return 0;
}

/* Compared as read, so a hand edit that writes the default out in full still
 * counts as the default. */
gboolean
nemo_config_is_default (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k = lookup_key (group, key);
	gboolean             same = TRUE;

	if (k == NULL || !key_is_stored (k))
		return TRUE;

	switch (k->type) {
	case NEMO_CONFIG_BOOL:
		same = nemo_config_get_boolean (group, key) == (g_strcmp0 (k->def, "true") == 0);
		break;
	case NEMO_CONFIG_INT:
		same = nemo_config_get_int64 (group, key) == (k->def ? g_ascii_strtoll (k->def, NULL, 10) : 0);
		break;
	case NEMO_CONFIG_FLOAT:
		same = nemo_config_get_double (group, key) == (k->def ? g_ascii_strtod (k->def, NULL) : 0.0);
		break;
	case NEMO_CONFIG_STRING: {
		char *now = nemo_config_get_string (group, key);

		same = g_strcmp0 (now, default_text (k) != NULL ? default_text (k) : "") == 0;
		g_free (now);
		break;
	}
	case NEMO_CONFIG_ENUM:
		same = nemo_config_get_enum (group, key) == enum_value_of (k, k->def);
		break;
	case NEMO_CONFIG_STRING_LIST: {
		char **now = nemo_config_get_strv (group, key);
		char  *none[] = { NULL };

		same = g_strv_equal ((const char *const *) now,
		                     k->def_list != NULL ? k->def_list : (const char *const *) none);
		g_strfreev (now);
		break;
	}
	}
	return same;
}

/* Returns: (transfer full): free with g_strfreev */
char **
nemo_config_get_default_strv (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k = lookup_key (group, key);

	if (k == NULL || k->type != NEMO_CONFIG_STRING_LIST || k->def_list == NULL)
		return g_new0 (char *, 1);
	return g_strdupv ((char **) k->def_list);
}

/* Returns: (transfer none) */
const char *
nemo_config_get_summary (NemoConfigGroup *group, const char *key)
{
	const NemoConfigKey *k = lookup_key (group, key);

	return k != NULL ? k->summary : NULL;
}

void
nemo_config_reset_all (void)
{
	const NemoConfigKey *k;

	g_return_if_fail (config_ready);

	for (k = nemo_config_keys; k->key != NULL; k++) {
		if (key_is_stored (k))
			nemo_config_reset (nemo_config_get_group (k->group), k->key);
	}
}

#ifdef G_OS_WIN32
/* A leading slash that isn't a UNC share. Nothing a Windows install writes
 * starts that way, so it can only be a path from a POSIX machine. */
static gboolean
is_posix_absolute (const char *value)
{
	return value != NULL && value[0] == '/' && value[1] != '/';
}
#endif

void
nemo_config_drop_foreign_paths (void)
{
#ifdef G_OS_WIN32
	const NemoConfigKey *k;

	g_return_if_fail (config_ready);

	for (k = nemo_config_keys; k->key != NULL; k++) {
		NemoConfigGroup *group;
		int              status = key_status (k);

		if (k->type != NEMO_CONFIG_STRING && k->type != NEMO_CONFIG_STRING_LIST)
			continue;
		/* A key the reader can't make sense of, such as one written twice, falls
		 * back to the default on a read, and writing that back would replace a
		 * line the user can still fix by hand with one they never typed. */
		if (status != SHCL_GOOD && status != SHCL_EMPTY)
			continue;

		group = nemo_config_get_group (k->group);

		if (k->type == NEMO_CONFIG_STRING) {
			char *value = nemo_config_get_string (group, k->key);

			if (is_posix_absolute (value))
				nemo_config_reset (group, k->key);
			g_free (value);
		} else {
			char **values = nemo_config_get_strv (group, k->key);
			GPtrArray *kept = g_ptr_array_new ();
			guint i;

			for (i = 0; values[i] != NULL; i++) {
				if (!is_posix_absolute (values[i]))
					g_ptr_array_add (kept, values[i]);
			}

			if (kept->len != g_strv_length (values)) {
				if (kept->len == 0) {
					nemo_config_reset (group, k->key);
				} else {
					g_ptr_array_add (kept, NULL);
					nemo_config_set_strv (group, k->key,
					                      (const char *const *) kept->pdata);
				}
			}

			g_ptr_array_free (kept, TRUE);
			g_strfreev (values);
		}
	}
#endif
}

/* Returns: (transfer full): free with g_strfreev */
char **
nemo_config_list_keys (NemoConfigGroup *group)
{
	const NemoConfigKey *k;
	GPtrArray           *out = g_ptr_array_new ();
	const char          *name = group ? group->name : "";

	for (k = nemo_config_keys; k->key != NULL; k++) {
		if (g_strcmp0 (k->group, name) == 0)
			g_ptr_array_add (out, g_strdup (k->key));
	}
	g_ptr_array_add (out, NULL);
	return (char **) g_ptr_array_free (out, FALSE);
}

/* Property binding */

typedef struct {
	NemoConfigGroup      *group;
	char                 *key;
	GObject              *object;
	char                 *property;
	NemoConfigBindFlags   flags;
	NemoConfigGetMapping  get_mapping;
	NemoConfigSetMapping  set_mapping;
	gpointer              user_data;
	GDestroyNotify        destroy;
	gulong                config_handler;
	gulong                notify_handler;
	gboolean              syncing;
} ConfigBinding;

static void
config_value_clear (NemoConfigValue *cv)
{
	g_clear_pointer (&cv->s, g_free);
	g_clear_pointer (&cv->sv, g_strfreev);
}

static void
read_config_value (ConfigBinding *b, NemoConfigValue *cv)
{
	const NemoConfigKey *k = find_key (b->group->name, b->key);

	memset (cv, 0, sizeof (*cv));
	if (k == NULL)
		return;

	cv->type = k->type;
	switch (k->type) {
	case NEMO_CONFIG_BOOL:
		cv->b = nemo_config_get_boolean (b->group, b->key);
		break;
	case NEMO_CONFIG_INT:
		cv->i = nemo_config_get_int64 (b->group, b->key);
		break;
	case NEMO_CONFIG_FLOAT:
		cv->d = nemo_config_get_double (b->group, b->key);
		break;
	case NEMO_CONFIG_STRING:
		cv->s = nemo_config_get_string (b->group, b->key);
		break;
	case NEMO_CONFIG_STRING_LIST:
		cv->sv = nemo_config_get_strv (b->group, b->key);
		break;
	case NEMO_CONFIG_ENUM:
		cv->i = nemo_config_get_enum (b->group, b->key);
		cv->s = nemo_config_get_string (b->group, b->key);
		break;
	}
}

static void
write_config_value (ConfigBinding *b, const NemoConfigValue *cv)
{
	switch (cv->type) {
	case NEMO_CONFIG_BOOL:
		nemo_config_set_boolean (b->group, b->key, cv->b);
		break;
	case NEMO_CONFIG_INT:
		nemo_config_set_int64 (b->group, b->key, cv->i);
		break;
	case NEMO_CONFIG_FLOAT:
		nemo_config_set_double (b->group, b->key, cv->d);
		break;
	case NEMO_CONFIG_STRING:
		nemo_config_set_string (b->group, b->key, cv->s);
		break;
	case NEMO_CONFIG_STRING_LIST:
		nemo_config_set_strv (b->group, b->key, (const char *const *) cv->sv);
		break;
	case NEMO_CONFIG_ENUM:
		/* A set-mapping hands us the nick and leaves the number at 0, so
		 * taking the number here wrote the zero-valued nick whatever the
		 * user picked. Only the unmapped path fills the number. */
		if (cv->s != NULL)
			set_enum_by_nick (b->group, b->key, cv->s);
		else
			nemo_config_set_enum (b->group, b->key, (gint) cv->i);
		break;
	}
}

/* The key's declared default, as read_config_value would give it. */
static void
default_config_value (const NemoConfigKey *k, NemoConfigValue *cv)
{
	memset (cv, 0, sizeof (*cv));
	cv->type = k->type;
	switch (k->type) {
	case NEMO_CONFIG_BOOL:
		cv->b = g_strcmp0 (k->def, "true") == 0;
		break;
	case NEMO_CONFIG_INT:
		cv->i = k->def ? g_ascii_strtoll (k->def, NULL, 10) : 0;
		break;
	case NEMO_CONFIG_FLOAT:
		cv->d = k->def ? g_ascii_strtod (k->def, NULL) : 0.0;
		break;
	case NEMO_CONFIG_STRING:
		cv->s = g_strdup (default_text (k) != NULL ? default_text (k) : "");
		break;
	case NEMO_CONFIG_STRING_LIST:
		cv->sv = k->def_list ? g_strdupv ((char **) k->def_list) : g_new0 (char *, 1);
		break;
	case NEMO_CONFIG_ENUM:
		cv->i = enum_value_of (k, k->def);
		cv->s = g_strdup (k->def);
		break;
	}
}

/* config value -> property value. @value is left unset on FALSE. */
static gboolean
binding_map_to_property (ConfigBinding *b, GParamSpec *pspec,
                         const NemoConfigValue *cv, GValue *value)
{
	g_value_init (value, pspec->value_type);

	if (b->get_mapping != NULL) {
		if (!b->get_mapping (value, cv, b->user_data)) {
			g_value_unset (value);
			return FALSE;
		}
		return TRUE;
	}

	switch (cv->type) {
	case NEMO_CONFIG_BOOL: {
		gboolean v = cv->b;
		if (b->flags & NEMO_CONFIG_BIND_INVERT_BOOLEAN)
			v = !v;
		g_value_set_boolean (value, v);
		break;
	}
	case NEMO_CONFIG_INT:
	case NEMO_CONFIG_ENUM:
		if (pspec->value_type == G_TYPE_UINT)
			g_value_set_uint (value, (guint) cv->i);
		else
			g_value_set_int (value, (gint) cv->i);
		break;
	case NEMO_CONFIG_FLOAT:
		g_value_set_double (value, cv->d);
		break;
	case NEMO_CONFIG_STRING:
		g_value_set_string (value, cv->s);
		break;
	case NEMO_CONFIG_STRING_LIST:
		g_value_unset (value);
		return FALSE;
	}
	return TRUE;
}

/* config -> property */
static void
binding_sync_to_object (ConfigBinding *b)
{
	NemoConfigValue cv;
	GParamSpec     *pspec;
	GValue          value = G_VALUE_INIT;

	if (b->syncing || b->object == NULL)
		return;

	pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (b->object),
	                                      b->property);
	if (pspec == NULL)
		return;

	read_config_value (b, &cv);
	if (!binding_map_to_property (b, pspec, &cv, &value)) {
		config_value_clear (&cv);
		return;
	}

	b->syncing = TRUE;
	g_object_set_property (b->object, b->property, &value);
	b->syncing = FALSE;

	g_value_unset (&value);
	config_value_clear (&cv);
}

/* property -> config */
static void
binding_sync_to_config (ConfigBinding *b)
{
	const NemoConfigKey *k;
	NemoConfigValue      cv;
	GParamSpec          *pspec;
	GValue               value = G_VALUE_INIT;

	if (b->syncing || b->object == NULL)
		return;

	k = find_key (b->group->name, b->key);
	if (k == NULL)
		return;

	pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (b->object),
	                                      b->property);
	if (pspec == NULL)
		return;

	g_value_init (&value, pspec->value_type);
	g_object_get_property (b->object, b->property, &value);

	memset (&cv, 0, sizeof (cv));
	cv.type = k->type;

	if (b->set_mapping != NULL) {
		if (!b->set_mapping (&value, &cv, b->user_data)) {
			g_value_unset (&value);
			config_value_clear (&cv);
			return;
		}
	} else {
		switch (k->type) {
		case NEMO_CONFIG_BOOL: {
			gboolean v = g_value_get_boolean (&value);
			if (b->flags & NEMO_CONFIG_BIND_INVERT_BOOLEAN)
				v = !v;
			cv.b = v;
			break;
		}
		case NEMO_CONFIG_INT:
		case NEMO_CONFIG_ENUM:
			cv.i = (pspec->value_type == G_TYPE_UINT)
			     ? (gint64) g_value_get_uint (&value)
			     : (gint64) g_value_get_int (&value);
			break;
		case NEMO_CONFIG_FLOAT:
			cv.d = g_value_get_double (&value);
			break;
		case NEMO_CONFIG_STRING:
			cv.s = g_value_dup_string (&value);
			break;
		case NEMO_CONFIG_STRING_LIST:
			g_value_unset (&value);
			return;
		}
	}

	b->syncing = TRUE;
	write_config_value (b, &cv);
	b->syncing = FALSE;

	g_value_unset (&value);
	config_value_clear (&cv);
}

static void
on_config_changed (G_GNUC_UNUSED NemoConfigGroup *group, G_GNUC_UNUSED const char *key, gpointer data)
{
	binding_sync_to_object ((ConfigBinding *) data);
}

static void
on_property_notify (G_GNUC_UNUSED GObject *object, G_GNUC_UNUSED GParamSpec *pspec, gpointer data)
{
	binding_sync_to_config ((ConfigBinding *) data);
}

static void
binding_free (ConfigBinding *b)
{
	if (b->config_handler != 0)
		g_signal_handler_disconnect (b->group, b->config_handler);
	if (b->destroy != NULL)
		b->destroy (b->user_data);
	g_free (b->key);
	g_free (b->property);
	g_free (b);
}

static void
binding_object_gone (gpointer data, G_GNUC_UNUSED GObject *where_the_object_was)
{
	ConfigBinding *b = data;

	b->object = NULL;
	binding_free (b);
}

/* Beside NEMO_CONFIG_BOUND_KEY, for nemo_config_control_key and _default. */
#define BOUND_GROUP   "nemo-config-bound-group"
#define BOUND_NAME    "nemo-config-bound-name"
#define BOUND_BINDING "nemo-config-bound-binding"

void
nemo_config_mark_control (gpointer object, NemoConfigGroup *group, const char *key)
{
	g_return_if_fail (G_IS_OBJECT (object));
	g_return_if_fail (NEMO_IS_CONFIG_GROUP (group));

	if (g_object_get_data (object, NEMO_CONFIG_BOUND_KEY) != NULL)
		return;
	g_object_set_data_full (object, NEMO_CONFIG_BOUND_KEY,
	                        group->name != NULL && *group->name != '\0'
	                        ? g_strdup_printf ("%s.%s", group->name, key)
	                        : g_strdup (key),
	                        g_free);
	/* Groups live as long as the process. */
	g_object_set_data (object, BOUND_GROUP, group);
	g_object_set_data_full (object, BOUND_NAME, g_strdup (key), g_free);
}

gboolean
nemo_config_control_key (gpointer object, NemoConfigGroup **group, const char **key)
{
	NemoConfigGroup *g;
	const char      *name;

	g_return_val_if_fail (G_IS_OBJECT (object), FALSE);

	g = g_object_get_data (object, BOUND_GROUP);
	name = g_object_get_data (object, BOUND_NAME);
	if (g == NULL || name == NULL)
		return FALSE;
	if (group != NULL)
		*group = g;
	if (key != NULL)
		*key = name;
	return TRUE;
}

gboolean
nemo_config_control_default (gpointer object, GValue *value)
{
	ConfigBinding       *b;
	const NemoConfigKey *k;
	GParamSpec          *pspec;
	NemoConfigValue      cv;
	gboolean             ok;

	g_return_val_if_fail (G_IS_OBJECT (object), FALSE);

	b = g_object_get_data (object, BOUND_BINDING);
	if (b == NULL)
		return FALSE;
	k = find_key (b->group->name, b->key);
	pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (object), b->property);
	if (k == NULL || pspec == NULL)
		return FALSE;

	default_config_value (k, &cv);
	ok = binding_map_to_property (b, pspec, &cv, value);
	config_value_clear (&cv);
	return ok;
}

void
nemo_config_bind_with_mapping (NemoConfigGroup      *group,
                               const char           *key,
                               gpointer              object,
                               const char           *property,
                               NemoConfigBindFlags   flags,
                               NemoConfigGetMapping  get_mapping,
                               NemoConfigSetMapping  set_mapping,
                               gpointer              user_data,
                               GDestroyNotify        destroy)
{
	ConfigBinding *b;
	gboolean       do_get, do_set;

	g_return_if_fail (NEMO_IS_CONFIG_GROUP (group));
	g_return_if_fail (G_IS_OBJECT (object));

	/* DEFAULT means both directions, as it did before. */
	do_get = (flags & NEMO_CONFIG_BIND_GET) || !(flags & (NEMO_CONFIG_BIND_GET | NEMO_CONFIG_BIND_SET));
	do_set = (flags & NEMO_CONFIG_BIND_SET) || !(flags & (NEMO_CONFIG_BIND_GET | NEMO_CONFIG_BIND_SET));

	b = g_new0 (ConfigBinding, 1);
	b->group       = group;
	b->key         = g_strdup (key);
	b->object      = object;
	b->property    = g_strdup (property);
	b->flags       = flags;
	b->get_mapping = get_mapping;
	b->set_mapping = set_mapping;
	b->user_data   = user_data;
	b->destroy     = destroy;

	if (do_get) {
		char *detailed = g_strdup_printf ("changed::%s", key);
		b->config_handler = g_signal_connect (group, detailed,
		                                      G_CALLBACK (on_config_changed), b);
		g_free (detailed);
	}
	if (do_set) {
		char *detailed = g_strdup_printf ("notify::%s", property);
		b->notify_handler = g_signal_connect (object, detailed,
		                                      G_CALLBACK (on_property_notify), b);
		g_free (detailed);
	}

	g_object_weak_ref (object, binding_object_gone, b);

	/* A get-only binding is a side effect, such as sensitivity, not what the
	   control edits. */
	if (do_set && g_object_get_data (object, NEMO_CONFIG_BOUND_KEY) == NULL) {
		nemo_config_mark_control (object, group, key);
		/* Freed with the object, so it can't outlive the data. */
		g_object_set_data (object, BOUND_BINDING, b);
	}

	if (do_get)
		binding_sync_to_object (b);
	else if (do_set)
		binding_sync_to_config (b);
}

void
nemo_config_bind (NemoConfigGroup     *group,
                  const char          *key,
                  gpointer             object,
                  const char          *property,
                  NemoConfigBindFlags  flags)
{
	nemo_config_bind_with_mapping (group, key, object, property, flags,
	                               NULL, NULL, NULL, NULL);
}
