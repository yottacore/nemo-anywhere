#!/usr/bin/env python3

##	- Purpose: Reads one list of strings out of the app's settings file, or a default out of its schema, for the action layout editor. Enough SHCL for that and no more: a flat `group.key:` or a key under a group line, its items in brackets, bare with commas as older files had them, or stacked one `- ` item per line, as the app writes a long list.
##	- Kept apart from the editor so it runs without GTK. Test dg52y has the app write the file and reads it back through here.
##	- Syntax: lesettings.py <settings.shcl> <group.key> [schema.shcl]
##	  Prints the list as a JSON array, the schema's default when the file doesn't set it, or null when neither has it.

##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

# SHCL 3 has no backslash escapes. An escape is a name or a code point between 2 of these marks, in bare and quoted text alike.
ESCAPE_MARK = "◉"
ESCAPE_NAMES = {
    "NUL": "\x00", "NULL": "\x00", "BEL": "\x07", "BELL": "\x07", "BACKSPACE": "\x08", "BS": "\x08",
    "TAB": "\t", "HT": "\t", "HORIZONTAL_TAB": "\t",
    "NEWLINE": "\n", "LF": "\n", "LINEFEED": "\n", "LINE_FEED": "\n", "NEW_LINE": "\n",
    "VT": "\x0b", "VERTICAL_TAB": "\x0b", "VERTICALTAB": "\x0b", "FF": "\x0c", "FORM_FEED": "\x0c", "FORMFEED": "\x0c",
    "CR": "\r", "CARRIAGERETURN": "\r", "CARRIAGE_RETURN": "\r",
    "CRLF": "\r\n", "CARRIAGERETURN_LINEFEED": "\r\n", "CARRIAGE_RETURN_LINE_FEED": "\r\n",
    "ESC": "\x1b", "ESCAPE": "\x1b", "DEL": "\x7f", "DELETE": "\x7f", "SPACE": " ",
    "SINGLE_QUOTE": "'", "SQUOTE": "'", "S_QUOTE": "'", "SINGLEQUOTE": "'",
    "DOUBLE_QUOTE": '"', "DQUOTE": '"', "D_QUOTE": '"', "DOUBLEQUOTE": '"',
    "BACK_TICK": "`", "BACKTICK": "`", "TICK": "`", "ESCAPE_CHAR": ESCAPE_MARK, "FISHEYE": ESCAPE_MARK,
}
CODE_POINT = re.compile(r"^(?:U\+|UNICODE\+|UNICODE-|UNICODE_|UNICODE|U-|U_|U)([0-9A-F]{1,6})$", re.IGNORECASE)


def read_text(path: str | Path) -> str | None:
    """A whole file as text, or None when it isn't there."""
    try:
        return Path(path).read_text(encoding="utf-8", errors="replace")
    except OSError:
        return None


def resolve_escapes(text: str) -> str:
    """Text with its escapes put back as the characters they stand for. A mark with no name after it, or a name that isn't one, stays as typed."""
    if ESCAPE_MARK not in text:
        return text

    out = []
    at = 0
    while True:
        start = text.find(ESCAPE_MARK, at)
        end = text.find(ESCAPE_MARK, start + 1) if start >= 0 else -1
        if end < 0:
            out.append(text[at:])
            return "".join(out)

        name = text[start + 1:end]
        point = CODE_POINT.match(name)
        if name.upper() in ESCAPE_NAMES:
            out.append(text[at:start] + ESCAPE_NAMES[name.upper()])
        elif point and int(point.group(1), 16) <= 0x10FFFF and not 0xD800 <= int(point.group(1), 16) <= 0xDFFF:
            out.append(text[at:start] + chr(int(point.group(1), 16)))
        else:
            out.append(text[at:end + 1])
        at = end + 1


def split_items(text: str, one: bool = False) -> list[str]:
    """Splits a list value, bracketed or bare, into plain strings. With one set, it reads the single value of a `- ` item instead, where a comma is part of the text. An unquoted `#` starts a comment."""
    stops = "\"'`#" if one else "\"'`,]#"
    items = []
    piece = None
    at = 0
    text = text.strip()
    if text.startswith("[") and not one:
        text = text[1:]

    while at < len(text):
        char = text[at]
        if char in "\"'`":
            close = text.find(char, at + 1)
            close = len(text) if close < 0 else close
            body = text[at + 1:close]
            piece = (piece or "") + (body if char == "`" else resolve_escapes(body))
            at = close + 1
        elif char in stops:
            if piece is not None:
                items.append(piece)
            piece = None
            if char != ",":
                return items
            at += 1
        elif char in " \t":
            at += 1
        else:
            end = at
            while end < len(text) and text[end] not in stops:
                end += 1
            piece = (piece or "") + resolve_escapes(text[at:end].rstrip())
            at = end

    if piece is not None:
        items.append(piece)
    return items


def indent_of(line: str) -> int:
    return len(line) - len(line.lstrip(" \t"))


def read_list(text: str, key: str) -> list[str] | None:
    """The list set for group.key in a settings file's text, or None when the file doesn't set it."""
    lines = text.split("\n")  # not splitlines, which also breaks at a form feed or a line separator inside a quoted name
    group = ""
    for number, raw in enumerate(lines):
        stripped = raw.strip()
        if not stripped or stripped.startswith("#"):
            continue

        name, sep, value = stripped.partition(":")
        if not sep:
            continue

        name = name.strip()
        indented = indent_of(raw) > 0
        full = f"{group}.{name}" if indented and group else name

        if full == key:
            return split_items(value) if value.split("#", 1)[0].strip() else stacked_items(lines, number)
        if not indented and not value.split("#", 1)[0].strip():
            group = name

    return None


def stacked_items(lines: list[str], number: int) -> list[str]:
    """The `- ` items under the key at lines[number]. Each is one value, quoted or bare."""
    items = []
    depth = indent_of(lines[number])
    for raw in lines[number + 1:]:
        stripped = raw.strip()
        if not stripped or stripped.startswith("#"):
            continue
        if indent_of(raw) <= depth or not (stripped == "-" or stripped.startswith(("- ", "-\t"))):
            break
        items.extend(split_items(stripped[1:], one=True) or [""])
    return items


def schema_default(text: str, key: str) -> list[str] | None:
    """A field's default out of the schema's text, or None when it has none."""
    in_field = False
    lines = text.split("\n")
    for number, raw in enumerate(lines):
        stripped = raw.strip()
        if stripped.startswith("field:"):
            in_field = stripped.partition(":")[2].strip() == key
        elif in_field and stripped.startswith("default:"):
            value = stripped.partition(":")[2]
            return split_items(value) if value.split("#", 1)[0].strip() else stacked_items(lines, number)
    return None


def main(argv: list[str]) -> int:
    if len(argv) not in (3, 4):
        sys.stderr.write("usage: lesettings.py <settings.shcl> <group.key> [schema.shcl]\n")
        return 2

    text = read_text(argv[1])
    values = read_list(text, argv[2]) if text is not None else None
    if values is None and len(argv) == 4:
        schema = read_text(argv[3])
        values = schema_default(schema, argv[2]) if schema is not None else None

    sys.stdout.write(json.dumps(values) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
