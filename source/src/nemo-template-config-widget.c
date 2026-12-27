/* nemo-template-config-widget.h */

/*  A widget that displays a list of templates. The user can add, remove and rename them.
 */

#include <config.h>
#include "nemo-template-config-widget.h"
#include "nemo-application.h"
#include "nemo-view.h"
#include "nemo-file.h"
#include "nemo-global-preferences.h"
#include <eel/eel-stock-dialogs.h>
#include <libnemo-private/nemo-file-utilities.h>
#include <libnemo-private/nemo-file-operations.h>
#include <libnemo-private/nemo-program-choosing.h>
#include "nemo-error-reporting.h"

#include <glib.h>
#ifdef G_OS_WIN32
#include <libnemo-private/nemo-launch-win32.h>
#endif

G_DEFINE_TYPE (NemoTemplateConfigWidget, nemo_template_config_widget, NEMO_TYPE_CONFIG_BASE_WIDGET);

typedef struct {
    NemoTemplateConfigWidget *widget;

    gchar *name;
    gchar *content_desc;
    gchar *path;
    GIcon *gicon;
} TemplateInfo;

#define TEMPLATE_ATTRIBUTES \
    G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE "," \
    G_FILE_ATTRIBUTE_STANDARD_ICON

enum {
    TARGET_URI_LIST,
    TARGET_TEXT_PLAIN
};

static GtkTargetEntry drop_targets[] = {
    {"text/uri-list", 0, TARGET_URI_LIST},
    {"text/plain", 0, TARGET_TEXT_PLAIN}
};

static void refresh_widget (NemoTemplateConfigWidget *widget);
static void start_renaming_selected_row (NemoTemplateConfigWidget *widget, GtkWidget *row);
static void template_info_free (TemplateInfo *info);
/* NULL once the settings dialog is gone. */
static GtkWindow *
widget_window (gpointer widget)
{
    GtkWidget *top = gtk_widget_get_toplevel (GTK_WIDGET (widget));

    return GTK_IS_WINDOW (top) ? GTK_WINDOW (top) : NULL;
}

static void
template_info_free (TemplateInfo *info)
{
    g_free (info->name);
    g_free (info->content_desc);
    g_free (info->path);
    g_object_unref (info->gicon);
    g_free (info);
}

static void
cancel_file_monitors (NemoTemplateConfigWidget *widget)
{
    GList *l;

    for (l = widget->dir_monitors; l != NULL; l = l->next) {
        g_file_monitor_cancel (l->data);
        g_object_unref (l->data);
    }

    g_list_free (widget->dir_monitors);
    widget->dir_monitors = NULL;
}

static void
on_dir_changed (G_GNUC_UNUSED GFileMonitor     *monitor,
                G_GNUC_UNUSED GFile            *file,
                G_GNUC_UNUSED GFile            *other_file,
                G_GNUC_UNUSED GFileMonitorEvent event_type,
                gpointer          user_data)
{
    NemoTemplateConfigWidget *widget = NEMO_TEMPLATE_CONFIG_WIDGET (user_data);

    refresh_widget (widget);
}

static void
monitor_path (NemoTemplateConfigWidget *widget, const gchar *path)
{
    GFile *dir = g_file_new_for_path (path);

    GFileMonitor *mon = g_file_monitor_directory (dir, G_FILE_MONITOR_SEND_MOVED, NULL, NULL);

    g_object_unref (dir);

    if (mon != NULL) {
        g_signal_connect (mon, "changed", G_CALLBACK (on_dir_changed), widget);
        widget->dir_monitors = g_list_append (widget->dir_monitors, mon);
    }
}

static void
on_row_selected (G_GNUC_UNUSED GtkWidget *box,
                  GtkWidget *row,
                  gpointer   user_data)
{
    NemoTemplateConfigWidget *widget = NEMO_TEMPLATE_CONFIG_WIDGET (user_data);

    gtk_widget_set_sensitive (widget->remove_button, row != NULL);
    gtk_widget_set_sensitive (widget->rename_button, row != NULL);
    gtk_widget_set_sensitive (widget->edit_button, row != NULL);
}

