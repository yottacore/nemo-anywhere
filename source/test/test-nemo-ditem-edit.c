/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-ditem-edit.c - an edit to a launcher changes only the key edited.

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

/* The launcher box in Properties wrote the file back whole from a copy read without comments or other languages, so one
 * edit dropped them, and put the new text under a key such as GenericName[de_DE.UTF-8]. A save that failed only logged,
 * and the field kept the text as if saved (2026112815520009, 2026112815520058). Renaming a link file is the same write. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#ifdef G_OS_UNIX
#include <unistd.h>
#endif

#include <libnemo-private/nemo-file.h>
#include <libnemo-private/nemo-file-attributes.h>
#include <libnemo-private/nemo-global-preferences.h>
#include <libnemo-private/nemo-link.h>
#include <libnemo-private/nemo-user-text.h>

#include "nemo-desktop-item-properties.h"

#include "test-scratch.h"
#include "test-check.h"

static const char *launcher =
	"# Launcher made by hand, keep this note\n"
	"[Desktop Entry]\n"
	"Type=Application\n"
	"Name=App\n"
	"Name[de]=Anwendung\n"
	"Name[fr]=Programme\n"
	"Comment=Old comment\n"
	"Comment[de]=Alter Kommentar\n"
	"Exec=true\n"
	"\n"
	"# the icon\n"
	"Icon=folder\n"
	"X-Custom-Key=kept\n";

static void
spin (int times)
{
	while (times-- > 0) {
		while (g_main_context_iteration (NULL, FALSE)) {
		}
		g_usleep (2000);
	}
}

static void
use_language (const char *locale)
{
	g_unsetenv ("LANGUAGE");
	g_setenv ("LC_ALL", locale, TRUE);
	g_setenv ("LC_MESSAGES", locale, TRUE);
	g_setenv ("LANG", locale, TRUE);
}

static NemoFile *
loaded (const char *path)
{
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	NemoFile *file = nemo_file_get_by_uri (uri);
	NemoFileAttributes wanted = NEMO_FILE_ATTRIBUTE_INFO | NEMO_FILE_ATTRIBUTE_LINK_INFO;
	int spins;

	nemo_file_invalidate_all_attributes (file);
	nemo_file_monitor_add (file, file, wanted);
	for (spins = 0; spins < 5000 && !nemo_file_check_if_ready (file, wanted); spins++) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
	check (nemo_file_check_if_ready (file, wanted));
	return file;
}

static void
release (NemoFile *file)
{
	nemo_file_monitor_remove (file, file);
	nemo_file_unref (file);
}

static GtkWidget *
find_named (GtkWidget *w, const char *name)
{
	GList *children, *l;
	GtkWidget *found = NULL;

	if (g_strcmp0 (gtk_widget_get_name (w), name) == 0) {
		return w;
	}
	if (!GTK_IS_CONTAINER (w)) {
		return NULL;
	}
	children = gtk_container_get_children (GTK_CONTAINER (w));
	for (l = children; l != NULL && found == NULL; l = l->next) {
		found = find_named (l->data, name);
	}
	g_list_free (children);
	return found;
}

typedef struct {
	NemoFile *file;
	GtkWidget *window;
	GtkWidget *box;
} Page;

static void
page_open (Page *page, const char *path)
{
	GList one = { NULL, NULL, NULL };
	gint64 end;

	page->file = loaded (path);
	one.data = page->file;
	check (nemo_desktop_item_properties_should_show (&one));
	page->window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	page->box = nemo_desktop_item_properties_make_box (gtk_size_group_new (GTK_SIZE_GROUP_HORIZONTAL), &one);
	gtk_container_add (GTK_CONTAINER (page->window), page->box);
	gtk_widget_show_all (page->window);
	end = test_deadline (4);
	while (find_named (page->box, "Exec") == NULL && g_get_monotonic_time () < end) {
		g_main_context_iteration (NULL, FALSE);
		g_usleep (2000);
	}
	check (find_named (page->box, "Exec") != NULL);
}

static void
page_close (Page *page)
{
	gtk_widget_destroy (page->window);
	release (page->file);
	spin (5);
}

static GtkEntry *
field (Page *page, const char *key)
{
	GtkWidget *w = find_named (page->box, key);

	check (w != NULL && GTK_IS_ENTRY (w));
	return GTK_ENTRY (w);
}

static void
type_and_enter (Page *page, const char *key, const char *text)
{
	GtkEntry *entry = field (page, key);

	gtk_entry_set_text (entry, text);
	g_signal_emit_by_name (entry, "activate");
	spin (5);
}

static void
leave (Page *page, const char *key)
{
	GtkWidget *entry = GTK_WIDGET (field (page, key));
	GdkEvent *event = gdk_event_new (GDK_FOCUS_CHANGE);
	gboolean handled = FALSE;

	event->focus_change.in = FALSE;
	event->focus_change.window = g_object_ref (gtk_widget_get_window (entry));
	g_signal_emit_by_name (entry, "focus-out-event", event, &handled);
	gdk_event_free (event);
	spin (5);
}

static int
error_dialogs (gboolean destroy)
{
	GList *tops = gtk_window_list_toplevels (), *l;
	int n = 0;

	for (l = tops; l != NULL; l = l->next) {
		if (GTK_IS_MESSAGE_DIALOG (l->data) && gtk_widget_get_visible (l->data)) {
			n++;
			if (destroy) {
				gtk_widget_destroy (l->data);
			}
		}
	}
	g_list_free (tops);
	return n;
}

static char *
contents (const char *path)
{
	char *text = NULL;

	if (!g_file_get_contents (path, &text, NULL, NULL)) {
		return g_strdup ("(unreadable)");
	}
	return text;
}

/* The fixture with one line swapped, which is all an edit may change. */
static char *
with_line (const char *text, const char *old_line, const char *new_line)
{
	const char *at = strstr (text, old_line);

	check (at != NULL);
	if (at == NULL) {
		return g_strdup (text);
	}
	return g_strdup_printf ("%.*s%s%s", (int) (at - text), text, new_line, at + strlen (old_line));
}

