/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-file-utilities.h - interface for file manipulation routines.

   Copyright (C) 1999, 2000, 2001 Eazel, Inc.

   The Gnome Library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Library General Public License as
   published by the Free Software Foundation; either version 2 of the
   License, or (at your option) any later version.

   The Gnome Library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Library General Public License for more details.

   You should have received a copy of the GNU Library General Public
   License along with the Gnome Library; see the file COPYING.LIB.  If not,
   write to the Free Software Foundation, Inc., 51 Franklin Street - Suite 500,
   Boston, MA 02110-1335, USA.

   Authors: John Sullivan <sullivan@eazel.com>
*/

#ifndef NEMO_FILE_UTILITIES_H
#define NEMO_FILE_UTILITIES_H

#include <gio/gio.h>
#include <gtk/gtk.h>

/* Used in view classes to mark pinned and favorite files */
#define UNAVAILABLE_TEXT_WEIGHT PANGO_WEIGHT_LIGHT
#define NORMAL_TEXT_WEIGHT PANGO_WEIGHT_NORMAL
#define PINNED_TEXT_WEIGHT PANGO_WEIGHT_BOLD

#define DEFAULT_NEMO_DIRECTORY_MODE (0755)
#define DEFAULT_DESKTOP_DIRECTORY_MODE (0755)

/* The per-user dir our config dir is in - roaming AppData on Windows,
 * Application Support on macOS, XDG elsewhere. Not freed by the caller. */
const char *nemo_get_user_config_root            (void);

/* The per-user dir our cache dir is in - local AppData on Windows,
 * ~/Library/Caches on macOS, XDG elsewhere. Not freed by the caller. */
const char *nemo_get_user_cache_root             (void);

/* A program by name, never from the current folder on Windows. See arc_find_program. Freed by the caller. */
char *   nemo_find_program                       (const char *name);

/* <cache root>/nemo-anywhere, created if it isn't there. Freed by the caller,
 * and NULL if the dir couldn't be made. */
char *   nemo_get_user_cache_directory           (void);

/* The file cache's database in that dir. Its journal files start with the same name. */
#define NEMO_CACHE_DB_FILE_NAME "files.db"

/* Folders under <user data dir>/nemo-anywhere. On Windows that is also where older builds kept settings, and the settings move leaves only these behind, so every one goes through nemo_get_user_data_subdir. Freed by the caller. */
#define NEMO_USER_DATA_ACTIONS        "actions"
#define NEMO_USER_DATA_SCRIPTS        "scripts"
#define NEMO_USER_DATA_SEARCH_HELPERS "search-helpers"
char *   nemo_get_user_data_subdir               (const char *name);

/* The one-time move of an old config folder into the new one. */
void     nemo_move_old_config_dir_for_test       (const char *legacy,
                                                  const char *user_directory);

/* These functions all return something something that needs to be
 * freed with g_free, isn't NULL, and is guaranteed to exist.
 */
char *   nemo_get_xdg_dir                        (const char *type);
char *   nemo_get_user_directory                 (void);
char *   nemo_get_home_directory_uri             (void);
gboolean nemo_is_desktop_directory_file          (GFile *dir,
						      const char *filename);
gboolean nemo_is_root_directory                  (GFile *dir);
gboolean nemo_is_desktop_directory               (GFile *dir);
gboolean nemo_is_home_directory                  (GFile *dir);
gboolean nemo_is_home_directory_file             (GFile *dir,
						      const char *filename);
gboolean nemo_is_in_system_dir                   (GFile *location);
/* TRUE when uri is root itself or lies under it. A bare prefix isn't enough:
   ".../ab" isn't under ".../a". A root that already ends in '/' (file:///)
   matches by prefix alone. */
gboolean nemo_uri_is_at_or_under                 (const char *uri,
						      const char *root);
char *   nemo_get_gmc_desktop_directory          (void);

gboolean nemo_should_use_templates_directory     (void);
char *   nemo_get_templates_directory            (void);
void     nemo_ensure_valid_templates_directory   (void);
char *   nemo_get_templates_directory_uri        (void);

char *   nemo_get_searches_directory             (void);

char *	 nemo_compute_title_for_location	     (GFile *file);
char *	 nemo_compute_window_title		     (const char *location_title);
char *   nemo_compute_search_title_for_location (GFile *location);
void     nemo_note_process_start                 (void);
gint64   nemo_get_uptime_seconds                 (void);
char *   nemo_format_uptime                      (gint64 seconds);
/* Never NULL, freed by the caller, and not made here: a lookup that made the folder left a Desktop in every home a window opened in. */
char *   nemo_get_desktop_directory              (void);
GFile *  nemo_get_desktop_location               (void);
char *   nemo_get_desktop_directory_uri          (void);
/* For when the user sends something there. */
void     nemo_ensure_desktop_directory           (void);

