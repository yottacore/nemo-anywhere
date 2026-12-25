/* The fence: a test may delete or move only inside its own folders.
 *
 * Its own folders are the cell the runner named in NEMO_TEST_SCRATCH (the
 * temp dir when a test is run by hand), plus every directory test_scratch_dir
 * made. On POSIX this file takes over unlink, rmdir, remove, rename, and their
 * at forms for the whole process, so GLib, GIO, SQLite, libarchive, and the
 * app's own code all go through it. On macOS that takes a dylib, see
 * FENCED below. On Windows it puts itself in front of the same calls in every
 * loaded module's import table. A refused call ends the test, since an error
 * that comes back is too easy to swallow.
 *
 * On Linux the bubblewrap jail in cicd/linux/jail.bash backs this up. On
 * the other boxes it's the only wall. A program the test starts, such as the
 * app itself, isn't fenced unless it is a test binary too.
 *
 * Two things outside go through all the same. A delete of something that
 * isn't there harms nothing, and fontconfig tries one on every font folder it
 * scans (2026102219444112). On Windows a move of the test's own item to a new
 * name in the user's Recycle Bin is how the shell recycles it, and the item
 * stays the test's own in there, to be put back or cleared. Anything else in
 * the bin is still refused. */

#define _GNU_SOURCE

#include <config.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
#include <sddl.h>
#else
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __FreeBSD__
#include <sys/types.h>
#include <sys/user.h>
#endif
#endif

#include "test-fence.h"

/* Room for every scratch dir a test makes. A few make a dozen. */
#define MAX_ROOTS 256

typedef enum {
	FENCE_DELETE,
	FENCE_MOVE,
	FENCE_ONTO,
	FENCE_REPLACE,
} FenceKind;

static const char *const kind_name[] = {
	[FENCE_DELETE]  = "delete",
	[FENCE_MOVE]    = "move",
	[FENCE_ONTO]    = "move onto",
	[FENCE_REPLACE] = "replace",
};

#ifndef _WIN32

/* GLib and the rest call these through the PLT, and the definitions below
   have to win over libc's there. A build with hidden visibility would keep
   them to this binary. */
#if defined(__GNUC__)
#define FENCE_EXPORT __attribute__ ((visibility ("default")))
#else
#define FENCE_EXPORT
#endif

/* Mach-O binds each library's imports to the library that had them at link
   time, so on macOS an unlink defined here would catch only the test's own
   calls, and GLib's would go straight to libSystem. There, this file is a
   dylib the test links, and dyld puts each FENCED call in front of the real
   one for every other image, through the __interpose section at the end.
   Calls made from inside this dylib still go to the real ones, so those are
   called by name. */
#ifdef __APPLE__
#define FENCE_FN static
#define FENCED(name) fence_##name
#else
#define FENCE_FN FENCE_EXPORT
#define FENCED(name) name
#endif

typedef int (*path_fn)      (const char *);
typedef int (*unlinkat_fn)  (int, const char *, int);
typedef int (*rename_fn)    (const char *, const char *);
typedef int (*renameat_fn)  (int, const char *, int, const char *);
#if defined(__linux__) || defined(__APPLE__)
typedef int (*renameat2_fn) (int, const char *, int, const char *, unsigned int);
#endif
#ifdef __APPLE__
typedef int (*renamex_fn)   (const char *, const char *, unsigned int);
#endif

static path_fn      real_unlink;
static path_fn      real_rmdir;
static path_fn      real_remove;
static unlinkat_fn  real_unlinkat;
static rename_fn    real_rename;
static renameat_fn  real_renameat;
#ifdef __linux__
static renameat2_fn real_renameat2;
#endif
#ifdef __APPLE__
static renamex_fn   real_renamex_np;
static renameat2_fn real_renameatx_np;
#endif

static char *roots[MAX_ROOTS];
static int n_roots;
static pthread_mutex_t roots_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;

#ifdef __APPLE__
/* dlsym hands back the FENCED call here too, RTLD_NEXT included. */
#define REAL_OF(name) (name)
#else
#define REAL_OF(name) real_of (#name)

static void *
real_of (const char *name)
{
	void *fn = dlsym (RTLD_NEXT, name);

	if (fn == NULL) {
		fprintf (stderr, "fence: no %s to call\n", name);
		abort ();
	}
	return fn;
}
#endif

static void
add_root (const char *dir)
{
	char canon[PATH_MAX];
	const char *use = dir;
	int i;

	if (dir == NULL || dir[0] != '/') {
		return;
	}
	if (realpath (dir, canon) != NULL) {
		use = canon;
	}
	/* Never the whole box, whatever the environment says. */
	if (strcmp (use, "/") == 0) {
		return;
	}

	pthread_mutex_lock (&roots_lock);
	for (i = 0; i < n_roots && strcmp (roots[i], use) != 0; i++) {
	}
	if (i == n_roots) {
		// codeql[cpp/memory-never-freed] kept for the life of the process
		if (n_roots < MAX_ROOTS && (roots[n_roots] = strdup (use)) != NULL) {
			n_roots++;
		} else {
			fprintf (stderr, "fence: no room for %s\n", dir);
		}
	}
	pthread_mutex_unlock (&roots_lock);
}

