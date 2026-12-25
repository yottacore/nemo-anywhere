/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-tab-list.c - the tab list with sub-tabs in it.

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

/* Three levels of tabs. Each sub-tab is a row under its parent, indented a
 * step further per level. Every row on the way to the page showing is lit,
 * so a parent always has one sub-tab lit with it. Stepping goes through the
 * pages with nothing under them, in list order, wrapping, and skips what is
 * hidden. The page showing is the innermost one. Rows follow pages added,
 * hidden and retitled later, and either end can go first without the other
 * tripping on it. */

#include <config.h>

#include <stdlib.h>
#include <gtk/gtk.h>

#include <libnemo-private/nemo-tab-list.h>

#include "test-check.h"

static GtkWidget *
page (GtkWidget *stack, const char *title)
{
	GtkWidget *child = gtk_label_new (title);

	gtk_widget_show (child);
	gtk_stack_add_titled (GTK_STACK (stack), child, title, title);

	return child;
}

static GtkWidget *
sub_stack (GtkWidget *stack, const char *title)
{
	GtkWidget *child = gtk_stack_new ();

	gtk_widget_show (child);
	gtk_stack_add_titled (GTK_STACK (stack), child, title, title);

	return child;
}

static void
collect_rows (GtkWidget *widget, gpointer data)
{
	if (GTK_IS_LIST_BOX_ROW (widget)) {
		g_ptr_array_add (data, widget);
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), collect_rows, data);
	}
}

/* Rows as "title:indent", with a * on lit ones and - on hidden ones. */
static char *
describe (GtkWidget *list)
{
	GPtrArray *rows = g_ptr_array_new ();
	GString *out = g_string_new (NULL);
	int step = 0;
	guint i;

	collect_rows (list, rows);
	/* One step of indent is whatever the first indented row has. */
	for (i = 0; i < rows->len && step == 0; i++) {
		step = gtk_widget_get_margin_start (gtk_bin_get_child (GTK_BIN (rows->pdata[i])));
	}
	for (i = 0; i < rows->len; i++) {
		GtkWidget *row = rows->pdata[i];
		GtkWidget *label = gtk_bin_get_child (GTK_BIN (row));

		if (out->len > 0) {
			g_string_append_c (out, ' ');
		}
		g_string_append_printf (out, "%s%s%s:%d",
					gtk_widget_get_visible (row) ? "" : "-",
					(gtk_widget_get_state_flags (row) & GTK_STATE_FLAG_SELECTED) ? "*" : "",
					gtk_label_get_text (GTK_LABEL (label)),
					step > 0 ? gtk_widget_get_margin_start (label) / step : 0);
	}
	g_ptr_array_free (rows, TRUE);

	return g_string_free (out, FALSE);
}

static void
expect (GtkWidget *list, const char *wanted, int line)
{
	char *got = describe (list);

	if (g_strcmp0 (got, wanted) != 0) {
		g_printerr ("FAIL line %d:\n  got    %s\n  wanted %s\n", line, got, wanted);
		failures++;
	}
	g_free (got);
}

#define EXPECT(list, wanted) expect ((list), (wanted), __LINE__)

static GtkWidget *
row_for (GtkWidget *list, const char *title)
{
	GPtrArray *rows = g_ptr_array_new ();
	GtkWidget *found = NULL;
	guint i;

	collect_rows (list, rows);
	for (i = 0; i < rows->len && found == NULL; i++) {
		if (g_strcmp0 (gtk_label_get_text (GTK_LABEL (gtk_bin_get_child (rows->pdata[i]))), title) == 0) {
			found = rows->pdata[i];
		}
	}
	g_ptr_array_free (rows, TRUE);

	return found;
}

/* The label in that row. NULL, and a failure, when there's no such row. */
static GtkWidget *
label_of (GtkWidget *list, const char *title)
{
	GtkWidget *row = row_for (list, title);

	check (row != NULL);
	return row != NULL ? gtk_bin_get_child (GTK_BIN (row)) : NULL;
}

static void
click (GtkWidget *list, const char *title)
{
	GtkWidget *row = row_for (list, title);

	check (row != NULL);
	if (row != NULL) {
		g_signal_emit_by_name (gtk_widget_get_parent (row), "row-activated", row);
	}
}

