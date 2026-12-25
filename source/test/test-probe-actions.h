/* The program's actions by name, for a preloaded probe. Including this puts a stand-in for gtk_ui_manager_new in front of GTK's, which notes every manager the program makes. */

#ifndef TEST_PROBE_ACTIONS_H
#define TEST_PROBE_ACTIONS_H

#include <dlfcn.h>

#include <gtk/gtk.h>

#ifndef RTLD_NEXT
#error "define _GNU_SOURCE before the first include"
#endif

static GList *test_probe_managers;

static inline void
test_probe_manager_gone_cb (G_GNUC_UNUSED gpointer data, GObject *gone)
{
	test_probe_managers = g_list_remove (test_probe_managers, gone);
}

GtkUIManager *
gtk_ui_manager_new (void)
{
	static GtkUIManager *(*real) (void);
	GtkUIManager *manager;

	if (real == NULL) {
		*(void **) &real = dlsym (RTLD_NEXT, "gtk_ui_manager_new");
	}
	manager = real ();
	test_probe_managers = g_list_prepend (test_probe_managers, manager);
	g_object_weak_ref (G_OBJECT (manager), test_probe_manager_gone_cb, NULL);

	return manager;
}

G_GNUC_BEGIN_IGNORE_DEPRECATIONS

/* The first action of that name, sensitive or not, or NULL. */
static inline GtkAction *
test_probe_action (const char *name)
{
	GtkAction *action = NULL;
	GList *m, *g;

	for (m = test_probe_managers; m != NULL && action == NULL; m = m->next) {
		for (g = gtk_ui_manager_get_action_groups (m->data); g != NULL && action == NULL; g = g->next) {
			action = gtk_action_group_get_action (g->data, name);
		}
	}

	return action;
}

/* Runs the first sensitive action of that name. FALSE when there is none. */
static inline gboolean
test_probe_activate (const char *name)
{
	GList *m, *g;

	for (m = test_probe_managers; m != NULL; m = m->next) {
		for (g = gtk_ui_manager_get_action_groups (m->data); g != NULL; g = g->next) {
			GtkAction *action = gtk_action_group_get_action (g->data, name);

			if (action != NULL && gtk_action_is_sensitive (action)) {
				gtk_action_activate (action);
				return TRUE;
			}
		}
	}

	return FALSE;
}

G_GNUC_END_IGNORE_DEPRECATIONS

#endif /* TEST_PROBE_ACTIONS_H */
