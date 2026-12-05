#!/usr/bin/env python3

##	- Purpose: Every piece of text the interface shows reads as a sentence, not
##	  as a headline: only the first word capitalized, and anything that's a
##	  name left alone. This is easy to undo by accident, since a label copied
##	  from upstream nemo comes in Title Case, so it's checked rather than trusted.
##	- Scope: text already marked translatable, and nothing else. That is the
##	  body of _() and N_() in C, the text of a translatable element in a
##	  .ui/.glade, and the Name/Comment of a bundled action.
##	- A word is left alone when it starts a sentence, is a name (NAMES below),
##	  is an acronym, or has a capital of its own past the first letter.
##	  Whole strings that the rule reads wrong are listed in KEEP, each with why.
##	- Words the interface no longer uses are reported too (RETIRED below). The
##	  settings window was Preferences upstream, and a label copied from there
##	  brings the old name back.
##	- --self-test runs both checks over made-up files, so a change that blinds
##	  them shows up there rather than as a clean run over the tree.
##	  Test ID: ddwm5
##	- Exit 1 on any finding, so it gates. Syntax: lint-ui-case.py <source-root>
##	  or lint-ui-case.py --self-test

##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

import os
import re
import sys
import tempfile
from collections.abc import Iterator

# Names that keep their capital wherever they stand.
NAMES = set("""
Windows Linux BSD FreeBSD OpenBSD NetBSD macOS Mac OS Unix POSIX Unicode ASCII
GNOME Cinnamon Expo GTK GLib GIO GVfs Adwaita Segoe GNU Btrfs
Nemo Nemo's Anywhere Nautilus Explorer Dolphin Finder
Trash Home Desktop Documents Downloads Music Pictures Videos Public
Network Recent Favorites Favourites
MIME URI URL UTF SHA MD ID DPI CPU RAM USB DVD CD ISO PDF SVG PNG JPEG GIF EXIF
ZIP RAR TAR XZ GZ BZ LZMA SELinux SMB NFS FTP SFTP SSH WebDAV DAV AFP AFC
Ctrl Alt Shift Esc Enter Space Backspace
F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 F11 F12
January February March April May June July August September October November
December Monday Tuesday Wednesday Thursday Friday Saturday Sunday
I A
""".split())

# Strings the rule reads wrong, and why each one is right as it stands.
KEEP = set([
    # Legal text, quoted verbatim.
    "Nemo is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation; version 2 of the License only.",
    "Nemo is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more details.",
    "You should have received a copy of the GNU General Public License along with Nemo; if not, write to the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA",
    # The name a new file is given on disk, not interface text.
    "Untitled Folder",
    "Untitled Document",
    # Property nicknames on a GObject; never shown to anyone.
    "Cursor Position",
    "Selection Bound",
    # Default and Current are the names of the two tabs on Views.
    "Copy settings to Current",
    "Copy settings to Default",
    # 7-Zip is the program's name.
    "Install 7-Zip or RAR to unpack all of it.",
    # Windows Search is the indexer's name.
    "Use the Windows Search index for folders it covers",
    # Disc formats are named things.
    "These files are on a Photo CD.",
    "These files are on a Picture CD.",
    "These files are on a Super Video CD.",
    "These files are on a Video CD.",
    "These files are on a Video DVD.",
    "These files are on an Audio CD.",
    "These files are on an Audio DVD.",
    "23 GiB (Blu-ray)",
    # Sentences that name a menu item, a tab or a sidebar, which keeps its own
    # capital the same way a proper noun does.
    "Move or copy files previously selected by a Cut or Copy command",
    "Move or copy files previously selected by a Cut or Copy command into the selected folder",
    "Move or copy files previously selected by a Cut or Copy command into this folder",
    "Prepare the selected files to be copied with a Paste command",
    "Prepare the selected files to be moved with a Paste command",
    "Prepare this folder to be copied with a Paste command",
    "Prepare this folder to be moved with a Paste command",
    '\\"%s\\" will be copied if you select the Paste command',
    '\\"%s\\" will be moved if you select the Paste command',
    "The %'d selected item will be moved if you select the Paste command",
    "The %'d selected items%s will be moved if you select the Paste command",
    "The %'d selected item will be copied if you select the Paste command",
    "The %'d selected items%s will be copied if you select the Paste command",
    "No templates found. Click New or drag a file here to create one.",
    "Scripts: All executable files in this folder will appear in the Scripts menu.",
    "&lt;i&gt;Windows has a hidden attribute of its own, so the two kinds are separate here. The View menu switches both at once.&lt;/i&gt;",
    "Visible action and extension entries can be configured in the Plugins tab",
    "Select Places as the default sidebar",
    "Select Tree as the default sidebar",
    "Customize the layout and appearance of your actions in Nemo's menus",
    "Go to Computer",
    "Include a Delete command that bypasses Trash",
    "Bypass the Trash when the Delete key is pressed",
    "The file \\\"%s\\\" has no known programs associated with it.  If you trust the source of this file, and have sufficient permissions, you can mark it executable and launch it.  Or, you can use the Open with dialog to pick a program to associate it with.",
    "The file \\\"%s\\\" has no known programs associated with it.  Use the Open with dialog to pick a program to open it with.",
    "You have chosen to hide the main menu.  You can get it back temporarily by:\\n\\n- Tapping the <Alt> key\\n- Right-clicking an empty region of the main toolbar\\n- Right-clicking an empty region of the status bar.\\n\\nYou can restore it permanently by selecting this option again from the View menu.",
    # Windows names both of these itself, capitals and all.
    "Windows allows symlinks only with Developer Mode turned on, or when running as administrator.",
    "Symlinks need Developer Mode turned on, or Nemo Anywhere running as administrator.",
    "Points to the original by its path. Programs treat it as the original. "
    "The computer opening the link follows the path, so over a network share an "
    "absolute one can lead to that computer's own disk, and Windows skips symlinks "
    "on shares by default. Making one needs Developer Mode or admin rights.",
    "Only a file on this computer can go to the Recycle Bin.",
    "The item couldn't be moved to the Recycle Bin (error %d).",
    # A window title: the file's name, then what the window is.
    "%s - File browser",
    # A selection model named after upstream, which behaves as it does.
    "Nemo Classic",
])

