/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-command.c - the command lines the 7z and rar programs are run with.

   Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu).

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; version 2 of the
   License.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, see <http://www.gnu.org/licenses/>.
*/

#include "arc-command.h"

#include <string.h>

#include <glib/gi18n.h>

/* 7-Zip takes 0,1,3,5,7,9; rar takes 0-5. Both are mapped from the 0-9 the
   dialog offers so the two ends of the scale mean the same thing everywhere. */
static int
seven_zip_level (int level)
{
	static const int steps[] = { 0, 1, 1, 3, 3, 5, 5, 7, 7, 9 };

	return steps[CLAMP (level, 0, ARC_LEVEL_MAX)];
}

static int
rar_level (int level)
{
	static const int steps[] = { 0, 1, 1, 2, 2, 3, 3, 4, 4, 5 };

	return steps[CLAMP (level, 0, ARC_LEVEL_MAX)];
}

/* rar reads @name as a list file to load, both after -x and as a source when
   nothing by that name can be opened, as with a link that leads nowhere. It
   takes ./@name as the name and stores it without the ./.
   Returns: (transfer full): free with g_free */
char *
arc_rar_name (const char *prefix, const char *name)
{
	return g_strconcat (prefix, name[0] == '@' ? "./" : "", name, NULL);
}

#ifdef G_OS_WIN32
/* A copy of the app's PATHEXT test, which the core can't call. */
static gboolean
on_pathext (const char *name,
	    const char *pathext)
{
	const char *dot;
	g_auto (GStrv) entries = NULL;
	guint i;

	dot = strrchr (name, '.');
	if (dot == NULL || dot[1] == '\0') {
		return FALSE;
	}

	entries = g_strsplit (pathext != NULL ? pathext : ".COM;.EXE;.BAT;.CMD", ";", -1);
	for (i = 0; entries[i] != NULL; i++) {
		if (g_ascii_strcasecmp (g_strstrip (entries[i]), dot) == 0) {
			return TRUE;
		}
	}

	return FALSE;
}
#endif

/* By the program's own name, so a line pointed at another build still counts,
   and one that runs something else is left alone. On Windows PATH can find a
   wrapper such as rar.cmd before the real exe, so any PATHEXT type counts. */
static gboolean
runs_one_of (char              **argv,
	     const char * const *names)
{
	char *base = g_path_get_basename (argv[0]);
	char *dot = strrchr (base, '.');
	gboolean found = FALSE;
	int i;

#ifdef G_OS_WIN32
	if (dot != NULL && dot != base && on_pathext (base, g_getenv ("PATHEXT"))) {
		*dot = '\0';
	}
#else
	if (dot != NULL && dot != base && g_ascii_strcasecmp (dot, ".exe") == 0) {
		*dot = '\0';
	}
#endif
	for (i = 0; names[i] != NULL && !found; i++) {
		found = g_ascii_strcasecmp (base, names[i]) == 0;
	}
	g_free (base);

	return found;
}

/* Returns: (transfer full): free with g_strfreev */
char **
arc_add_run_switches (char   **argv,
		      gboolean compressing)
{
	static const char * const seven_zip[] = { "7z", "7za", "7zr", "7zz", "7zg", NULL };
	static const char * const rar[] = { "rar", "winrar", NULL };
	const char *add = NULL;
	char **out;
	guint end, len, i;

	if (argv == NULL || argv[0] == NULL) {
		return argv;
	}

	/* Both programs take a switch anywhere before the "--", so the end of
	   the switches is the last place one goes, and the last -r rar sees is
	   the one it takes. */
	end = 1;
	while (argv[end] != NULL && strcmp (argv[end], "--") != 0) {
		end++;
	}

	if (runs_one_of (argv, seven_zip)) {
		add = "-spd";
		for (i = 1; i < end; i++) {
			if (g_ascii_strcasecmp (argv[i], add) == 0) {
				return argv;
			}
		}
	} else if (compressing && runs_one_of (argv, rar)) {
		add = "-r0";
	} else {
		return argv;
	}

	len = g_strv_length (argv);
	out = g_new (char *, len + 2);
	memcpy (out, argv, end * sizeof (char *));
	out[end] = g_strdup (add);
	memcpy (out + end + 1, argv + end, (len - end + 1) * sizeof (char *));
	g_free (argv);

	return out;
}

