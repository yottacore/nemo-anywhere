/* How a path in a tab gets shorter when the row runs out of room, and which tab
 * gives up room first. The root and the folder's own name have to survive every
 * step, or 2 tabs stop being told apart. */

#include <config.h>

#include <stdlib.h>
#include <string.h>
#include <glib.h>

#include <libnemo-private/nemo-file-utilities.h>

#include "test-check.h"

/* The narrowest a tab gets, and the most a tab behind the front one does. */
#define TAB_MIN 50
#define TAB_CAP 400

typedef struct {
	const char *path;
	char        separator;
	const char *home;
	const char *want[5];
} FormsCase;

static const FormsCase forms_cases[] = {
	{ "C:\\Users\\somebody\\data\\prs\\dev", '\\', NULL,
	  { "C:\\Users\\somebody\\data\\prs\\dev", "C:\\Users\\somebody\\...\\dev", "C:\\Users\\...\\dev", "C:\\...\\dev" } },
	/* A hidden folder keeps the letter after its dot, and a path under home reads as ~ once it is being shortened. */
	{ "/home/somebody/.config/nemo-anywhere/x", '/', "/home/somebody",
	  { "/home/somebody/.config/nemo-anywhere/x", "~/.config/nemo-anywhere/x", "~/.config/.../x", "~/.../x" } },
	/* A folder that only shares home's prefix isn't under it. */
	{ "/home/somebodyelse/a", '/', "/home/somebody", { "/home/somebodyelse/a", "/home/.../a", "/.../a" } },
	{ "/home/somebody", '/', "/home/somebody/", { "/home/somebody", "~" } },
	/* Two folders can't be beaten by an ellipsis. */
	{ "C:\\a\\project", '\\', NULL, { "C:\\a\\project" } },
	{ "C:\\", '\\', NULL, { "C:\\" } },
	/* A share's root is the server and the share together. */
	{ "\\\\box\\share\\team\\docs\\old", '\\', NULL,
	  { "\\\\box\\share\\team\\docs\\old", "\\\\box\\share\\team\\...\\old", "\\\\box\\share\\...\\old" } },
	/* Initials only turn up where the folder names are shorter than the ellipsis that would replace them. */
	{ "/home/somebody", '/', NULL, { "/home/somebody", "/.../somebody", "/h/somebody" } },
	{ NULL, '/', NULL, { NULL } },
};

static void
check_forms (const FormsCase *test)
{
	gchar **got = nemo_path_forms (test->path, test->separator, test->home);
	gchar *got_text = g_strjoinv (" | ", got);
	gchar *want_text = g_strjoinv (" | ", (gchar **) test->want);

	if (g_strcmp0 (got_text, want_text) != 0) {
		g_printerr ("FAIL: %s\n  got:    %s\n  wanted: %s\n", test->path != NULL ? test->path : "(none)", got_text, want_text);
		failures++;
	}

	g_free (got_text);
	g_free (want_text);
	g_strfreev (got);
}

/* Every form keeps the root and the last name, and each is shorter than the one
   before it. Every path here is long enough to have a short form. */
static void
check_invariants (const char *path, char separator, const char *home,
		  const char *root, const char *name)
{
	gchar **got = nemo_path_forms (path, separator, home);
	guint i;

	if (g_strv_length (got) < 2) {
		g_printerr ("FAIL: %s got no shorter form\n", path);
		failures++;
	}

	for (i = 0; got[i] != NULL; i++) {
		if (!g_str_has_prefix (got[i], root) || !g_str_has_suffix (got[i], name)) {
			g_printerr ("FAIL: %s lost its root or name in %s\n", path, got[i]);
			failures++;
		}
		if (i > 0 && g_utf8_strlen (got[i], -1) >= g_utf8_strlen (got[i - 1], -1)) {
			g_printerr ("FAIL: %s is not shorter than %s\n", got[i], got[i - 1]);
			failures++;
		}
	}

	g_strfreev (got);
}

/* counts is how many forms each tab has, with their widths in the same place. Up to the first 0. */
typedef struct {
	const char *name;
	gint        widths[3][3];
	guint       counts[4];
	guint       front;
	gint        room;
	guint       want[3];
} FitCase;

