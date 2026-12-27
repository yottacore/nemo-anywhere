/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-big-properties-probe.c - Properties on every file of a big
   folder, timed from inside the program.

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

/* Preloaded into the program, which opens a folder of NEMO_BIGPROPS_ROWS rows in the list view. Selects them all and opens Properties with Alt+Enter. The window must come to show NEMO_BIGPROPS_FILES files and 1 folder, within NEMO_BIGPROPS_CPU_MS of the main thread's CPU. Writes "ok"/"FAIL" lines and "done" to NEMO_BIGPROPS_OUT. */

#include <stdlib.h>
#include <time.h>
#include <gtk/gtk.h>

#include "test-probe.h"

static FILE      *out;
static int        rows;
static int        max_cpu_ms;
static char      *files_text;
static GtkWidget *window;
static GtkWidget *props;
static int        waited;
static int        step;
static int        step_at;
static gint64     cpu_start;

typedef struct {
	const char *text;
	int         count;
} LabelCount;

static gint64
thread_cpu_us (void)
{
	struct timespec ts;

	clock_gettime (CLOCK_THREAD_CPUTIME_ID, &ts);
	return (gint64) ts.tv_sec * G_USEC_PER_SEC + ts.tv_nsec / 1000;
}

static void
count_labels_cb (GtkWidget *widget, gpointer data)
{
	LabelCount *labels = data;

	if (GTK_IS_LABEL (widget) && g_strcmp0 (gtk_label_get_text (GTK_LABEL (widget)), labels->text) == 0) {
		labels->count++;
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), count_labels_cb, data);
	}
}

static gboolean
shows (const char *text)
{
	LabelCount labels = { text, 0 };

	count_labels_cb (props, &labels);
	return labels.count > 0;
}

static gboolean
give_up (int limit, const char *what)
{
	if (waited - step_at <= test_probe_limit (limit)) {
		return G_SOURCE_CONTINUE;
	}
	test_probe_report (out, FALSE, what);
	test_probe_finish (out);
	return G_SOURCE_REMOVE;
}

static gboolean
tick (G_GNUC_UNUSED gpointer data)
{
	GtkWidget *list, *tree;
	GtkTreeModel *model;
	char *what;
	int cpu_ms;

	waited++;
	switch (step) {
	case 0:
		window = test_probe_window ("NemoWindow");
		list = window != NULL ? test_probe_find (window, "NemoListView", TRUE) : NULL;
		tree = list != NULL ? test_probe_find (list, "GtkTreeView", TRUE) : NULL;
		model = tree != NULL ? gtk_tree_view_get_model (GTK_TREE_VIEW (tree)) : NULL;
		if (model == NULL || gtk_tree_model_iter_n_children (model, NULL) != rows) {
			return give_up (600, "the list view showed the folder");
		}
		break;
	case 1:
		/* Let the folder settle before the clock starts. */
		if (waited - step_at < 20) {
			return G_SOURCE_CONTINUE;
		}
		gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_a, GDK_CONTROL_MASK);
		break;
	case 2:
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		cpu_start = thread_cpu_us ();
		test_probe_report (out, gtk_accel_groups_activate (G_OBJECT (window), GDK_KEY_Return, GDK_MOD1_MASK), "Alt+Enter is a shortcut in the window");
		break;
	case 3:
		props = test_probe_window ("NemoPropertiesWindow");
		if (props == NULL || !shows (files_text)) {
			return give_up (1200, "Properties opened and counted every file");
		}
		break;
	case 4:
		/* The updates that come after it opens count too. */
		if (waited - step_at < 10) {
			return G_SOURCE_CONTINUE;
		}
		cpu_ms = (int) ((thread_cpu_us () - cpu_start) / 1000);
		test_probe_report (out, shows (files_text), "Properties counted every file");
		test_probe_report (out, shows ("1"), "Properties counted the folder once");
		what = g_strdup_printf ("Properties on %d items took %d ms of CPU (under %d)", rows, cpu_ms, max_cpu_ms);
		test_probe_report (out, cpu_ms < max_cpu_ms, what);
		g_free (what);
		test_probe_finish (out);
		return G_SOURCE_REMOVE;
	}

	step++;
	step_at = waited;
	return G_SOURCE_CONTINUE;
}

__attribute__((constructor)) static void
start (void)
{
	const char *count = g_getenv ("NEMO_BIGPROPS_ROWS");
	const char *limit = g_getenv ("NEMO_BIGPROPS_CPU_MS");

	files_text = g_strdup (g_getenv ("NEMO_BIGPROPS_FILES"));
	if (count == NULL || limit == NULL || files_text == NULL) {
		return;
	}
	rows = atoi (count);
	max_cpu_ms = atoi (limit);
	out = test_probe_open ("NEMO_BIGPROPS_OUT");
	if (out == NULL) {
		return;
	}
	g_timeout_add (100, tick, NULL);
}
