/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-metadata-store.c - app-owned per-file metadata store.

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
#include "nemo-metadata-store.h"

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>

#include "nemo-file-utilities.h"

#define STORE_FILE_NAME "metadata.json"
#define LOCK_FILE_NAME "metadata.json.lock"
#define SAVE_DELAY_SECONDS 2
#define READ_TRIES 3
#define REREAD_DELAY_MS 100
#define TRASHED_PREFIX "nemo-trashed:"

/* uri -> (key -> MetaValue). Mutations can come from file-operation
 * worker threads (via the move hook), so everything under the mutex. */
static GHashTable *store = NULL;
/* The file as this process last read or wrote it, in the same form as the store. Every window saves its whole store, so only what changed in the file since then is taken from it, or one window's save would undo another's (2026112815520008). */
static GHashTable *known = NULL;
static GMutex store_mutex;
static guint save_timeout_id = 0;
static gboolean dirty = FALSE;
/* A damaged store file that couldn't be moved aside. */
static gboolean save_blocked = FALSE;
/* The file is there but can't be read, so a save would write over what's in it. Cleared on the next read that works. */
static gboolean unreadable = FALSE;
static GFileMonitor *store_monitor = NULL;
static guint reread_id = 0;
static NemoMetadataStoreChangedFunc changed_func = NULL;

typedef struct {
	char  *value;   /* string entry */
	char **values;  /* list entry; exactly one of the two is set */
} MetaValue;

typedef enum {
	READ_OK,
	READ_DAMAGED,
	READ_FAILED,
} ReadResult;

/* One value another window changed, for changed_func. mv NULL means removed. */
typedef struct {
	char      *uri;
	char      *key;
	MetaValue *mv;
} StoreChange;

static void
meta_value_free (gpointer data)
{
	MetaValue *mv = data;

	if (mv == NULL) {
		return;
	}
	g_free (mv->value);
	g_strfreev (mv->values);
	g_free (mv);
}

static MetaValue *
meta_value_new_string (const char *value)
{
	MetaValue *mv = g_new0 (MetaValue, 1);
	mv->value = g_strdup (value);
	return mv;
}

static MetaValue *
meta_value_new_stringv (char **values)
{
	MetaValue *mv = g_new0 (MetaValue, 1);
	mv->values = g_strdupv (values);
	return mv;
}

static MetaValue *
meta_value_copy (const MetaValue *mv)
{
	return mv->values != NULL ? meta_value_new_stringv (mv->values) : meta_value_new_string (mv->value);
}

static gboolean
meta_value_equal (const MetaValue *a, const MetaValue *b)
{
	if (a == NULL || b == NULL) {
		return a == b;
	}
	if (a->values != NULL || b->values != NULL) {
		return a->values != NULL && b->values != NULL &&
		       g_strv_equal ((const char * const *) a->values, (const char * const *) b->values);
	}
	return g_strcmp0 (a->value, b->value) == 0;
}

static void
store_change_free (gpointer data)
{
	StoreChange *change = data;

	g_free (change->uri);
	g_free (change->key);
	meta_value_free (change->mv);
	g_free (change);
}

static GHashTable *
new_file_table (void)
{
	return g_hash_table_new_full (g_str_hash, g_str_equal,
				      g_free, meta_value_free);
}

static GHashTable *
new_store_table (void)
{
	return g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
				      (GDestroyNotify) g_hash_table_destroy);
}

static GHashTable *
copy_store_table (GHashTable *from)
{
	GHashTable *to = new_store_table ();
	GHashTableIter file_iter, key_iter;
	gpointer uri, table, key, value;

	g_hash_table_iter_init (&file_iter, from);
	while (g_hash_table_iter_next (&file_iter, &uri, &table)) {
		GHashTable *file_table = new_file_table ();

		g_hash_table_iter_init (&key_iter, table);
		while (g_hash_table_iter_next (&key_iter, &key, &value)) {
			g_hash_table_replace (file_table, g_strdup (key), meta_value_copy (value));
		}
		g_hash_table_replace (to, g_strdup (uri), file_table);
	}

	return to;
}

static const MetaValue *
lookup_value (GHashTable *table, const char *uri, const char *key)
{
	GHashTable *file_table = g_hash_table_lookup (table, uri);

	return file_table != NULL ? g_hash_table_lookup (file_table, key) : NULL;
}

