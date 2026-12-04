#!/usr/bin/env python3

# Static analyzers over the C build: gcc's -fanalyzer and the clang analyzer.
# cicd/utility/analyze.bash drives it; see there for the stage itself.
#
#   run      Inside a build container. Runs one analyzer over every C file in a
#            compile_commands.json, once per set of flags it's built with, and
#            prints each run's diagnostics, paths made relative to the repo.
#            A file on analyze-slow.txt for the lane is run as listed there,
#            and before the rest. Fails on a bad line there, or an entry for
#            the lane naming a file that isn't in its list. With --ctu, clang
#            only, it first indexes every file's external functions, so the
#            analyzer follows calls into the other .c files of the same list.
#   cover    Fails when a tracked .c is in neither compile list, or when one
#            under source/unused/, which nothing should build, is in one.
#   count    Counts unique findings per area from run's logs. Vendored ones on
#            analyze-vendored.txt count as suppressed instead. Fails on any
#            finding left, wherever it is, on an entry on the list that
#            matches nothing, so the list can't go stale, and on a file not
#            analyzed, cut off at the cap or not compiled.
#   planted  Inside a build container. Runs one analyzer over a planted leak and
#            null dereference, and fails unless it reports both. With --ctu,
#            the leak and the NULL come from a second file, and a plain clang
#            run has to miss both, so only following the call finds them. A
#            NULL read the second file suppresses has to stay quiet, so the
#            second file is parsed as the analyzer sees it.
#
# --self-test runs cover and count over made-up input, the -Werror form of a
# gcc finding included, since a parser that only knows "warning:" counts 0.
# Test ID: de8em
#
# Syntax: analyze.py run --tool gcc|clang --db <compile_commands.json> [--lane linux|win] [--jobs N] [--ctu]
#         analyze.py cover <repo root> <db>...
#         analyze.py count [--supp <list>] [--no-stale] <repo root> <log>...
#         analyze.py planted --tool gcc|clang --cc <compiler> [--ctu]
#         analyze.py --self-test

# Copyright (c) 2026 t00mietum
# Licensed under the GNU General Public License, version 2 only.
# SPDX-License-Identifier: GPL-2.0-only

import collections
import concurrent.futures
import ctypes
import ctypes.util
import json
import os
import re
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile
from collections.abc import Sequence
from typing import TypedDict

SRC = "/src/"
TU_TIMEOUT = int(os.environ.get("ANALYZE_TU_TIMEOUT", "900"))
VENDORED = ("vendor/", "source/cut-n-paste-code/")
TESTS = ("source/test/", "source/fuzz/")
AREAS = ("vendored", "inherited", "ours", "tests", "system")
SUPP_FILE = "cicd/utility/analyze-vendored.txt"
SLOW_FILE = "cicd/utility/analyze-slow.txt"

# gcc: "f.c:1:2: warning: ... [-Wanalyzer-x]", or "error: ... [-Werror=analyzer-x]".
GCC_RE = re.compile(r"^(\S[^:]*):(\d+):(\d+): (?:warning|error): .*\[-W(?:error=)?(analyzer-[a-z0-9-]+)\]$")
# clang: checker names are dotted, such as core.NullDereference or unix.Malloc.
CLANG_RE = re.compile(r"^(\S[^:]*):(\d+):(\d+): warning: .*\[((?:alpha|apiModeling|core|cplusplus|deadcode|nullability|optin|security|unix|valist)\.[A-Za-z0-9_.]+)\]$")
DIAG_RE = re.compile(r"^(\S[^:]*):(\d+):(\d+): ")
DROP_WITH_ARG = {"-o", "-MF", "-MQ", "-MT"}
DROP = {"-MD", "-MMD", "-Werror", "-pipe"}


class Entry(TypedDict, total=False):
    directory: str
    file: str
    command: str
    arguments: list[str]
    output: str


Run = tuple[str, Entry, str]
Finding = tuple[str, int, int, str]
SuppKey = tuple[str, int, str]


def private_dir(entry: Entry) -> str:
    out = entry.get("output")
    if not out:
        argv = entry.get("arguments") or shlex.split(entry["command"])
        out = argv[argv.index("-o") + 1] if "-o" in argv else ""
    return os.path.dirname(out)