static void
check_text (const char *path, const char *wanted)
{
	g_autofree char *got = contents (path);

	check (strcmp (got, wanted) == 0);
	if (strcmp (got, wanted) != 0) {
		g_printerr ("  file:\n%s  wanted:\n%s", got, wanted);
	}
}

static void
write_fixture (const char *path, const char *text)
{
	check (g_file_set_contents (path, text, -1, NULL));
}

static void
test_edit_keeps_rest (const char *dir)
{
	g_autofree char *path = g_build_filename (dir, "keep.desktop", NULL);
	g_autofree char *wanted = with_line (launcher, "Comment[de]=Alter Kommentar\n", "Comment[de]=Neuer Kommentar\n");
	g_autofree char *got = NULL;
	Page page;

	use_language ("de_DE.UTF-8");
	write_fixture (path, launcher);
	page_open (&page, path);
	check (strcmp (gtk_entry_get_text (field (&page, "Comment")), "Alter Kommentar") == 0);

	/* What the field showed is what changes; comments, other languages and unknown keys stay. */
	type_and_enter (&page, "Comment", "Neuer Kommentar");
	check_text (path, wanted);

	/* No translation shown: the language goes in without its encoding. */
	type_and_enter (&page, "GenericName", "Werkzeug");
	got = contents (path);
	check (strstr (got, "\nGenericName[de_DE]=Werkzeug\n") != NULL);
	check (strstr (got, ".UTF-8") == NULL);
	check (strstr (got, "# Launcher made by hand, keep this note\n") == got);
	check (strstr (got, "Name[fr]=Programme\n") != NULL);
	check (error_dialogs (TRUE) == 0);
	page_close (&page);
}

static void
test_edit_plain_locale (const char *dir)
{
	g_autofree char *path = g_build_filename (dir, "plain.desktop", NULL);
	g_autofree char *wanted = with_line (launcher, "Comment=Old comment\n", "Comment=New comment\n");
	g_autofree char *wanted2 = with_line (wanted, "Exec=true\n", "Exec=false\n");
	Page page;

	use_language ("C");
	write_fixture (path, launcher);
	page_open (&page, path);
	check (strcmp (gtk_entry_get_text (field (&page, "Comment")), "Old comment") == 0);

	/* C is the plain key, never Comment[C]. */
	type_and_enter (&page, "Comment", "New comment");
	check_text (path, wanted);
	type_and_enter (&page, "Exec", "false");
	check_text (path, wanted2);
	page_close (&page);
}

static void
test_edit_after_outside_change (const char *dir)
{
	g_autofree char *path = g_build_filename (dir, "changed.desktop", NULL);
	g_autofree char *later = g_strconcat (launcher, "X-Added-Later=1\n", NULL);
	g_autofree char *wanted = with_line (later, "Exec=true\n", "Exec=false\n");
	Page page;

	use_language ("C");
	write_fixture (path, launcher);
	page_open (&page, path);

	/* Another program changed it while the page was open. */
	write_fixture (path, later);
	type_and_enter (&page, "Exec", "false");
	check_text (path, wanted);
	page_close (&page);
}