/* A password and volumes are requirements, so a line edited past either one
   is refused. Run anyway, it would write a readable archive, or one file. A
   token stands for something while it has a value, and the line names it by
   its marker. */
static gboolean
line_keeps_requirements (const char            *name,
			 const char            *text,
			 const ArcCommandToken *tokens,
			 GError               **error)
{
	gboolean ok = TRUE;
	int i;

	for (i = 0; tokens[i].name != NULL && ok; i++) {
		char *marker;
		gboolean password = strcmp (tokens[i].name, "PASSWORD") == 0;

		if ((!password && strcmp (tokens[i].name, "SPLIT") != 0) ||
		    tokens[i].values == NULL || tokens[i].values[0] == NULL) {
			continue;
		}

		marker = g_strconcat ("{{", tokens[i].name, "}}", NULL);
		if (strstr (text, marker) == NULL) {
			if (password) {
				g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					     _("The %s command line in the settings has no {{PASSWORD}}, "
					       "so the archive wouldn't be encrypted."), name);
			} else {
				g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					     _("The %s command line in the settings has no {{SPLIT}}, "
					       "so the archive wouldn't be split into volumes."), name);
			}
			ok = FALSE;
		}
		g_free (marker);
	}

	return ok;
}

void
arc_tool_names_init (ArcToolNames *names)
{
	names->sources = g_ptr_array_new_with_free_func (g_free);
	names->skips = g_ptr_array_new_with_free_func (g_free);
	names->moved = g_ptr_array_new_with_free_func (g_free);
}

void
arc_tool_names_clear (ArcToolNames *names)
{
	g_clear_pointer (&names->sources, g_ptr_array_unref);
	g_clear_pointer (&names->skips, g_ptr_array_unref);
	g_clear_pointer (&names->moved, g_ptr_array_unref);
}

/* Names on the line, as the job handed them before it wrote lists. */
static void
tool_names_from_lists (ArcToolNames *out,
		       ArcBackend    backend,
		       GList        *names,
		       GList        *leave_out)
{
	GList *l;

	arc_tool_names_init (out);
	for (l = names; l != NULL; l = l->next) {
		g_ptr_array_add (out->sources, backend == ARC_BACKEND_RAR
				 ? arc_rar_name ("", l->data) : g_strdup (l->data));
	}
	for (l = leave_out; l != NULL; l = l->next) {
		g_ptr_array_add (out->skips, backend == ARC_BACKEND_RAR
				 ? arc_rar_name ("-x", l->data) : g_strconcat ("-x!", (char *) l->data, NULL));
	}
}

/* 7-Zip reads @list after a "--" as a file by that name, and a switch there
   is a name too, so ours go ahead of it wherever the line put them. */
static void
move_before_stop (char **argv, GPtrArray *moved)
{
	guint stop = 1, i, j;

	while (argv[stop] != NULL && strcmp (argv[stop], "--") != 0) {
		stop++;
	}
	if (argv[stop] == NULL || moved == NULL) {
		return;
	}

	for (i = stop + 1; argv[i] != NULL; i++) {
		gboolean ours = FALSE;

		for (j = 0; j < moved->len && !ours; j++) {
			ours = strcmp (argv[i], g_ptr_array_index (moved, j)) == 0;
		}
		if (ours) {
			char *word = argv[i];

			memmove (argv + stop + 1, argv + stop, (i - stop) * sizeof (char *));
			argv[stop] = word;
			stop++;
		}
	}
}

/* On Windows each program splits its own command line. 7-Zip drops every " and
   has no escape for one, and rar's "" isn't the C runtime's \", so the
   archive would be locked with another password (2026112815520031). */
