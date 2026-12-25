/* Searching from the window's own search bar, for a preloaded probe, and counting the loads it sets going. */

#ifndef TEST_PROBE_SEARCH_H
#define TEST_PROBE_SEARCH_H

#include <gtk/gtk.h>

#include "test-probe.h"

/* The file name entry, the first one in the bar, or NULL with no bar up. window can be NULL. */
static inline GtkEntry *
test_probe_search_entry (GtkWidget *window)
{
	GtkWidget *bar = window != NULL ? test_probe_find (window, "NemoQueryEditor", TRUE) : NULL;
	GtkWidget *entry = bar != NULL ? test_probe_find (bar, "GtkEntry", TRUE) : NULL;

	return entry != NULL ? GTK_ENTRY (entry) : NULL;
}

/* Types the query and presses Enter. The bar has to be up. */
static inline void
test_probe_search (GtkWidget *window, const char *text)
{
	GtkEntry *entry = test_probe_search_entry (window);

	gtk_entry_set_text (entry, text);
	g_signal_emit_by_name (entry, "activate");
}

static inline gboolean
test_probe_load_cb (G_GNUC_UNUSED GSignalInvocationHint *hint, G_GNUC_UNUSED guint n_params, G_GNUC_UNUSED const GValue *params, gpointer data)
{
	(*(guint *) data)++;
	return TRUE;
}

/* Adds one to loads each time a folder view starts to load, from here on. A window has to be up first. */
static inline void
test_probe_count_loads (guint *loads)
{
	g_signal_add_emission_hook (g_signal_lookup ("begin_loading", g_type_from_name ("NemoView")), 0, test_probe_load_cb, loads, NULL);
}

#endif /* TEST_PROBE_SEARCH_H */
