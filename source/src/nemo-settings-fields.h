/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-settings-fields.h - clicks, the wheel and Enter in the Settings window.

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

#ifndef NEMO_SETTINGS_FIELDS_H
#define NEMO_SETTINGS_FIELDS_H

#include <gtk/gtk.h>

/* Every text and number field under dialog selects all on the click that
   focuses it, and Enter in one is the default button, unless the field has
   its own use for Enter. The wheel over a number field or a dropdown scrolls
   the page and leaves the value alone. Call once every page is built and
   every field's own handlers are connected. */
void nemo_settings_fields_setup (GtkWidget *dialog);

#endif /* NEMO_SETTINGS_FIELDS_H */