static void
on_row_activated (G_GNUC_UNUSED GtkWidget *box,
                  GtkWidget *row,
                  gpointer   user_data)
{
    g_return_if_fail (GTK_IS_WIDGET (row));

    NemoTemplateConfigWidget *widget = NEMO_TEMPLATE_CONFIG_WIDGET (user_data);

    if (row == NULL) {
        return;
    }

    start_renaming_selected_row (widget, row);
}

static gchar **
get_filename_tuple (const gchar *path)
{
    g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();
    g_autofree gchar *basename = g_path_get_basename (path);
    gchar *ptr;

    ptr = g_strrstr (basename, ".");

    if (ptr != NULL) {
        gchar *stem = g_strndup (basename, ptr - basename);
        g_strv_builder_add (builder, stem);
        g_free (stem);
        g_strv_builder_add (builder, ptr + 1);
    } else {
        g_strv_builder_add (builder, basename);
    }

    return g_strv_builder_end (builder);
}

static TemplateInfo *
new_entry (const gchar *filename)
{
    GFileInfo *file_info;
    GFile *file;
    GError *error = NULL;
    gchar **basename_tuple;

    TemplateInfo *info = g_new0 (TemplateInfo, 1);

    file = g_file_new_for_path (filename);
    file_info = g_file_query_info (file, TEMPLATE_ATTRIBUTES , 0, NULL, &error);

    if (error != NULL) {
        g_warning ("Failed to query content type for %s: %s", filename, error->message);
        g_clear_error (&error);

        info->content_desc = g_strdup (_("Unknown template"));
    } else {
        const gchar *ctype = g_file_info_get_content_type (file_info);

        info->content_desc = g_content_type_get_description (ctype);
        info->gicon = g_object_ref (g_file_info_get_icon (file_info));
    }

    basename_tuple = get_filename_tuple (filename);
    info->name = g_strdup (basename_tuple[0]);
    g_strfreev (basename_tuple);

    info->path = g_strdup (filename);

    g_clear_object (&file_info);
    g_object_unref (file);

    return info;
}

static void
populate_from_directory (NemoTemplateConfigWidget *widget, const gchar *path)
{
    GDir *dir;

    monitor_path (widget, path);
    dir = g_dir_open (path, 0, NULL);

    if (dir) {
        const char *name;

        while ((name = g_dir_read_name (dir))) {
            char *filename;

            filename = g_build_filename (path, name, NULL);

            if (g_file_test (filename, G_FILE_TEST_IS_DIR)) {
                populate_from_directory (widget, filename);
                g_free (filename);
                continue;
            }

            widget->templates = g_list_append (widget->templates, new_entry (filename));
            g_free (filename);
        }

        g_dir_close (dir);
    }
}

static void
refresh_widget (NemoTemplateConfigWidget *widget)
{
    if (widget->templates != NULL) {
        g_list_free_full (widget->templates, (GDestroyNotify) template_info_free);
        widget->templates = NULL;
    }

    nemo_config_base_widget_clear_list (NEMO_CONFIG_BASE_WIDGET (widget));
    cancel_file_monitors (widget);

    gchar *path = NULL;

    if (nemo_should_use_templates_directory ()) {
        path = nemo_get_templates_directory ();
        populate_from_directory (widget, path);
        g_clear_pointer (&path, g_free);
    }

    if (widget->templates == NULL) {
        GtkWidget *empty_label = gtk_label_new (NULL);
        gchar *markup = NULL;

        markup = g_strdup_printf ("<i>%s</i>", _("No templates found. Click New or drag a file here to create one."));

        gtk_label_set_markup (GTK_LABEL (empty_label), markup);
        g_free (markup);

        GtkWidget *empty_row = gtk_list_box_row_new ();
        gtk_container_add (GTK_CONTAINER (empty_row), empty_label);

        gtk_widget_show_all (empty_row);
        gtk_container_add (GTK_CONTAINER (NEMO_CONFIG_BASE_WIDGET (widget)->listbox), empty_row);
        gtk_widget_set_sensitive (empty_row, FALSE);
    } else {
        GList *l;
        GtkSizeGroup *group = gtk_size_group_new (GTK_SIZE_GROUP_HORIZONTAL);

        for (l = widget->templates; l != NULL; l=l->next) {
            GtkWidget *w;
            GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);
            gchar *markup;

            TemplateInfo *info = l->data;

            w = gtk_image_new_from_gicon (info->gicon, GTK_ICON_SIZE_BUTTON);
            gtk_box_pack_start (GTK_BOX (box), w, FALSE, FALSE, 0);

            w = gtk_label_new (info->content_desc);
            markup = g_strdup_printf ("<b>%s</b>", info->name);
            gtk_label_set_markup (GTK_LABEL (w), markup);
            g_free (markup);
            gtk_label_set_xalign (GTK_LABEL (w), 0.0);
            gtk_size_group_add_widget (group, w);
            gtk_box_pack_start (GTK_BOX (box), w, FALSE, FALSE, 2);

            w = gtk_label_new (info->content_desc);
            gtk_label_set_xalign (GTK_LABEL (w), 0.0);
            gtk_box_pack_start (GTK_BOX (box), w, TRUE, TRUE, 0);

            GtkWidget *row = gtk_list_box_row_new ();
            g_object_set(G_OBJECT (row),
                         "margin-top", 4,
                         "margin-bottom", 4,
                         NULL);

            gtk_container_add (GTK_CONTAINER (row), box);

            g_object_set_data (G_OBJECT (row), "template-info", info);

            gtk_widget_show_all (row);
            gtk_container_add (GTK_CONTAINER (NEMO_CONFIG_BASE_WIDGET (widget)->listbox), row);
        }

        gtk_widget_set_sensitive (GTK_WIDGET (NEMO_CONFIG_BASE_WIDGET (widget)->listbox), TRUE);
    }

    nemo_config_base_widget_set_default_buttons_sensitive (NEMO_CONFIG_BASE_WIDGET (widget), widget->templates != NULL);
}

