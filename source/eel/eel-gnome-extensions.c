/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* eel-gnome-extensions.c - implementation of new functions that operate on
                            gnome classes. Perhaps some of these should be
  			    rolled into gnome someday.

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

   Authors: Darin Adler <darin@eazel.com>
*/

#include <config.h>

#define GNOME_DESKTOP_USE_UNSTABLE_API

#include "eel-gnome-extensions.h"

#include <gtk/gtk.h>

/* Adapted from gio - gdesktopappinfo.c - prepend_terminal_to_vector. The command follows as arguments of its own, never escaped, as GLib does: a backslash before each space reached the program as part of the path in a quoted line (2026112815520060). */
static const struct {
    const char *exec;
    const char *exec_arg;
} known_terminals[] = {
    { "alacritty", "-e" },
    { "color-xterm", "-e" },
    { "dtterm", "-e" },
    { "foot", "--" },
    { "gnome-terminal", "--" },
    { "kgx", "-e" },
    { "kitty", "--" },
    { "konsole", "-e" },
    { "lxterminal", "-e" },
    { "mate-terminal", "-x" },
    { "nxterm", "-e" },
    { "rxvt", "-e" },
    { "sakura", "-x" },
    { "st", "-e" },
    { "terminator", "-x" },
    { "terminology", "-e" },
    { "tilix", "-e" },
    { "wezterm", "--" },
    { "xfce4-terminal", "-x" },
    { "xterm", "-e" },
};

/* The desktop's terminal choice, where a desktop publishes one. NULL
   otherwise - the known-terminals scan below is the answer everywhere else.
   eel is under libnemo-private, so it can't ask the config store. */
static GSettings *
terminal_settings_new (void)
{
    GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
    GSettingsSchema *schema = source ? g_settings_schema_source_lookup (source, "org.cinnamon.desktop.default-applications.terminal", TRUE) : NULL;

    if (schema != NULL) {
        g_settings_schema_unref (schema);
        return g_settings_new ("org.cinnamon.desktop.default-applications.terminal");
    }
    return NULL;
}

/* Returns: (transfer full): free with g_free */
char *
eel_gnome_get_fallback_terminal_exec (void)
{
    gsize i;

    for (i = 0; i < G_N_ELEMENTS (known_terminals); i++) {
        gchar *term_path = g_find_program_in_path (known_terminals[i].exec);

        if (term_path != NULL) {
            g_free (term_path);
            return g_strdup (known_terminals[i].exec);
        }
    }

    return NULL;
}

/* Returns: (transfer full): the terminal and its run switch, then @command. NULL when no terminal is found. Free with g_strfreev. */
char **
eel_gnome_terminal_argv (const char * const *command)
{
    GSettings *settings;
    gchar *terminal = NULL;
    GPtrArray *argv;
    gssize found = -1;
    gsize i;

    g_return_val_if_fail (command != NULL && command[0] != NULL, NULL);

    settings = terminal_settings_new ();
    terminal = settings ? g_settings_get_string (settings, "exec") : NULL;
    g_clear_object (&settings);

    for (i = 0; terminal != NULL && i < G_N_ELEMENTS (known_terminals); i++) {
        if (g_strcmp0 (known_terminals[i].exec, terminal) == 0) {
            found = (gssize) i;
            break;
        }
    }
    g_free (terminal);

    for (i = 0; found < 0 && i < G_N_ELEMENTS (known_terminals); i++) {
        gchar *term_path = g_find_program_in_path (known_terminals[i].exec);

        if (term_path != NULL) {
            found = (gssize) i;
        }
        g_free (term_path);
    }

    /* None configured and none of the known ones on PATH - a real case off Cinnamon. */
    if (found < 0) {
        return NULL;
    }

    argv = g_ptr_array_new ();
    g_ptr_array_add (argv, g_strdup (known_terminals[found].exec));
    g_ptr_array_add (argv, g_strdup (known_terminals[found].exec_arg));
    for (i = 0; command[i] != NULL; i++) {
        g_ptr_array_add (argv, g_strdup (command[i]));
    }
    g_ptr_array_add (argv, NULL);

    return (char **) g_ptr_array_free (argv, FALSE);
}
