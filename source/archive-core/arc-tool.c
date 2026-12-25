/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* arc-tool.c - running 7z or rar, and reading what it prints.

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

#include "arc-tool.h"

#include <string.h>

/* Past this the oldest half goes, since the end is what says how it went. */
#define OUTPUT_LIMIT (1024 * 1024)

/* What the error dialog has room for. */
#define TAIL_BYTES 4096

static gboolean
mid_character (char byte)
{
	return ((guchar) byte & 0xC0) == 0x80;
}

/* What a tool printed, as a terminal would leave it. Both redraw their
   progress with backspaces, which would otherwise pile up for as long as the
   job runs. */
static void
take_output (ArcToolOutput *output,
	     const char    *buffer,
	     gsize          count)
{
	GString *text;
	gsize i;

	if (output->text == NULL) {
		output->text = g_string_new (NULL);
	}
	text = output->text;

	for (i = 0; i < count; i++) {
		if (buffer[i] != '\b') {
			g_string_append_c (text, buffer[i]);
			if (text->len >= OUTPUT_LIMIT) {
				g_string_erase (text, 0, OUTPUT_LIMIT / 2);
				output->cut = TRUE;
			}
			continue;
		}

		/* One character back, not one byte, and never onto the line above. */
		while (text->len > 0 && text->str[text->len - 1] != '\n') {
			gboolean first_byte = !mid_character (text->str[text->len - 1]);

			g_string_truncate (text, text->len - 1);
			if (first_byte) {
				break;
			}
		}
	}
}

void
arc_tool_output_clear (ArcToolOutput *output)
{
	if (output->text != NULL) {
		g_string_free (output->text, TRUE);
	}
	output->text = NULL;
	output->cut = FALSE;
}

/* Returns: (transfer full): free with g_free */
char *
arc_tool_tail (const ArcToolOutput *output)
{
	const char *start;

	if (output->text == NULL) {
		return g_strdup ("");
	}

	start = output->text->str;
	if (output->text->len > TAIL_BYTES) {
		start += output->text->len - TAIL_BYTES;
		while (*start != '\0' && mid_character (*start)) {
			start++;
		}
	}

	return g_strstrip (g_strdup (start));
}

gboolean
arc_tool_percent (const char *text,
		  gsize       length,
		  int        *percent)
{
	gboolean found = FALSE;
	gsize i;

	for (i = 0; i < length; i++) {
		gsize start;
		int value;

		if (!g_ascii_isdigit (text[i])) {
			continue;
		}

		start = i;
		value = 0;
		while (i < length && g_ascii_isdigit (text[i])) {
			value = value * 10 + (text[i] - '0');
			if (value > 100) {
				value = 101;	/* too big to be a percentage */
			}
			i++;
		}

		if (i > start && i < length && text[i] == '%' && value <= 100) {
			*percent = value;
			found = TRUE;
		}
	}

	return found;
}

GSubprocessFlags
arc_tool_stderr_flag (void)
{
#ifdef G_OS_WIN32
	return G_SUBPROCESS_FLAGS_STDERR_PIPE;
#else
	return G_SUBPROCESS_FLAGS_STDERR_MERGE;
#endif
}

/* Read to the end even past the limit, or a tool with a lot to say would
   block on a full pipe. */
static gpointer
read_stderr (gpointer data)
{
	GInputStream *in = data;
	GString *text = g_string_new (NULL);
	char buffer[4096];
	gssize count;

	while ((count = g_input_stream_read (in, buffer, sizeof (buffer), NULL, NULL)) > 0) {
		if (text->len < OUTPUT_LIMIT) {
			g_string_append_len (text, buffer, MIN ((gsize) count, OUTPUT_LIMIT - text->len));
		}
	}

	g_object_unref (in);
	return g_string_free (text, FALSE);
}

/* Returns: (transfer full): hand it to arc_tool_stderr_finish, which joins it */
GThread *
arc_tool_stderr_start (const ArcHost *host,
		       ArcRun        *process)
{
	GInputStream *in = arc_run_stderr (host, process);

	if (in == NULL) {
		return NULL;
	}

	return g_thread_new ("tool-stderr", read_stderr, g_object_ref (in));
}

/* Returns: (transfer full): free with g_free */
char *
arc_tool_stderr_finish (GThread *reader)
{
	return reader != NULL ? g_thread_join (reader) : NULL;
}

/* Returns: (transfer full): free with arc_run_free */
ArcRun *
arc_tool_run (const ArcHost    *host,
	      char            **argv,
	      const char       *cwd,
	      GSubprocessFlags  extra_flags,
	      gboolean          pulses,
	      GCancellable     *cancellable,
	      ArcToolOutput    *output,
	      GError          **error)
{
	ArcRun *process;
	GInputStream *out;
	GThread *err_reader;
	char *err_text;
	char buffer[4096];

	process = arc_run_start (host, (const gchar * const *) argv, cwd,
				 extra_flags | G_SUBPROCESS_FLAGS_STDOUT_PIPE | arc_tool_stderr_flag (),
				 error);
	if (process == NULL) {
		return NULL;
	}

	out = arc_run_stdout (host, process);
	err_reader = arc_tool_stderr_start (host, process);

	while (TRUE) {
		gssize count = g_input_stream_read (out, buffer, sizeof (buffer),
						    cancellable, NULL);
		int percent = -1;

		if (count <= 0) {
			break;
		}

		take_output (output, buffer, (gsize) count);

		if (pulses) {
			arc_pulse (host);
		} else if (arc_tool_percent (buffer, (gsize) count, &percent)) {
			arc_fraction (host, percent, 100);
		}
	}

	if (g_cancellable_is_cancelled (cancellable)) {
		arc_run_force_exit (host, process);
	}

	err_text = arc_tool_stderr_finish (err_reader);
	if (err_text != NULL && err_text[0] != '\0') {
		if (output->text != NULL && output->text->len > 0 && output->text->str[output->text->len - 1] != '\n') {
			take_output (output, "\n", 1);
		}
		take_output (output, err_text, strlen (err_text));
	}
	g_free (err_text);

	return process;
}
