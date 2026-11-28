/* -*- Mode: C; indent-tabs-mode: f; c-basic-offset: 4; tab-width: 4 -*- */

/* nemo-global-preferences.h - Nemo specific preference keys and
                                   functions.

   Copyright (C) 1999, 2000, 2001 Eazel, Inc.

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU Library General Public License as
   published by the Free Software Foundation; either version 2 of the
   License, or (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Library General Public License for more details.

   You should have received a copy of the GNU Library General Public
   License along with this program; see the file COPYING.LIB.  If not,
   write to the Free Software Foundation, Inc., 51 Franklin Street - Suite 500,
   Boston, MA 02110-1335, USA.

   Authors: Ramiro Estrugo <ramiro@eazel.com>
*/

#ifndef NEMO_GLOBAL_PREFERENCES_H
#define NEMO_GLOBAL_PREFERENCES_H

#include <gio/gio.h>

#include <libnemo-private/nemo-config.h>
#include <libnemo-private/nemo-desktop-settings.h>

G_BEGIN_DECLS

/* Machine-wide, not per-feature: how much of this computer a job may use. */
#define NEMO_PERFORMANCE_GROUP			"performance"
#define NEMO_PREFERENCES_CPU_PERCENT	"cpu-percent"
#define NEMO_PREFERENCES_CLONE_MIN_KIB	"clone-min-kib"

/* Developer scaffolding, off for everyone else. */
#define NEMO_DEBUG_GROUP						"debug"
#define NEMO_PREFERENCES_TESTGUARD_ALL_DELETES	"testguard-all-deletes"

/* The file cache and when it is cleaned up. */
#define NEMO_FILE_CACHE_GROUP				"file-cache"
#define NEMO_FILE_CACHE_MAX_SIZE_GIB			"max-size-gib"
#define NEMO_FILE_CACHE_MEMORY_GIB			"memory-gib"
#define NEMO_FILE_CACHE_MAX_AGE_DAYS			"max-age-days"
#define NEMO_FILE_CACHE_DROP_MISSING			"drop-missing"
#define NEMO_FILE_CACHE_CHECKSUM_FULL_READS		"checksum-full-reads"
#define NEMO_FILE_CACHE_SAVE_CHECKSUM			"save-checksum"
#define NEMO_FILE_CACHE_SAVE_CHECKSUM_EXTERNAL		"save-checksum-external"
#define NEMO_FILE_CACHE_PRUNE_MIN_HOURS			"prune-min-hours"
#define NEMO_FILE_CACHE_PRUNE_MAX_HOURS			"prune-max-hours"
#define NEMO_FILE_CACHE_PRUNE_IDLE_MINUTES		"prune-idle-minutes"

/* Windows */
#define NEMO_PREFERENCES_WINDOW_PER_PROCESS	"window-per-process"

/* Drag and drop options */
#define NEMO_PREFERENCES_CONFIRM_DRAG_MOVE	"confirm-drag-move"
#define NEMO_PREFERENCES_CONFIRM_DRAG_COPY	"confirm-drag-copy"

/* Trash options */
#define NEMO_PREFERENCES_CONFIRM_MOVE_TO_TRASH	"confirm-move-to-trash"
#define NEMO_PREFERENCES_CONFIRM_TRASH			"confirm-trash"
#define NEMO_PREFERENCES_CONFIRM_MANY_ITEMS		"confirm-many-items"
#define NEMO_PREFERENCES_ENABLE_DELETE			"enable-delete"
#define NEMO_PREFERENCES_SWAP_TRASH_DELETE      "swap-trash-delete"

/* Desktop options */
#define NEMO_PREFERENCES_DESKTOP_IS_HOME_DIR                "desktop-is-home-dir"

/* Display  */
/* Appearance: light/dark mode plus the chosen widget and icon themes. */
#define NEMO_PREFERENCES_APPEARANCE_MODE		"mode"
#define NEMO_PREFERENCES_APPEARANCE_GTK_THEME	"gtk-theme"
#define NEMO_PREFERENCES_APPEARANCE_ICON_THEME	"icon-theme"

