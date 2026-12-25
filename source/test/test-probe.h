/* What the probes preloaded into the program share: the file they report to, finding a widget, and a limit that fits a slow box. GTK only, since a probe links nothing of ours. */

#ifndef TEST_PROBE_H
#define TEST_PROBE_H

#include <stdio.h>

#include <gtk/gtk.h>

/* Opens the file the variable names, or NULL when it isn't set. Anything the program starts would load the probe too, and empty the file, so the variable and LD_PRELOAD are unset. Copy any other variable first. */
static inline FILE *
test_probe_open (const char *variable)
{
	const char *path = g_getenv (variable);
	FILE *out;

	if (path == NULL) {
		return NULL;
	}
	// codeql[cpp/world-writable-file-creation] a test's own scratch file
	out = fopen (path, "w");
	g_unsetenv (variable);
	g_unsetenv ("LD_PRELOAD");

	return out;
}

static inline void
test_probe_report (FILE *out, gboolean passed, const char *what)
{
	fprintf (out, "%s %s\n", passed ? "ok" : "FAIL", what);
	fflush (out);
}

/* What the driver waits for. */
static inline void
test_probe_finish (FILE *out)
{
	fprintf (out, "done\n");
	fflush (out);
}

/* By name, since the program's types aren't linked here. FALSE when no such type is registered. */
static inline gboolean
test_probe_is_a (gpointer object, const char *type_name)
{
	GType type = g_type_from_name (type_name);

	return type != 0 && object != NULL && g_type_is_a (G_OBJECT_TYPE (object), type);
}

/* The last mapped toplevel of that type, or NULL. */
static inline GtkWidget *
test_probe_window (const char *type_name)
{
	GList *toplevels = gtk_window_list_toplevels ();
	GtkWidget *found = NULL;
	GList *l;

	for (l = toplevels; l != NULL; l = l->next) {
		if (test_probe_is_a (l->data, type_name) && gtk_widget_get_mapped (l->data)) {
			found = l->data;
		}
	}
	g_list_free (toplevels);

	return found;
}

typedef struct {
	const char *type_name;
	gboolean    mapped;
	GtkWidget  *found;
} TestProbeFind;

static inline void
test_probe_find_cb (GtkWidget *widget, gpointer data)
{
	TestProbeFind *find = data;

	if (find->found != NULL) {
		return;
	}
	if (test_probe_is_a (widget, find->type_name) && (!find->mapped || gtk_widget_get_mapped (widget))) {
		find->found = widget;
	} else if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), test_probe_find_cb, data);
	}
}

/* The first widget of that type at or below within, or NULL. With mapped, only one that's on screen. */
static inline GtkWidget *
test_probe_find (GtkWidget *within, const char *type_name, gboolean mapped)
{
	TestProbeFind find = { type_name, mapped, NULL };

	test_probe_find_cb (within, &find);
	return find.found;
}

/* ticks, times the slowness the driver measured, see test_scratch_environ. */
static inline int
test_probe_limit (int ticks)
{
	const char *slowness = g_getenv ("NEMO_TEST_SLOWNESS");

	return slowness != NULL ? (int) (ticks * MAX (1.0, g_ascii_strtod (slowness, NULL))) : ticks;
}

#endif /* TEST_PROBE_H */
