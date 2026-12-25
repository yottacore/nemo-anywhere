/* -*- Mode: C; indent-tabs-mode: t; c-basic-offset: 8; tab-width: 8 -*- */

/* test-nemo-connecting.c - the window says it is connecting while a share
   mounts, fades and takes no input but Escape meanwhile, and Escape stops
   it.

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

/* After an smb:// address was typed, nothing showed that the app was working
 * on it until a login prompt or the share turned up (2026100816170921). First
 * the host the sign names is checked for a set of addresses, then the built
 * program runs with test-nemo-connecting-probe preloaded, which stalls the
 * mount and looks at the window while it waits.
 *
 * Needs the built program (argv[1]), the probe (argv[2]) and a display. Linux
 * and FreeBSD only, since it works by LD_PRELOAD. */

#include <config.h>

#include <stdlib.h>

#include <gio/gio.h>
#include <glib/gstdio.h>

#include <libnemo-private/nemo-share.h>

#include "test-scratch.h"
#include "test-check.h"
#if defined (__linux__) || defined (__FreeBSD__)
#include "test-preload.h"
#endif

/* NULL where the visit stays on this machine. */
static void
check_host (const char *uri, const char *want)
{
	GFile *location = g_file_new_for_uri (uri);
	char *host = nemo_share_host_to_reach (location);

	if (g_strcmp0 (host, want) != 0) {
		g_printerr ("FAIL host of %s: got %s, expected %s\n", uri,
			    host != NULL ? host : "(none)", want != NULL ? want : "(none)");
		failures++;
	}
	g_free (host);
	g_object_unref (location);
}

static void
check_hosts (void)
{
	char *root = test_scratch_dir ("nemo-connecting-share-XXXXXX", NULL);
	char *inside = g_build_filename (root, "deep", NULL);
	const char *roots[] = { root, NULL };
	GFile *file;
	char *host;

	check_host ("smb://fakehost/share", "fakehost");
	check_host ("smb://DOMAIN;someone@fakehost/share/folder", "fakehost");
	check_host ("sftp://someone@[::1]:2222/home", "::1");
	check_host ("ftp://someone:pa%40ss@ftp.example.com/pub", "ftp.example.com");
	check_host ("dav://web%2Dbox/files", "web-box");
	check_host ("network:///", "");
	check_host ("smb:///", "");
	check_host ("trash:///", NULL);
	check_host ("recent:///", NULL);
	check_host ("mtp://Phone_1234/", NULL);
	check_host ("file:///", NULL);

	/* A mounted share has no server in its path, so the sign names the mount. */
	nemo_share_set_roots_for_test (roots);
	file = g_file_new_for_path (inside);
	host = nemo_share_host_to_reach (file);
	check (g_strcmp0 (host, root) == 0);
	g_free (host);
	g_object_unref (file);
	nemo_share_set_roots_for_test (NULL);

	file = g_file_new_for_path (inside);
	host = nemo_share_host_to_reach (file);
	check (host == NULL);
	g_free (host);
	g_object_unref (file);

	g_free (inside);
	g_free (root);
}

#if defined (__linux__) || defined (__FreeBSD__)
static void
run_window (const char *exe, const char *probe)
{
	g_autofree char *root = test_scratch_dir ("nemo-connecting-XXXXXX", NULL);
	g_autofree char *folder = g_build_filename (root, "start", NULL);
	g_autofree char *file = g_build_filename (folder, "a.txt", NULL);
	g_autofree char *out = g_build_filename (root, "connecting.txt", NULL);
	g_autofree char *text = NULL;
	char **envp;
	GPid pid;

	check (g_mkdir_with_parents (folder, 0700) == 0);
	check (g_file_set_contents (file, "a", -1, NULL));

	envp = test_scratch_environ (root);
	/* No gvfs, so smb:// goes nowhere but the probe. */
	envp = g_environ_setenv (envp, "GIO_USE_VFS", "local", TRUE);
	envp = g_environ_setenv (envp, "NEMO_CONNECTING_OUT", out, TRUE);
	pid = test_preload_start (exe, probe, "800x600", folder, envp);
	if (pid == 0) {
		return;
	}

	/* The probe gives its first step 30 seconds, and the other 14 have 10 each. */
	text = test_preload_wait (pid, out, 180);
	test_preload_results (NULL, text, 18);
	test_stop (pid);
}
#endif

int
main (G_GNUC_UNUSED int argc, G_GNUC_UNUSED char *argv[])
{
#if defined (__linux__) || defined (__FreeBSD__)
	/* The click and drop checks go by what is under the pointer. Before any
	 * scratch dir, since a relaunch never cleans up after this copy. */
	if (argc >= 3) {
		test_own_display (argc, argv, "1280x900x24");
	}
#endif

	check_hosts ();

#if !defined (__linux__) && !defined (__FreeBSD__)
	g_print ("SKIP: drives the program through LD_PRELOAD, which is Linux and FreeBSD only here\n");
	return failures > 0 ? EXIT_FAILURE : 77;
#else
	if (argc < 3) {
		g_printerr ("usage: %s <nemo-anywhere> <probe module>\n", argv[0]);
		return 1;
	}
	if (g_getenv ("DISPLAY") == NULL) {
		g_print ("SKIP: no display\n");
		return failures > 0 ? EXIT_FAILURE : 77;
	}

	run_window (argv[1], argv[2]);

	if (failures > 0) {
		g_printerr ("%d failure(s)\n", failures);
		return EXIT_FAILURE;
	}

	g_print ("OK\n");
	return EXIT_SUCCESS;
#endif
}
