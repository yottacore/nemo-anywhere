/* nemo-link-edit.c
 *
 * Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License version 2, as published by the
 * Free Software Foundation.
 */

#include <config.h>
#include "nemo-link-edit.h"
#include "nemo-delete-guard.h"
#include "nemo-file-utilities.h"
#include "nemo-link-copy.h"
#include "nemo-lnk.h"

#include <errno.h>
#include <string.h>

#include <glib/gi18n.h>
#include <glib/gstdio.h>

#include <eel/eel-stock-dialogs.h>

#ifdef G_OS_WIN32
#include <windows.h>

/* FILE_ID_INFO and FileIdInfo, which MSYS2's headers hide below their default _WIN32_WINNT of 0x601 (Windows 7). Same layout and value. */
typedef struct {
	ULONGLONG VolumeSerialNumber;
	BYTE FileId[16];
} IdInfo;
#define ID_INFO_CLASS ((FILE_INFO_BY_HANDLE_CLASS) 18)
#endif

static gboolean
check_name (const char *name, GError **error)
{
	if (name == NULL || name[0] == '\0' || strcmp (name, ".") == 0 || strcmp (name, "..") == 0) {
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME,
			     _("\"%s\" can't be used as a name."), name != NULL ? name : "");
		return FALSE;
	}

	return nemo_file_name_check_chars (name, error);
}

#ifdef G_OS_WIN32
/* The file's own id, links not followed. FALSE when it can't be opened. */
static gboolean
file_id (const char *path, IdInfo *id)
{
	gunichar2 *wide = g_utf8_to_utf16 (path, -1, NULL, NULL, NULL);
	HANDLE handle;
	gboolean found = FALSE;

	if (wide == NULL) {
		return FALSE;
	}
	handle = CreateFileW ((LPCWSTR) wide, FILE_READ_ATTRIBUTES,
			      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
			      FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
	g_free (wide);
	if (handle == INVALID_HANDLE_VALUE) {
		return FALSE;
	}

	memset (id, 0, sizeof *id);
	found = GetFileInformationByHandleEx (handle, ID_INFO_CLASS, id, sizeof *id);
	if (!found) {
		/* Older Windows and some file systems have only the 64-bit index. */
		BY_HANDLE_FILE_INFORMATION info;

		found = GetFileInformationByHandle (handle, &info);
		if (found) {
			id->VolumeSerialNumber = info.dwVolumeSerialNumber;
			memcpy (id->FileId, &info.nFileIndexLow, sizeof info.nFileIndexLow);
			memcpy (id->FileId + sizeof info.nFileIndexLow, &info.nFileIndexHigh, sizeof info.nFileIndexHigh);
		}
	}
	CloseHandle (handle);

	/* Some network file systems give every file id 0. */
	if (found) {
		static const BYTE none[16] = { 0 };

		found = memcmp (id->FileId, none, sizeof none) != 0;
	}

	return found;
}

/* The names alone, case ignored one UTF-16 unit at a time as NTFS does, for files that have no id to compare. */
static gboolean
same_name_ignoring_case (const char *a, const char *b)
{
	gunichar2 *wa = g_utf8_to_utf16 (a, -1, NULL, NULL, NULL);
	gunichar2 *wb = g_utf8_to_utf16 (b, -1, NULL, NULL, NULL);
	gboolean same = wa != NULL && wb != NULL &&
			CompareStringOrdinal ((LPCWCH) wa, -1, (LPCWCH) wb, -1, TRUE) == CSTR_EQUAL;

	g_free (wa);
	g_free (wb);
	return same;
}
#endif

/* Whether a and b are one file, links not followed. The files themselves are compared, since no fold of the names matches the file system's: g_utf8_casefold makes "ss" of sharp s (U+00DF), which NTFS keeps apart, and a folder can be case-sensitive. */
static gboolean
same_file (const char *a, const char *b)
{
#ifdef G_OS_WIN32
	IdInfo ia, ib;

	if (file_id (a, &ia) && file_id (b, &ib)) {
		return memcmp (&ia, &ib, sizeof ia) == 0;
	}
	return same_name_ignoring_case (a, b);
#else
	GStatBuf sa, sb;

	return g_lstat (a, &sa) == 0 && g_lstat (b, &sb) == 0 &&
	       sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
#endif
}

#ifndef G_OS_WIN32
/* Whether a and b are one directory entry, under 2 spellings where the
   file system ignores case or normalization. A symlink with a second hard
   link could pass the inode test alone. */
static gboolean
one_entry (const char *a, const char *b)
{
	GStatBuf sa, sb;

	return g_lstat (a, &sa) == 0 && g_lstat (b, &sb) == 0 &&
	       sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino && sa.st_nlink == 1;
}
#endif

static gboolean
is_taken (const char *path)
{
	GStatBuf info;

	return g_lstat (path, &info) == 0;
}

/* Where the item will be once renamed, or NULL with error set when the name
   won't do or is taken by something else. */
static char *
renamed_path (const char *path, const char *new_name, GError **error)
{
	char *dir, *new_path;

	if (!check_name (new_name, error)) {
		return NULL;
	}

	dir = g_path_get_dirname (path);
	new_path = g_build_filename (dir, new_name, NULL);
	g_free (dir);

	if (strcmp (new_path, path) != 0 && is_taken (new_path) && !same_file (new_path, path)) {
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS,
			     _("There is already something named \"%s\" here."), new_name);
		g_free (new_path);
		return NULL;
	}

	return new_path;
}