static void
init (void)
{
	const char *cell = getenv ("NEMO_TEST_SCRATCH");

	/* All of them now, so a call never has to look one up halfway. */
	real_unlink    = (path_fn)     REAL_OF (unlink);
	real_rmdir     = (path_fn)     REAL_OF (rmdir);
	real_remove    = (path_fn)     REAL_OF (remove);
	real_unlinkat  = (unlinkat_fn) REAL_OF (unlinkat);
	real_rename    = (rename_fn)   REAL_OF (rename);
	real_renameat  = (renameat_fn) REAL_OF (renameat);
#ifdef __linux__
	real_renameat2 = (renameat2_fn) REAL_OF (renameat2);
#endif
#ifdef __APPLE__
	real_renamex_np   = (renamex_fn)   REAL_OF (renamex_np);
	real_renameatx_np = (renameat2_fn) REAL_OF (renameatx_np);
#endif

	if (cell != NULL && cell[0] != '\0') {
		char *copy = strdup (cell);
		char *save = NULL;
		char *part;

		for (part = copy != NULL ? strtok_r (copy, ":", &save) : NULL; part != NULL;
		     part = strtok_r (NULL, ":", &save)) {
			add_root (part);
		}
		free (copy);
	} else {
		const char *tmp = getenv ("TMPDIR");

		add_root (tmp != NULL && tmp[0] == '/' ? tmp : "/tmp");
	}
}

#ifdef __APPLE__
static void check_in_front (void);
#endif

/* Runs before main, so a test is fenced from its first line. */
__attribute__ ((constructor)) static void
fence_start (void)
{
	pthread_once (&once, init);
#ifdef __APPLE__
	check_in_front ();
#endif
}

void
test_fence_start (void)
{
	fence_start ();
}

static int
dir_of_fd (int dirfd, char out[PATH_MAX])
{
	if (dirfd == AT_FDCWD) {
		return getcwd (out, PATH_MAX) != NULL;
	}
#if defined(__linux__)
	{
		char link[64];
		ssize_t n;

		snprintf (link, sizeof link, "/proc/self/fd/%d", dirfd);
		n = readlink (link, out, PATH_MAX - 1);
		if (n <= 0) {
			return 0;
		}
		out[n] = '\0';
		return out[0] == '/';
	}
#elif defined(__APPLE__)
	/* PATH_MAX is MAXPATHLEN here, the size F_GETPATH wants. */
	return fcntl (dirfd, F_GETPATH, out) == 0 && out[0] == '/';
#elif defined(__FreeBSD__) && defined(F_KINFO)
	{
		struct kinfo_file info;

		memset (&info, 0, sizeof info);
		info.kf_structsize = KINFO_FILE_SIZE;
		if (fcntl (dirfd, F_KINFO, &info) != 0 || info.kf_path[0] != '/') {
			return 0;
		}
		snprintf (out, PATH_MAX, "%s", info.kf_path);
		return 1;
	}
#else
	return 0;
#endif
}

/* Where a delete of path ends up: the folder it's in with every link resolved, plus its last name as it stands, since a delete takes the link and not what it points at. 1 when found. 0 when the folder isn't there to resolve, so the real call fails on its own. -1 when the folder of an open descriptor can't be named, or the joined path is too long to check, which are refused - the kernel limits only the path given, not cwd plus it. */
static int
resolve (int dirfd, const char *path, char out[PATH_MAX])
{
	char full[PATH_MAX], dir[PATH_MAX];
	char *slash, *name;
	size_t len;
	int n;

	if (path[0] == '/') {
		n = snprintf (full, sizeof full, "%s", path);
	} else {
		if (!dir_of_fd (dirfd, dir)) {
			return dirfd == AT_FDCWD ? 0 : -1;
		}
		n = snprintf (full, sizeof full, "%s/%s", dir, path);
	}
	if (n < 0 || (size_t) n >= sizeof full) {
		return -1;
	}

	len = strlen (full);
	while (len > 1 && full[len - 1] == '/') {
		full[--len] = '\0';
	}
	slash = strrchr (full, '/');
	if (slash == NULL) {
		return realpath (full, out) != NULL;
	}
	name = slash + 1;
	if (strcmp (name, ".") == 0 || strcmp (name, "..") == 0 || name[0] == '\0') {
		return realpath (full, out) != NULL;
	}

	if (slash == full) {
		snprintf (dir, sizeof dir, "/");
	} else {
		*slash = '\0';
		if (realpath (full, dir) == NULL) {
			return 0;
		}
	}
	n = snprintf (out, PATH_MAX, "%s/%s", strcmp (dir, "/") == 0 ? "" : dir, name);
	return n >= 0 && n < PATH_MAX ? 1 : -1;
}

static int
inside (const char *canon)
{
	int i, found = 0;

	pthread_mutex_lock (&roots_lock);
	for (i = 0; i < n_roots && !found; i++) {
		size_t len = strlen (roots[i]);

		found = strncmp (canon, roots[i], len) == 0 && (canon[len] == '/' || canon[len] == '\0');
	}
	pthread_mutex_unlock (&roots_lock);
	return found;
}