gboolean
arc_password_fits_command (const char  *password,
			   GError     **why)
{
#ifdef G_OS_WIN32
	if (password != NULL && strchr (password, '"') != NULL) {
		g_set_error_literal (why, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
				     _("7-Zip and RAR on Windows can't take a password that has a \" in it."));
		return FALSE;
	}
#else
	(void) password;
	(void) why;
#endif
	return TRUE;
}

/* What a marker in a line can stand for. */
typedef enum {
	WORD_PROGRAM,
	WORD_FORMAT,
	WORD_LEVEL,
	WORD_THREADS,
	WORD_PASSWORD,
	WORD_SPLIT,
	WORD_SOLID,
	WORD_DEDUPE,
	WORD_RECOVERY,
	WORD_LOCK,
	WORD_LINKS,
	WORD_TARGET_ARCHIVE,
	WORD_SOURCE_ITEMS,
	WORD_SOURCE_ARCHIVE,
	WORD_TARGET_FOLDER,
	WORD_TARGET_FOLDER_SEP,
	N_WORDS
} Word;

/* The words each one becomes on this run's line, none where it stands for nothing. */
typedef struct {
	GPtrArray *words[N_WORDS];
} LineWords;

/* warn_if_dropped marks the ones that stand for something the Compress dialog was asked for, so a line edited past one of them can say which control went quiet. */
typedef struct {
	const char *name;
	Word        word;
	gboolean    warn_if_dropped;
} Marker;

static const Marker create_markers[] = {
	{ "PROGRAM",        WORD_PROGRAM,        FALSE },
	{ "FORMAT",         WORD_FORMAT,         TRUE },
	{ "LEVEL",          WORD_LEVEL,          TRUE },
	{ "THREADS",        WORD_THREADS,        FALSE },
	{ "PASSWORD",       WORD_PASSWORD,       TRUE },
	{ "SPLIT",          WORD_SPLIT,          TRUE },
	{ "SOLID",          WORD_SOLID,          TRUE },
	{ "DEDUPE",         WORD_DEDUPE,         TRUE },
	{ "RECOVERY",       WORD_RECOVERY,       TRUE },
	{ "LOCK",           WORD_LOCK,           TRUE },
	{ "LINKS",          WORD_LINKS,          TRUE },
	{ "TARGET_ARCHIVE", WORD_TARGET_ARCHIVE, FALSE },
	{ "SOURCE_ITEMS",   WORD_SOURCE_ITEMS,   FALSE },
	{ NULL,             N_WORDS,             FALSE }
};

/* Dropping {{PASSWORD}} is the one that bites: with no switch at all an encrypted archive waits for a console that isn't there, and the job hangs. */
static const Marker extract_markers[] = {
	{ "PROGRAM",                      WORD_PROGRAM,           FALSE },
	{ "PASSWORD",                     WORD_PASSWORD,          TRUE },
	{ "SOURCE_ARCHIVE",               WORD_SOURCE_ARCHIVE,    FALSE },
	{ "TARGET_FOLDER",                WORD_TARGET_FOLDER,     FALSE },
	{ "TARGET_FOLDER_WITH_SEPARATOR", WORD_TARGET_FOLDER_SEP, FALSE },
	{ NULL,                           N_WORDS,                FALSE }
};

/* Takes the word. */
static void
words_add (LineWords *w,
	   Word       word,
	   char      *taken)
{
	if (w->words[word] == NULL) {
		w->words[word] = g_ptr_array_new_with_free_func (g_free);
	}
	g_ptr_array_add (w->words[word], taken);
}

static void
words_add_copies (LineWords       *w,
		  Word             word,
		  const GPtrArray *from)
{
	guint i;

	for (i = 0; from != NULL && i < from->len; i++) {
		words_add (w, word, g_strdup (g_ptr_array_index (from, i)));
	}
}

static void
words_clear (LineWords *w)
{
	guint i;

	for (i = 0; i < N_WORDS; i++) {
		g_clear_pointer (&w->words[i], g_ptr_array_unref);
	}
}

static gboolean
has_password (const ArcOptions *options)
{
	return options->password != NULL && options->password[0] != '\0';
}