# Words the interface no longer says, each with what it says instead.
RETIRED = {
    "preferences": "Settings",
}

# A mnemonic underscore is inside the word it marks, so it's part of the
# token and the letter after it doesn't start a word of its own.
WORD_RE = re.compile(r"\\n|<[^>]*>|[A-Za-z][A-Za-z'’_]*|[.?!:;\"'‘“]")

# A long message is often written as adjacent literals; they are one string to
# anyone reading it, so they are checked as one.
C_RE = re.compile(r'\b(?:N_|_)\(\s*("(?:[^"\\]|\\.)*"(?:\s*"(?:[^"\\]|\\.)*")*)')
UI_RE = re.compile(r'translatable="yes"[^>]*>([^<]*)</')
ACTION_RE = re.compile(r'^(?:Name|Comment)=(.*)$', re.M)
LITERAL_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')
# A plural call has 2 labels of its own and is easy to overlook. That's
# what left "Copy Paths" and "Make Links" in Title Case after the first sweep.
NGETTEXT_RE = re.compile(r'\bngettext\s*\(')


def ngettext_strings(text: str) -> Iterator[tuple[int, str]]:
    """Every string literal inside an ngettext call, with its line."""
    for m in NGETTEXT_RE.finditer(text):
        depth = 1
        i = m.end()
        parts = []
        while i < len(text) and depth > 0:
            ch = text[i]
            if ch == '"':
                line = text.count("\n", 0, i) + 1
                joined = []
                # Adjacent literals are one string to whoever reads it.
                while True:
                    lit = LITERAL_RE.match(text, i)
                    if lit is None:
                        break
                    joined.append(lit.group(1))
                    i = lit.end()
                    while i < len(text) and text[i] in " \t\r\n":
                        i += 1
                if not joined:
                    break
                parts.append((line, "".join(joined)))
                continue
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
            i += 1

        for line, body in parts:
            yield line, body


def offenders(text: str) -> list[str]:
    """The words that should have been lower case, in order."""
    bad = []
    sentence_start = True

    for m in WORD_RE.finditer(text):
        word = m.group(0)

        if not word[0].isalpha():
            # Punctuation, a line break or markup: what follows starts a sentence.
            sentence_start = True
            continue

        first, sentence_start = sentence_start, False
        bare = word.replace("_", "")

        if (first or not bare[0].isupper() or bare in NAMES or bare.isupper() or
            any(c.isupper() for c in bare[1:])):
            continue

        bad.append(word)

    return bad