static gboolean
rename_to (const char *path, const char *new_path, GError **error)
{
	int saved;

	if (strcmp (path, new_path) == 0 || g_rename (path, new_path) == 0) {
		return TRUE;
	}

	saved = errno;
	g_set_error (error, G_IO_ERROR, g_io_error_from_errno (saved),
		     _("Couldn't rename it: %s"), g_strerror (saved));
	return FALSE;
}

/* A name in dir that nothing has, for the new link to be made under
   before it takes the old one's place. A long name is left out of it, since
   a name can't pass 255 bytes. */
static char *
spare_path (const char *dir, const char *name)
{
	for (;;) {
		char *spare_name = g_strdup_printf (".%s.edit-%06x", strlen (name) > 200 ? "link" : name,
						    g_random_int_range (0, 0xffffff));
		char *spare = g_build_filename (dir, spare_name, NULL);

		g_free (spare_name);
		if (!is_taken (spare)) {
			return spare;
		}
		g_free (spare);
	}
}

static gboolean
remove_link (const char *path, GError **error)
{
	GFile *file = g_file_new_for_path (path);
	gboolean ok = nemo_delete_guard_remove_link (file, error);

	g_object_unref (file);
	return ok;
}

gboolean
nemo_link_edit_symlink (const char  *link_path,
                        const char  *new_name,
                        const char  *new_target,
                        GError     **error)
{
	GFile *file;
	NemoLinkKind kind;
	char *dir = NULL, *new_path = NULL, *old_target = NULL, *spare = NULL;
	gboolean ok = FALSE;
#ifndef G_OS_WIN32
	gboolean same_entry;
#endif

	if (new_target == NULL || new_target[0] == '\0') {
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
				     _("A link has to point at something."));
		return FALSE;
	}

	file = g_file_new_for_path (link_path);
	kind = nemo_link_kind (file, NULL);
	if (kind == NEMO_LINK_NONE || !nemo_link_read_target (file, &old_target, NULL)) {
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
			     _("\"%s\" isn't a link any more."), link_path);
		goto out;
	}

	new_path = renamed_path (link_path, new_name, error);
	if (new_path == NULL) {
		goto out;
	}

	if (strcmp (old_target, new_target) == 0) {
		ok = rename_to (link_path, new_path, error);
		goto out;
	}

	dir = g_path_get_dirname (link_path);

#ifdef G_OS_WIN32
	/* Windows keeps file and folder symlinks apart. A new target that is
	   there decides; one that isn't keeps the kind the link had. */
	if (kind != NEMO_LINK_JUNCTION) {
		char *resolved = g_path_is_absolute (new_target)
			? g_strdup (new_target) : g_build_filename (dir, new_target, NULL);

		if (g_file_test (resolved, G_FILE_TEST_IS_DIR)) {
			kind = NEMO_LINK_DIR_SYMLINK;
		} else if (g_file_test (resolved, G_FILE_TEST_EXISTS)) {
			kind = NEMO_LINK_FILE_SYMLINK;
		}
		g_free (resolved);
	}