static void
on_remove_row_clicked (G_GNUC_UNUSED GtkWidget *button, gpointer user_data)
{
    NemoTemplateConfigWidget *widget = NEMO_TEMPLATE_CONFIG_WIDGET (user_data);
    GtkListBoxRow *row = gtk_list_box_get_selected_row (GTK_LIST_BOX (NEMO_CONFIG_BASE_WIDGET (widget)->listbox));

    if (row == NULL) {
        return;
    }

    TemplateInfo *info = g_object_get_data (G_OBJECT (row), "template-info");
    GtkWidget *toplevel = gtk_widget_get_toplevel (GTK_WIDGET (widget));
    GList *files = g_list_prepend (NULL, g_file_new_for_path (info->path));

    /* A template is a file of the person's own. It goes to the trash through
     * the same job as any other, so it is asked about and logged. */
    nemo_file_operations_trash_or_delete (files,
                                          GTK_IS_WINDOW (toplevel) ? GTK_WINDOW (toplevel) : NULL,
                                          NULL, NULL);
    g_list_free_full (files, g_object_unref);
}

static void
on_rename_entry_changed (GtkEditable *editable, gpointer user_data)
{
    GtkDialog *dialog = GTK_DIALOG (user_data);
    GtkEntry *entry = GTK_ENTRY (editable);
    gchar *text = g_strdup (gtk_entry_get_text (entry));
    gboolean name_ok = nemo_name_hint_update (g_object_get_data (G_OBJECT (dialog), "name-hint"),
                                              gtk_entry_get_text (entry));

    g_strstrip (text); 
    gtk_widget_set_sensitive (gtk_dialog_get_widget_for_response (dialog, GTK_RESPONSE_ACCEPT),
                              *text != '\0' && name_ok);
    g_free (text);
}

typedef struct {
    NemoTemplateConfigWidget *widget;
    gchar *new_name;
} TemplateRename;

static void
template_renamed (GObject *source, GAsyncResult *res, gpointer user_data)
{
    TemplateRename *rename = user_data;
    GError *error = NULL;
    GFile *renamed = g_file_set_display_name_finish (G_FILE (source), res, &error);

    if (renamed != NULL) {
        g_object_unref (renamed);
    } else {
        NemoFile *file = nemo_file_get (G_FILE (source));

        nemo_report_error_renaming_file (file, rename->new_name, error, widget_window (rename->widget));
        nemo_file_unref (file);
        g_error_free (error);
    }

    g_object_unref (rename->widget);
    g_free (rename->new_name);
    g_free (rename);
}