/* Locate a file in either the uers directory or the datadir. */
/* Installed data, translations and helper binaries, resolved against the
   running executable so a relocated prefix (and every Windows layout) works.
   Never NULL; owned by nemo. */
const char * nemo_get_data_dir                   (void);
const char * nemo_get_locale_dir                 (void);
const char * nemo_get_bin_dir                    (void);
/* g_get_system_data_dirs without repeated entries. Owned by nemo. */
const char * const * nemo_get_system_data_dirs   (void);
/* The running executable itself. NULL when the platform gives no answer. */
char *       nemo_get_exe_path                   (void);
#ifndef G_OS_WIN32
/* pkexec's argv to start @exe as root on @folder, shown on @display. @policy_dir is where polkit's actions are, NULL for the system's. NULL when it can't be done. */
char **      nemo_open_as_root_argv              (const char *exe,
                                                  const char *folder,
                                                  const char *display,
                                                  const char *policy_dir);
#endif
/* Point the runtime at our own prefix. Must be the first thing main does. */
void         nemo_setup_runtime_environment      (void);
/* Sets @var for this process only. A program of the user's, or a new copy of
 * ours, starts with what was there before. */
void         nemo_setenv_own                     (const char *var,
                                                  const char *value,
                                                  gboolean    overwrite);
/* This process's environment with every nemo_setenv_own undone, for a program
 * of the user's or a new copy of ours.
 * Returns: (transfer full): free with g_strfreev */
char       **nemo_get_user_environ               (void);
/* The same for a program started through @context. */
void         nemo_launch_context_use_user_environ (GAppLaunchContext *context);
#ifndef G_OS_WIN32
/* g_spawn_async with nemo_get_user_environ, for a program of the user's.
 * G_SPAWN_SEARCH_PATH searches the user's PATH. */
gboolean     nemo_spawn_for_user                 (const char  *workdir,
                                                  char       **argv,
                                                  GSpawnFlags  flags,
                                                  GPid        *child_pid,
                                                  GError     **error);
#endif
/* Undoes nemo_setenv_own in this process for a moment, for a call that starts
 * a program and takes no environment. Hand the result back to
 * nemo_restore_own_environ, which frees it.
 * Returns: (transfer full): free with nemo_restore_own_environ */
char       **nemo_swap_in_user_environ           (void);
void         nemo_restore_own_environ            (char **saved);

char *   nemo_get_data_file_path                 (const char *partial_path);

gboolean nemo_is_file_roller_installed           (void);

/* Inhibit/Uninhibit GNOME Power Manager */
int    nemo_inhibit_power_manager                (const char *message) G_GNUC_WARN_UNUSED_RESULT;
void     nemo_uninhibit_power_manager            (int cookie);

/* Return an allocated file name that is guranteed to be unique, but
 * tries to make the name readable to users.
 * This isn't race-free, so don't use for security-related things
 */
char *   nemo_ensure_unique_file_name            (const char *directory_uri,
						      const char *base_name,
			                              const char *extension);
char *   nemo_unique_temporary_file_name         (void);

GFile *  nemo_find_existing_uri_in_hierarchy     (GFile *location);

GFile *
nemo_find_file_insensitive (GFile *parent, const gchar *name);

char * nemo_get_accel_map_file (void);
char * nemo_get_legacy_accel_map_file (void);

char * nemo_get_scripts_directory_path (void);

GHashTable * nemo_trashed_files_get_original_directories (GList *files,
							      GList **unhandled_files);
void nemo_restore_files_from_trash (GList *files,
					GtkWindow *parent_window);

typedef void (*NemoMountGetContent) (const char **content, gpointer user_data);

char ** nemo_get_cached_x_content_types_for_mount (GMount *mount);
void nemo_get_x_content_types_for_mount_async (GMount *mount,
						   NemoMountGetContent callback,
						   GCancellable *cancellable,
						   gpointer user_data);

gchar *nemo_get_mount_icon_name (GMount *mount);

/* g_volume_monitor_get_mounts, except on Windows, where GLib's list asks the
   shell about every drive letter and so waits on any mapped to a share that
   isn't answering (nemo-drives-win32.h). Every list of mounts goes through
   here.
   Returns: (transfer full): free with g_list_free_full and g_object_unref */