#endif

#ifndef G_OS_WIN32
	/* Asked before the rename. After it, where the new name is the old link
	   under another spelling, removing the old name would take the new link
	   with it, and a cached lookup of the old spelling can still show the
	   old link. */
	same_entry = strcmp (new_path, link_path) == 0 || one_entry (new_path, link_path);
#endif

	spare = spare_path (dir, new_name);
	if (!nemo_link_create (new_target, spare, dir, kind, error)) {
		goto out;
	}

#ifdef G_OS_WIN32
	/* Nothing takes the place of a folder in one step here, so the old link
	   goes first. If it won't go, the new one is taken back. */
	if (!remove_link (link_path, error)) {
		remove_link (spare, NULL);
		goto out;
	}
	if (g_rename (spare, new_path) != 0) {
		int saved = errno;
		char *spare_name = g_path_get_basename (spare);

		g_set_error (error, G_IO_ERROR, g_io_error_from_errno (saved),
			     _("The new link was left as \"%s\": %s"), spare_name, g_strerror (saved));
		g_free (spare_name);
		goto out;
	}
#else
	/* A rename over a symlink replaces the link, so under the same name the
	   old one is never missing. */
	if (g_rename (spare, new_path) != 0) {
		int saved = errno;

		remove_link (spare, NULL);
		g_set_error (error, G_IO_ERROR, g_io_error_from_errno (saved),
			     _("Couldn't put the new link in place: %s"), g_strerror (saved));
		goto out;
	}
	if (!same_entry && !remove_link (link_path, error)) {
		goto out;
	}
#endif
	ok = TRUE;

 out:
	g_object_unref (file);
	g_free (dir);
	g_free (new_path);
	g_free (old_target);
	g_free (spare);

	return ok;
}

gboolean
nemo_link_edit_is_shortcut (GFile *link)
{
	const char *path = g_file_peek_path (link);
	char *name;
	gboolean yes;

	if (path == NULL || nemo_link_kind (link, NULL) != NEMO_LINK_NONE) {
		return FALSE;
	}
	name = g_path_get_basename (path);
	yes = nemo_lnk_has_extension (name);
	g_free (name);

	return yes;
}

gboolean
nemo_link_edit_shortcut (const char  *lnk_path,
                         const char  *new_name,
                         gboolean     set_paths,
                         const char  *absolute,
                         const char  *relative,
                         const char  *portable,
                         GError     **error)
{
	GFile *file;
	char *old_name, *full_name, *new_path;
	const char *extension = ".lnk";
	gboolean ok;

	/* Written through a symlink, the save would replace the symlink with a
	   copy of what it points at. */
	file = g_file_new_for_path (lnk_path);
	ok = nemo_link_kind (file, NULL) == NEMO_LINK_NONE;
	g_object_unref (file);
	if (!ok) {
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
			     _("\"%s\" is a symlink or junction, not a shortcut."), lnk_path);
		return FALSE;
	}

	/* The dialog shows the name without its extension, so it goes back on as the old name had it: Doc.LNK stays Doc.LNK. */
	old_name = g_path_get_basename (lnk_path);
	if (nemo_lnk_has_extension (old_name)) {
		extension = old_name + strlen (old_name) - 4;
	}
	full_name = new_name != NULL && new_name[0] != '\0' && !nemo_lnk_has_extension (new_name)
		? g_strconcat (new_name, extension, NULL) : g_strdup (new_name);
	g_free (old_name);
	new_path = renamed_path (lnk_path, full_name, error);
	g_free (full_name);
	if (new_path == NULL) {
		return FALSE;
	}

	ok = (!set_paths || nemo_lnk_set_paths (lnk_path, absolute, relative, portable, error)) &&
	     rename_to (lnk_path, new_path, error);
	g_free (new_path);

	return ok;
}