# (file, entry, tag) once per file and set of flags, since a file built into 2
# targets can see different headers (2026102408163141). Meson gives each target
# its own -I<target>.p, which has only objects, so that one doesn't count.
# The tag names the target when a file has more than one run.
def load_db(path: str) -> list[Run]:
    with open(path, encoding="utf-8") as f:
        entries = json.load(f)
    runs = {}
    for e in entries:
        full = os.path.normpath(os.path.join(e["directory"], e["file"]))
        priv = private_dir(e)
        flags = tuple(a for a in analyzer_argv(e, "gcc", None) if a != "-I" + priv)
        runs.setdefault((full, e["directory"], flags), (full, e, priv))
    per_file = collections.Counter(full for full, _, _ in runs.values())
    return sorted(((full, e, priv if per_file[full] > 1 else "") for full, e, priv in runs.values()),
                  key=lambda r: (r[0], r[2]))


def analyzer_argv(entry: Entry, tool: str, clang: str | None) -> list[str]:
    argv = entry.get("arguments") or shlex.split(entry["command"])
    out = []
    skip = False
    for a in argv[1:]:
        if skip:
            skip = False
            continue
        if a in DROP_WITH_ARG:
            skip = True
            continue
        if a in DROP or a.startswith("-flto") or a.startswith("-fdiagnostics-color"):
            continue
        out.append(a)
    if tool == "gcc":
        return [argv[0]] + out + ["-fanalyzer", "-fdiagnostics-plain-output", "-o", "/dev/null"]
    # The mingw driver name tells clang the target; it reads the same headers.
    target = ["--target=x86_64-w64-mingw32"] if "mingw32" in os.path.basename(argv[0]) else []
    out = [a for a in out if a != "-c"]
    return [clang] + target + out + ["-Wno-unknown-warning-option", "-Wno-unused-command-line-argument"] \
        + ([] if tool == "clang-parse" else ["--analyze", "--analyzer-output", "text", "-fno-color-diagnostics", "-o", "/dev/null"])


def rel(directory: str, path: str) -> str:
    full = os.path.normpath(os.path.join(directory, path))
    return full[len(SRC):] if full.startswith(SRC) else full