/* mv NULL takes the key out, and the uri with its last key. */
static void
put_value (GHashTable *table, const char *uri, const char *key, const MetaValue *mv)
{
	GHashTable *file_table = g_hash_table_lookup (table, uri);

	if (mv == NULL) {
		if (file_table != NULL && g_hash_table_remove (file_table, key) &&
		    g_hash_table_size (file_table) == 0) {
			g_hash_table_remove (table, uri);
		}
		return;
	}
	if (file_table == NULL) {
		file_table = new_file_table ();
		g_hash_table_replace (table, g_strdup (uri), file_table);
	}
	g_hash_table_replace (file_table, g_strdup (key), meta_value_copy (mv));
}

static char *
store_path (void)
{
	char *dir, *path;

	dir = nemo_get_user_directory ();
	path = g_build_filename (dir, STORE_FILE_NAME, NULL);
	g_free (dir);

	return path;
}

static char *
lock_path (void)
{
	char *dir, *path;

	dir = nemo_get_user_directory ();
	path = g_build_filename (dir, LOCK_FILE_NAME, NULL);
	g_free (dir);

	return path;
}

/* Lets callers skip the uri build and the global lock entirely while nothing is
 * stored - the common case, and this runs for every file on every info update.
 * -1 means "not loaded yet", which reads as not-empty so the slow path runs. */
static gint store_entry_count = -1;

/* caller holds the mutex */
static void
sync_count_locked (void)
{
	g_atomic_int_set (&store_entry_count, store != NULL ? (gint) g_hash_table_size (store) : -1);
}

gboolean
nemo_metadata_store_is_empty (void)
{
	return g_atomic_int_get (&store_entry_count) == 0;
}

static GHashTable *
parse_store (JsonNode *root)
{
	GHashTable *parsed = new_store_table ();
	JsonObjectIter file_iter;
	const char *uri;
	JsonNode *file_node;

	if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root)) {
		return parsed;
	}

	json_object_iter_init (&file_iter, json_node_get_object (root));
	while (json_object_iter_next (&file_iter, &uri, &file_node)) {
		GHashTable *file_table;
		JsonObjectIter key_iter;
		const char *key;
		JsonNode *value_node;

		if (!JSON_NODE_HOLDS_OBJECT (file_node)) {
			continue;
		}

		file_table = new_file_table ();

		json_object_iter_init (&key_iter, json_node_get_object (file_node));
		while (json_object_iter_next (&key_iter, &key, &value_node)) {
			if (JSON_NODE_HOLDS_VALUE (value_node) &&
			    json_node_get_value_type (value_node) == G_TYPE_STRING) {
				g_hash_table_replace (file_table, g_strdup (key),
						      meta_value_new_string (json_node_get_string (value_node)));
			} else if (JSON_NODE_HOLDS_ARRAY (value_node)) {
				JsonArray *array = json_node_get_array (value_node);
				guint len = json_array_get_length (array);
				char **values = g_new0 (char *, len + 1);
				guint i, n = 0;
				MetaValue *mv;

				for (i = 0; i < len; i++) {
					JsonNode *el = json_array_get_element (array, i);
					if (JSON_NODE_HOLDS_VALUE (el) &&
					    json_node_get_value_type (el) == G_TYPE_STRING) {
						values[n++] = g_strdup (json_node_get_string (el));
					}
				}

				mv = g_new0 (MetaValue, 1);
				mv->values = values;
				g_hash_table_replace (file_table, g_strdup (key), mv);
			}
		}

		if (g_hash_table_size (file_table) > 0) {
			g_hash_table_replace (parsed, g_strdup (uri), file_table);
		} else {
			g_hash_table_destroy (file_table);
		}
	}

	return parsed;
}