static void
words_for_7z (LineWords        *w,
	      ArcFormat         format,
	      const ArcOptions *options,
	      gboolean          keep_links,
	      gboolean          links_only)
{
	words_add (w, WORD_FORMAT, g_strdup (format == ARC_FORMAT_7Z ? "-t7z" : "-tzip"));
	words_add (w, WORD_LEVEL, g_strdup_printf ("-mx=%d", seven_zip_level (options->level)));

	if (has_password (options)) {
		/* A password on a command line is readable in the process
		   list; there is no other way to hand it to either tool.
		   It is a value rather than part of the line, so it never
		   ends up in the config file. */
		words_add (w, WORD_PASSWORD, g_strconcat ("-p", options->password, NULL));

		if (format == ARC_FORMAT_ZIP) {
			words_add (w, WORD_PASSWORD, g_strdup ("-mem=AES256"));
		} else if (options->encrypt_names) {
			words_add (w, WORD_PASSWORD, g_strdup ("-mhe=on"));
		}
	}
	if (options->split_size > 0 && !links_only) {
		words_add (w, WORD_SPLIT, g_strdup_printf ("-v%llub", (unsigned long long) options->split_size));
	}
	if (format == ARC_FORMAT_7Z) {
		words_add (w, WORD_SOLID, g_strdup (options->solid ? "-ms=on" : "-ms=off"));
	}
	if (keep_links && (arc_backend_caps (format, ARC_BACKEND_7Z) & ARC_CAP_STORE_LINKS)) {
		words_add (w, WORD_LINKS, g_strdup ("-snl"));
	}
}

static void
words_for_rar (LineWords        *w,
	       const ArcOptions *options,
	       gboolean          keep_links,
	       gboolean          links_only)
{
	words_add (w, WORD_LEVEL, g_strdup_printf ("-m%d", rar_level (options->level)));

	if (has_password (options)) {
		words_add (w, WORD_PASSWORD, g_strconcat (options->encrypt_names ? "-hp" : "-p", options->password, NULL));
	}
	if (options->split_size > 0 && !links_only) {
		words_add (w, WORD_SPLIT, g_strdup_printf ("-v%llub", (unsigned long long) options->split_size));
	}
	words_add (w, WORD_SOLID, g_strdup (options->solid ? "-s" : "-s-"));

	if (options->dedupe) {
		words_add (w, WORD_DEDUPE, g_strdup ("-oi"));
	}
	/* Both for the real run. A locked archive can't be added to. */
	if (options->recovery_record && !links_only) {
		words_add (w, WORD_RECOVERY, g_strdup ("-rr3p"));
	}
	if (options->lock && !links_only) {
		words_add (w, WORD_LOCK, g_strdup ("-k"));
	}

	/* -ol keeps links as links. Without it rar follows them, which is
	   what not keeping them means; -ola would keep them too, with the
	   path made absolute, and -ol- would drop them. */
	if (keep_links) {
		words_add (w, WORD_LINKS, g_strdup ("-ol"));
	}
	/* With -r, "sub/name" means every "name" under sub. Only a line
	   edited in the settings still has it, and the last one said is
	   the one rar takes. */
	if (links_only) {
		words_add (w, WORD_LINKS, g_strdup ("-r-"));
	}
}

/* The line from settings with its markers replaced. NULL with why set when it can't be run as written, or was edited past what a compress needs. */
static char **
expand_line (const ArcSettings *settings,
	     const ArcHost     *host,
	     ArcLine            line,
	     LineWords         *w,
	     const Marker      *markers,
	     GError           **why)
{
	static const char * const nothing[] = { NULL };
	const char *name = arc_line_name (line);
	const char *text = settings->lines[line] != NULL ? settings->lines[line] : "";
	ArcCommandToken tokens[N_WORDS + 1] = { { NULL, NULL, FALSE } };
	GError *error = NULL;
	char **argv;
	guint i;

	for (i = 0; markers[i].name != NULL; i++) {
		GPtrArray *words = w->words[markers[i].word];

		if (words != NULL) {
			g_ptr_array_add (words, NULL);
		}
		tokens[i].name = markers[i].name;
		tokens[i].values = words != NULL ? (const char * const *) words->pdata : nothing;
		tokens[i].warn_if_dropped = markers[i].warn_if_dropped;
	}

	argv = arc_command_expand (host, text, tokens, &error);
	if (argv == NULL) {
		g_warning ("The %s command line can't be run as written (%s): %s", name, error->message, text);
		g_set_error (why, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
			     _("The %s command line in the settings can't be run as written: %s"),
			     name, error->message);
		g_clear_error (&error);
		return NULL;
	}
	if (markers == create_markers && !line_keeps_requirements (name, text, tokens, &error)) {
		g_warning ("%s", error->message);
		g_propagate_error (why, error);
		g_strfreev (argv);
		return NULL;
	}

	arc_command_warn_unused (host, line, text, tokens);
	return argv;
}