#define NEMO_PREFERENCES_SHOW_HIDDEN_FILES			"show-hidden-files"
#define NEMO_PREFERENCES_SHOW_SHORTCUT_EXTENSION		"show-shortcut-extension"
#define NEMO_PREFERENCES_SHOW_ADVANCED_PERMISSIONS		"show-advanced-permissions"
#define NEMO_PREFERENCES_DATE_FORMAT            "date-format"

/* Windows only. These live in the "windows" group, and the preferences
   dialog shows them on a page of their own. */
#define NEMO_PREFERENCES_PATH_SEPARATOR			"path-separator"
#define NEMO_PREFERENCES_ALLOW_SLASH_INPUT		"allow-slash-input"
#define NEMO_PREFERENCES_SHOW_DOT_FILES			"show-dot-files"
#define NEMO_PREFERENCES_USE_SEARCH_INDEX		"use-search-index"

/* Mouse */
#define NEMO_PREFERENCES_MOUSE_USE_EXTRA_BUTTONS		"mouse-use-extra-buttons"
#define NEMO_PREFERENCES_MOUSE_FORWARD_BUTTON		"mouse-forward-button"
#define NEMO_PREFERENCES_MOUSE_BACK_BUTTON			"mouse-back-button"

typedef enum
{
	NEMO_DATE_FORMAT_LOCALE,
	NEMO_DATE_FORMAT_ISO,
	NEMO_DATE_FORMAT_INFORMAL
} NemoDateFormat;

typedef enum
{
	NEMO_NEW_TAB_POSITION_AFTER_CURRENT_TAB,
	NEMO_NEW_TAB_POSITION_END,
} NemoNewTabPosition;

/* Single/Double click preference  */
#define NEMO_PREFERENCES_CLICK_POLICY			"click-policy"

/* What a rename starts out with selected: the whole name, or just the part
 * before the extension */
#define NEMO_PREFERENCES_RENAME_SELECTS_WHOLE_NAME "rename-selects-whole-name"

/* Under Nemo Anywhere, F2 takes the whole name and Shift+F2 leaves the
 * extension out, rather than the other way round */
#define NEMO_PREFERENCES_RENAME_SWAP_KEYS "rename-swap-keys"

/* Quick renames with two single clicks and pause in-between*/
#define NEMO_PREFERENCES_CLICK_TO_RENAME "quick-renames-with-pause-in-between"

/* Activating executable text files */
#define NEMO_PREFERENCES_EXECUTABLE_TEXT_ACTIVATION		"executable-text-activation"

/* Image viewers to pass nemo view sort order to */
#define NEMO_PREFERENCES_IMAGE_VIEWERS_WITH_EXTERNAL_SORT "image-viewers-with-external-sort"

/* Spatial or browser mode */
#define NEMO_PREFERENCES_ALWAYS_USE_BROWSER			"always-use-browser"
#define NEMO_PREFERENCES_NEW_TAB_POSITION			"tabs-open-position"
#define NEMO_PREFERENCES_ALWAYS_SHOW_TABS			"always-show-tabs"
#define NEMO_PREFERENCES_TAB_WIDTH_MIN_PERCENT		"tab-width-min-percent"
#define NEMO_PREFERENCES_TAB_WIDTH_MAX_PERCENT		"tab-width-max-percent"

#define NEMO_PREFERENCES_SHOW_LOCATION_ENTRY		"show-location-entry"
#define NEMO_PREFERENCES_SHOW_PREVIOUS_ICON_TOOLBAR     "show-previous-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_NEXT_ICON_TOOLBAR     "show-next-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_UP_ICON_TOOLBAR		"show-up-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_EDIT_ICON_TOOLBAR		"show-edit-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_RELOAD_ICON_TOOLBAR		"show-reload-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_HOME_ICON_TOOLBAR		"show-home-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_COMPUTER_ICON_TOOLBAR		"show-computer-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_SEARCH_ICON_TOOLBAR		"show-search-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_NEW_FOLDER_ICON_TOOLBAR   "show-new-folder-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_OPEN_IN_TERMINAL_TOOLBAR   "show-open-in-terminal-toolbar"
#define NEMO_PREFERENCES_SHOW_ICON_VIEW_ICON_TOOLBAR   "show-icon-view-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_LIST_VIEW_ICON_TOOLBAR   "show-list-view-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_COMPACT_VIEW_ICON_TOOLBAR   "show-compact-view-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_IMAGE_VIEW_ICON_TOOLBAR   "show-image-view-icon-toolbar"
#define NEMO_PREFERENCES_SHOW_ROOT_WARNING                "show-root-warning"
#define NEMO_PREFERENCES_SHOW_SHOW_THUMBNAILS_TOOLBAR     "show-show-thumbnails-toolbar"
#define NEMO_PREFERENCES_SHOW_TOGGLE_EXTRA_PANE_TOOLBAR "show-toggle-extra-pane-toolbar"