void
nemo_template_config_widget_rename (NemoTemplateConfigWidget *widget,
                                    const gchar              *path,
                                    const gchar              *new_name)
{
    GFile *file = g_file_new_for_path (path);
    TemplateRename *rename = g_new0 (TemplateRename, 1);

    rename->widget = g_object_ref (widget);
    rename->new_name = g_strdup (new_name);
    g_file_set_display_name_async (file, new_name, G_PRIORITY_DEFAULT, NULL, template_renamed, rename);
    g_object_unref (file);
}

static void
start_renaming_selected_row (NemoTemplateConfigWidget *widget, GtkWidget *row)
{
    TemplateInfo *info = g_object_get_data (G_OBJECT (row), "template-info");
    /* The rows are remade when the folder changes, which can be while this asks. */
    g_autofree gchar *path = g_strdup (info->path);

    gint response = 0;
    GtkWidget *rename_dialog;
    rename_dialog = gtk_dialog_new_with_buttons ("Rename template",
                                          GTK_WINDOW (gtk_widget_get_toplevel (GTK_WIDGET (widget))),
                                          GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                          _("_Cancel"),
                                          GTK_RESPONSE_REJECT,
                                          _("_Rename"),
                                          GTK_RESPONSE_ACCEPT,
                                          NULL);
    gtk_dialog_set_default_response (GTK_DIALOG (rename_dialog), GTK_RESPONSE_ACCEPT);

    GtkWidget *content = gtk_dialog_get_content_area (GTK_DIALOG (rename_dialog));
    GtkWidget *entry = gtk_entry_new ();
    gtk_entry_set_activates_default (GTK_ENTRY (entry), TRUE);
    gtk_box_pack_start (GTK_BOX (content), entry, FALSE, FALSE, 0);
    GtkWidget *hint = nemo_name_hint_new ();
    gtk_box_pack_start (GTK_BOX (content), hint, FALSE, FALSE, 0);
    g_object_set_data (G_OBJECT (rename_dialog), "name-hint", hint);
    gtk_entry_set_text (GTK_ENTRY (entry), info->name);
    g_signal_connect (GTK_EDITABLE (entry), "changed", G_CALLBACK (on_rename_entry_changed), rename_dialog);

    gtk_widget_show_all (rename_dialog);
    response = eel_dialog_run (&rename_dialog, GTK_WIDGET (widget));
    if (response == GTK_RESPONSE_ACCEPT) {
        gchar **basename_tuple = get_filename_tuple (path);
        gchar *new_name = NULL;

        if (g_strv_length (basename_tuple) > 1) {
            new_name = g_strdup_printf ("%s.%s", gtk_entry_get_text (GTK_ENTRY (entry)), basename_tuple[1]);
        } else {
            new_name = g_strdup (gtk_entry_get_text (GTK_ENTRY (entry)));
        }

        g_strfreev (basename_tuple);

        nemo_template_config_widget_rename (widget, path, new_name);
        g_free (new_name);
    }

    g_clear_pointer (&rename_dialog, gtk_widget_destroy);
}

static void
templates_added (G_GNUC_UNUSED GHashTable *debuting_uris, G_GNUC_UNUSED gboolean success, gpointer user_data)
{
    NemoTemplateConfigWidget *widget = user_data;

    /* Nothing is watching the folder to list it. */
    if (widget->dir_monitors == NULL && widget_window (widget) != NULL) {
        refresh_widget (widget);
    }

    g_object_unref (widget);
}

/* Returns: (transfer full) (nullable): the URI, or NULL for something that's neither a full path nor a URI */
static gchar *
import_source_uri (const gchar *filename)
{
    GFile *source;
    gchar *uri;

    if (g_path_is_absolute (filename)) {
        source = g_file_new_for_path (filename);
    } else if (g_uri_is_valid (filename, G_URI_FLAGS_NONE, NULL)) {
        source = g_file_new_for_uri (filename);
    } else {
        g_warning ("Invalid file path or uri: %s", filename);
        return NULL;
    }

    uri = g_file_get_uri (source);
    g_object_unref (source);

    return uri;
}