/* Returns: (transfer full): free with g_strfreev, or NULL with why in error */
char **
arc_build_tool_command (const ArcSettings  *settings,
			const ArcHost      *host,
			ArcBackend          backend,
			ArcFormat           format,
			const ArcOptions   *options,
			const char         *program,
			const char         *archive_path,
			const ArcToolNames *names,
			gboolean            keep_links,
			gboolean            links_only,
			GError            **why)
{
	LineWords w = { { NULL } };
	char **argv;

	g_return_val_if_fail (settings != NULL, NULL);
	g_return_val_if_fail (options != NULL, NULL);
	g_return_val_if_fail (program != NULL, NULL);
	g_return_val_if_fail (archive_path != NULL, NULL);
	g_return_val_if_fail (names != NULL, NULL);

	if (backend != ARC_BACKEND_7Z && backend != ARC_BACKEND_RAR) {
		return NULL;
	}
	if (has_password (options) && !arc_password_fits_command (options->password, why)) {
		return NULL;
	}

	if (backend == ARC_BACKEND_7Z) {
		words_for_7z (&w, format, options, keep_links, links_only);
	} else {
		words_for_rar (&w, options, keep_links, links_only);
	}
	words_add (&w, WORD_THREADS, g_strdup_printf (backend == ARC_BACKEND_7Z ? "-mmt=%d" : "-mt%d", (int) settings->threads));
	/* Left alone, both follow every link, folders too. */
	words_add_copies (&w, WORD_LINKS, names->skips);
	words_add (&w, WORD_PROGRAM, g_strdup (program));
	words_add (&w, WORD_TARGET_ARCHIVE, g_strdup (archive_path));
	words_add_copies (&w, WORD_SOURCE_ITEMS, names->moved);
	words_add_copies (&w, WORD_SOURCE_ITEMS, names->sources);

	argv = expand_line (settings, host, backend == ARC_BACKEND_7Z ? ARC_LINE_CREATE_7Z : ARC_LINE_CREATE_RAR, &w, create_markers, why);
	if (argv != NULL) {
		move_before_stop (argv, names->moved);
		argv = arc_add_run_switches (argv, TRUE);
	}
	words_clear (&w);

	return argv;
}

/* Returns: (transfer full): free with g_strfreev */
char **
arc_build_command (const ArcSettings *settings,
		   const ArcHost     *host,
		   ArcBackend         backend,
		   ArcFormat          format,
		   const ArcOptions  *options,
		   const char        *program,
		   const char        *archive_path,
		   GList             *names,
		   GList             *leave_out)
{
	ArcToolNames words;
	char **argv;

	tool_names_from_lists (&words, backend, names, leave_out);
	argv = arc_build_tool_command (settings, host, backend, format, options, program, archive_path,
				       &words, arc_stores_symlinks (options, format, backend), FALSE, NULL);
	arc_tool_names_clear (&words);
	return argv;
}

/* Returns: (transfer full): free with g_strfreev */
char **
arc_build_links_command (const ArcSettings *settings,
			 const ArcHost     *host,
			 ArcBackend         backend,
			 ArcFormat          format,
			 const ArcOptions  *options,
			 const char        *program,
			 const char        *archive_path,
			 GList             *names)
{
	ArcToolNames words;
	char **argv;

	tool_names_from_lists (&words, backend, names, NULL);
	argv = arc_build_tool_command (settings, host, backend, format, options, program, archive_path,
				       &words, TRUE, TRUE, NULL);
	arc_tool_names_clear (&words);
	return argv;
}