/* A missing file reads as empty. A read that fails is tried again, since on Windows a scanner can hold the file for a moment after a save; only a file that reads and doesn't parse counts as damaged. */
static ReadResult
read_store_file (const char *path, GHashTable **out, GError **error)
{
	char *contents = NULL;
	gsize length = 0;
	JsonParser *parser;
	int tries;

	*out = NULL;
	for (tries = 0; ; tries++) {
		GError *read_error = NULL;

		if (g_file_get_contents (path, &contents, &length, &read_error)) {
			break;
		}
		if (g_error_matches (read_error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
			g_error_free (read_error);
			*out = new_store_table ();
			return READ_OK;
		}
		if (tries + 1 >= READ_TRIES) {
			g_propagate_error (error, read_error);
			return READ_FAILED;
		}
		g_error_free (read_error);
		g_usleep (50 * 1000);
	}

	parser = json_parser_new ();
	if (!json_parser_load_from_data (parser, contents, (gssize) length, error)) {
		g_object_unref (parser);
		g_free (contents);
		return READ_DAMAGED;
	}
	*out = parse_store (json_parser_get_root (parser));
	g_object_unref (parser);
	g_free (contents);

	return READ_OK;
}

/* caller holds the mutex. The file's changes since known go into the store, beating a change here that isn't saved yet, since they're the newer ones. A key the file lost was taken out by another window. Takes @now. */
static void
take_file_locked (GHashTable *now, GPtrArray *changes)
{
	GHashTableIter file_iter, key_iter;
	gpointer uri, table, key, value;

	g_hash_table_iter_init (&file_iter, now);
	while (g_hash_table_iter_next (&file_iter, &uri, &table)) {
		g_hash_table_iter_init (&key_iter, table);
		while (g_hash_table_iter_next (&key_iter, &key, &value)) {
			if (meta_value_equal (lookup_value (known, uri, key), value)) {
				continue;
			}
			put_value (store, uri, key, value);
			if (changes != NULL) {
				StoreChange *change = g_new0 (StoreChange, 1);

				change->uri = g_strdup (uri);
				change->key = g_strdup (key);
				change->mv = meta_value_copy (value);
				g_ptr_array_add (changes, change);
			}
		}
	}

	g_hash_table_iter_init (&file_iter, known);
	while (g_hash_table_iter_next (&file_iter, &uri, &table)) {
		g_hash_table_iter_init (&key_iter, table);
		while (g_hash_table_iter_next (&key_iter, &key, &value)) {
			if (lookup_value (now, uri, key) != NULL) {
				continue;
			}
			put_value (store, uri, key, NULL);
			if (changes != NULL) {
				StoreChange *change = g_new0 (StoreChange, 1);

				change->uri = g_strdup (uri);
				change->key = g_strdup (key);
				g_ptr_array_add (changes, change);
			}
		}
	}

	g_hash_table_destroy (known);
	known = now;
}

/* caller holds the mutex, and the file lock where it has one. FALSE when the file couldn't be taken in, so saving now would write over what's in it. */
static gboolean
read_file_locked (GPtrArray *changes)
{
	GError *error = NULL;
	GHashTable *now = NULL;
	char *path;
	gboolean taken = FALSE;

	path = store_path ();
	switch (read_store_file (path, &now, &error)) {
	case READ_OK:
		if (unreadable) {
			g_message ("nemo-metadata: %s can be read again, so metadata is saved again", path);
		}
		unreadable = FALSE;
		take_file_locked (now, changes);
		taken = TRUE;
		break;
	case READ_FAILED:
		if (!unreadable) {
			g_warning ("nemo-metadata: can't read %s: %s - metadata won't be saved until it can be read", path, error->message);
		}
		unreadable = TRUE;
		break;
	case READ_DAMAGED:
	default:
		{
			char *aside = g_strconcat (path, ".bad", NULL);

			/* Every folder's view, zoom, sort, and layout is in here. Say so,
			 * and keep the damaged file: the next save would otherwise write
			 * over the only copy. */
			if (g_rename (path, aside) == 0) {
				g_warning ("nemo-metadata: can't read %s: %s - keeping it as %s",
				           path, error->message, aside);
				/* Nothing is on disk now, and nothing here was taken out. */
				g_hash_table_remove_all (known);
				taken = TRUE;
			} else {
				int rename_errno = errno;

				/* Still the only copy, so nothing gets saved over it this run. */
				save_blocked = TRUE;
				g_warning ("nemo-metadata: can't read %s: %s - can't move it to %s either (%s), so metadata won't be saved until restart",
				           path, error->message, aside, g_strerror (rename_errno));
			}
			g_free (aside);
		}
		break;
	}
	g_clear_error (&error);
	g_free (path);

	return taken;
}

/* caller holds the mutex */
static void
ensure_loaded (void)
{
	NemoFileLock *lock;
	char *lpath;

	if (store != NULL) {
		return;
	}

	store = new_store_table ();
	known = new_store_table ();

	lpath = lock_path ();
	lock = nemo_file_lock_take (lpath);
	read_file_locked (NULL);
	nemo_file_lock_drop (lock);
	g_free (lpath);
}

static char *
store_to_data (gsize *length)
{
	JsonBuilder *builder;
	JsonGenerator *generator;
	JsonNode *root;
	GHashTableIter file_iter;
	gpointer uri, table;
	char *data;

	builder = json_builder_new ();
	json_builder_begin_object (builder);

	g_hash_table_iter_init (&file_iter, store);
	while (g_hash_table_iter_next (&file_iter, &uri, &table)) {
		GHashTableIter key_iter;
		gpointer key, value;

		json_builder_set_member_name (builder, (const char *) uri);
		json_builder_begin_object (builder);

		g_hash_table_iter_init (&key_iter, (GHashTable *) table);
		while (g_hash_table_iter_next (&key_iter, &key, &value)) {
			MetaValue *mv = value;

			json_builder_set_member_name (builder, (const char *) key);
			if (mv->values != NULL) {
				int i;

				json_builder_begin_array (builder);
				for (i = 0; mv->values[i] != NULL; i++) {
					json_builder_add_string_value (builder, mv->values[i]);
				}
				json_builder_end_array (builder);
			} else {
				json_builder_add_string_value (builder, mv->value);
			}
		}

		json_builder_end_object (builder);
	}

	json_builder_end_object (builder);

	root = json_builder_get_root (builder);
	generator = json_generator_new ();
	json_generator_set_root (generator, root);
	data = json_generator_to_data (generator, length);

	json_node_unref (root);
	g_object_unref (generator);
	g_object_unref (builder);

	return data;
}

/* caller holds the mutex. Takes in what other windows saved first, under the file lock, so the write keeps their changes. */
static void
save_now (GPtrArray *changes)
{
	NemoFileLock *lock;
	char *path, *lpath, *data;
	gsize length;

	if (!dirty || store == NULL || save_blocked) {
		return;
	}

	lpath = lock_path ();
	lock = nemo_file_lock_take (lpath);
	g_free (lpath);

	if (!read_file_locked (changes)) {
		nemo_file_lock_drop (lock);
		return;
	}

	data = store_to_data (&length);
	path = store_path ();
	{
		GError *error = NULL;
		/* Only clear dirty on a real write, or a failed save is invisible
		 * and the shutdown flush becomes a no-op (data lost). */
		if (g_file_set_contents (path, data, length, &error)) {
			dirty = FALSE;
			g_hash_table_destroy (known);
			known = copy_store_table (store);
		} else {
			g_warning ("nemo-metadata: can't write %s: %s", path, error->message);
			g_clear_error (&error);
		}
	}
	nemo_file_lock_drop (lock);

	g_free (path);
	g_free (data);
}

/* Without the mutex, on the main thread, so the callback can update files. */
static void
report_changes (GPtrArray *changes)
{
	guint i;

	for (i = 0; changed_func != NULL && i < changes->len; i++) {
		StoreChange *change = g_ptr_array_index (changes, i);

		changed_func (change->uri, change->key,
			      change->mv != NULL ? change->mv->value : NULL,
			      change->mv != NULL ? change->mv->values : NULL);
	}
}

static gboolean
save_timeout_callback (G_GNUC_UNUSED gpointer user_data)
{
	GPtrArray *changes = g_ptr_array_new_with_free_func (store_change_free);

	g_mutex_lock (&store_mutex);
	save_timeout_id = 0;
	save_now (changes);
	sync_count_locked ();
	g_mutex_unlock (&store_mutex);

	report_changes (changes);
	g_ptr_array_unref (changes);

	return G_SOURCE_REMOVE;
}

/* caller holds the mutex */
static void
schedule_save (void)
{
	dirty = TRUE;
	if (save_timeout_id == 0) {
		save_timeout_id = g_timeout_add_seconds (SAVE_DELAY_SECONDS,
							 save_timeout_callback, NULL);
	}
}

/* caller holds the mutex; removes the uri entry when its table empties */
static void
remove_key (const char *uri, const char *key)
{
	GHashTable *file_table;

	file_table = g_hash_table_lookup (store, uri);
	if (file_table == NULL) {
		return;
	}

	if (g_hash_table_remove (file_table, key)) {
		if (g_hash_table_size (file_table) == 0) {
			g_hash_table_remove (store, uri);
		}
		schedule_save ();
	}
}

void
nemo_metadata_store_set_string (const char *uri,
				const char *key,
				const char *value)
{
	GHashTable *file_table;
	MetaValue *old;

	g_return_if_fail (uri != NULL && key != NULL);

	g_mutex_lock (&store_mutex);
	ensure_loaded ();

	if (value == NULL) {
		remove_key (uri, key);
		sync_count_locked ();
		g_mutex_unlock (&store_mutex);
		return;
	}

	file_table = g_hash_table_lookup (store, uri);
	if (file_table == NULL) {
		file_table = new_file_table ();
		g_hash_table_replace (store, g_strdup (uri), file_table);
	}

	old = g_hash_table_lookup (file_table, key);
	if (old == NULL || old->value == NULL || strcmp (old->value, value) != 0) {
		g_hash_table_replace (file_table, g_strdup (key),
				      meta_value_new_string (value));
		schedule_save ();
	}

	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

void
nemo_metadata_store_set_stringv (const char *uri,
				 const char *key,
				 char      **values)
{
	GHashTable *file_table;
	MetaValue *old;

	g_return_if_fail (uri != NULL && key != NULL);

	g_mutex_lock (&store_mutex);
	ensure_loaded ();

	if (values == NULL) {
		remove_key (uri, key);
		sync_count_locked ();
		g_mutex_unlock (&store_mutex);
		return;
	}

	file_table = g_hash_table_lookup (store, uri);
	if (file_table == NULL) {
		file_table = new_file_table ();
		g_hash_table_replace (store, g_strdup (uri), file_table);
	}

	old = g_hash_table_lookup (file_table, key);
	if (old == NULL || old->values == NULL ||
	    !g_strv_equal ((const char * const *) old->values,
			   (const char * const *) values)) {
		g_hash_table_replace (file_table, g_strdup (key),
				      meta_value_new_stringv (values));
		schedule_save ();
	}

	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

/* returns a copy, or NULL when the key is unset or has a list
 * Returns: (transfer full): free with g_free */
char *
nemo_metadata_store_get_string (const char *uri,
				const char *key)
{
	GHashTable *file_table;
	MetaValue *mv;
	char *value = NULL;

	g_return_val_if_fail (uri != NULL && key != NULL, NULL);

	g_mutex_lock (&store_mutex);
	ensure_loaded ();

	file_table = g_hash_table_lookup (store, uri);
	if (file_table != NULL && (mv = g_hash_table_lookup (file_table, key)) != NULL) {
		value = g_strdup (mv->value);
	}

	sync_count_locked ();
	g_mutex_unlock (&store_mutex);

	return value;
}

/* Returns: (transfer full): free with g_strfreev */
char **
nemo_metadata_store_get_stringv (const char *uri,
				 const char *key)
{
	GHashTable *file_table;
	MetaValue *mv;
	char **values = NULL;

	g_return_val_if_fail (uri != NULL && key != NULL, NULL);

	g_mutex_lock (&store_mutex);
	ensure_loaded ();

	file_table = g_hash_table_lookup (store, uri);
	if (file_table != NULL && (mv = g_hash_table_lookup (file_table, key)) != NULL) {
		values = g_strdupv (mv->values);
	}

	sync_count_locked ();
	g_mutex_unlock (&store_mutex);

	return values;
}

gboolean
nemo_metadata_store_has_any (const char         *uri,
			     const char * const *keys)
{
	GHashTable *file_table;
	gboolean found = FALSE;
	int i;

	g_return_val_if_fail (uri != NULL && keys != NULL, FALSE);

	if (nemo_metadata_store_is_empty ()) {
		return FALSE;
	}

	g_mutex_lock (&store_mutex);
	ensure_loaded ();

	file_table = g_hash_table_lookup (store, uri);
	for (i = 0; file_table != NULL && keys[i] != NULL && !found; i++) {
		found = g_hash_table_contains (file_table, keys[i]);
	}

	sync_count_locked ();
	g_mutex_unlock (&store_mutex);

	return found;
}

void
nemo_metadata_store_apply_to_info (const char *uri,
				   GFileInfo  *info)
{
	GHashTable *file_table;
	GHashTableIter iter;
	gpointer key, value;

	g_return_if_fail (uri != NULL && G_IS_FILE_INFO (info));

	g_mutex_lock (&store_mutex);
	ensure_loaded ();

	file_table = g_hash_table_lookup (store, uri);
	if (file_table != NULL) {
		g_hash_table_iter_init (&iter, file_table);
		while (g_hash_table_iter_next (&iter, &key, &value)) {
			MetaValue *mv = value;
			char *attr;

			attr = g_strconcat ("metadata::", (const char *) key, NULL);
			if (mv->values != NULL) {
				g_file_info_set_attribute_stringv (info, attr, mv->values);
			} else {
				g_file_info_set_attribute_string (info, attr, mv->value);
			}
			g_free (attr);
		}
	}

	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

/* caller holds the mutex. Takes out the uri and everything under it; TRUE when there was any. */
static gboolean
remove_tree_locked (const char *uri)
{
	GHashTableIter iter;
	gpointer key;
	char *prefix;
	gboolean changed;

	changed = g_hash_table_remove (store, uri);
	prefix = g_strconcat (uri, "/", NULL);
	g_hash_table_iter_init (&iter, store);
	while (g_hash_table_iter_next (&iter, &key, NULL)) {
		if (g_str_has_prefix ((const char *) key, prefix)) {
			g_hash_table_iter_remove (&iter);
			changed = TRUE;
		}
	}
	g_free (prefix);

	return changed;
}

/* caller holds the mutex. Rewrites the uri and everything under it to new_uri; TRUE when there was any. */
static gboolean
rename_locked (const char *old_uri, const char *new_uri)
{
	GHashTableIter iter;
	gpointer key, value;
	gpointer orig_key, orig_value;
	char *old_prefix;
	GPtrArray *moved_uris;
	gsize prefix_len;
	guint i;
	gboolean changed = FALSE;

	/* the entry itself */
	if (g_hash_table_steal_extended (store, old_uri, &orig_key, &orig_value)) {
		g_free (orig_key);
		g_hash_table_replace (store, g_strdup (new_uri), orig_value);
		changed = TRUE;
	}

	/* descendants, when a directory moved - the array is only built if there
	 * are any, which for a plain file move there never are */
	old_prefix = g_strconcat (old_uri, "/", NULL);
	prefix_len = strlen (old_prefix);
	moved_uris = NULL;

	g_hash_table_iter_init (&iter, store);
	while (g_hash_table_iter_next (&iter, &key, &value)) {
		if (g_str_has_prefix ((const char *) key, old_prefix)) {
			if (moved_uris == NULL) {
				moved_uris = g_ptr_array_new_with_free_func (g_free);
			}
			g_ptr_array_add (moved_uris, g_strdup ((const char *) key));
		}
	}

	for (i = 0; moved_uris != NULL && i < moved_uris->len; i++) {
		const char *child_old = g_ptr_array_index (moved_uris, i);
		char *child_new;

		if (!g_hash_table_steal_extended (store, child_old, &orig_key, &orig_value)) {
			continue;
		}
		g_free (orig_key);

		child_new = g_strconcat (new_uri, "/", child_old + prefix_len, NULL);
		g_hash_table_replace (store, child_new, orig_value);
		changed = TRUE;
	}

	if (moved_uris != NULL) {
		g_ptr_array_unref (moved_uris);
	}
	g_free (old_prefix);

	return changed;
}

/* Where a trashed entry waits. Kept in the file rather than in memory, since a restore can come from another window's process or a later run. No real uri starts with it. */
static char *
trashed_uri (const char *uri)
{
	return g_strconcat (TRASHED_PREFIX, uri, NULL);
}

/* caller holds the mutex */
static gboolean
untrash_locked (const char *uri)
{
	char *held = trashed_uri (uri);
	gboolean changed;

	/* A file already there with its own entry keeps it, and the held one goes. */
	if (g_hash_table_contains (store, uri)) {
		changed = remove_tree_locked (held);
	} else {
		changed = rename_locked (held, uri);
	}
	g_free (held);

	return changed;
}

void
nemo_metadata_store_rename (const char *old_uri,
			    const char *new_uri)
{
	gboolean changed = FALSE;

	g_return_if_fail (old_uri != NULL && new_uri != NULL);

	if (strcmp (old_uri, new_uri) == 0) {
		return;
	}

	g_mutex_lock (&store_mutex);
	ensure_loaded ();

	/* This runs once per moved file. An empty store is the usual case and
	 * leaves at once; past that the descendant scan below is one pass over
	 * the store, which only ever has folders given settings of their own. */
	if (g_hash_table_size (store) > 0) {
		changed = rename_locked (old_uri, new_uri);
		/* A restore out of the trash is a move from it, and brings back what the trash set aside. */
		if (g_str_has_prefix (old_uri, "trash:")) {
			changed |= untrash_locked (new_uri);
		}
	}

	if (changed) {
		schedule_save ();
	}
	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

void
nemo_metadata_store_remove (const char *uri)
{
	g_return_if_fail (uri != NULL);

	g_mutex_lock (&store_mutex);
	ensure_loaded ();
	if (remove_tree_locked (uri)) {
		schedule_save ();
	}
	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

void
nemo_metadata_store_trash (const char *uri)
{
	char *held;
	gboolean changed;

	g_return_if_fail (uri != NULL);

	g_mutex_lock (&store_mutex);
	ensure_loaded ();
	held = trashed_uri (uri);
	/* An older trashed file of the same name gives way to this one, and none of its entries stay behind for a restore of this one to pick up. */
	changed = remove_tree_locked (held);
	changed = rename_locked (uri, held) || changed;
	if (changed) {
		schedule_save ();
	}
	g_free (held);
	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

void
nemo_metadata_store_untrash (const char *uri)
{
	g_return_if_fail (uri != NULL);

	g_mutex_lock (&store_mutex);
	ensure_loaded ();
	if (untrash_locked (uri)) {
		schedule_save ();
	}
	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

void
nemo_metadata_store_forget_trashed (void)
{
	GHashTableIter iter;
	gpointer key;
	gboolean changed = FALSE;

	g_mutex_lock (&store_mutex);
	ensure_loaded ();
	g_hash_table_iter_init (&iter, store);
	while (g_hash_table_iter_next (&iter, &key, NULL)) {
		if (g_str_has_prefix ((const char *) key, TRASHED_PREFIX)) {
			g_hash_table_iter_remove (&iter);
			changed = TRUE;
		}
	}
	if (changed) {
		schedule_save ();
	}
	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

void
nemo_metadata_store_flush (void)
{
	g_mutex_lock (&store_mutex);
	if (save_timeout_id != 0) {
		g_source_remove (save_timeout_id);
		save_timeout_id = 0;
	}
	save_now (NULL);
	sync_count_locked ();
	g_mutex_unlock (&store_mutex);
}

static gboolean
reread_later (G_GNUC_UNUSED gpointer data)
{
	GPtrArray *changes = g_ptr_array_new_with_free_func (store_change_free);

	g_mutex_lock (&store_mutex);
	reread_id = 0;
	/* A store that isn't loaded yet reads the file fresh when it loads, and a blocked store leaves the damaged file alone. */
	if (store != NULL && !save_blocked) {
		NemoFileLock *lock;
		char *lpath = lock_path ();

		lock = nemo_file_lock_take (lpath);
		g_free (lpath);
		read_file_locked (changes);
		nemo_file_lock_drop (lock);
		/* A save held back while the file couldn't be read goes ahead now. */
		if (dirty && !unreadable) {
			schedule_save ();
		}
		sync_count_locked ();
	}
	g_mutex_unlock (&store_mutex);

	report_changes (changes);
	g_ptr_array_unref (changes);

	return G_SOURCE_REMOVE;
}

/* Another window's save is a rename over the file, which comes as several events. */
static void
store_file_changed (G_GNUC_UNUSED GFileMonitor *monitor,
		    G_GNUC_UNUSED GFile        *file,
		    G_GNUC_UNUSED GFile        *other,
		    GFileMonitorEvent           event,
		    G_GNUC_UNUSED gpointer      data)
{
	if (event == G_FILE_MONITOR_EVENT_PRE_UNMOUNT || event == G_FILE_MONITOR_EVENT_UNMOUNTED) {
		return;
	}
	if (reread_id == 0) {
		reread_id = g_timeout_add (REREAD_DELAY_MS, reread_later, NULL);
	}
}

void
nemo_metadata_store_watch (NemoMetadataStoreChangedFunc func)
{
	GFile *file;
	char *path;

	changed_func = func;
	if (store_monitor != NULL) {
		return;
	}

	path = store_path ();
	file = g_file_new_for_path (path);
	store_monitor = g_file_monitor_file (file, G_FILE_MONITOR_NONE, NULL, NULL);
	if (store_monitor != NULL) {
		g_signal_connect (store_monitor, "changed", G_CALLBACK (store_file_changed), NULL);
	}
	g_object_unref (file);
	g_free (path);
}