/* Which views should be displayed for new windows */
#define NEMO_WINDOW_STATE_START_WITH_STATUS_BAR		"start-with-status-bar"
#define NEMO_WINDOW_STATE_START_WITH_PLACES		"start-with-places"
#define NEMO_WINDOW_STATE_START_WITH_TREE		"start-with-tree"
#define NEMO_WINDOW_STATE_START_WITH_TOOLBAR		"start-with-toolbar"
#define NEMO_WINDOW_STATE_START_WITH_MENU_BAR           "start-with-menu-bar"
#define NEMO_WINDOW_STATE_GEOMETRY				"geometry"
#define NEMO_WINDOW_STATE_MAXIMIZED				"maximized"
#define NEMO_WINDOW_STATE_SIDEBAR_WIDTH			"sidebar-width"
#define NEMO_WINDOW_STATE_SIDEBAR_TREE_WIDTH		"sidebar-tree-width"
#define NEMO_WINDOW_STATE_MY_COMPUTER_EXPANDED  "my-computer-expanded"
#define NEMO_WINDOW_STATE_BOOKMARKS_EXPANDED    "bookmarks-expanded"
#define NEMO_WINDOW_STATE_DEVICES_EXPANDED      "devices-expanded"
#define NEMO_WINDOW_STATE_NETWORK_EXPANDED      "network-expanded"

/* App state - things nemo records about itself rather than settings anyone picks */
#define NEMO_STATE_GROUP                        "state"
#define NEMO_STATE_FIRST_RUN_DONE               "first-run-done"

/* Sorting order */
#define NEMO_PREFERENCES_SORT_DIRECTORIES_FIRST		"sort-directories-first"
#define NEMO_PREFERENCES_SORT_FAVORITES_FIRST		"sort-favorites-first"
#define NEMO_PREFERENCES_DEFAULT_SORT_ORDER			"default-sort-order"
#define NEMO_PREFERENCES_DEFAULT_SORT_IN_REVERSE_ORDER	"default-sort-in-reverse-order"

/* The default folder viewer - one of the two enums below */
#define NEMO_PREFERENCES_DEFAULT_FOLDER_VIEWER		"default-folder-viewer"
#define NEMO_PREFERENCES_INHERIT_VIEW_SETTINGS		"inherit-view-settings"

#define NEMO_PREFERENCES_SHOW_FULL_PATH_TITLES      "show-full-path-titles"

#define NEMO_PREFERENCES_CLOSE_DEVICE_VIEW_ON_EJECT "close-device-view-on-device-eject"

#define NEMO_PREFERENCES_START_WITH_DUAL_PANE "start-with-dual-pane"
#define NEMO_PREFERENCES_REMEMBER_FOLDER_SETTINGS "remember-folder-settings"
#define NEMO_PREFERENCES_REMEMBER_FOLDER_SORT "remember-folder-sort"
#define NEMO_PREFERENCES_ZOOM_RESIZES_WINDOW "zoom-resizes-window"
#define NEMO_PREFERENCES_SHOW_BOOKMARKS_IN_TO_MENUS "show-bookmarks-in-to-menus"
#define NEMO_PREFERENCES_SHOW_PLACES_IN_TO_MENUS "show-places-in-to-menus"

#define NEMO_PREFERENCES_RECENT_ENABLED "remember-recent-files"

#define NEMO_PREFERENCES_SIDEBAR_BOOKMARK_BREAKPOINT "sidebar-bookmark-breakpoint"

enum
{
	NEMO_DEFAULT_FOLDER_VIEWER_ICON_VIEW,
	NEMO_DEFAULT_FOLDER_VIEWER_COMPACT_VIEW,
	NEMO_DEFAULT_FOLDER_VIEWER_LIST_VIEW,
	NEMO_DEFAULT_FOLDER_VIEWER_OTHER,
	NEMO_DEFAULT_FOLDER_VIEWER_IMAGE_VIEW
};