/* Returns: (transfer full): free with g_strfreev */
char **
arc_build_extract_command (const ArcSettings *settings,
			   const ArcHost     *host,
			   ArcBackend         backend,
			   const char        *program,
			   const char        *archive_path,
			   const char        *destination_path,
			   const char        *password,
			   GError           **why)
{
	LineWords w = { { NULL } };
	gboolean seven = backend == ARC_BACKEND_7Z;
	char **argv;

	g_return_val_if_fail (settings != NULL, NULL);
	g_return_val_if_fail (program != NULL, NULL);
	g_return_val_if_fail (archive_path != NULL, NULL);
	g_return_val_if_fail (destination_path != NULL, NULL);

	if (!seven && backend != ARC_BACKEND_RAR) {
		return NULL;
	}

	/* Always answered, never asked: with no password switch at all
	   an encrypted archive stops for one on a console we don't
	   have, and the job would hang instead of failing. */
	if (password != NULL && password[0] != '\0') {
		if (!arc_password_fits_command (password, why)) {
			return NULL;
		}
		words_add (&w, WORD_PASSWORD, g_strconcat ("-p", password, NULL));
	} else {
		words_add (&w, WORD_PASSWORD, g_strdup (seven ? "-p" : "-p-"));
	}
	words_add (&w, WORD_PROGRAM, g_strdup (program));
	words_add (&w, WORD_SOURCE_ARCHIVE, g_strdup (archive_path));
	words_add (&w, WORD_TARGET_FOLDER, g_strdup (destination_path));
	words_add (&w, WORD_TARGET_FOLDER_SEP, g_strconcat (destination_path, G_DIR_SEPARATOR_S, NULL));

	argv = expand_line (settings, host, seven ? ARC_LINE_EXTRACT_7Z : ARC_LINE_EXTRACT_RAR, &w, extract_markers, why);
	if (argv != NULL) {
		argv = arc_add_run_switches (argv, FALSE);
	}
	words_clear (&w);

	return argv;
}

static gboolean
names_skipped (const char *path,
	       gsize       length,
	       GList      *skipped)
{
	GList *l;

	/* 7-Zip ends a folder's name with a slash. */
	if (length > 1 && path[length - 1] == '/') {
		length--;
	}

	for (l = skipped; l != NULL; l = l->next) {
		const char *name = l->data;

		if (strlen (name) == length && strncmp (name, path, length) == 0) {
			return TRUE;
		}
	}

	return FALSE;
}

/* The part of a whole path below base, as it was handed over, or NULL. */
static const char *
name_below (const char *path,
	    const char *base)
{
	gsize length = strlen (base);

	while (length > 0 && G_IS_DIR_SEPARATOR (base[length - 1])) {
		length--;
	}
	if (strncmp (path, base, length) != 0 || path[length] != '/') {
		return NULL;
	}
	path += length + 1;
	return g_str_has_prefix (path, "./") ? path + 2 : path;
}

/* Both tools end on "WARNING: Cannot open 2 files" under Windows. The line doesn't name any file, so all it gives is how many there are. */
static gboolean
open_count (const char *line,
	    guint      *count)
{
	const char *rest;
	char *end;
	guint64 value;

	if (!g_str_has_prefix (line, "WARNING: Cannot open ")) {
		return FALSE;
	}

	rest = line + strlen ("WARNING: Cannot open ");
	if (!g_ascii_isdigit (*rest)) {
		return FALSE;
	}

	value = g_ascii_strtoull (rest, &end, 10);
	if (strcmp (end, " file") != 0 && strcmp (end, " files") != 0) {
		return FALSE;
	}

	*count = (guint) MIN (value, G_MAXUINT);
	return TRUE;
}