GList *nemo_get_mounts (GVolumeMonitor *monitor);
gchar *nemo_get_volume_icon_name (GVolume *volume);
gchar *nemo_get_drive_icon_name (GDrive *drive);

gchar *nemo_get_best_guess_file_mimetype (const gchar *filename,
                                          GFileInfo   *info,
                                          goffset      size);

gboolean nemo_treating_root_as_normal (void);
gboolean nemo_user_is_root (void);

GMount *nemo_get_mount_for_location_safe (GFile *location);
gboolean nemo_location_is_network_safe (GFile *location);
gboolean nemo_path_is_network_safe (const gchar *path);

/* A drive root such as "C:\". Every part of the UI that names a location asks here, so
   the sidebar, the breadcrumb and the title agree. Always FALSE/NULL off win32. */
gboolean nemo_location_is_drive_root (GFile *location);
gchar *nemo_get_drive_root_name (GFile *location);
gchar *nemo_build_path_list_text (GList *locations, gchar separator);

gchar *nemo_filename_get_extension (const gchar *name);

/* Shorter and shorter spellings of a path for a crowded tab row, longest first.
   home is spelled with the same separator, or NULL for no ~. */
gchar **nemo_path_forms (const gchar *path, gchar separator, const gchar *home);

/* What nemo_path_forms should be given as home here: the home folder, or NULL
   on Windows, where no shell prints a ~ and the drive matters. */
const gchar *nemo_path_display_home (void);

/* Which form fits avail pixels, given one width per form, longest first. */
guint nemo_path_form_for_width (const gint *widths, guint count, gint avail);

/* Which of each tab's forms to show so the row fits in avail pixels. widths[i]
   has the pixel width of each of tab i's forms, longest first. Tab active is
   the one in front and isn't capped at max_px. */
void nemo_path_forms_fit (guint count, const gint *const *widths, const guint *form_counts,
                          guint active, gint min_px, gint max_px, gint avail, guint *chosen);

/* The path a tab shows when the full-path preference is on, or NULL when
   it is off or the location has no local path. */
gchar *nemo_compute_title_path_for_location (GFile *location);

/* Which separator paths are shown with. Windows takes either, so it is the
   user's choice there; elsewhere there is only one and these do nothing. */
void     nemo_path_init_display_separator (void);
gchar    nemo_path_get_display_separator (void);
gchar    nemo_path_get_other_separator (void);
void     nemo_path_apply_separator (gchar *path, gchar separator);
void     nemo_path_apply_display_separator (gchar *path);
gchar   *nemo_location_get_display_name (GFile *location);
gboolean nemo_path_input_is_allowed (const gchar *text);

/* What Windows refuses in a name, besides control characters. FAT takes the
   same set on any platform. */
#define NEMO_WINDOWS_NAME_BAD_CHARS "/:*?\"<>\\|"

/* The first character of a typed name that a file name can't have here, or
   NULL: "/" on POSIX, the set above and control characters on Windows. GLib
   on Windows turns most of these into a plain I/O error, so a name is checked
   before it goes to disk. On Windows the message and the check also refuse a
   device name such as "CON" or "nul.txt", and a name ending in a dot or a
   space. The message says why, and is NULL for a good name; free it with
   g_free. */
const gchar *nemo_file_name_find_bad_char (const gchar *name);
gchar       *nemo_file_name_bad_char_message (const gchar *name);
gboolean     nemo_file_name_check_chars (const gchar *name, GError **error);
/* The same for a name typed for one file in a known folder, as in a conflict dialog, where "." and ".." would name the folder or its parent instead. */
gchar       *nemo_file_name_typed_message (const gchar *name);
/* How long the Windows device name at the start of name is, 0 for none. The
   same on every platform. */
gsize        nemo_file_name_windows_device (const gchar *name);
/* For a name made from text no one typed as a name, such as a page title:
   each of those characters becomes "_", and on Windows so does each trailing
   dot or space, and a device name gets "_" in front.
   Returns: (transfer full): free with g_free */
gchar       *nemo_file_name_make_valid (const gchar *name);
/* A copy's name after the drive it goes to refused it, by the filesystem type
   GIO gave for the drive. On FAT, exFAT, NTFS, and a fuse mount, each character
   Windows refuses becomes "_" and trailing spaces go. TRUE if it changed. */
gboolean     nemo_file_name_make_valid_for_fs (char *filename, const char *dest_fs_type);