/* Through the copy job, as Remove goes through the trash job: a name already in the folder gets the usual conflict question, rather than a copy that replaced the old template unasked. One job for a whole drop, so the question's "apply to all" covers it. */
static void
import_uris (NemoTemplateConfigWidget *widget, const GList *uris)
{
    gchar *template_dir;
    GFile *dir;
    gchar *dir_uri;

    if (uris == NULL) {
        return;
    }

    nemo_ensure_valid_templates_directory ();
    template_dir = nemo_get_templates_directory ();
    dir = g_file_new_for_path (template_dir);
    dir_uri = g_file_get_uri (dir);

    nemo_file_operations_copy_move (uris, NULL, dir_uri, GDK_ACTION_COPY, GTK_WIDGET (widget),
                                    templates_added, g_object_ref (widget));

    g_free (dir_uri);
    g_object_unref (dir);
    g_free (template_dir);
}

void
nemo_template_config_widget_import (NemoTemplateConfigWidget *widget,
                                    const gchar              *filename)
{
    gchar *uri = import_source_uri (filename);
    GList *uris;

    if (uri == NULL) {
        return;
    }

    uris = g_list_prepend (NULL, uri);
    import_uris (widget, uris);
    g_list_free_full (uris, g_free);
}

static gboolean
file_has_valid_app_association (const GtkFileFilterInfo *filter_info, G_GNUC_UNUSED gpointer data)
{
    g_autofree gchar *content_type = g_content_type_from_mime_type (filter_info->mime_type);
    g_autoptr(GAppInfo) app_info = g_app_info_get_default_for_type (content_type, FALSE);

    return app_info != NULL;
}

static void
on_new_template_clicked (G_GNUC_UNUSED GtkWidget *button, gpointer user_data)
{
    NemoTemplateConfigWidget *widget = NEMO_TEMPLATE_CONFIG_WIDGET (user_data);
    GtkWidget *dialog;
    gint response = 0;

    dialog = gtk_file_chooser_dialog_new (_("Select a document to use as a template"),
                                          GTK_WINDOW (gtk_widget_get_toplevel (GTK_WIDGET (widget))),
                                          GTK_FILE_CHOOSER_ACTION_OPEN,
                                          _("Cancel"),
                                          GTK_RESPONSE_CANCEL,
                                          _("Select"),
                                          GTK_RESPONSE_ACCEPT,
                                          NULL);

    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name (filter, "Files associated with applications");
    gtk_file_filter_add_custom (filter, GTK_FILE_FILTER_MIME_TYPE,
                                file_has_valid_app_association, NULL, NULL);

    gtk_file_chooser_add_filter (GTK_FILE_CHOOSER (dialog), filter);
    response = eel_dialog_run (&dialog, GTK_WIDGET (widget));

    if (response == GTK_RESPONSE_ACCEPT) {
        GtkFileChooser *file_chooser = GTK_FILE_CHOOSER (dialog);
        gchar *selected_filename = gtk_file_chooser_get_filename (file_chooser);

        if (selected_filename != NULL) {
            nemo_template_config_widget_import (widget, selected_filename);
        }

        g_free (selected_filename);
    }

    g_clear_pointer (&dialog, gtk_widget_destroy);
}

#ifndef G_OS_WIN32
static void
template_opened (G_GNUC_UNUSED GObject *source, GAsyncResult *res, gpointer user_data)
{
    GError *error = NULL;

    if (!g_app_info_launch_default_for_uri_finish (res, &error)) {
        nemo_show_start_error (widget_window (user_data), error);
        g_error_free (error);
    }
    g_object_unref (user_data);
}
#endif

static void
on_rename_row_clicked (G_GNUC_UNUSED GtkWidget *button, gpointer user_data)
{
    NemoTemplateConfigWidget *widget = NEMO_TEMPLATE_CONFIG_WIDGET (user_data);
    GtkWidget *row = GTK_WIDGET (gtk_list_box_get_selected_row (GTK_LIST_BOX (NEMO_CONFIG_BASE_WIDGET (widget)->listbox)));

    if (row == NULL) {
        return;
    }

    start_renaming_selected_row (widget, row);
}