/* A new list often gets the address of the one before it, and has to watch the stack all the same. */
static void
test_list_replaced (void)
{
	GtkWidget *stack = g_object_ref_sink (gtk_stack_new ());
	int i;

	page (stack, "A");
	for (i = 0; i < 20; i++) {
		GtkWidget *list = g_object_ref_sink (nemo_tab_list_new ());
		GtkWidget *added;

		nemo_tab_list_set_stack (NEMO_TAB_LIST (list), GTK_STACK (stack));
		EXPECT (list, "*A:0");
		added = page (stack, "B");
		EXPECT (list, "*A:0 B:0");
		gtk_widget_destroy (added);
		EXPECT (list, "*A:0");

		gtk_widget_destroy (list);
		g_object_unref (list);
	}
	gtk_widget_destroy (stack);
	g_object_unref (stack);
}

static int warned = 0;

static GLogWriterOutput
counting_writer (GLogLevelFlags level, const GLogField *fields, gsize n_fields, gpointer data)
{
	if (level & (G_LOG_LEVEL_WARNING | G_LOG_LEVEL_CRITICAL)) {
		warned++;
	}
	return g_log_writer_default (level, fields, n_fields, data);
}

/* The stack shows another page before the one going is off it. */
static void
test_showing_page_removed (void)
{
	GtkWidget *root = g_object_ref_sink (gtk_stack_new ());
	GtkWidget *list = g_object_ref_sink (nemo_tab_list_new ());
	GtkWidget *a, *b, *b1;
	int before;

	a = page (root, "A");
	b = sub_stack (root, "B");
	b1 = page (b, "B1");
	page (b, "B2");
	nemo_tab_list_set_stack (NEMO_TAB_LIST (list), GTK_STACK (root));
	EXPECT (list, "*A:0 B:0 B1:1 B2:1");

	before = warned;
	gtk_widget_destroy (a);
	EXPECT (list, "*B:0 *B1:1 B2:1");
	gtk_widget_destroy (b1);
	EXPECT (list, "*B:0 *B2:1");
	check (warned == before);

	gtk_widget_destroy (list);
	g_object_unref (list);
	gtk_widget_destroy (root);
	g_object_unref (root);
}

/* A, B with B1 and B2 in it, B2 with B2a and B2b, and C, in a window beside their list. */
typedef struct {
	GtkWidget *window, *root, *list;
	GtkWidget *b, *b1, *b2, *b2a, *c;
	GtkWidget *inner;	/* what's inside B2a */
} Pages;

static void
check_clicks_and_steps (Pages *pages)
{
	/* Indent: 0, 1 or 2 steps. */
	EXPECT (pages->list, "*A:0 B:0 B1:1 B2:1 B2a:2 B2b:2 C:0");

	/* A parent and its showing sub-tab are lit, at every depth. */
	click (pages->list, "B2b");
	EXPECT (pages->list, "A:0 *B:0 B1:1 *B2:1 B2a:2 *B2b:2 C:0");
	check (gtk_stack_get_visible_child (GTK_STACK (pages->root)) == pages->b);

	/* A parent opens on the sub-tab it last showed. */
	click (pages->list, "C");
	EXPECT (pages->list, "A:0 B:0 B1:1 B2:1 B2a:2 B2b:2 *C:0");
	click (pages->list, "B");
	EXPECT (pages->list, "A:0 *B:0 B1:1 *B2:1 B2a:2 *B2b:2 C:0");

	/* A change made to a stack from outside is shown too. */
	gtk_stack_set_visible_child (GTK_STACK (pages->b), pages->b1);
	EXPECT (pages->list, "A:0 *B:0 *B1:1 B2:1 B2a:2 B2b:2 C:0");

	/* Stepping walks the pages with nothing under them, and wraps. */
	check (nemo_tab_list_step (NEMO_TAB_LIST (pages->list), 1));
	EXPECT (pages->list, "A:0 *B:0 B1:1 *B2:1 *B2a:2 B2b:2 C:0");
	nemo_tab_list_step (NEMO_TAB_LIST (pages->list), 1);
	nemo_tab_list_step (NEMO_TAB_LIST (pages->list), 1);
	EXPECT (pages->list, "A:0 B:0 B1:1 B2:1 B2a:2 B2b:2 *C:0");
	nemo_tab_list_step (NEMO_TAB_LIST (pages->list), 1);
	EXPECT (pages->list, "*A:0 B:0 B1:1 B2:1 B2a:2 B2b:2 C:0");
	nemo_tab_list_step (NEMO_TAB_LIST (pages->list), -1);
	EXPECT (pages->list, "A:0 B:0 B1:1 B2:1 B2a:2 B2b:2 *C:0");
	nemo_tab_list_step (NEMO_TAB_LIST (pages->list), -1);
	EXPECT (pages->list, "A:0 *B:0 B1:1 *B2:1 B2a:2 *B2b:2 C:0");
}