/* A line to put under a name entry, saying why the name won't do, from nemo_file_name_typed_message. Hidden while the name is fine. update returns whether the name is good. */
GtkWidget *nemo_name_hint_new (void);
gboolean   nemo_name_hint_update (GtkWidget *hint, const gchar *name);

/* A new folder named with separators in it makes each folder of the path,
   nested. "/" counts everywhere and "\\" on Windows too, since neither can be
   in a name there. On Windows "/" counts only while typed locations take it.
   With that off, has_separator returns FALSE for a name with "/" in it, so the
   plain rename refuses it. The split drops trailing separators and refuses a
   leading one, an empty part, a "/" that isn't a separator, any other character
   a name can't have, "." and "..". NULL with error set on a refusal.
   Returns: (transfer full): free with g_strfreev */
gboolean nemo_new_folder_name_has_separator (const gchar *text);
gchar  **nemo_new_folder_path_split (const gchar *text, GError **error);

/* What a rename selects before anything is typed, in characters: the whole
   name when whole is TRUE or rename-selects-whole-name is on, otherwise the
   name without its extension. An end of -1 is the end of the name. */
void     nemo_rename_region (const char *name,
                             gboolean    whole,
                             int        *start_offset,
                             int        *end_offset);

/* Whether rename-selects-whole-name counts under the selection model in
   force. Under Nemo Anywhere it doesn't: F2 and Shift+F2 are fixed. */
gboolean nemo_rename_setting_applies (void);

/* The whole argument nemo_rename_region gets from F2 (shifted FALSE) or
   Shift+F2. Shift+F2 asks for the whole name, unless rename-swap-keys trades
   the 2 keys, which it does under Nemo Anywhere only. A folder is whole
   either way, and other ways to start a rename aren't affected. */
gboolean nemo_rename_key_takes_whole (gboolean shifted);

/* Browsing inside an archive needs the gvfs archive backend. Asked once at
   startup, so the menu item is either there for the whole run or never. */
void     nemo_archive_mount_init (void);
gboolean nemo_archive_mount_supported (void);
GFile   *nemo_archive_mount_location (GFile *archive);

/* GIO's content type is a file extension on Windows and a UTI on macOS, so
   one never equals a MIME type there without converting it first. */
#if defined (G_OS_WIN32) || defined (__APPLE__)
#define NEMO_CONTENT_TYPE_NOT_MIME 1
#endif

/* g_content_type_is_a, but also right on Windows and macOS for a mime pattern
   such as "image/" plus a star, and for the types
   nemo_content_type_get_mime_type knows when nothing has registered them, such
   as a .desktop link file.
   Safe from any thread. */
gboolean nemo_content_type_is_a (const char *content_type, const char *mime_type);

/* g_content_type_equals, with the same mapping as above. NULL is equal to
   nothing.
   Safe from any thread. */
gboolean nemo_content_type_equals (const char *content_type, const char *mime_type);

/* The MIME type of a content type, which on Windows is a file extension and
   on macOS a UTI. The formats a search converter or a thumbnailer is installed for
   are known there even when nothing installed has registered them.
   Safe from any thread.
   Returns: (transfer full): free with g_free */
char *nemo_content_type_get_mime_type (const char *content_type);

/* TRUE when Windows runs a file by this name as a program: its extension is on
   @pathext, a PATHEXT list, in any case. NULL means cmd's own list when
   PATHEXT is unset. */
gboolean nemo_name_is_on_pathext (const char *name, const char *pathext);

/* Whether @file's filesystem is mounted read-only. @fs_info is from
   g_file_query_filesystem_info with filesystem::readonly asked for, and may be
   NULL. Read this rather than the attribute: on macOS GLib gives every local
   path the flags of the sealed system volume at /.
   May block, so call it from a job thread. */
gboolean nemo_filesystem_is_read_only (GFile *file, GFileInfo *fs_info);

/* A lock our own windows take around one read, merge and write of a file each of them saves whole, so 2 saves never both start from the same copy. @path is the lock file, made when missing and never removed. Waits up to about 2 seconds, then gives up and returns NULL, since a save that goes ahead unlocked is better than a window that hangs. Other programs don't take it.
   Safe from any thread. */
typedef struct _NemoFileLock NemoFileLock;
NemoFileLock *nemo_file_lock_take (const char *path);
void nemo_file_lock_drop (NemoFileLock *lock);
#endif /* NEMO_FILE_UTILITIES_H */