static void
refuse (const char *what, const char *path, const char *canon)
{
	int i;

	fprintf (stderr, "fence: refused to %s %s", what, path);
	if (canon != NULL && strcmp (canon, path) != 0) {
		fprintf (stderr, " (%s)", canon);
	}
	fprintf (stderr, ", which is outside this test's own folders:\n");
	for (i = 0; i < n_roots; i++) {
		fprintf (stderr, "fence:     %s\n", roots[i]);
	}
	abort ();
}

static int
is_gone (int dirfd, const char *path)
{
	struct stat info;
	int saved = errno;
	int gone = fstatat (dirfd, path, &info, AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT;

	errno = saved;
	return gone;
}

static void
fence (FenceKind kind, int dirfd, const char *path)
{
	char canon[PATH_MAX];
	int found;

	pthread_once (&once, init);
	if (path == NULL) {
		return;
	}
	found = resolve (dirfd, path, canon);
	if (found == 0 || (found > 0 && inside (canon)) || (kind == FENCE_DELETE && is_gone (dirfd, path))) {
		return;
	}
	refuse (kind_name[kind], path, found > 0 ? canon : NULL);
}

void
test_fence_allow (const char *dir)
{
	pthread_once (&once, init);
	add_root (dir);
}

int
test_fence_allows (const char *path)
{
	char canon[PATH_MAX];

	pthread_once (&once, init);
	return resolve (AT_FDCWD, path, canon) > 0 && inside (canon);
}

FENCE_FN int
FENCED (unlink) (const char *path)
{
	fence (FENCE_DELETE, AT_FDCWD, path);
	return real_unlink (path);
}

FENCE_FN int
FENCED (rmdir) (const char *path)
{
	fence (FENCE_DELETE, AT_FDCWD, path);
	return real_rmdir (path);
}

FENCE_FN int
FENCED (remove) (const char *path)
{
	fence (FENCE_DELETE, AT_FDCWD, path);
	return real_remove (path);
}

FENCE_FN int
FENCED (unlinkat) (int dirfd, const char *path, int flags)
{
	fence (FENCE_DELETE, dirfd, path);
	return real_unlinkat (dirfd, path, flags);
}

FENCE_FN int
FENCED (rename) (const char *from, const char *to)
{
	fence (FENCE_MOVE, AT_FDCWD, from);
	fence (FENCE_ONTO, AT_FDCWD, to);
	return real_rename (from, to);
}

FENCE_FN int
FENCED (renameat) (int from_dir, const char *from, int to_dir, const char *to)
{
	fence (FENCE_MOVE, from_dir, from);
	fence (FENCE_ONTO, to_dir, to);
	return real_renameat (from_dir, from, to_dir, to);
}

#ifdef __linux__
FENCE_EXPORT int
renameat2 (int from_dir, const char *from, int to_dir, const char *to, unsigned int flags)
{
	fence (FENCE_MOVE, from_dir, from);
	fence (FENCE_ONTO, to_dir, to);
	return real_renameat2 (from_dir, from, to_dir, to, flags);
}
#endif

#ifdef __APPLE__
/* With RENAME_SWAP both paths are moved, and both are already checked. */
static int
fence_renamex_np (const char *from, const char *to, unsigned int flags)
{
	fence (FENCE_MOVE, AT_FDCWD, from);
	fence (FENCE_ONTO, AT_FDCWD, to);
	return real_renamex_np (from, to, flags);
}

static int
fence_renameatx_np (int from_dir, const char *from, int to_dir, const char *to, unsigned int flags)
{
	fence (FENCE_MOVE, from_dir, from);
	fence (FENCE_ONTO, to_dir, to);
	return real_renameatx_np (from_dir, from, to_dir, to, flags);
}

/* The layout dyld reads: each entry puts the first call in front of the
   second for every image but this one. */
typedef struct {
	const void *mine;
	const void *real;
} Interpose;

#define INTERPOSE(name) { (const void *) fence_##name, (const void *) name }

__attribute__ ((used, section ("__DATA,__interpose"))) static const Interpose interposed[] = {
	INTERPOSE (unlink),
	INTERPOSE (rmdir),
	INTERPOSE (remove),
	INTERPOSE (unlinkat),
	INTERPOSE (rename),
	INTERPOSE (renameat),
	INTERPOSE (renamex_np),
	INTERPOSE (renameatx_np),
};

/* In the order above. */
static const char *const interposed_names[] = {
	"unlink", "rmdir", "remove", "unlinkat", "rename", "renameat", "renamex_np", "renameatx_np",
};

_Static_assert (sizeof interposed / sizeof interposed[0] == sizeof interposed_names / sizeof interposed_names[0],
		"one name per interposed call");

/* dyld skips the section without a word when it won't interpose, such as for
   a program it treats as restricted, or a dylib loaded after launch. dlsym
   gives the call the rest of the process gets, so a test that would run with
   no fence stops here instead. */
static void
check_in_front (void)
{
	size_t i;

	for (i = 0; i < sizeof interposed / sizeof interposed[0]; i++) {
		if (dlsym (RTLD_DEFAULT, interposed_names[i]) != interposed[i].mine) {
			fprintf (stderr, "fence: dyld didn't put the fence in front of %s, so this test would run unfenced\n",
				 interposed_names[i]);
			abort ();
		}
	}
}
#endif

#else /* _WIN32 */

/* Paths are compared in their final form, junctions and 8.3 names resolved,
   with no \\?\ in front. A path past this can't be checked, so it's refused. A \\?\ one can have 32767 characters, and Windows takes it. */
#define FENCE_PATH 4096

static wchar_t *roots[MAX_ROOTS];
static int n_roots;
static SRWLOCK roots_lock = SRWLOCK_INIT;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static SRWLOCK patch_lock = SRWLOCK_INIT;
static wchar_t *own_sid;
/* What the test recycled, as the $R path each item got in the bin. A test can
   recycle some hundreds. Under roots_lock. */
static wchar_t **binned;
static size_t n_binned, binned_room;

/* 1 when found, 0 when it can't be opened, -1 when its real path doesn't fit. */
static int
final_path (const wchar_t *path, wchar_t *out, DWORD size)
{
	HANDLE handle;
	DWORD n;

	handle = CreateFileW (path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
			      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
	if (handle == INVALID_HANDLE_VALUE) {
		return 0;
	}
	n = GetFinalPathNameByHandleW (handle, out, size, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	CloseHandle (handle);
	if (n == 0) {
		return 0;
	}
	if (n >= size) {
		return -1;
	}

	if (wcsncmp (out, L"\\\\?\\UNC\\", 8) == 0) {
		memmove (out + 2, out + 8, (wcslen (out + 8) + 1) * sizeof (wchar_t));
	} else if (wcsncmp (out, L"\\\\?\\", 4) == 0) {
		memmove (out, out + 4, (wcslen (out + 4) + 1) * sizeof (wchar_t));
	}
	return 1;
}

static void
add_root_w (const wchar_t *dir)
{
	wchar_t full[FENCE_PATH], canon[FENCE_PATH];
	const wchar_t *use;
	DWORD n;
	size_t len;
	int i;

	n = GetFullPathNameW (dir, FENCE_PATH, full, NULL);
	if (n == 0 || n >= FENCE_PATH) {
		return;
	}
	use = final_path (full, canon, FENCE_PATH) == 1 ? canon : full;
	len = wcslen (use);
	while (len > 0 && (use[len - 1] == L'\\' || use[len - 1] == L'/')) {
		len--;
	}
	/* A drive root isn't a scratch folder. */
	if (len <= 2) {
		return;
	}

	AcquireSRWLockExclusive (&roots_lock);
	for (i = 0; i < n_roots && !(wcslen (roots[i]) == len && _wcsnicmp (roots[i], use, len) == 0); i++) {
	}
	if (i == n_roots) {
		// codeql[cpp/memory-never-freed] kept for the life of the process
		if (n_roots < MAX_ROOTS && (roots[n_roots] = calloc (len + 1, sizeof (wchar_t))) != NULL) {
			memcpy (roots[n_roots], use, len * sizeof (wchar_t));
			n_roots++;
		} else {
			fprintf (stderr, "fence: no room for another folder\n");
		}
	}
	ReleaseSRWLockExclusive (&roots_lock);
}

static int
widen (UINT code_page, const char *text, wchar_t *out, int size)
{
	return text != NULL && MultiByteToWideChar (code_page, 0, text, -1, out, size) > 0;
}

/* Answers as the POSIX resolve does: 1 when found, 0 when the folder isn't there, -1 when the path or its folder's real one is too long to check. out is only set on 1. */
static int
resolve_w (const wchar_t *path, wchar_t out[FENCE_PATH])
{
	wchar_t full[FENCE_PATH], dir[FENCE_PATH];
	wchar_t *cut, *name;
	DWORD n;
	size_t len;
	int found, written;

	n = GetFullPathNameW (path, FENCE_PATH, full, NULL);
	if (n == 0) {
		return 0;
	}
	if (n >= FENCE_PATH) {
		return -1;
	}
	len = wcslen (full);
	while (len > 3 && (full[len - 1] == L'\\' || full[len - 1] == L'/') && full[len - 2] != L':') {
		full[--len] = L'\0';
	}
	cut = wcsrchr (full, L'\\');
	if (cut == NULL || cut[1] == L'\0') {
		return final_path (full, out, FENCE_PATH);
	}
	name = cut + 1;
	/* C: alone is the current folder on C:, not its root, so the parent of
	   C:\x keeps its backslash. out has it until the result goes there. */
	len = (size_t) (cut - full) + (cut > full && cut[-1] == L':' ? 1 : 0);
	memcpy (out, full, len * sizeof (wchar_t));
	out[len] = L'\0';
	found = final_path (out, dir, FENCE_PATH);
	if (found != 1) {
		return found;
	}
	len = wcslen (dir);
	written = _snwprintf (out, FENCE_PATH, L"%ls%ls%ls", dir,
			      len > 0 && dir[len - 1] == L'\\' ? L"" : L"\\", name);
	return written > 0 && written < FENCE_PATH ? 1 : -1;
}

static int
under_w (const wchar_t *canon, const wchar_t *root)
{
	size_t len = wcslen (root);

	return _wcsnicmp (canon, root, len) == 0 && (canon[len] == L'\\' || canon[len] == L'\0');
}

/* The item itself, anything in it, or the $I twin beside it. */
static int
in_binned (const wchar_t *canon)
{
	size_t i;

	for (i = 0; i < n_binned; i++) {
		size_t len = wcslen (binned[i]);
		size_t mark = (size_t) (wcsrchr (binned[i], L'\\') - binned[i]) + 2;

		if (under_w (canon, binned[i]) ||
		    (wcslen (canon) == len && canon[mark] == L'I' && _wcsnicmp (canon, binned[i], mark) == 0 &&
		     _wcsicmp (canon + mark + 1, binned[i] + mark + 1) == 0)) {
			return 1;
		}
	}
	return 0;
}

static int
inside_w (const wchar_t *canon)
{
	int i, found = 0;

	AcquireSRWLockShared (&roots_lock);
	for (i = 0; i < n_roots && !found; i++) {
		found = under_w (canon, roots[i]);
	}
	found = found || in_binned (canon);
	ReleaseSRWLockShared (&roots_lock);
	return found;
}

static void
refuse_w (const char *what, const wchar_t *path, const wchar_t *canon)
{
	int i;

	fprintf (stderr, "fence: refused to %s %ls", what, path);
	if (canon != NULL && wcscmp (canon, path) != 0) {
		fprintf (stderr, " (%ls)", canon);
	}
	fprintf (stderr, ", which is outside this test's own folders:\n");
	for (i = 0; i < n_roots; i++) {
		fprintf (stderr, "fence:     %ls\n", roots[i]);
	}
	fflush (stderr);
	/* abort() can stop on a dialog; this can't. 3 is what abort() exits with. */
	TerminateProcess (GetCurrentProcess (), 3);
}

static void fence_init (void);

static int
is_gone_w (const wchar_t *path)
{
	DWORD saved = GetLastError ();
	int gone = GetFileAttributesW (path) == INVALID_FILE_ATTRIBUTES &&
		   (GetLastError () == ERROR_FILE_NOT_FOUND || GetLastError () == ERROR_PATH_NOT_FOUND);

	SetLastError (saved);
	return gone;
}

/* X:\$Recycle.Bin\<this user's sid>\$R<name>, not there yet. The shell
   recycles that way, and its $I twin records where the item came from. Both are
   the test's own from then on. The source of the move was checked first. */
static int
recycled_w (const wchar_t *canon)
{
	static const wchar_t bin[] = L"$Recycle.Bin\\";
	size_t bin_len = sizeof bin / sizeof bin[0] - 1;
	size_t sid_len = own_sid != NULL ? wcslen (own_sid) : 0;
	const wchar_t *name;
	int ok = 0;

	if (sid_len == 0 || wcslen (canon) < 3 || canon[1] != L':' || canon[2] != L'\\' ||
	    _wcsnicmp (canon + 3, bin, bin_len) != 0) {
		return 0;
	}
	name = canon + 3 + bin_len;
	if (_wcsnicmp (name, own_sid, sid_len) != 0 || name[sid_len] != L'\\') {
		return 0;
	}
	name += sid_len + 1;
	if (wcsncmp (name, L"$R", 2) != 0 || wcschr (name, L'\\') != NULL || !is_gone_w (canon)) {
		return 0;
	}

	AcquireSRWLockExclusive (&roots_lock);
	if (n_binned == binned_room) {
		size_t room = binned_room > 0 ? binned_room * 2 : 64;
		wchar_t **grown = realloc (binned, room * sizeof *binned);

		if (grown != NULL) {
			binned = grown;
			binned_room = room;
		}
	}
	// codeql[cpp/memory-never-freed] kept for the life of the process
	if (n_binned < binned_room && (binned[n_binned] = _wcsdup (canon)) != NULL) {
		n_binned++;
		ok = 1;
	}
	ReleaseSRWLockExclusive (&roots_lock);
	return ok;
}

static void
fence_w (FenceKind kind, const wchar_t *path)
{
	wchar_t canon[FENCE_PATH];
	int found;

	fence_init ();
	if (path == NULL || (found = resolve_w (path, canon)) == 0 || (found == 1 && inside_w (canon)) ||
	    (kind == FENCE_DELETE && is_gone_w (path)) || (found == 1 && kind == FENCE_ONTO && recycled_w (canon))) {
		return;
	}
	refuse_w (kind_name[kind], path, found == 1 ? canon : NULL);
}

static void
fence_a (FenceKind kind, const char *path)
{
	wchar_t wide[FENCE_PATH];

	if (widen (CP_ACP, path, wide, FENCE_PATH)) {
		fence_w (kind, wide);
	}
}

/* Each hooked call, with the address it had in kernelbase and in kernel32. An
   import table may have either, depending on whether the module asked for
   kernel32 by name or for an API set. The real call is kernelbase's where it
   has one: kernel32's is often a stub that goes through kernel32's own import
   table, and a hook called from there would call itself. */
typedef struct {
	const char *name;
	void       *hook;
	void       *real;
	void       *also;
} Hook;

enum {
	H_DELETE_W, H_DELETE_A, H_RMDIR_W, H_RMDIR_A, H_MOVE_W, H_MOVE_A, H_MOVE_EX_W, H_MOVE_EX_A,
	H_MOVE_PROGRESS_W, H_MOVE_PROGRESS_A, H_REPLACE_W,
	N_HOOKS
};

static BOOL WINAPI hook_delete_w        (LPCWSTR path);
static BOOL WINAPI hook_delete_a        (LPCSTR path);
static BOOL WINAPI hook_rmdir_w         (LPCWSTR path);
static BOOL WINAPI hook_rmdir_a         (LPCSTR path);
static BOOL WINAPI hook_move_w          (LPCWSTR from, LPCWSTR to);
static BOOL WINAPI hook_move_a          (LPCSTR from, LPCSTR to);
static BOOL WINAPI hook_move_ex_w       (LPCWSTR from, LPCWSTR to, DWORD flags);
static BOOL WINAPI hook_move_ex_a       (LPCSTR from, LPCSTR to, DWORD flags);
static BOOL WINAPI hook_move_progress_w (LPCWSTR from, LPCWSTR to, LPPROGRESS_ROUTINE progress, LPVOID data, DWORD flags);
static BOOL WINAPI hook_move_progress_a (LPCSTR from, LPCSTR to, LPPROGRESS_ROUTINE progress, LPVOID data, DWORD flags);
static BOOL WINAPI hook_replace_w       (LPCWSTR replaced, LPCWSTR replacement, LPCWSTR backup, DWORD flags,
					 LPVOID exclude, LPVOID reserved);

static Hook hooks[N_HOOKS] = {
	[H_DELETE_W]        = { "DeleteFileW",           (void *) hook_delete_w,        NULL, NULL },
	[H_DELETE_A]        = { "DeleteFileA",           (void *) hook_delete_a,        NULL, NULL },
	[H_RMDIR_W]         = { "RemoveDirectoryW",      (void *) hook_rmdir_w,         NULL, NULL },
	[H_RMDIR_A]         = { "RemoveDirectoryA",      (void *) hook_rmdir_a,         NULL, NULL },
	[H_MOVE_W]          = { "MoveFileW",             (void *) hook_move_w,          NULL, NULL },
	[H_MOVE_A]          = { "MoveFileA",             (void *) hook_move_a,          NULL, NULL },
	[H_MOVE_EX_W]       = { "MoveFileExW",           (void *) hook_move_ex_w,       NULL, NULL },
	[H_MOVE_EX_A]       = { "MoveFileExA",           (void *) hook_move_ex_a,       NULL, NULL },
	[H_MOVE_PROGRESS_W] = { "MoveFileWithProgressW", (void *) hook_move_progress_w, NULL, NULL },
	[H_MOVE_PROGRESS_A] = { "MoveFileWithProgressA", (void *) hook_move_progress_a, NULL, NULL },
	[H_REPLACE_W]       = { "ReplaceFileW",          (void *) hook_replace_w,       NULL, NULL },
};

#define REAL(index, type) ((type) hooks[index].real)

typedef BOOL (WINAPI *DeleteW)  (LPCWSTR);
typedef BOOL (WINAPI *DeleteA)  (LPCSTR);
typedef BOOL (WINAPI *MoveW)    (LPCWSTR, LPCWSTR);
typedef BOOL (WINAPI *MoveA)    (LPCSTR, LPCSTR);
typedef BOOL (WINAPI *MoveExW)  (LPCWSTR, LPCWSTR, DWORD);
typedef BOOL (WINAPI *MoveExA)  (LPCSTR, LPCSTR, DWORD);
typedef BOOL (WINAPI *MoveProgW) (LPCWSTR, LPCWSTR, LPPROGRESS_ROUTINE, LPVOID, DWORD);
typedef BOOL (WINAPI *MoveProgA) (LPCSTR, LPCSTR, LPPROGRESS_ROUTINE, LPVOID, DWORD);
typedef BOOL (WINAPI *ReplaceW) (LPCWSTR, LPCWSTR, LPCWSTR, DWORD, LPVOID, LPVOID);

static BOOL WINAPI
hook_delete_w (LPCWSTR path)
{
	fence_w (FENCE_DELETE, path);
	return REAL (H_DELETE_W, DeleteW) (path);
}

static BOOL WINAPI
hook_delete_a (LPCSTR path)
{
	fence_a (FENCE_DELETE, path);
	return REAL (H_DELETE_A, DeleteA) (path);
}

static BOOL WINAPI
hook_rmdir_w (LPCWSTR path)
{
	fence_w (FENCE_DELETE, path);
	return REAL (H_RMDIR_W, DeleteW) (path);
}

static BOOL WINAPI
hook_rmdir_a (LPCSTR path)
{
	fence_a (FENCE_DELETE, path);
	return REAL (H_RMDIR_A, DeleteA) (path);
}

static BOOL WINAPI
hook_move_w (LPCWSTR from, LPCWSTR to)
{
	fence_w (FENCE_MOVE, from);
	fence_w (FENCE_ONTO, to);
	return REAL (H_MOVE_W, MoveW) (from, to);
}

static BOOL WINAPI
hook_move_a (LPCSTR from, LPCSTR to)
{
	fence_a (FENCE_MOVE, from);
	fence_a (FENCE_ONTO, to);
	return REAL (H_MOVE_A, MoveA) (from, to);
}

/* No destination with MOVEFILE_DELAY_UNTIL_REBOOT is a delete at boot. */
static BOOL WINAPI
hook_move_ex_w (LPCWSTR from, LPCWSTR to, DWORD flags)
{
	fence_w (FENCE_MOVE, from);
	fence_w (FENCE_ONTO, to);
	return REAL (H_MOVE_EX_W, MoveExW) (from, to, flags);
}

static BOOL WINAPI
hook_move_ex_a (LPCSTR from, LPCSTR to, DWORD flags)
{
	fence_a (FENCE_MOVE, from);
	fence_a (FENCE_ONTO, to);
	return REAL (H_MOVE_EX_A, MoveExA) (from, to, flags);
}

static BOOL WINAPI
hook_move_progress_w (LPCWSTR from, LPCWSTR to, LPPROGRESS_ROUTINE progress, LPVOID data, DWORD flags)
{
	fence_w (FENCE_MOVE, from);
	fence_w (FENCE_ONTO, to);
	return REAL (H_MOVE_PROGRESS_W, MoveProgW) (from, to, progress, data, flags);
}

static BOOL WINAPI
hook_move_progress_a (LPCSTR from, LPCSTR to, LPPROGRESS_ROUTINE progress, LPVOID data, DWORD flags)
{
	fence_a (FENCE_MOVE, from);
	fence_a (FENCE_ONTO, to);
	return REAL (H_MOVE_PROGRESS_A, MoveProgA) (from, to, progress, data, flags);
}

static BOOL WINAPI
hook_replace_w (LPCWSTR replaced, LPCWSTR replacement, LPCWSTR backup, DWORD flags, LPVOID exclude, LPVOID reserved)
{
	fence_w (FENCE_REPLACE, replaced);
	fence_w (FENCE_MOVE, replacement);
	fence_w (FENCE_ONTO, backup);
	return REAL (H_REPLACE_W, ReplaceW) (replaced, replacement, backup, flags, exclude, reserved);
}

static void
patch_module (HMODULE module)
{
	BYTE *base = (BYTE *) module;
	IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *) base;
	IMAGE_NT_HEADERS *nt;
	IMAGE_DATA_DIRECTORY imports;
	IMAGE_IMPORT_DESCRIPTOR *import;

	if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
		return;
	}
	nt = (IMAGE_NT_HEADERS *) (base + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE) {
		return;
	}
	imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (imports.VirtualAddress == 0) {
		return;
	}

	for (import = (IMAGE_IMPORT_DESCRIPTOR *) (base + imports.VirtualAddress); import->Name != 0; import++) {
		IMAGE_THUNK_DATA *thunk;

		for (thunk = (IMAGE_THUNK_DATA *) (base + import->FirstThunk); thunk->u1.Function != 0; thunk++) {
			void **slot = (void **) &thunk->u1.Function;
			size_t i;

			for (i = 0; i < N_HOOKS; i++) {
				MEMORY_BASIC_INFORMATION page;
				DWORD writable, old;

				if (hooks[i].real == NULL || (*slot != hooks[i].real && *slot != hooks[i].also)) {
					continue;
				}
				/* Some modules keep the table in a page of code, which
				   another thread may be running. */
				if (VirtualQuery (slot, &page, sizeof page) == 0) {
					break;
				}
				writable = page.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
							   PAGE_EXECUTE_WRITECOPY) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
				if (VirtualProtect (slot, sizeof *slot, writable, &old)) {
					*slot = hooks[i].hook;
					VirtualProtect (slot, sizeof *slot, old, &old);
				}
				break;
			}
		}
	}
}