/* The shortcut's full path to its target, local if it has one. */
static char *
lnk_absolute (const NemoLnk *lnk)
{
	if (lnk->local_path != NULL) {
		return g_strdup (lnk->local_path);
	}
	if (lnk->net_share != NULL) {
		if (lnk->net_path == NULL || lnk->net_path[0] == '\0') {
			return g_strdup (lnk->net_share);
		}
		return g_strconcat (lnk->net_share, "\\", lnk->net_path, NULL);
	}

	return g_strdup ("");
}

static GtkWidget *
add_field (GtkGrid *grid, int row, const char *label_text, const char *value, const char *tip)
{
	GtkWidget *label = gtk_label_new_with_mnemonic (label_text);
	GtkWidget *entry = gtk_entry_new ();

	gtk_widget_set_halign (label, GTK_ALIGN_END);
	gtk_label_set_mnemonic_widget (GTK_LABEL (label), entry);
	gtk_entry_set_text (GTK_ENTRY (entry), value != NULL ? value : "");
	gtk_entry_set_width_chars (GTK_ENTRY (entry), 48);
	gtk_entry_set_activates_default (GTK_ENTRY (entry), TRUE);
	gtk_widget_set_hexpand (entry, TRUE);
	if (tip != NULL) {
		gtk_widget_set_tooltip_text (label, tip);
		gtk_widget_set_tooltip_text (entry, tip);
	}

	gtk_grid_attach (grid, label, 0, row, 1, 1);
	gtk_grid_attach (grid, entry, 1, row, 1, 1);

	return entry;
}

static const char *
entry_text (GtkWidget *entry)
{
	return gtk_entry_get_text (GTK_ENTRY (entry));
}

/* What the dialog shows for a link or a shortcut, as it was, and the entries it's changed in. */
typedef struct {
	char      *path;
	gboolean   is_lnk;
	char      *shown_name;
	char      *target;	/* a link's */
	NemoLnk    lnk;		/* the rest are a shortcut's */
	char      *absolute;
	GtkWidget *name_entry;
	GtkWidget *target_entry;
	GtkWidget *absolute_entry;
	GtkWidget *relative_entry;
	GtkWidget *portable_entry;
} LinkFields;

static void
clear_link_fields (LinkFields *fields)
{
	g_free (fields->shown_name);
	nemo_lnk_clear (&fields->lnk);
	g_free (fields->absolute);
	g_free (fields->target);
	g_free (fields->path);
}

/* fields starts zeroed, and is cleared by the caller either way.
   Returns: (transfer full) (nullable): what to say when it can't be read, free with g_free. NULL when it was */
static char *
read_link_fields (GFile *link, LinkFields *fields)
{
	char *name, *text = NULL;

	fields->path = g_file_get_path (link);
	if (fields->path == NULL) {
		return g_strdup (_("Only a link in a local folder can be edited."));
	}
	name = g_path_get_basename (fields->path);
	fields->is_lnk = nemo_link_edit_is_shortcut (link);

	if (fields->is_lnk) {
		if (nemo_lnk_read (fields->path, &fields->lnk)) {
			/* Shown the way the shell shows it, without the extension. */
			fields->shown_name = g_strndup (name, strlen (name) - 4);
			fields->absolute = lnk_absolute (&fields->lnk);
		} else {
			text = g_strdup_printf (_("\"%s\" isn't a shortcut that can be read."), name);
		}
	} else if (nemo_link_kind (link, NULL) != NEMO_LINK_NONE &&
		   nemo_link_read_target (link, &fields->target, NULL)) {
		fields->shown_name = g_strdup (name);
	} else {
		text = g_strdup_printf (_("\"%s\" isn't a symlink or junction."), name);
	}
	g_free (name);

	return text;
}

