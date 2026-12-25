/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-tool.h - running 7z or rar, and reading what it prints.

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

#ifndef ARC_TOOL_H
#define ARC_TOOL_H

#include <gio/gio.h>

#include "arc-host.h"

G_BEGIN_DECLS

/* What a tool printed, stderr after the rest, with the backspaces of its
   progress applied. cut is set once the oldest half was dropped at the limit,
   so what's left isn't all it said. Starts zeroed. */
typedef struct {
	GString  *text;
	gboolean  cut;
} ArcToolOutput;

void             arc_tool_output_clear  (ArcToolOutput       *output);

/* The end of what the tool said, for the error dialog. Caller frees. */
char            *arc_tool_tail          (const ArcToolOutput *output);

/* Starts a line in cwd and reads what it prints until it ends, moving the
   progress bar as it goes, by its percent, or by pulses where that isn't the
   job's. A cancel stops it. The caller waits on what comes back, and frees
   it. NULL if it couldn't be started. */
ArcRun          *arc_tool_run           (const ArcHost       *host,
					 char               **argv,
					 const char          *cwd,
					 GSubprocessFlags     extra_flags,
					 gboolean             pulses,
					 GCancellable        *cancellable,
					 ArcToolOutput       *output,
					 GError             **error);

/* A tool's stderr is folded into its stdout on Unix only. Elsewhere it gets
   a pipe of its own, read on a thread from start to finish, and the caller
   puts what it said after the rest. finish takes NULL, and returns NULL where
   there was no pipe; caller frees. */
GSubprocessFlags arc_tool_stderr_flag   (void);
GThread         *arc_tool_stderr_start  (const ArcHost *host,
					 ArcRun        *process);
char            *arc_tool_stderr_finish (GThread       *reader);

/* Both tools write a running "NN%". The newest one in text wins. FALSE when
   there's none. */
gboolean         arc_tool_percent       (const char    *text,
					 gsize          length,
					 int           *percent);

G_END_DECLS

#endif /* ARC_TOOL_H */