/* The modules the real calls live in are left as they are, for the reason
   above Hook. */
static HMODULE real_homes[3];

static int
is_real_home (HMODULE module)
{
	return module == real_homes[0] || module == real_homes[1] || module == real_homes[2];
}

/* What the loader hands a load notification. Only the address is used. */
typedef struct {
	ULONG       flags;
	const void *full_name;
	const void *base_name;
	void       *base;
	ULONG       size;
} LoadNote;

typedef void (CALLBACK *LoadNoteFn) (ULONG reason, const LoadNote *note, void *context);
typedef LONG (NTAPI *RegisterFn) (ULONG flags, LoadNoteFn fn, void *context, void **cookie);

#define LOAD_NOTE_LOADED 1

/* A module loaded later has an import table of its own to patch. The loader
   says so once the module's imports are bound, holding its lock, and no other
   thread loads or unloads anything until this returns. Patching every module
   from LoadLibrary's return instead raced the loader: a module could be
   unloaded in the middle of the walk, or have its table written meanwhile,
   and a test died of an access violation now and then. */
static void CALLBACK
on_load (ULONG reason, const LoadNote *note, void *unused_context)
{
	(void) unused_context;

	if (reason != LOAD_NOTE_LOADED || note == NULL || note->base == NULL || is_real_home (note->base)) {
		return;
	}
	AcquireSRWLockExclusive (&patch_lock);
	patch_module (note->base);
	ReleaseSRWLockExclusive (&patch_lock);
}