static void
on_edit_template_clicked (G_GNUC_UNUSED GtkWidget *button, gpointer user_data)
{
    NemoTemplateConfigWidget *widget = NEMO_TEMPLATE_CONFIG_WIDGET (user_data);
    GtkWidget *row = GTK_WIDGET (gtk_list_box_get_selected_row (GTK_LIST_BOX (NEMO_CONFIG_BASE_WIDGET (widget)->listbox)));

    if (row == NULL) {
        return;
    }

    TemplateInfo *info = g_object_get_data (G_OBJECT (row), "template-info");

#ifdef G_OS_WIN32
    GError *error = NULL;

    if (!nemo_launch_win32_open_path (info->path, NULL, &error)) {
        nemo_show_start_error (GTK_WINDOW (gtk_widget_get_toplevel (row)), error);
        g_clear_error (&error);
    }
#else
    GFile *file = g_file_new_for_path (info->path);
    gchar *uri = g_file_get_uri (file);
    g_object_unref (file);

    GAppLaunchContext *context = G_APP_LAUNCH_CONTEXT (gdk_display_get_app_launch_context (gdk_display_get_default ()));

    nemo_launch_context_use_user_environ (context);

    g_app_info_launch_default_for_uri_async (uri, context, NULL, template_opened, g_object_ref (widget));
    g_object_unref (context);

    g_free (uri);
#endif
}

static void
on_open_folder_clicked (G_GNUC_UNUSED GtkWidget *button, G_GNUC_UNUSED NemoTemplateConfigWidget *widget)
{
    gchar *path = NULL;
    nemo_ensure_valid_templates_directory ();
    path = nemo_get_templates_directory ();
    GFile *location = g_file_new_for_path (path);

    nemo_application_open_location (nemo_application_get_singleton (),
                                    location,
                                    NULL,
                                    NEMO_APP_SLUG);

    g_free (path);
    g_object_unref (location);
}

static void
on_drag_data_received(G_GNUC_UNUSED GtkWidget *widget,
                      GdkDragContext *context,
                      G_GNUC_UNUSED gint x, G_GNUC_UNUSED gint y,
                      GtkSelectionData *data,
                      guint target_type,
                      guint time,
                      gpointer user_data)
{
    NemoTemplateConfigWidget *self = NEMO_TEMPLATE_CONFIG_WIDGET (user_data);
    gboolean success = FALSE;

    if (data != NULL && gtk_selection_data_get_length(data) >= 0) {
        const guchar *raw_data = gtk_selection_data_get_data(data);

        if (target_type == TARGET_URI_LIST) {
            gchar **uris = g_uri_list_extract_uris((const gchar*)raw_data);

            if (uris != NULL && uris[0] != NULL) {
                GList *list = NULL;

                for (int i = 0; uris[i] != NULL; i++) {
                    gchar *uri = import_source_uri (uris[i]);

                    if (uri != NULL) {
                        list = g_list_prepend (list, uri);
                    }
                }

                list = g_list_reverse (list);
                import_uris (self, list);
                g_list_free_full (list, g_free);
                success = TRUE;
            }
            g_strfreev (uris);
        } else if (target_type == TARGET_TEXT_PLAIN) {
            nemo_template_config_widget_import (self, (const gchar *) raw_data);
            success = TRUE;
        }
    }

    gtk_drag_finish(context, success, FALSE, time);
}

static gboolean
on_drag_motion (GtkWidget *widget,
                GdkDragContext *context,
                G_GNUC_UNUSED gint x, G_GNUC_UNUSED gint y,
                guint time,
                G_GNUC_UNUSED gpointer user_data)
{
    GdkAtom target = gtk_drag_dest_find_target(widget, context, NULL);

    if (target == GDK_NONE) {
        gdk_drag_status(context, 0, time);
        return FALSE;
    } else {
        gdk_drag_status(context, GDK_ACTION_COPY, time);
        return TRUE;
    }
}

static void
nemo_template_config_widget_finalize (GObject *object)
{
    NemoTemplateConfigWidget *widget = NEMO_TEMPLATE_CONFIG_WIDGET (object);

    if (widget->templates != NULL) {
        g_list_free_full (widget->templates, (GDestroyNotify) template_info_free);
        widget->templates = NULL;
    }

    cancel_file_monitors (widget);

    G_OBJECT_CLASS (nemo_template_config_widget_parent_class)->finalize (object);
}

static void
nemo_template_config_widget_class_init (NemoTemplateConfigWidgetClass *klass)
{
    GObjectClass *oclass;
    oclass = G_OBJECT_CLASS (klass);

    oclass->finalize = nemo_template_config_widget_finalize;
}