gboolean
arc_only_skipped_links (ArcBackend  backend,
			int         exit_status,
			const char *output,
			const char *base,
			GList      *skipped)
{
	char **lines;
	char *above;
	GHashTable *named;	/* the skipped links named, each once */
	gboolean in_list = FALSE;
	gboolean clean = TRUE;
	guint counted = 0;
	guint count;
	gboolean only;
	guint i;

	if (output == NULL || skipped == NULL) {
		return FALSE;
	}
	/* 7-Zip's 1 is any warning at all; rar's 6 is a file it couldn't open. */
	if (!(backend == ARC_BACKEND_7Z && exit_status == 1) &&
	    !(backend == ARC_BACKEND_RAR && exit_status == 6)) {
		return FALSE;
	}

	lines = g_strsplit (output, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		g_strstrip (lines[i]);
#ifdef G_OS_WIN32
		g_strdelimit (lines[i], "\\", '/');
#endif
	}

	above = g_strdup (base != NULL ? base : "");
#ifdef G_OS_WIN32
	g_strdelimit (above, "\\", '/');
#endif

	named = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

	for (i = 0; clean && lines[i] != NULL; i++) {
		const char *line = lines[i];

		if (open_count (line, &count)) {
			counted = MAX (counted, count);
			continue;
		}

		if (backend == ARC_BACKEND_RAR) {
			/* "Cannot open <name>", then the reason on a line of its own. */
			if (g_str_has_prefix (line, "Cannot open ")) {
				const char *name = line + strlen ("Cannot open ");

				/* Said as it was handed over, see arc_rar_name. */
				if (g_str_has_prefix (name, "./@")) {
					name += 2;
				}
				clean = names_skipped (name, strlen (name), skipped);
				/* cppcheck-suppress leakNoVarFunctionCall ; named owns its keys and frees them */
				g_hash_table_add (named, g_strdup (name));
			} else if (g_str_has_prefix (line, "Cannot read contents of ")) {
				const char *name = name_below (line + strlen ("Cannot read contents of "), above);

				clean = name != NULL && names_skipped (name, strlen (name), skipped);
				if (clean) {
					/* cppcheck-suppress leakNoVarFunctionCall ; named owns its keys and frees them */
					g_hash_table_add (named, g_strdup (name));
				}
			} else if (g_str_has_prefix (line, "Cannot ") ||
				   g_str_has_prefix (line, "WARNING") ||
				   g_str_has_prefix (line, "ERROR")) {
				clean = FALSE;
			}
			continue;
		}

		/* 7-Zip lists them again at the end, "<name> : <reason>", under
		   one heading for the scan and another for files it couldn't
		   read while writing. Every one has to be a link we know of. */
		if (g_str_has_suffix (line, "WARNINGS for files and folders:") ||
		    g_str_has_suffix (line, "WARNINGS for files:")) {
			in_list = TRUE;
		} else if (in_list) {
			if (g_str_has_prefix (line, "----")) {
				in_list = FALSE;
			} else if (line[0] != '\0') {
				/* A name can contain " : " itself, so try each one. */
				const char *separator = strstr (line, " : ");

				while (separator != NULL &&
				       !names_skipped (line, (gsize) (separator - line), skipped)) {
					separator = strstr (separator + 1, " : ");
				}
				clean = separator != NULL;
				if (clean) {
					/* cppcheck-suppress leakNoVarFunctionCall ; named owns its keys and frees them */
					g_hash_table_add (named, g_strndup (line, (gsize) (separator - line)));
				}
			}
		} else if (g_str_has_prefix (line, "WARNING")) {
			/* As it happens: "WARNING: <reason>", and the name next. */
			const char *name = lines[i + 1];

			clean = name != NULL && names_skipped (name, strlen (name), skipped);
			if (clean) {
				/* cppcheck-suppress leakNoVarFunctionCall ; named owns its keys and frees them */
				g_hash_table_add (named, g_strdup (name));
			}
			i++;
		} else if (g_str_has_prefix (line, "ERROR")) {
			clean = FALSE;
		}
	}

	only = clean && g_hash_table_size (named) > 0 && counted <= g_hash_table_size (named);

	g_hash_table_destroy (named);
	g_strfreev (lines);
	g_free (above);

	return only;
}