/* The modules already there, once. Each is pinned first, so another thread
   can't unload it mid-walk, and one that is already gone is skipped. They'd
   stay loaded for the test's life anyway. */
static void
patch_all (void)
{
	HMODULE modules[1024], pinned;
	DWORD needed = 0, i, n, n_kept = 0;

	if (!K32EnumProcessModules (GetCurrentProcess (), modules, sizeof modules, &needed)) {
		return;
	}
	n = needed / sizeof modules[0] < 1024 ? needed / sizeof modules[0] : 1024;
	for (i = 0; i < n; i++) {
		if (!is_real_home (modules[i]) &&
		    GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
					(LPCWSTR) modules[i], &pinned)) {
			modules[n_kept++] = pinned;
		}
	}

	AcquireSRWLockExclusive (&patch_lock);
	for (i = 0; i < n_kept; i++) {
		patch_module (modules[i]);
	}
	ReleaseSRWLockExclusive (&patch_lock);
}

/* LocalAlloc'd, kept for the life of the process. NULL leaves the bin closed. */
static wchar_t *
sid_of_process (void)
{
	union {
		TOKEN_USER user;
		BYTE       room[SECURITY_MAX_SID_SIZE + sizeof (TOKEN_USER)];
	} info;
	HANDLE token;
	DWORD n = 0;
	wchar_t *sid = NULL;

	if (!OpenProcessToken (GetCurrentProcess (), TOKEN_QUERY, &token)) {
		return NULL;
	}
	if (GetTokenInformation (token, TokenUser, &info, sizeof info, &n) &&
	    !ConvertSidToStringSidW (info.user.User.Sid, &sid)) {
		sid = NULL;
	}
	CloseHandle (token);
	return sid;
}