static void
test_failed_save (const char *dir)
{
	g_autofree char *path = g_build_filename (dir, "gone.desktop", NULL);
	g_autofree char *wanted = with_line (launcher, "Comment=Old comment\n", "Comment=Kept text\n");
	Page page;

	use_language ("C");
	write_fixture (path, launcher);
	page_open (&page, path);

	/* A folder in its place fails both the read and the write, root or not. */
	check (g_remove (path) == 0);
	check (g_mkdir (path, 0755) == 0);

	type_and_enter (&page, "Comment", "Kept text");
	check (error_dialogs (FALSE) == 1);
	check (strcmp (gtk_entry_get_text (field (&page, "Comment")), "Kept text") == 0);
	check (g_file_test (path, G_FILE_TEST_IS_DIR));

	/* The dialog taking the focus is a leave too. It tries again, and doesn't stack a second dialog. */
	leave (&page, "Comment");
	check (error_dialogs (TRUE) == 1);

	/* The text wasn't taken as saved, so leaving the field once it can be written saves it. */
	check (g_rmdir (path) == 0);
	write_fixture (path, launcher);
	leave (&page, "Comment");
	check_text (path, wanted);
	check (error_dialogs (TRUE) == 0);

	/* Enter after a failure tells again. */
	check (g_remove (path) == 0);
	check (g_mkdir (path, 0755) == 0);
	type_and_enter (&page, "Comment", "Second try");
	check (error_dialogs (TRUE) == 1);
	type_and_enter (&page, "Comment", "Second try");
	check (error_dialogs (TRUE) == 1);
	check (g_rmdir (path) == 0);
	page_close (&page);
}

static void
test_read_only (const char *dir)
{
	g_autofree char *path = g_build_filename (dir, "locked.desktop", NULL);
	Page page;

	use_language ("C");
	write_fixture (path, launcher);
	check (g_chmod (path, 0444) == 0);
	page_open (&page, path);
	if (nemo_file_can_write (page.file)) {
#ifdef G_OS_UNIX
		/* Root writes any file whatever its mode. */
		check (geteuid () == 0);
#endif
		g_print ("note: read-only case not checked, the file reads as writable here\n");
	} else {
		check (!gtk_widget_get_sensitive (GTK_WIDGET (field (&page, "Comment"))));
		check (!gtk_widget_get_sensitive (GTK_WIDGET (field (&page, "Exec"))));
		check (find_named (page.box, "read-only-note") != NULL);
	}
	page_close (&page);
	check (g_chmod (path, 0644) == 0);

	/* And a writable one has neither. */
	page_open (&page, path);
	check (nemo_file_can_write (page.file));
	check (gtk_widget_get_sensitive (GTK_WIDGET (field (&page, "Comment"))));
	check (find_named (page.box, "read-only-note") == NULL);
	page_close (&page);
}

static void
test_link_rename (const char *dir)
{
	g_autofree char *path = g_build_filename (dir, "rename.desktop", NULL);
	g_autofree char *uri = g_filename_to_uri (path, NULL, NULL);
	g_autofree char *wanted = with_line (launcher, "Name[de]=Anwendung\n", "Name[de]=Umbenannt\n");

	use_language ("de_DE.UTF-8");
	write_fixture (path, launcher);
	check (nemo_link_local_set_text (uri, "Umbenannt"));
	check_text (path, wanted);
}

static void
test_edit_locale (void)
{
	GKeyFile *keys = g_key_file_new ();
	char *locale;

	check (g_key_file_load_from_data (keys, launcher, -1, G_KEY_FILE_KEEP_TRANSLATIONS, NULL));

	use_language ("de_DE.UTF-8");
	locale = nemo_user_text_edit_locale (keys, "Desktop Entry", "Name");
	check (g_strcmp0 (locale, "de") == 0);
	g_free (locale);
	locale = nemo_user_text_edit_locale (keys, "Desktop Entry", "GenericName");
	check (g_strcmp0 (locale, "de_DE") == 0);
	g_free (locale);

	use_language ("sr_RS.UTF-8@latin");
	locale = nemo_user_text_edit_locale (keys, "Desktop Entry", "Name");
	check (g_strcmp0 (locale, "sr_RS@latin") == 0);
	g_free (locale);

	use_language ("fr_FR");
	locale = nemo_user_text_edit_locale (keys, "Desktop Entry", "Name");
	check (g_strcmp0 (locale, "fr") == 0);
	g_free (locale);

	use_language ("C");
	locale = nemo_user_text_edit_locale (keys, "Desktop Entry", "Name");
	check (g_strcmp0 (locale, "C") == 0);
	g_free (locale);

	g_key_file_free (keys);
}

int
main (int argc, char **argv)
{
	g_autofree char *dir = NULL;
	char *tmp;

	tmp = test_scratch_config_home ("nemo-ditem-edit-test-XXXXXX");
	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}
	nemo_global_preferences_init ();

	dir = g_build_filename (tmp, "here", NULL);
	check (g_mkdir (dir, 0755) == 0);

	test_edit_locale ();
	test_edit_keeps_rest (dir);
	test_edit_plain_locale (dir);
	test_edit_after_outside_change (dir);
	test_failed_save (dir);
	test_read_only (dir);
	test_link_rename (dir);

	g_free (tmp);

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("PASS\n");
	return EXIT_SUCCESS;
}
