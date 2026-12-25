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

/* A widget's place on screen. */
static inline void
test_probe_screen_rect (GtkWidget *widget, GdkRectangle *rect)
{
	GtkWidget *toplevel = gtk_widget_get_toplevel (widget);
	int x = 0, y = 0;

	gdk_window_get_origin (gtk_widget_get_window (toplevel), &rect->x, &rect->y);
	gtk_widget_translate_coordinates (widget, toplevel, 0, 0, &x, &y);
	rect->x += x;
	rect->y += y;
	rect->width = gtk_widget_get_allocated_width (widget);
	rect->height = gtk_widget_get_allocated_height (widget);
}

typedef struct {
	const char *text;
	GtkWidget  *found;
} TestProbeLookup;

static inline void
test_probe_button_cb (GtkWidget *widget, gpointer data)
{
	TestProbeLookup *lookup = data;

	if (lookup->found != NULL) {
		return;
	}
	if (GTK_IS_BUTTON (widget) && gtk_widget_get_mapped (widget)) {
		G_GNUC_BEGIN_IGNORE_DEPRECATIONS
		GtkAction *action = gtk_activatable_get_related_action (GTK_ACTIVATABLE (widget));

		if (action != NULL && g_strcmp0 (gtk_action_get_name (action), lookup->text) == 0) {
			lookup->found = widget;
			return;
		}
		G_GNUC_END_IGNORE_DEPRECATIONS
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), test_probe_button_cb, data);
	}
}

/* The button on screen that runs the action of that name, or NULL. */
static inline GtkWidget *
test_probe_button (GtkWidget *within, const char *action)
{
	TestProbeLookup lookup = { action, NULL };

	test_probe_button_cb (within, &lookup);
	return lookup.found;
}

static inline void
test_probe_menu_item_cb (GtkWidget *widget, gpointer data)
{
	TestProbeLookup *lookup = data;

	if (lookup->found != NULL) {
		return;
	}
	if (GTK_IS_MENU_ITEM (widget) && gtk_widget_get_visible (widget) && g_strcmp0 (gtk_menu_item_get_label (GTK_MENU_ITEM (widget)), lookup->text) == 0) {
		lookup->found = widget;
		return;
	}
	if (GTK_IS_CONTAINER (widget)) {
		gtk_container_forall (GTK_CONTAINER (widget), test_probe_menu_item_cb, data);
	}
}

/* The first menu item with that label, underlines included, or NULL. Menus hang off their own toplevels, shown or not. */
static inline GtkWidget *
test_probe_menu_item (const char *label)
{
	GList *toplevels = gtk_window_list_toplevels ();
	TestProbeLookup lookup = { label, NULL };
	GList *l;

	for (l = toplevels; l != NULL && lookup.found == NULL; l = l->next) {
		test_probe_menu_item_cb (l->data, &lookup);
	}
	g_list_free (toplevels);

	return lookup.found;
}

/* Whether the menu's check or radio item with that label is on. */
static inline gboolean
test_probe_ticked (const char *label)
{
	GtkWidget *item = test_probe_menu_item (label);

	return GTK_IS_CHECK_MENU_ITEM (item) && gtk_check_menu_item_get_active (GTK_CHECK_MENU_ITEM (item));
}

/* Answers the delete question with its last button. FALSE when it isn't up. */
static inline gboolean
test_probe_answer_delete (void)
{
	GtkWidget *dialog = test_probe_window ("GtkMessageDialog");
	GList *buttons;
	char *text = NULL;
	gboolean asked;

	if (dialog == NULL) {
		return FALSE;
	}
	g_object_get (dialog, "text", &text, NULL);
	asked = text != NULL && g_str_has_prefix (text, "Are you sure you want to permanently delete");
	g_free (text);
	if (!asked) {
		return FALSE;
	}
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	buttons = gtk_container_get_children (GTK_CONTAINER (gtk_dialog_get_action_area (GTK_DIALOG (dialog))));
	G_GNUC_END_IGNORE_DEPRECATIONS
	if (buttons != NULL) {
		gtk_button_clicked (GTK_BUTTON (g_list_last (buttons)->data));
	}
	g_list_free (buttons);

	return TRUE;
}

/* Whether any column of the row is exactly that text. By the value's own type, since a column can be declared string and have something else in it. */
static inline gboolean
test_probe_row_has_text (GtkTreeModel *model, GtkTreeIter *iter, const char *text)
{
	gboolean found = FALSE;
	int column;

	for (column = 0; column < gtk_tree_model_get_n_columns (model) && !found; column++) {
		GValue value = G_VALUE_INIT;

		gtk_tree_model_get_value (model, iter, column, &value);
		found = G_VALUE_HOLDS_STRING (&value) && g_strcmp0 (g_value_get_string (&value), text) == 0;
		g_value_unset (&value);
	}

	return found;
}

/* Hands the program a button press or release at a place in one of its GDK windows. Every event gets its own time, so 2 clicks never read as a double. */
static inline void
test_probe_click (GdkWindow *window, GdkEventType type, guint button, int x, int y)
{
	GdkSeat *seat = gdk_display_get_default_seat (gdk_window_get_display (window));
	GdkEvent *event = gdk_event_new (type);
	int origin_x, origin_y;

	gdk_window_get_origin (window, &origin_x, &origin_y);
	event->button.window = g_object_ref (window);
	event->button.time = (guint32) (g_get_monotonic_time () / 1000);
	event->button.x = x;
	event->button.y = y;
	event->button.x_root = origin_x + x;
	event->button.y_root = origin_y + y;
	event->button.button = button;
	if (type == GDK_BUTTON_RELEASE) {
		event->button.state = GDK_BUTTON1_MASK << (button - 1);
	}
	gdk_event_set_device (event, gdk_seat_get_pointer (seat));
	gtk_main_do_event (event);
	gdk_event_free (event);
}

/* Hands the program a key press or release the way a real one comes, which is always at the toplevel. */
static inline void
test_probe_key (GtkWidget *toplevel, GdkEventType type, guint keyval, GdkModifierType state)
{
	GdkDisplay *display = gtk_widget_get_display (toplevel);
	GdkEvent *event = gdk_event_new (type);
	GdkKeymapKey *keys = NULL;
	gint n_keys = 0;

	event->key.window = g_object_ref (gtk_widget_get_window (toplevel));
	event->key.send_event = TRUE;
	event->key.time = GDK_CURRENT_TIME;
	event->key.keyval = keyval;
	event->key.state = state;
	if (gdk_keymap_get_entries_for_keyval (gdk_keymap_get_for_display (display), keyval, &keys, &n_keys) && n_keys > 0) {
		event->key.hardware_keycode = (guint16) keys[0].keycode;
		event->key.group = (guint8) keys[0].group;
	}
	g_free (keys);
	gdk_event_set_device (event, gdk_seat_get_keyboard (gdk_display_get_default_seat (display)));
	gtk_main_do_event (event);
	gdk_event_free (event);
}

/* ticks, times the slowness the driver measured, see test_scratch_environ. */
static inline int
test_probe_limit (int ticks)
{
	const char *slowness = g_getenv ("NEMO_TEST_SLOWNESS");

	return slowness != NULL ? (int) (ticks * MAX (1.0, g_ascii_strtod (slowness, NULL))) : ticks;
}

#endif /* TEST_PROBE_H */
