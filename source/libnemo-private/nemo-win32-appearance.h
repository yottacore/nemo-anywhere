/* Win32-only: follow the Windows system light/dark app-theme setting. Isolated
   from GTK sources so <windows.h>'s macro pollution stays contained.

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

#ifndef NEMO_WIN32_APPEARANCE_H
#define NEMO_WIN32_APPEARANCE_H

#include <glib.h>

/* Called (on the main loop) with the current setting: TRUE = prefer dark. */
typedef void (*NemoWin32DarkChanged) (gboolean dark, gpointer user_data);

/* TRUE if Windows is set to a dark app theme (AppsUseLightTheme == 0). */
gboolean nemo_win32_prefers_dark (void);

/* Call once. @cb fires on the main loop whenever the setting moves between light and dark, but not for the value it starts with. */
void nemo_win32_watch_dark (NemoWin32DarkChanged cb, gpointer user_data);

#endif /* NEMO_WIN32_APPEARANCE_H */