static void
nemo_template_config_widget_init (NemoTemplateConfigWidget *self)
{
    self->templates = NULL;

    GtkWidget *label = nemo_config_base_widget_get_label (NEMO_CONFIG_BASE_WIDGET (self));
    gtk_list_box_set_selection_mode (GTK_LIST_BOX (NEMO_CONFIG_BASE_WIDGET (self)->listbox), GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click (GTK_LIST_BOX (NEMO_CONFIG_BASE_WIDGET (self)->listbox), FALSE);

    gchar *title = g_strdup (_("Templates"));
    gchar *markup = g_strdup_printf ("<b>%s</b>", title);

    gtk_label_set_markup (GTK_LABEL (label), markup);

    g_free (title);
    g_free (markup);

    GtkWidget *widget = gtk_button_new_from_icon_name ("folder-symbolic", GTK_ICON_SIZE_BUTTON);

    GtkWidget *bb = NEMO_CONFIG_BASE_WIDGET (self)->rbuttonbox;
    gtk_box_pack_end (GTK_BOX (bb),
                      widget,
                      FALSE, FALSE, 0);
    gtk_widget_show (widget);

    g_signal_connect (widget, "clicked", G_CALLBACK (on_open_folder_clicked), self);

    bb = NEMO_CONFIG_BASE_WIDGET (self)->lbuttonbox;

    widget = gtk_button_new_with_label (_("New"));
    gtk_widget_set_tooltip_text (widget, _("Create a new template"));

    gtk_box_pack_start (GTK_BOX (bb),
                      widget,
                      FALSE, FALSE, 0);
    gtk_widget_show (widget);
    g_signal_connect (widget, "clicked", G_CALLBACK (on_new_template_clicked), self);

    widget = gtk_button_new_with_label (_("Remove"));
    gtk_widget_set_tooltip_text (widget, _("Delete the selected template"));

    gtk_box_pack_start (GTK_BOX (bb),
                      widget,
                      FALSE, FALSE, 0);
    gtk_widget_show (widget);
    g_signal_connect (widget, "clicked", G_CALLBACK (on_remove_row_clicked), self);
    self->remove_button = widget;

    widget = gtk_button_new_with_label (_("Rename"));
    gtk_widget_set_tooltip_text (widget, _("Rename the selected template"));

    gtk_box_pack_start (GTK_BOX (bb),
                      widget,
                      FALSE, FALSE, 0);
    gtk_widget_show (widget);
    g_signal_connect (widget, "clicked", G_CALLBACK (on_rename_row_clicked), self);
    self->rename_button = widget;

    widget = gtk_button_new_with_label (_("Edit content"));
    gtk_widget_set_tooltip_text (widget, _("Modify the selected template's contents"));

    gtk_box_pack_start (GTK_BOX (bb),
                      widget,
                      FALSE, FALSE, 0);
    gtk_widget_show (widget);
    g_signal_connect (widget, "clicked", G_CALLBACK (on_edit_template_clicked), self);
    self->edit_button = widget;

    gtk_widget_hide (nemo_config_base_widget_get_enable_button (NEMO_CONFIG_BASE_WIDGET (self)));
    gtk_widget_hide (nemo_config_base_widget_get_disable_button (NEMO_CONFIG_BASE_WIDGET (self)));

    g_signal_connect (NEMO_CONFIG_BASE_WIDGET (self)->listbox, "row-selected", G_CALLBACK (on_row_selected), self);
    g_signal_connect (NEMO_CONFIG_BASE_WIDGET (self)->listbox, "row-activated", G_CALLBACK (on_row_activated), self);

    gtk_drag_dest_set(NEMO_CONFIG_BASE_WIDGET (self)->listbox,
                      GTK_DEST_DEFAULT_ALL,
                      drop_targets,
                      G_N_ELEMENTS(drop_targets),
                      GDK_ACTION_COPY);

    g_signal_connect(NEMO_CONFIG_BASE_WIDGET (self)->listbox, "drag-data-received",
                    G_CALLBACK(on_drag_data_received), self);
    g_signal_connect(NEMO_CONFIG_BASE_WIDGET (self)->listbox, "drag-motion",
                    G_CALLBACK(on_drag_motion), NULL);

    refresh_widget (self);
    on_row_selected (NEMO_CONFIG_BASE_WIDGET (self)->listbox, NULL, self);
}

/* Returns: (transfer floating) */
GtkWidget *
nemo_template_config_widget_new (void)
{
  return g_object_new (NEMO_TYPE_TEMPLATE_CONFIG_WIDGET, NULL);
}