/* A hidden page loses its row, and its sub-tabs theirs, and stepping
   passes it by. */
static void
check_hidden_pages (Pages *pages)
{
	gtk_widget_hide (pages->b1);
	gtk_widget_hide (pages->b2);
	EXPECT (pages->list, "A:0 *B:0 -B1:1 -B2:1 -B2a:2 -B2b:2 C:0");
	nemo_tab_list_step (NEMO_TAB_LIST (pages->list), 1);
	EXPECT (pages->list, "A:0 B:0 -B1:1 -B2:1 -B2a:2 -B2b:2 *C:0");
	nemo_tab_list_step (NEMO_TAB_LIST (pages->list), 1);
	nemo_tab_list_step (NEMO_TAB_LIST (pages->list), 1);
	EXPECT (pages->list, "A:0 *B:0 -B1:1 -B2:1 -B2a:2 -B2b:2 C:0");
	gtk_widget_show (pages->b1);
	gtk_widget_show (pages->b2);
	click (pages->list, "B2a");
	EXPECT (pages->list, "A:0 *B:0 B1:1 *B2:1 *B2a:2 B2b:2 C:0");
}

static void
check_labels (Pages *pages)
{
	/* The label for a widget is its innermost page's. */
	check (nemo_tab_list_get_label (NEMO_TAB_LIST (pages->list), pages->inner) == label_of (pages->list, "B2a"));
	check (nemo_tab_list_get_label (NEMO_TAB_LIST (pages->list), pages->c) == label_of (pages->list, "C"));
	check (nemo_tab_list_get_label (NEMO_TAB_LIST (pages->list), pages->window) == NULL);

	/* The page showing is the innermost one, sub-tabs followed down. */
	check (nemo_tab_list_get_page (NEMO_TAB_LIST (pages->list)) == pages->b2a);
	click (pages->list, "C");
	check (nemo_tab_list_get_page (NEMO_TAB_LIST (pages->list)) == pages->c);
	click (pages->list, "B");
	check (nemo_tab_list_get_page (NEMO_TAB_LIST (pages->list)) == pages->b2a);
}

/* Retitled, added and removed later. */
static void
check_changed_later (Pages *pages)
{
	GtkWidget *added;

	gtk_container_child_set (GTK_CONTAINER (pages->root), pages->c, "title", "See", NULL);
	EXPECT (pages->list, "A:0 *B:0 B1:1 *B2:1 *B2a:2 B2b:2 See:0");
	added = page (pages->b, "B3");
	EXPECT (pages->list, "A:0 *B:0 B1:1 *B2:1 *B2a:2 B2b:2 B3:1 See:0");
	gtk_widget_destroy (added);
	EXPECT (pages->list, "A:0 *B:0 B1:1 *B2:1 *B2a:2 B2b:2 See:0");
}

/* Sub-tabs under a switch they share, from a stack marked as sub-tabs.
   A stack inside a page that isn't marked is the page's own. */
static void
check_shared_switch (void)
{
	GtkWidget *root = gtk_stack_new ();
	GtkWidget *list = nemo_tab_list_new ();
	GtkWidget *y = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *shared = gtk_check_button_new_with_label ("shared");
	GtkWidget *marked = gtk_stack_new ();
	GtkWidget *z = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *unmarked = gtk_stack_new ();
	GtkWidget *y2;

	g_object_ref_sink (list);
	g_object_ref_sink (root);
	page (root, "X");
	gtk_style_context_add_class (gtk_widget_get_style_context (marked), NEMO_TAB_LIST_SUB_TABS);
	page (marked, "Y1");
	y2 = page (marked, "Y2");
	gtk_container_add (GTK_CONTAINER (y), shared);
	gtk_container_add (GTK_CONTAINER (y), marked);
	gtk_widget_show_all (y);
	gtk_stack_add_titled (GTK_STACK (root), y, "Y", "Y");
	page (unmarked, "Z1");
	page (unmarked, "Z2");
	gtk_container_add (GTK_CONTAINER (z), unmarked);
	gtk_widget_show_all (z);
	gtk_stack_add_titled (GTK_STACK (root), z, "Z", "Z");

	nemo_tab_list_set_stack (NEMO_TAB_LIST (list), GTK_STACK (root));
	EXPECT (list, "*X:0 Y:0 Y1:1 Y2:1 Z:0");
	nemo_tab_list_step (NEMO_TAB_LIST (list), 1);
	EXPECT (list, "X:0 *Y:0 *Y1:1 Y2:1 Z:0");
	nemo_tab_list_step (NEMO_TAB_LIST (list), 1);
	EXPECT (list, "X:0 *Y:0 Y1:1 *Y2:1 Z:0");
	nemo_tab_list_step (NEMO_TAB_LIST (list), 1);
	EXPECT (list, "X:0 Y:0 Y1:1 Y2:1 *Z:0");
	click (list, "Y");
	EXPECT (list, "X:0 *Y:0 Y1:1 *Y2:1 Z:0");
	check (nemo_tab_list_get_label (NEMO_TAB_LIST (list), shared) == label_of (list, "Y"));
	gtk_widget_hide (y2);
	EXPECT (list, "X:0 *Y:0 *Y1:1 -Y2:1 Z:0");

	gtk_widget_destroy (list);
	g_object_unref (list);
	gtk_widget_destroy (root);
	g_object_unref (root);
}