static GtkWidget *
build_edit_dialog (GtkWindow *parent, LinkFields *fields)
{
	GtkWidget *dialog, *grid;
	int row = 0;

	dialog = gtk_dialog_new_with_buttons (_("Edit link"), parent,
					      GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					      _("_Cancel"), GTK_RESPONSE_CANCEL,
					      _("_Save"), GTK_RESPONSE_OK,
					      NULL);
	gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
	gtk_window_set_resizable (GTK_WINDOW (dialog), TRUE);

	grid = gtk_grid_new ();
	gtk_grid_set_row_spacing (GTK_GRID (grid), 6);
	gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
	gtk_container_set_border_width (GTK_CONTAINER (grid), 12);
	gtk_box_pack_start (GTK_BOX (gtk_dialog_get_content_area (GTK_DIALOG (dialog))), grid, TRUE, TRUE, 0);

	fields->name_entry = add_field (GTK_GRID (grid), row++, _("_Name:"), fields->shown_name, NULL);
	if (fields->is_lnk) {
		GtkWidget *note = gtk_label_new (_("An empty path is left out. At least one is needed."));

		fields->absolute_entry = add_field (GTK_GRID (grid), row++, _("_Absolute path:"), fields->absolute,
						    _("The full path, such as C:\\Users\\me\\file.txt, or a share path, "
						      "such as \\\\server\\share\\file.txt."));
		fields->relative_entry = add_field (GTK_GRID (grid), row++, _("_Relative path:"), fields->lnk.relative_path,
						    _("The way from the folder the shortcut is in, such as ..\\docs\\file.txt."));
		fields->portable_entry = add_field (GTK_GRID (grid), row++, _("_Portable path:"), fields->lnk.env_path,
						    _("A path with environment variables in it, such as "
						      "%USERPROFILE%\\Documents\\file.txt. Windows follows this one "
						      "from a shortcut made anywhere."));

		gtk_widget_set_halign (note, GTK_ALIGN_START);
		gtk_style_context_add_class (gtk_widget_get_style_context (note), "dim-label");
		gtk_grid_attach (GTK_GRID (grid), note, 1, row, 1, 1);
	} else {
		fields->target_entry = add_field (GTK_GRID (grid), row, _("_Points to:"), fields->target,
						  _("A relative path is followed from the folder the link is in."));
	}
	gtk_widget_show_all (grid);

	return dialog;
}

static gboolean
is_changed (GtkWidget *entry, const char *was)
{
	return strcmp (entry_text (entry), was != NULL ? was : "") != 0;
}

static gboolean
save_edit (const LinkFields *fields, GError **error)
{
	if (fields->is_lnk) {
		gboolean changed = is_changed (fields->absolute_entry, fields->absolute) ||
				   is_changed (fields->relative_entry, fields->lnk.relative_path) ||
				   is_changed (fields->portable_entry, fields->lnk.env_path);

		return nemo_link_edit_shortcut (fields->path, entry_text (fields->name_entry), changed,
						entry_text (fields->absolute_entry),
						entry_text (fields->relative_entry),
						entry_text (fields->portable_entry), error);
	}

	return nemo_link_edit_symlink (fields->path, entry_text (fields->name_entry),
				       entry_text (fields->target_entry), error);
}

static void
show_save_error (GtkWidget *dialog, const GError *error)
{
	GtkWidget *message = gtk_message_dialog_new (GTK_WINDOW (dialog), GTK_DIALOG_MODAL,
						     GTK_MESSAGE_ERROR, GTK_BUTTONS_OK, "%s",
						     _("The link couldn't be changed"));

	gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (message), "%s", error->message);
	eel_dialog_set_default (GTK_DIALOG (message), GTK_RESPONSE_OK);
	gtk_dialog_run (GTK_DIALOG (message));
	gtk_widget_destroy (message);
}

void
nemo_link_edit_ask (GtkWindow *parent,
                    GFile     *link)
{
	LinkFields fields = { 0 };
	char *problem = read_link_fields (link, &fields);
	GtkWidget *dialog;

	if (problem != NULL) {
		eel_show_error_dialog (_("This link can't be edited"), problem, parent);
		g_free (problem);
		clear_link_fields (&fields);
		return;
	}

	dialog = build_edit_dialog (parent, &fields);

	/* It stays up after a save that failed, so a typo can be fixed rather than typed again. */
	while (gtk_dialog_run (GTK_DIALOG (dialog)) == GTK_RESPONSE_OK) {
		GError *error = NULL;

		if (save_edit (&fields, &error)) {
			break;
		}
		show_save_error (dialog, error);
		g_error_free (error);
	}

	gtk_widget_destroy (dialog);
	clear_link_fields (&fields);
}