static BOOL CALLBACK
init_once (PINIT_ONCE unused_once, PVOID unused_param, PVOID *unused_context)
{
	HMODULE kernel32 = GetModuleHandleW (L"kernel32.dll");
	HMODULE kernelbase = GetModuleHandleW (L"kernelbase.dll");
	HMODULE ntdll = GetModuleHandleW (L"ntdll.dll");
	RegisterFn register_note = NULL;
	void *cookie = NULL;
	wchar_t cell[FENCE_PATH];
	DWORD n;
	size_t i;

	(void) unused_once;
	(void) unused_param;
	(void) unused_context;

	real_homes[0] = kernel32;
	real_homes[1] = kernelbase;
	real_homes[2] = ntdll;
	for (i = 0; i < N_HOOKS; i++) {
		hooks[i].real = kernelbase != NULL ? (void *) GetProcAddress (kernelbase, hooks[i].name) : NULL;
		hooks[i].also = kernel32 != NULL ? (void *) GetProcAddress (kernel32, hooks[i].name) : NULL;
		if (hooks[i].real == NULL) {
			hooks[i].real = hooks[i].also;
		}
	}

	own_sid = sid_of_process ();

	n = GetEnvironmentVariableW (L"NEMO_TEST_SCRATCH", cell, FENCE_PATH);
	if (n > 0 && n < FENCE_PATH) {
		wchar_t *part = cell;
		wchar_t *end;

		do {
			end = wcschr (part, L';');
			if (end != NULL) {
				*end = L'\0';
			}
			if (part[0] != L'\0') {
				add_root_w (part);
			}
			part = end + 1;
		} while (end != NULL);
	} else {
		n = GetTempPathW (FENCE_PATH, cell);
		if (n > 0 && n < FENCE_PATH) {
			add_root_w (cell);
		}
	}

	/* Before the walk, so a module loaded meanwhile is caught one way or the
	   other. Patching one twice changes nothing. */
	if (ntdll != NULL) {
		register_note = (RegisterFn) (void *) GetProcAddress (ntdll, "LdrRegisterDllNotification");
	}
	if (register_note == NULL || register_note (0, on_load, NULL, &cookie) != 0) {
		fprintf (stderr, "fence: no load notices here; a module loaded later is not fenced\n");
		fflush (stderr);
	}
	patch_all ();
	return TRUE;
}

static void
fence_init (void)
{
	InitOnceExecuteOnce (&once, init_once, NULL, NULL);
}

__attribute__ ((constructor)) static void
fence_start (void)
{
	fence_init ();
}

void
test_fence_start (void)
{
	fence_init ();
}

void
test_fence_allow (const char *dir)
{
	wchar_t wide[FENCE_PATH];

	fence_init ();
	if (widen (CP_UTF8, dir, wide, FENCE_PATH)) {
		add_root_w (wide);
	}
}

int
test_fence_allows (const char *path)
{
	wchar_t wide[FENCE_PATH], canon[FENCE_PATH];

	fence_init ();
	return widen (CP_UTF8, path, wide, FENCE_PATH) && resolve_w (wide, canon) == 1 && inside_w (canon);
}

#endif /* _WIN32 */