/* Nowhere to go with a single page. */
static void
check_single_page (void)
{
	GtkWidget *stack = gtk_stack_new ();
	GtkWidget *list = nemo_tab_list_new ();

	page (stack, "Only");
	g_object_ref_sink (list);
	nemo_tab_list_set_stack (NEMO_TAB_LIST (list), GTK_STACK (stack));
	check (!nemo_tab_list_step (NEMO_TAB_LIST (list), 1));

	/* The stack goes first, then the list. */
	g_object_ref_sink (stack);
	gtk_widget_destroy (stack);
	g_object_unref (stack);
	check (nemo_tab_list_get_stack (NEMO_TAB_LIST (list)) == NULL);
	check (!nemo_tab_list_step (NEMO_TAB_LIST (list), 1));
	gtk_widget_destroy (list);
	g_object_unref (list);
}

int
main (int argc, char *argv[])
{
	GtkWidget *box;
	Pages pages;

	if (!gtk_init_check (&argc, &argv)) {
		g_print ("SKIP: no display\n");
		return 77;
	}

	g_log_set_writer_func (counting_writer, NULL, NULL);

	pages.root = gtk_stack_new ();
	page (pages.root, "A");
	pages.b = sub_stack (pages.root, "B");
	pages.b1 = page (pages.b, "B1");
	pages.b2 = sub_stack (pages.b, "B2");
	pages.inner = gtk_button_new_with_label ("inside B2a");
	pages.b2a = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
	gtk_container_add (GTK_CONTAINER (pages.b2a), pages.inner);
	gtk_widget_show_all (pages.b2a);
	gtk_stack_add_titled (GTK_STACK (pages.b2), pages.b2a, "B2a", "B2a");
	page (pages.b2, "B2b");
	pages.c = page (pages.root, "C");

	pages.list = nemo_tab_list_new ();
	nemo_tab_list_set_stack (NEMO_TAB_LIST (pages.list), GTK_STACK (pages.root));
	check (nemo_tab_list_get_stack (NEMO_TAB_LIST (pages.list)) == GTK_STACK (pages.root));

	box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_container_add (GTK_CONTAINER (box), pages.list);
	gtk_container_add (GTK_CONTAINER (box), pages.root);
	pages.window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	gtk_container_add (GTK_CONTAINER (pages.window), box);
	gtk_widget_show_all (pages.window);

	/* The theme draws it as GtkStackSidebar. */
	check (g_strcmp0 (gtk_widget_class_get_css_name (GTK_WIDGET_GET_CLASS (pages.list)), "stacksidebar") == 0);

	check_clicks_and_steps (&pages);
	check_hidden_pages (&pages);
	check_labels (&pages);
	check_changed_later (&pages);
	check_shared_switch ();
	check_single_page ();

	/* And here the list goes first, then the stack. */
	gtk_widget_destroy (pages.list);
	gtk_stack_set_visible_child (GTK_STACK (pages.root), pages.c);
	gtk_widget_hide (pages.b);
	page (pages.root, "D");
	gtk_widget_destroy (pages.window);

	test_list_replaced ();
	test_showing_page_removed ();

	if (failures > 0) {
		g_printerr ("%d check(s) failed\n", failures);
		return EXIT_FAILURE;
	}
	g_print ("PASS\n");
	return EXIT_SUCCESS;
}