static const FitCase fit_cases[] = {
	/* Each tab keeps its full path. */
	{ "room for all", { { 300, 120, 60 }, { 200, 100, 50 } }, { 3, 3 }, 0, 1000, { 0, 0 } },
	/* A tab behind the front one is capped whatever room the row has. */
	{ "behind and over the cap", { { 300, 120, 60 }, { 500, 100, 50 } }, { 3, 3 }, 0, 1000, { 0, 1 } },
	/* The tab in front isn't capped: its whole path stands while the row has room for it. */
	{ "in front and over the cap", { { 500, 120, 60 }, { 200, 100, 50 } }, { 3, 3 }, 0, 1000, { 0, 0 } },
	/* The 2 behind shorten together, and stop as soon as the one in front can show its whole path. */
	{ "crowded", { { 600, 200, 80 }, { 300, 120, 60 }, { 350, 130, 70 } }, { 3, 3, 3 }, 0, 900, { 0, 1, 1 } },
	{ "more crowded", { { 600, 200, 80 }, { 300, 120, 60 }, { 350, 130, 70 } }, { 3, 3, 3 }, 0, 800, { 0, 2, 2 } },
	/* The tabs behind take the same step, so one of them being over the cap shortens the other as well. */
	{ "behind in step", { { 600, 200, 80 }, { 300, 130, 70 }, { 500, 120, 60 } }, { 3, 3, 3 }, 0, 5000, { 0, 1, 1 } },
	/* Tighter still: the tab in front gives way once the others have nothing left to give. */
	{ "front gives way last", { { 600, 200, 80 }, { 300, 120, 60 } }, { 3, 3 }, 0, 300, { 1, 2 } },
	/* The front tab is wherever the user left it, not always the first. */
	{ "front is the second tab", { { 300, 120, 60 }, { 600, 200, 80 } }, { 3, 3 }, 1, 700, { 2, 0 } },
	/* No cap, and nothing to shorten but itself. */
	{ "one tab", { { 300, 120, 60 } }, { 3 }, 0, 100, { 2 } },
	/* Nothing short enough: every tab ends at its last form and the row scrolls. */
	{ "no room at all", { { 300, 120, 60 }, { 40 } }, { 3, 1 }, 0, 10, { 2, 0 } },
	/* A tab already at the narrowest a tab gets would save nothing by being shortened, so it keeps its whole path. */
	{ "already narrow", { { 300, 120, 60 }, { 45, 30 } }, { 3, 2 }, 0, 10, { 2, 0 } },
};

static void
check_fit (const FitCase *test)
{
	const gint *widths[3];
	guint chosen[3];
	guint count, i;

	for (count = 0; test->counts[count] != 0; count++) {
		widths[count] = test->widths[count];
	}
	nemo_path_forms_fit (count, widths, test->counts, test->front, TAB_MIN, TAB_CAP, test->room, chosen);
	for (i = 0; i < count; i++) {
		if (chosen[i] != test->want[i]) {
			g_printerr ("FAIL: %s: tab %u took form %u (wanted %u)\n", test->name, i, chosen[i], test->want[i]);
			failures++;
		}
	}
}

/* What the window title asks: the longest that fits, or the shortest when none of them does. */
static void
check_title_width (void)
{
	const gint widths[] = { 300, 120, 60 };

	check (nemo_path_form_for_width (widths, 3, 1000) == 0);
	check (nemo_path_form_for_width (widths, 3, 200) == 1);
	check (nemo_path_form_for_width (widths, 3, 60) == 2);
	check (nemo_path_form_for_width (widths, 3, 10) == 2);
}

int
main (void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (forms_cases); i++) {
		check_forms (&forms_cases[i]);
	}

	/* Windows spelled with forward slashes, which the separator preference allows. */
	check_invariants ("C:/Users/somebody/data/prs/dev/github.com/someone/nemo-anywhere/github",
			  '/', NULL, "C:/", "/github");
	check_invariants ("/mnt/zfs/zf10/0-0/users/somebody/data/prs/dev/github.com/someone/nemo-anywhere",
			  '/', NULL, "/", "/nemo-anywhere");
	check_invariants ("/\xc3\xa9t\xc3\xa9/\xc3\xa0/b/c/d/\xc3\xa9t\xc3\xa9", '/', NULL, "/", "/\xc3\xa9t\xc3\xa9");

	for (i = 0; i < G_N_ELEMENTS (fit_cases); i++) {
		check_fit (&fit_cases[i]);
	}
	check_title_width ();

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("path-forms: all checks passed\n");
	return EXIT_SUCCESS;
}