/* These IIDs are used by the preferences code and in nemo-application.c */
#define NEMO_ICON_VIEW_IID		"OAFIID:Nemo_File_Manager_Icon_View"
#define NEMO_COMPACT_VIEW_IID	"OAFIID:Nemo_File_Manager_Compact_View"
#define NEMO_LIST_VIEW_IID		"OAFIID:Nemo_File_Manager_List_View"
#define NEMO_IMAGE_VIEW_IID		"OAFIID:Nemo_File_Manager_Image_View"
#define NEMO_DESKTOP_ICON_VIEW_IID  "OAFIID:Nemo_File_Manager_Desktop_Icon_View"
#define NEMO_DESKTOP_ICON_GRID_VIEW_IID  "OAFIID:Nemo_File_Manager_Desktop_Icon_Grid_View"

/* Icon View */
#define NEMO_PREFERENCES_ICON_VIEW_DEFAULT_ICON_SIZE		"default-icon-size"
#define NEMO_PREFERENCES_ICON_VIEW_DEFAULT_IMAGE_ICON_SIZE	"default-image-icon-size"
#define NEMO_PREFERENCES_ICON_VIEW_IMAGE_FOLDER_MIN_IMAGES	"image-folder-min-images"
#define NEMO_PREFERENCES_ICON_VIEW_IMAGE_FOLDER_MIN_PERCENT	"image-folder-min-percent"
#define NEMO_PREFERENCES_ICON_VIEW_IMAGE_FOLDER_SWITCH		"image-folder-switch"
#define NEMO_PREFERENCES_ICON_VIEW_LABELS_BESIDE_ICONS		"labels-beside-icons"

/* Which text attributes appear beneath icon names */
#define NEMO_PREFERENCES_ICON_VIEW_CAPTIONS				"captions"

/* The default size for thumbnail icons */
#define NEMO_PREFERENCES_ICON_VIEW_THUMBNAIL_SIZE			"thumbnail-size"

/* ellipsization preferences */
#define NEMO_PREFERENCES_ICON_VIEW_TEXT_ELLIPSIS_LIMIT		"text-ellipsis-limit"
#define NEMO_PREFERENCES_DESKTOP_TEXT_ELLIPSIS_LIMIT		"text-ellipsis-limit"

/* Compact View */
#define NEMO_PREFERENCES_COMPACT_VIEW_DEFAULT_ICON_SIZE		"default-icon-size"
#define NEMO_PREFERENCES_COMPACT_VIEW_ALL_COLUMNS_SAME_WIDTH	"all-columns-have-same-width"

/* List View */
#define NEMO_PREFERENCES_LIST_VIEW_DEFAULT_ICON_SIZE		"default-icon-size"
#define NEMO_PREFERENCES_LIST_VIEW_DEFAULT_VISIBLE_COLUMNS		"default-visible-columns"
#define NEMO_PREFERENCES_LIST_VIEW_DEFAULT_COLUMN_ORDER		"default-column-order"
#define NEMO_PREFERENCES_LIST_VIEW_ENABLE_EXPANSION         "enable-folder-expansion"
#define NEMO_PREFERENCES_LIST_VIEW_COLUMN_FIT_PERCENT       "column-fit-percent"
#define NEMO_PREFERENCES_LIST_VIEW_ROW_SHADING             "row-shading"
#define NEMO_PREFERENCES_LIST_VIEW_ROW_SHADING_COLOR       "row-shading-color"
#define NEMO_PREFERENCES_LIST_VIEW_ROW_HOVER_COLOR         "row-hover-color"

#define NEMO_PREFERENCES_MAX_THUMBNAIL_THREADS "thumbnail-threads"

enum
{
	NEMO_CLICK_POLICY_SINGLE,
	NEMO_CLICK_POLICY_DOUBLE
};

enum
{
	NEMO_EXECUTABLE_TEXT_LAUNCH,
	NEMO_EXECUTABLE_TEXT_DISPLAY,
	NEMO_EXECUTABLE_TEXT_ASK
};

typedef enum
{
	NEMO_SPEED_TRADEOFF_ALWAYS,
	NEMO_SPEED_TRADEOFF_LOCAL_ONLY,
    NEMO_SPEED_TRADEOFF_NEVER
} NemoSpeedTradeoffValue;