def run_one(full: str, entry: Entry, tool: str, clang: str | None, tag: str = "", extra: Sequence[str] = (),
            cap: int | None = None) -> str:
    # Added last, so a listed -O<n> wins over the build's.
    argv = analyzer_argv(entry, tool, clang) + list(extra)
    cap = max(cap or 0, TU_TIMEOUT)
    # Its own group, so a timeout takes cc1 down along with the driver.
    p = subprocess.Popen(argv, cwd=entry["directory"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, errors="replace", start_new_session=True)
    try:
        text = p.communicate(timeout=cap)[0]
        rc = p.returncode
    except subprocess.TimeoutExpired:
        os.killpg(p.pid, signal.SIGKILL)
        p.communicate()
        rc, text = 124, f"timed out after {cap} s\n"
    lines = []
    for line in text.splitlines():
        m = DIAG_RE.match(line)
        if m:
            line = rel(entry["directory"], m.group(1)) + line[len(m.group(1)):]
        lines.append(line)
    name = rel("/", full) + (f" [{tag}]" if tag else "")
    body = "\n".join(lines) + ("\n" if lines else "")
    return f"### {name} rc={rc}\n{body}"


SLOW_RE = re.compile(r"^((?:gcc|clang|clang-ctu)-(?:linux|win))\s+(\S+)\s+(-O[0-3gs]|cap=[1-9][0-9]*|skip)\s+(\S.*)$")


# {lane: {path: how}}, and a problem per bad line.
def parse_slow(text: str) -> tuple[dict[str, dict[str, str]], list[str]]:
    slow, problems = {}, []
    for n, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        m = SLOW_RE.match(line)
        if not m:
            problems.append(f"line {n}: want <lane> <path> -O<n>|cap=<s>|skip <reason>")
        elif m.group(2) in slow.get(m.group(1), {}):
            problems.append(f"line {n}: listed twice: {m.group(1)} {m.group(2)}")
        else:
            slow.setdefault(m.group(1), {})[m.group(2)] = m.group(3)
    return slow, problems


# The block run prints for one run, or None to analyze it, with its flags and cap.
def slow_plan(how: str | None) -> tuple[str | None, tuple[str, ...], int | None]:
    if how is None:
        return None, (), None
    if how == "skip":
        return f"skipped in this lane, per {SLOW_FILE}\n", (), None
    if how.startswith("cap="):
        return None, (), int(how[4:])
    return None, (how,), None


def find_tool(name: str) -> str | None:
    return shutil.which(name) or shutil.which(name + "-19")


# The cross-file index in tmp: externalDefMap.txt, from each external function's
# USR to the one file that defines it, and the command that parses that file.
# A USR more than one file defines, such as each test's main, is left out, so
# the analyzer never picks one at random. Returns the analyzer's extra flags.
# On-demand parsing, not saved ASTs, so it needs no disk for the whole tree.
def ctu_prepare(runs: Sequence[Run], clang: str | None, tmp: str, jobs: int) -> list[str] | None:
    mapper = find_tool("clang-extdef-mapping")
    if not mapper:
        return None
    firsts = {}
    for full, e, _ in runs:
        firsts.setdefault(full, e)

    # A plain parse doesn't define __clang_analyzer__, so without it the other
    # file's EEL_ANALYZER_SKIP lines lose their suppression.
    def flags(full: str, e: Entry) -> list[str]:
        src = os.path.normpath(os.path.join(e["directory"], e["file"]))
        return [a for a in analyzer_argv(e, "clang-parse", clang)[1:]
                if os.path.normpath(os.path.join(e["directory"], a)) != src] + ["-D__clang_analyzer__=1"]

    def defs(item: tuple[str, Entry]) -> tuple[str, list[str], int]:
        full, e = item
        try:
            p = subprocess.run([mapper, full, "--"] + flags(full, e), cwd=e["directory"], stdin=subprocess.DEVNULL,
                               capture_output=True, text=True, errors="replace", timeout=TU_TIMEOUT)
        except subprocess.TimeoutExpired:
            return full, [], 124
        usrs = []
        for line in p.stdout.splitlines():
            n, _, rest = line.partition(":")
            if n.isdigit() and len(rest) > int(n):
                usrs.append(rest[:int(n)])
        return full, usrs, p.returncode
    where = collections.defaultdict(set)
    bad = 0
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for full, usrs, rc in pool.map(defs, sorted(firsts.items())):
            bad += rc != 0
            for u in usrs:
                where[u].add(full)
    # A preload probe defines libc's own functions, such as free, to watch them; indexed, the analyzer reads that body instead of libc's model and every free reads as a leak.
    libc = ctypes.CDLL(ctypes.util.find_library("c"))
    interposed = {u for u in where if (m := re.fullmatch(r"c:@F@(\w+)", u)) and hasattr(libc, m.group(1))}
    once = sorted((u, next(iter(f))) for u, f in where.items() if len(f) == 1 and u not in interposed)
    with open(os.path.join(tmp, "externalDefMap.txt"), "w", encoding="utf-8") as f:
        f.writelines(f"{len(u)}:{u} {path}\n" for u, path in once)
    # JSON is YAML, which the invocation list is read as.
    with open(os.path.join(tmp, "invocations.yaml"), "w", encoding="utf-8") as f:
        json.dump({full: [clang, full] + flags(full, e) for full, e in firsts.items()}, f)
    print(f"### CTU index: {len(firsts)} files, {len(once)} functions, {len(where) - len(once) - len(interposed)} defined in more"
          f" than one file, {len(interposed)} of libc's left to its model, {bad} files not indexed")
    sys.stdout.flush()
    return [x for kv in ("experimental-enable-naive-ctu-analysis=true", "ctu-dir=" + tmp,
                         "ctu-invocation-list=" + os.path.join(tmp, "invocations.yaml"))
            for x in ("-Xclang", "-analyzer-config", "-Xclang", kv)]


def cmd_run(args: list[str]) -> int:
    tool = args[args.index("--tool") + 1]
    db = args[args.index("--db") + 1]
    ctu = "--ctu" in args
    if ctu and tool != "clang":
        print("[ FAILED: --ctu is clang's only ]")
        return 2
    lane = f"{'clang-ctu' if ctu else tool}-{args[args.index('--lane') + 1]}" if "--lane" in args else None
    jobs = int(args[args.index("--jobs") + 1]) if "--jobs" in args else max(1, (os.cpu_count() or 2) // 2)
    clang = None
    if tool == "clang":
        clang = find_tool("clang")
        if not clang:
            print("### SKIP no clang in this container")
            return 77
    with open(os.path.join(SRC, SLOW_FILE), encoding="utf-8") as f:
        slow, problems = parse_slow(f.read())
    for p in problems:
        print(f"[ FAILED: {SLOW_FILE}: {p} ]")
    if problems:
        return 1
    slow = slow.get(lane, {})
    runs = [r for r in load_db(db) if r[0].startswith(SRC) and r[0].endswith(".c")]
    stale = sorted(set(slow) - {rel("/", r[0]) for r in runs})
    with tempfile.TemporaryDirectory(prefix="ctu-") as tmp:
        ctu_flags = ctu_prepare(runs, clang, tmp, jobs) if ctu else []
        if ctu_flags is None:
            print("### SKIP no clang-extdef-mapping in this container")
            return 77
        rc = run_all(runs, slow, ctu_flags, tool, clang, jobs)
    for path in stale:
        print(f"[ FAILED: {SLOW_FILE}: {path} not in {db} ]")
    return 1 if stale or rc else 0


def run_all(runs: list[Run], slow: dict[str, str], ctu_flags: list[str], tool: str, clang: str | None,
            jobs: int) -> int:
    def one(r: Run) -> str:
        name = rel("/", r[0])
        block, extra, cap = slow_plan(slow.get(name))
        if block:
            label = name + (f" [{r[2]}]" if r[2] else "")
            return f"### {label} rc=0\n{block}"
        return run_one(r[0], r[1], tool, clang, r[2], tuple(ctu_flags) + extra, cap)
    # The slow ones start first, so the rest overlap them. Output keeps the list's order.
    order = sorted(range(len(runs)), key=lambda i: not slow.get(rel("/", runs[i][0]), "").startswith("cap="))
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        futures = {i: pool.submit(one, runs[i]) for i in order}
        for i in range(len(runs)):
            sys.stdout.write(futures[i].result())
            sys.stdout.flush()
    return 0


PLANTED = """#include <stdlib.h>
int planted_leak(int n) { int *p = malloc(4 * sizeof *p); if (!p) return -1; p[0] = n; return p[0]; }
int planted_null(int n) { int *q = 0; if (n > 1) return 0; return *q; }
"""
# The same 2 faults, with the malloc and the read of NULL in the other file. Not
# a NULL returned from there, since clang drops a report on a NULL an inlined
# call returned (suppress-null-return-paths).
PLANTED_CALLER = """int *planted_make(int n);
int planted_read(const int *q);
int planted_quiet(const int *q);
int planted_leak(int n) { int *p = planted_make(n); if (!p) return -1; return p[0]; }
int planted_null(void) { return planted_read(0); }
int planted_skipped(void) { return planted_quiet(0); }
"""
# planted_quiet's NULL read is suppressed the way EEL_ANALYZER_SKIP does it, so
# a report of it means the other file was parsed as the analyzer doesn't see it.
PLANTED_CALLEE = """#include <stdlib.h>
int *planted_make(int n) { int *p = malloc(4 * sizeof *p); if (p) p[0] = n; return p; }
int planted_read(const int *q) { return *q; }
int planted_quiet(const int *q) {
#if defined(__clang_analyzer__)
	[[clang::suppress]]
#endif
	return *q;
}
"""
PLANTED_QUIET_LINE = PLANTED_CALLEE.splitlines().index("\treturn *q;") + 1


def planted_found(block: str) -> set[str]:
    return {m.group(4) for m in (GCC_RE.match(x) or CLANG_RE.match(x) for x in block.splitlines())
            if m and os.path.basename(m.group(1)).startswith("planted")}


def cmd_planted(args: list[str]) -> int:
    tool = args[args.index("--tool") + 1]
    cc = args[args.index("--cc") + 1]
    ctu = "--ctu" in args
    clang = None
    if tool == "clang":
        clang = find_tool("clang")
        if not clang:
            print("### SKIP no clang in this container")
            return 77
    want = {"gcc": {"analyzer-malloc-leak", "analyzer-null-dereference"}, "clang": {"unix.Malloc", "core.NullDereference"}}[tool]
    with tempfile.TemporaryDirectory() as tmp:
        files = {"planted.c": PLANTED_CALLER, "planted_callee.c": PLANTED_CALLEE} if ctu else {"planted.c": PLANTED}
        entries = []
        for name, text in files.items():
            with open(os.path.join(tmp, name), "w", encoding="utf-8") as f:
                f.write(text)
            entries.append((os.path.join(tmp, name), {"directory": tmp, "file": name,
                            "arguments": [cc, "-Wall", "-c", name, "-o", name + ".o"]}, ""))
        plain = None
        if ctu:
            plain = run_one(entries[0][0], entries[0][1], tool, clang)
            with tempfile.TemporaryDirectory(prefix="ctu-") as ctu_tmp:
                flags = ctu_prepare(entries, clang, ctu_tmp, 1)
                if flags is None:
                    print("### SKIP no clang-extdef-mapping in this container")
                    return 77
                block = run_one(entries[0][0], entries[0][1], tool, clang, extra=flags)
        else:
            block = run_one(entries[0][0], entries[0][1], tool, clang)
    sys.stdout.write(block)
    missing = want - planted_found(block)
    result = "missed: " + ", ".join(sorted(missing)) if missing else "found"
    print(f"[ {tool}{' across files' if ctu else ''}: planted faults {result} ]")
    # A plain run that finds them too means the planted pair doesn't need the other file.
    seen = planted_found(plain) & want if plain is not None else set()
    if seen:
        print(f"[ FAILED: a plain clang run found {', '.join(sorted(seen))} too, so the planted pair proves nothing ]")
    quiet = ctu and any(m and os.path.basename(m.group(1)) == "planted_callee.c" and int(m.group(2)) == PLANTED_QUIET_LINE
                        for m in map(CLANG_RE.match, block.splitlines()))
    if quiet:
        print("[ FAILED: a suppression in the other file was ignored ]")
    return 1 if missing or seen or quiet else 0


UNUSED = "source/unused/"


def check_cover(tracked: set[str], built: set[str]) -> list[str]:
    problems = []
    for f in sorted(tracked):
        if f.startswith(UNUSED):
            if f in built:
                problems.append(f"built from {UNUSED}: {f}")
        elif f not in built:
            problems.append(f"in neither compile list: {f}")
    return problems


def cmd_cover(args: list[str]) -> int:
    root, dbs = args[0], args[1:]
    tracked = set(subprocess.run(["git", "-C", root, "ls-files", "*.c"], check=True,
                                 capture_output=True, text=True).stdout.split())
    built = set()
    for db in dbs:
        built |= {f[len(SRC):] for f, _, _ in load_db(db) if f.startswith(SRC)}
    problems = check_cover(tracked, built)
    for p in problems:
        print(f"[ FAILED: {p} ]")
    unused = {f for f in tracked if f.startswith(UNUSED)}
    print(f"[ {len(tracked)} tracked .c, {len(tracked & built)} in a compile list, {len(unused)} under {UNUSED} ]")
    return 1 if problems else 0


def area_of(path: str, inherited: set[str]) -> str:
    if path.startswith("/"):
        return "system"
    if path.startswith(VENDORED):
        return "vendored"
    if path.startswith(TESTS):
        return "tests"
    return "inherited" if path in inherited else "ours"


# The findings, the runs not analyzed, whether the analyzer was missing, and the
# runs analyze-slow.txt skips.
def parse_log(text: str) -> tuple[set[Finding], list[str], bool, list[str]]:
    findings, failed, skipped, listed = set(), [], False, []
    tu, rc, seen_error = None, 0, False
    for line in text.splitlines() + ["### end rc=0"]:
        if line.startswith("### SKIP"):
            skipped = True
            continue
        if line.startswith("### CTU index:"):
            continue
        if line.startswith("### "):
            # A file that didn't compile was never analyzed, which isn't a clean result.
            if tu and rc not in (0,) and seen_error:
                failed.append(tu)
            tu, _, rcs = line[4:].rpartition(" rc=")
            rc, seen_error = int(rcs), False
            continue
        m = GCC_RE.match(line) or CLANG_RE.match(line)
        if m:
            findings.add((m.group(1), int(m.group(2)), int(m.group(3)), m.group(4)))
        elif ": error: " in line or ": fatal error: " in line or line.startswith("timed out"):
            seen_error = True
        elif line.startswith("skipped in this lane") and tu:
            listed.append(tu)
    return findings, failed, skipped, listed


SUPP_RE = re.compile(r"^(\S+):(\d+)\s+(\S+)\s+(\S.*)$")


# (path, line, checker) -> reason, and a problem per bad line.
def parse_supp(text: str) -> tuple[dict[SuppKey, str], list[str]]:
    supp, problems = {}, []
    for n, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        m = SUPP_RE.match(line)
        if not m:
            problems.append(f"line {n}: want <path>:<line> <checker> <reason>")
            continue
        key = (m.group(1), int(m.group(2)), m.group(3))
        # Ours and inherited code are suppressed at the line, not here.
        if not key[0].startswith(VENDORED):
            problems.append(f"line {n}: not vendored: {key[0]}")
        elif key in supp:
            problems.append(f"line {n}: listed twice: {key[0]}:{key[1]} {key[2]}")
        else:
            supp[key] = m.group(4)
    return supp, problems


# Counts per log, the runs not analyzed, the stale entries, the findings left
# as (log, path, line, checker), and the runs analyze-slow.txt skips.
def count(logs: dict[str, str], inherited: set[str], supp: dict[SuppKey, str] | None = None) -> tuple[
        dict[str, dict[str, int] | None], dict[str, list[str]], list[SuppKey], list[tuple[str, str, int, str]],
        dict[str, list[str]]]:
    supp = supp or {}
    table, failed, used, left, listed = {}, {}, set(), set(), {}
    for name, text in logs.items():
        findings, bad, skipped, listed[name] = parse_log(text)
        row = dict.fromkeys(AREAS + ("suppressed",), 0)
        for f in findings:
            key = (f[0], f[1], f[3])
            if key in supp:
                used.add(key)
                row["suppressed"] += 1
            else:
                row[area_of(f[0], inherited)] += 1
                left.add((name,) + key)
        table[name] = None if skipped else row
        failed[name] = bad
    return table, failed, sorted(set(supp) - used), sorted(left), listed


# The baseline commit has upstream 6.6.4 under original/, moved to source/ right after.
def inherited_files(root: str) -> set[str]:
    base = subprocess.run(["git", "-C", root, "rev-list", "--max-parents=0", "HEAD"], check=True,
                          capture_output=True, text=True).stdout.split()[-1]
    return {re.sub(r"^original/", "source/", f) for f in subprocess.run(
        ["git", "-C", root, "ls-tree", "-r", "--name-only", base], check=True, capture_output=True, text=True).stdout.split()}


def cmd_count(args: list[str]) -> int:
    supp_file, no_stale = None, False
    while args and args[0] in ("--supp", "--no-stale"):
        if args[0] == "--supp":
            supp_file, args = args[1], args[2:]
        else:
            no_stale, args = True, args[1:]
    root, paths = args[0], args[1:]
    inherited = inherited_files(root)
    supp_file = supp_file or os.path.join(root, SUPP_FILE)
    with open(supp_file, encoding="utf-8") as f:
        supp, problems = parse_supp(f.read())
    for p in problems:
        print(f"[ FAILED: {supp_file}: {p} ]")
    logs = {}
    for p in paths:
        with open(p, encoding="utf-8", errors="replace") as f:
            logs[os.path.basename(p).rsplit(".", 1)[0]] = f.read()
    table, failed, stale, left, listed = count(logs, inherited, supp)
    # The cross-file run reads only clang's logs, so a vendored entry for gcc matches nothing there.
    stale = [] if no_stale else stale
    heads = " ".join(f"{a:>9}" for a in AREAS)
    print(f"{'log':<14} {heads} {'total':>7} {'suppressed':>10} {'failed':>9}")
    for name, row in table.items():
        if row is None:
            print(f"{name:<14} not run (analyzer missing in its container)")
            continue
        cells = " ".join(f"{row[a]:9d}" for a in AREAS)
        print(f"{name:<14} {cells} {sum(row[a] for a in AREAS):7d} {row['suppressed']:10d} {len(failed[name]):9d}")
    for name, tus in listed.items():
        for tu in tus:
            print(f"skipped per {os.path.basename(SLOW_FILE)} ({name}): {tu}")
    for name, bad in failed.items():
        for tu in bad:
            print(f"[ FAILED: not analyzed ({name}): {tu} ]")
    for name, path, line, checker in left:
        print(f"[ FAILED: not suppressed ({name}): {path}:{line} {checker} ]")
    for path, line, checker in stale:
        print(f"[ FAILED: stale suppression: {path}:{line} {checker} ]")
    return 1 if problems or left or stale or any(failed.values()) else 0


def self_test() -> int:
    with open(__file__, encoding="utf-8") as f:
        own = f.read()
    test_id = re.search(r"(?m)^# Test ID: (\S+)$", own).group(1)
    print(f"[ Test {test_id} analyze.py --self-test ]")
    bad = []
    log = "\n".join([
        "### source/src/a.c rc=1",
        "source/src/a.c:3:5: error: dereference of NULL 'p' [CWE-476] [-Werror=analyzer-null-dereference]",
        "source/test/t.c:9:1: warning: leak of 'q' [CWE-401] [-Wanalyzer-malloc-leak]",
        "vendor/x/y.c:2:9: warning: Potential leak of memory pointed to by 'r' [unix.Malloc]",
        "source/libnemo-private/old.c:4:4: warning: Value stored to 'x' is never read [deadcode.DeadStores]",
        "/usr/include/glib-2.0/glib/gmacros.h:1:1: warning: Null pointer passed [core.NonNullParamChecker]",
        "source/src/a.c:7:1: warning: unused variable 'z' [-Wunused-variable]",
        "### source/src/b.c rc=1",
        "source/src/b.c:1:10: fatal error: missing.h: No such file or directory",
        "### source/src/c.c rc=0",
    ])
    table, failed, _, left, _ = count({"gcc-linux": log}, {"source/libnemo-private/old.c"})
    want = {"vendored": 1, "inherited": 1, "ours": 1, "tests": 1, "system": 1, "suppressed": 0}
    if table["gcc-linux"] != want:
        bad.append(f"counts {table['gcc-linux']!r}, want {want!r}")
    if failed["gcc-linux"] != ["source/src/b.c"]:
        bad.append(f"not analyzed {failed['gcc-linux']!r}, want b.c only")
    if len(left) != 5 or ("gcc-linux", "source/src/a.c", 3, "analyzer-null-dereference") not in left:
        bad.append(f"left {left!r}, want the 5 counted")
    if count({"x": "### SKIP no clang"}, set())[0]["x"] is not None:
        bad.append("a skipped log counted as clean")
    # The cross-file run's index line heads its log, and isn't a file.
    ctu_log = "### CTU index: 2 files, 3 functions, 0 defined in more than one file, 0 files not indexed\n### source/src/c.c rc=0\n"
    try:
        table, failed, _, _, _ = count({"clang-linux": ctu_log}, set())
        if failed["clang-linux"] or table["clang-linux"]["ours"]:
            bad.append("the CTU index line read as a file")
    except ValueError as e:
        bad.append(f"the CTU index line read as a file: {e}")
    # The vendored finding is listed; a second entry matches nothing, by line and by checker.
    supp, problems = parse_supp("\n".join([
        "# comment",
        "vendor/x/y.c:2 unix.Malloc freed by its owner",
        "vendor/x/y.c:3 unix.Malloc gone after a bump",
        "vendor/x/y.c:2 core.NullDereference other checker",
    ]))
    table, _, stale, left, _ = count({"clang-linux": log}, {"source/libnemo-private/old.c"}, supp)
    if problems or (table["clang-linux"]["vendored"], table["clang-linux"]["suppressed"]) != (0, 1):
        bad.append(f"suppressed counts {table['clang-linux']!r}, problems {problems!r}")
    if stale != [("vendor/x/y.c", 2, "core.NullDereference"), ("vendor/x/y.c", 3, "unix.Malloc")]:
        bad.append(f"stale {stale!r}")
    if ("clang-linux", "vendor/x/y.c", 2, "unix.Malloc") in left:
        bad.append("a listed finding left as unsuppressed")
    _, problems = parse_supp("vendor/x/y.c:2 unix.Malloc\nsource/src/a.c:3 analyzer-null-dereference ours\n"
                             "vendor/x/y.c:4 unix.Malloc a\nvendor/x/y.c:4 unix.Malloc b\n")
    if len(problems) != 3:
        bad.append(f"bad list lines {problems!r}, want 3 (no reason, not vendored, twice)")
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", SUPP_FILE), encoding="utf-8") as f:
        problems = parse_supp(f.read())[1]
    bad += [f"{SUPP_FILE}: {p}" for p in problems]
    # A run cut off at the cap isn't analyzed, and fails; one the slow list skips is only named.
    log = f"### vendor/z/slow.c rc=124\ntimed out after 120 s\n### source/src/c.c rc=0\nskipped in this lane, per {SLOW_FILE}\n"
    _, failed, _, left, listed = count({"gcc-linux": log}, set())
    if failed["gcc-linux"] != ["vendor/z/slow.c"] or listed["gcc-linux"] != ["source/src/c.c"] or left:
        bad.append(f"cut off {failed['gcc-linux']!r}, skipped {listed['gcc-linux']!r}, want slow.c and c.c")
    slow, problems = parse_slow("# c\ngcc-linux a.c -O1 why\ngcc-win a.c cap=300 why\nclang-linux b.c skip why\n")
    if problems or slow != {"gcc-linux": {"a.c": "-O1"}, "gcc-win": {"a.c": "cap=300"}, "clang-linux": {"b.c": "skip"}}:
        bad.append(f"slow list {slow!r}, problems {problems!r}")
    if [slow_plan(h) for h in (None, "-O1", "cap=300")] != [(None, (), None), (None, ("-O1",), None), (None, (), 300)] \
            or not slow_plan("skip")[0]:
        bad.append("slow plans")
    _, problems = parse_slow("gcc-linux a.c -O1\ngcc-mac a.c -O1 why\ngcc-linux a.c -O9 why\ngcc-linux b.c skip x\ngcc-linux b.c cap=9 y\n")
    if len(problems) != 4:
        bad.append(f"bad slow lines {problems!r}, want 4 (no reason, lane, level, twice)")
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", SLOW_FILE), encoding="utf-8") as f:
        problems = parse_slow(f.read())[1]
    bad += [f"{SLOW_FILE}: {p}" for p in problems]
    tracked = {"a.c", "b.c", "c.c", UNUSED + "d.c", UNUSED + "e.c"}
    got = check_cover(tracked, {"a.c", "b.c", UNUSED + "e.c"})
    want_p = ["in neither compile list: c.c", f"built from {UNUSED}: {UNUSED}e.c"]
    if sorted(got) != sorted(want_p):
        bad.append(f"cover {got!r}")

    # w.c against 2 header folders runs twice; t.c, whose 3 entries differ only by
    # the target's own folder, runs once.
    def entry(src: str, target: str, *extra: str) -> Entry:
        out = f"{target}.p/{os.path.basename(src)}.o"
        return {"directory": "/build", "file": "../src/" + src, "output": out,
                "command": f"cc -I{target}.p {' '.join(extra)} -MD -MF {out}.d -o {out} -c ../src/{src}"}
    db = [entry("source/test/w.c", "test/w-1", "-I../src/vendor/old/1"), entry("source/test/w.c", "test/w-2", "-I../src/vendor/old/2"),
          entry("source/test/t.c", "test/a", "-Itest"), entry("source/test/t.c", "test/b", "-Itest"),
          entry("source/test/t.c", "test/c", "-Itest"), entry("source/src/s.c", "src/app")]
    with tempfile.TemporaryDirectory() as tmp:
        with open(os.path.join(tmp, "compile_commands.json"), "w", encoding="utf-8") as f:
            json.dump(db, f)
        got = [(full, tag) for full, _, tag in load_db(os.path.join(tmp, "compile_commands.json"))]
    want_r = [("/src/source/src/s.c", ""), ("/src/source/test/t.c", ""),
              ("/src/source/test/w.c", "test/w-1.p"), ("/src/source/test/w.c", "test/w-2.p")]
    if got != want_r:
        bad.append(f"runs {got!r}, want {want_r!r}")
    # A finding both runs report counts once, and a run that didn't compile is named by its target.
    log = "\n".join([
        "### source/test/w.c [test/w-1.p] rc=0",
        "vendor/old/1/h.h:5:3: warning: leak of 'p' [CWE-401] [-Wanalyzer-malloc-leak]",
        "source/test/w.c:8:3: warning: leak of 'q' [CWE-401] [-Wanalyzer-malloc-leak]",
        "### source/test/w.c [test/w-2.p] rc=1",
        "source/test/w.c:8:3: warning: leak of 'q' [CWE-401] [-Wanalyzer-malloc-leak]",
        "source/test/w.c:1:10: fatal error: h.h: No such file or directory",
    ])
    table, failed, _, _, _ = count({"gcc-linux": log}, set())
    if (table["gcc-linux"]["vendored"], table["gcc-linux"]["tests"]) != (1, 1):
        bad.append(f"2 runs counted {table['gcc-linux']!r}, want vendored 1, tests 1")
    if failed["gcc-linux"] != ["source/test/w.c [test/w-2.p]"]:
        bad.append(f"not analyzed {failed['gcc-linux']!r}, want the w-2 run")
    for b in bad:
        print(f"[ FAILED: {b} ]")
    print(f"[ {'FAILED' if bad else 'OK: analyze.py self-test'} ]")
    return 1 if bad else 0


def main() -> int:
    args = sys.argv[1:]
    if not args or args[0] in ("-h", "--help"):
        with open(__file__, encoding="utf-8") as f:
            print(f.read().split("\n\n")[1].replace("# ", "").replace("#", ""))
        return 0
    if args[0] == "--self-test":
        return self_test()
    return {"run": cmd_run, "cover": cmd_cover, "count": cmd_count, "planted": cmd_planted}[args[0]](args[1:])


if __name__ == "__main__":
    sys.exit(main())
