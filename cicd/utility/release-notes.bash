#!/usr/bin/env bash

##	- Purpose: Write a release's notes: the Downloads table, the version's
##	  changelog section, and the build number.
##	- With a version, prints the notes. The table comes from assets files in
##	  the form `gh release view <tag> --json assets` prints, and is left out
##	  without one. Several files make one table.
##	- The public notes leave out macOS files, and any changelog bullet about a
##	  macOS build or download. --private keeps both, for the private release.
##	- With --update <tag>, reads what the release has now and edits its
##	  notes to match. The local cut runs this once the release is up. The
##	  list is read again after the edit, and the edit is redone if it moved
##	  meanwhile. Then the private runner, when it's checked out, redoes its
##	  release's notes the same way, unless --no-private is given.
##	- A version with no changelog section gets a placeholder line, not a
##	  generated commit list.
##	- Syntax: release-notes.bash [--changelog <file>] [--private] <version> [assets.json...]
##	          release-notes.bash [--changelog <file>] [--no-private] --update <tag>

##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

set -Eeuo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=include/run-temp.bash
source "${here}/include/run-temp.bash"

fEcho(){ echo "[ $* ]"; }
fHelp(){ sed -n '/^##	- Purpose:/,/^##	Copyright/p' "${BASH_SOURCE[0]}" | sed '$d; s/^##	\{0,1\}//'; }

changelog=""
update=0; private=0; noPrivate=0
while (($#)); do case "$1" in
	--changelog)  changelog="${2:-}"; shift 2 ;;
	--update)     update=1; shift ;;
	--private)    private=1; shift ;;
	--no-private) noPrivate=1; shift ;;
	-h|--help)   fHelp; exit 0 ;;
	*) break ;;
esac; done
[[ -n "${1:-}" ]] || { fHelp; exit 2; }

## A Windows runner may start the store stub for python3, which runs nothing.
py=""
for cand in python3 python; do
	if "${cand}" -c '' >/dev/null 2>&1; then py="${cand}"; break; fi
done
[[ -n "${py}" ]] || { fEcho "FAILED: release notes need python" >&2; exit 1; }

## Drops each top-level bullet, with its sub-bullets, that talks about a macOS
## build or download, and a heading left with nothing under it. Each one
## dropped is named on stderr.
fNoMacBuilds(){
	"${py}" -c 'import re, sys
mac = re.compile(r"\bmacOS (?:builds?|downloads?|installers?|packages?|releases?|binar(?:y|ies)|app bundle|\.app\b|\.dmg|\.zip)"
                 r"|\b(?:build|built|download|installer|package)s? (?:for|of) macOS|\.dmg\b|\bnotari[sz]|\bApple silicon (?:build|binar)", re.I)
# Each line with the top-level bullet it belongs to, -1 for none. An indented
# line belongs to the bullet above it, even past a blank line.
rows, owner, text = [], -1, {}
for line in sys.stdin.read().splitlines():
    if line.startswith("- "):
        owner = len(rows)
        text[owner] = line
    elif line.strip() and not line[:1].isspace():
        owner = -1
    elif line.strip() and owner >= 0:
        text[owner] += " " + line.strip()
    rows.append((owner if line.strip() else -1, line))
drop = {o for o, t in text.items() if mac.search(t)}
for o in sorted(drop):
    print("public notes leave out: " + rows[o][1][:100], file=sys.stderr)
lines = [l for o, l in rows if o not in drop]
out = []
for i, l in enumerate(lines):
    if l.startswith("#"):
        rest = [x for x in lines[i + 1:] if x.strip()]
        if not rest or rest[0].startswith("#"):
            continue
    if not l.strip() and (not out or not out[-1].strip()):
        continue
    out.append(l)
while out and not out[-1].strip():
    out.pop()
print("\n".join(out))'
}

## $1 version, then assets files, if any.
fNotes(){
	local ver="${1#v}" body table="" build tableArgs=()
	shift
	if ! body="$(bash "${here}/changelog-notes.bash" "${ver}" ${changelog:+"${changelog}"})"; then
		echo "no changelog section for ${ver} - notes get a placeholder" >&2
		body="See the changelog for details."
	fi
	if ((private)); then tableArgs=(--private); else body="$(fNoMacBuilds <<< "${body}")"; fi
	(($# == 0)) || table="$("${py}" "${here}/release-table.py" "${tableArgs[@]}" "$@")"
	## Same number the binaries have: both read it off the release's commit date.
	## That's the tag once there is one, since notes redone later run from wherever HEAD is.
	build="$( tagCt="$(git -C "${here}/../.." log -1 --format=%ct "refs/tags/v${ver}" 2>/dev/null || true)"
		[[ -z "${tagCt}" ]] || export SOURCE_DATE_EPOCH="${tagCt}"
		source "${here}/include/source-date.bash"; fSetSourceDate "${here}/../.."
		"${py}" "${here}/../../source/build-number.py" )"
	[[ -z "${table}" ]] || printf '%s\n\n' "${table}"
	printf '%s\n' "${body}"
	printf '\n---\n\nBuild %s\n' "${build}"
}

if ((! update)); then
	fNotes "$@"
	exit 0
fi

tag="$1"
scratch="$(mktemp -d "${TMPDIR:-/tmp}/release-notes.XXXXXX")"
trap 'fSafeRm_IfThere "${scratch}"' EXIT
gh release view "${tag}" --json assets > "${scratch}/assets.json"
settled=0
for try in 1 2 3 4 5; do
	"${py}" "${here}/release-table.py" --names "${scratch}/assets.json" > "${scratch}/before.txt"
	fNotes "${tag}" "${scratch}/assets.json" > "${scratch}/notes.md"
	gh release edit "${tag}" --notes-file "${scratch}/notes.md" >/dev/null
	gh release view "${tag}" --json assets > "${scratch}/assets.json"
	"${py}" "${here}/release-table.py" --names "${scratch}/assets.json" > "${scratch}/after.txt"
	if cmp -s "${scratch}/before.txt" "${scratch}/after.txt"; then
		fEcho "OK: ${tag} notes list $(wc -l < "${scratch}/after.txt" | tr -d ' ') file(s)"
		settled=1; break
	fi
	fEcho "${tag} files changed while writing its notes, try ${try}"
done
((settled)) || { fEcho "FAILED: ${tag} files kept changing; rerun: cicd/utility/release-notes.bash --update ${tag}" >&2; exit 1; }
((! noPrivate)) || exit 0
## The private release links these files too, so its table goes stale with ours.
runner="$( root="$(cd "${here}/../.." && pwd)"; source "${here}/../config.bash" >/dev/null; echo "${PRIVATE_RUNNER:-}" )"
[[ -n "${runner}" && -x "${runner}" ]] || exit 0
"${runner}" --public "$(cd "${here}/../.." && pwd)" --publish "${tag}" --notes-only \
	|| { fEcho "FAILED: private release notes; rerun: ${runner} --public . --publish ${tag} --notes-only" >&2; exit 1; }
