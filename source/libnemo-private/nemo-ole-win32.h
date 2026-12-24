/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* nemo-ole-win32.h - memory blocks and format names for the Windows clipboard and drags.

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

#ifndef NEMO_OLE_WIN32_H
#define NEMO_OLE_WIN32_H

#include <glib.h>

G_BEGIN_DECLS

/* Nemo's own payloads, under the names the toolkit registers them as. */
#define NEMO_OLE_ICON_LIST_FORMAT L"x-special/gnome-icon-list"
#define NEMO_OLE_URI_LIST_FORMAT  L"text/uri-list"

/* The shell's own names. The CFSTR_ macros follow whether UNICODE is defined, which it isn't here, so they are written out wide. */
#define NEMO_OLE_SHELL_ID_LIST_FORMAT    L"Shell IDList Array"
#define NEMO_OLE_PERFORMED_EFFECT_FORMAT L"Performed DropEffect"

/* Each gives back an HGLOBAL, or NULL when there's no memory for it. It's the caller's to GlobalFree until it is handed to the clipboard or put in a medium. */
gpointer nemo_ole_win32_block_from  (gconstpointer data, gsize len);
gpointer nemo_ole_win32_block_copy  (gpointer block);
/* CF_HDROP for the paths, or NULL when one isn't UTF-8. */
gpointer nemo_ole_win32_hdrop_block (gchar **paths);

G_END_DECLS

#endif /* NEMO_OLE_WIN32_H */