#define NEMO_PREFERENCES_SHOW_DIRECTORY_ITEM_COUNTS "show-directory-item-counts"
#define NEMO_PREFERENCES_SHOW_IMAGE_FILE_THUMBNAILS	"show-image-thumbnails"
#define NEMO_PREFERENCES_IMAGE_FILE_THUMBNAIL_LIMIT	"thumbnail-limit"
#define NEMO_PREFERENCES_INHERIT_SHOW_THUMBNAILS "inherit-show-thumbnails"

/* bulk rename utility */
#define NEMO_PREFERENCES_BULK_RENAME_TOOL              "bulk-rename-tool"

/* Lockdown */
#define NEMO_PREFERENCES_LOCKDOWN_COMMAND_LINE         "disable-command-line"

/* Desktop */
#define NEMO_PREFERENCES_SHOW_DESKTOP   "show-desktop-icons"    /* DEPRECATED */
#define NEMO_PREFERENCES_USE_DESKTOP_GRID "use-desktop-grid"

/* File size unit prefix */
#define NEMO_PREFERENCES_SIZE_PREFIXES			"size-prefixes"

/* Which rules clicks and keys select and focus by. Only built models and
   the one being built are listed. See design_docs/20261020-103804_behavior-models.md. */
#define NEMO_PREFERENCES_SELECTION_MODEL		"selection-model"

typedef enum
{
	NEMO_SELECTION_MODEL_ANYWHERE_V1,
	NEMO_SELECTION_MODEL_CLASSIC,
	/* Affirmative switch off. Not in the dropdown until built (2026102019174440). */
	NEMO_SELECTION_MODEL_ANYWHERE
} NemoSelectionModel;

/* media handling */

#define GNOME_DESKTOP_MEDIA_HANDLING_AUTOMOUNT            "automount"
#define GNOME_DESKTOP_MEDIA_HANDLING_AUTOMOUNT_OPEN       "automount-open"
#define NEMO_PREFERENCES_MEDIA_HANDLING_DETECT_CONTENT    "detect-content"

/* Terminal */
#define GNOME_DESKTOP_TERMINAL_EXEC        "exec"

/* Tooltips */
#define NEMO_PREFERENCES_TOOLTIPS_ICON_VIEW            "tooltips-in-icon-view"
#define NEMO_PREFERENCES_TOOLTIPS_LIST_VIEW            "tooltips-in-list-view"
#define NEMO_PREFERENCES_TOOLTIP_FILE_TYPE             "tooltips-show-file-type"
#define NEMO_PREFERENCES_TOOLTIP_MOD_DATE              "tooltips-show-mod-date"
#define NEMO_PREFERENCES_TOOLTIP_ACCESS_DATE           "tooltips-show-access-date"
#define NEMO_PREFERENCES_TOOLTIP_CREATED_DATE          "tooltips-show-birth-date"
#define NEMO_PREFERENCES_TOOLTIP_FULL_PATH             "tooltips-show-path"

#define NEMO_PREFERENCES_DISABLE_MENU_WARNING          "disable-menu-warning"

/* Plugins */
#define NEMO_PLUGIN_PREFERENCES_DISABLED_EXTENSIONS    "disabled-extensions"
#define NEMO_PLUGIN_PREFERENCES_DISABLED_ACTIONS       "disabled-actions"
#define NEMO_PLUGIN_PREFERENCES_DISABLED_SCRIPTS       "disabled-scripts"
#define NEMO_PLUGIN_PREFERENCES_DISABLED_SEARCH_HELPERS "disabled-search-helpers"

/* Connect-to server dialog last-used method */
#define NEMO_PREFERENCES_LAST_SERVER_CONNECT_METHOD "last-server-connect-method"

/* File operations queue */
#define NEMO_PREFERENCES_NEVER_QUEUE_FILE_OPS          "never-queue-file-ops"

#define NEMO_PREFERENCES_CLICK_DOUBLE_PARENT_FOLDER    "click-double-parent-folder"
#define NEMO_PREFERENCES_EXPAND_ROW_ON_DND_DWELL       "expand-row-on-dnd-dwell"