def strings_in(path: str) -> Iterator[tuple[int, str]]:
    with open(path, encoding="utf-8", errors="replace") as f:
        text = f.read()

    if path.endswith((".c", ".h")):
        pattern = C_RE
    elif path.endswith((".ui", ".glade", ".xml")):
        pattern = UI_RE
    else:
        pattern = ACTION_RE

    for m in pattern.finditer(text):
        body = m.group(1)
        if pattern is C_RE:
            body = "".join(LITERAL_RE.findall(body))
        line = text.count("\n", 0, m.start()) + 1
        yield line, body

    if pattern is C_RE:
        for line, body in ngettext_strings(text):
            yield line, body


def retired_words(text: str) -> list[str]:
    """Retired words in the string, each with its replacement."""
    found = []
    for m in WORD_RE.finditer(text):
        bare = m.group(0).replace("_", "").lower()
        if bare in RETIRED:
            found.append(f"{m.group(0)} -> {RETIRED[bare]}")
    return found


def run(root: str) -> list[str]:
    """Every finding under root, one line each."""
    findings = []

    for base, _dirs, files in os.walk(root):
        if os.sep + "vendor" in base:
            continue
        for name in sorted(files):
            if not name.endswith((".c", ".h", ".ui", ".glade", ".xml",
                          ".nemo_action", ".nemo_action.in")):
                continue
            path = os.path.join(base, name)
            shown = path.replace(os.sep, "/")
            for line, body in strings_in(path):
                if not body.strip():
                    continue
                old = retired_words(body)
                if old:
                    findings.append(f"{shown}:{line}: retired word ({', '.join(old)}): {body}")
                if body.replace("_", "") in KEEP:
                    continue
                bad = offenders(body)
                if bad:
                    findings.append(f"{shown}:{line}: not sentence case ({', '.join(bad)}): {body}")

    return findings


SELF_TEST_C = """\
{ "Preferences", NULL, N_("Prefere_nces"), "<Primary>comma", N_("Edit Nemo preferences") },
{ "Settings", NULL, N_("_Settings"), NULL, N_("Edit Nemo settings") },
g_print (_("Copy Paths"));
g_print (_("Copy paths"));
"""
SELF_TEST_UI = """\
<property name="title" translatable="yes">File management preferences</property>
<property name="title" translatable="yes">File management settings</property>
<property name="title">Preferences, not translatable</property>
"""
SELF_TEST_EXPECTED = [
    "thing.c:1: retired word (Prefere_nces -> Settings)",
    "thing.c:1: retired word (preferences -> Settings)",
    "thing.c:3: not sentence case (Paths)",
    "thing.ui:1: retired word (preferences -> Settings)",
]


def self_test() -> int:
    with open(__file__, encoding="utf-8") as f:
        own = f.read()
    test_id = re.search(r"(?m)^##\t  Test ID: (\S+)$", own).group(1)
    print(f"[ Test {test_id} lint-ui-case.py --self-test ]")
    with tempfile.TemporaryDirectory() as tmp:
        for name, text in (("thing.c", SELF_TEST_C), ("thing.ui", SELF_TEST_UI)):
            with open(os.path.join(tmp, name), "w", encoding="utf-8") as f:
                f.write(text)
        got = [f.split(": ")[0].replace(tmp.replace(os.sep, "/") + "/", "")
               + ": " + f.split(": ")[1] for f in run(tmp)]
    if got != SELF_TEST_EXPECTED:
        sys.stderr.write(f"[ FAILED: UI case self-test: reported {got}, expected {SELF_TEST_EXPECTED} ]\n")
        return 1
    print("[ OK: UI case self-test ]")
    return 0


def main() -> int:
    if sys.argv[1:] == ["--self-test"]:
        return self_test()

    root = sys.argv[1] if len(sys.argv) > 1 else "source"
    findings = run(root)

    for finding in findings:
        sys.stderr.write(finding + "\n")

    if findings:
        sys.stderr.write(f"[ FAILED: UI case: {len(findings)} finding(s) ]\n")
        return 1

    print("[ OK: UI case: every translatable string is sentence case, with no retired words ]")

    return 0


if __name__ == "__main__":
    sys.exit(main())