#define NEMO_PREFERENCES_SHOW_MIME_MAKE_EXECUTABLE     "enable-mime-actions-make-executable"
#define NEMO_PREFERENCES_DEFERRED_ATTR_PRELOAD_LIMIT   "deferred-attribute-preload-limit"

#define NEMO_PREFERENCES_SEARCH_CONTENT_REGEX          "search-content-use-regex"
#define NEMO_PREFERENCES_SEARCH_FILES_REGEX            "search-files-use-regex"
#define NEMO_PREFERENCES_SEARCH_REGEX_FORMAT           "search-regex-format"
#define NEMO_PREFERENCES_SEARCH_USE_RAW                "search-content-use-raw"
#define NEMO_PREFERENCES_SEARCH_FILE_CASE              "search-file-case-sensitive"
#define NEMO_PREFERENCES_SEARCH_CONTENT_CASE           "search-content-case-sensitive"
#define NEMO_PREFERENCES_SEARCH_SKIP_FOLDERS           "search-skip-folders"
#define NEMO_PREFERENCES_SEARCH_FILES_RECURSIVELY      "search-files-recursively"
#define NEMO_PREFERENCES_SEARCH_VISIBLE_COLUMNS        "search-visible-columns"
#define NEMO_PREFERENCES_SEARCH_SORT_COLUMN            "search-sort-column"
#define NEMO_PREFERENCES_SEARCH_REVERSE_SORT           "search-reverse-sort"
/* Where paste, new folder, new file and open in terminal go when the list
   view shows more than one folder. See design_docs/20261020-103804_behavior-models.md. */
#define NEMO_PREFERENCES_PASTE_TARGET			"paste-target"

typedef enum
{
	NEMO_PASTE_TARGET_ANYWHERE,
	NEMO_PASTE_TARGET_CLASSIC,
	NEMO_PASTE_TARGET_VIEWED_FOLDER
} NemoPasteTarget;

#define NEMO_PREFERENCES_SEARCH_GROUP_BY_FOLDER        "group-by-folder"

void nemo_global_preferences_init                      (void);
void nemo_global_preferences_finalize                  (void);
char *nemo_global_preferences_get_default_folder_viewer_preference_as_iid (void);
gboolean nemo_global_preferences_get_inherit_view_settings (void);
gboolean nemo_global_preferences_get_inherit_show_thumbnails_preference (void);
gboolean nemo_global_preferences_get_remember_folder_settings (void);
gboolean nemo_global_preferences_get_remember_folder_sort (void);
int nemo_global_preferences_get_size_prefix_preference (void);
NemoSelectionModel nemo_global_preferences_get_selection_model (void);
NemoPasteTarget nemo_global_preferences_get_paste_target (void);
int nemo_global_preferences_get_cpu_thread_count (void);
char *nemo_global_preferences_get_desktop_iid (void);
gint nemo_global_preferences_get_tooltip_flags (void);
gboolean nemo_global_preferences_should_load_plugin (const gchar *name, const gchar *key);
gchar **nemo_global_preferences_get_fileroller_mimetypes (void);

#ifdef G_OS_WIN32
/* Ctrl+H on Windows: attribute-hidden files and dot-files both follow show. */
void nemo_global_preferences_set_show_all_hidden (gboolean show);
#endif

extern NemoConfigGroup *nemo_preferences;
extern NemoConfigGroup *nemo_icon_view_preferences;
extern NemoConfigGroup *nemo_list_view_preferences;
extern NemoConfigGroup *nemo_compact_view_preferences;
extern NemoConfigGroup *nemo_desktop_preferences;
extern NemoConfigGroup *nemo_window_state;
extern NemoConfigGroup *nemo_plugin_preferences;
extern NemoConfigGroup *nemo_menu_config_preferences;
extern NemoConfigGroup *nemo_search_preferences;
extern NemoConfigGroup *nemo_media_handling_preferences;
extern NemoConfigGroup *nemo_appearance_preferences;
extern NemoConfigGroup *nemo_windows_preferences;

/* Cached for fast access and used in nemo-file.c for constructing date/time strings */
extern GTimeZone      *prefs_current_timezone;
extern gboolean        prefs_current_24h_time_format;
extern NemoDateFormat  prefs_current_date_format;

extern GTimer    *nemo_startup_timer;

G_END_DECLS

#endif /* NEMO_GLOBAL_PREFERENCES_H */
