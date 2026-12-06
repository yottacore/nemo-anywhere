#!/usr/bin/env bash

##	- Purpose: Checks on the Linux release tarball that need no display.
##	  Every file it installs has the app's name somewhere in its path, so
##	  nothing can end up where upstream Nemo installs. The .deb and .rpm get the
##	  same check when dpkg-deb and rpm are on the box. And the action
##	  layout editor's launcher, copied into a prefix somewhere else, runs the
##	  editor beside it rather than the one it was configured with, under the
##	  name the program spawns it by, with the first python3 or python3.N on
##	  PATH that has PyGObject. And none of the tarball, .deb and .rpm has
##	  the office programs and libgsf the app no longer includes, through
##	  cicd/utility/test-bundle-left-out.bash.
##	- A missing tarball skips with exit 77.
##	- Syntax: cicd/linux/test-prefix.bash [tarball | --arch ARCH]
##	  The default is this version's x86_64 tarball; --arch picks another
##	  arch's. The only thing run is the editor's shell launcher, so any arch
##	  checks on any box.
##	- Test ID: dd5f0

##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

set -Eeuo pipefail
echo "[ Test $(sed -n 's/^##[[:space:]]*\(- \)\{0,1\}Test ID: //p' "${BASH_SOURCE[0]}") ${BASH_SOURCE[0]##*/} ]"

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# shellcheck source=../utility/include/run-temp.bash
source "${root}/cicd/utility/include/run-temp.bash"
cd "${root}"

fEcho_Clean(){ echo "${@}"; }
fEcho(){       if [[ -n "${*}" ]]; then fEcho_Clean "[ ${*} ]"; else fEcho_Clean ""; fi; }

readonly slug="nemo-anywhere"
readonly editor="${slug}-action-layout-editor"
ver="$(grep -oP "(?<![_[:alnum:]])version\s*:\s*'\K[^']+" source/meson.build | head -1 || true)"
if [[ "${1:-}" == --arch ]]; then
	tarball="${root}/cicd/artifacts/release/${slug}-${ver}-linux-${2:?--arch needs an arch}.tar.gz"
else
	tarball="${1:-${root}/cicd/artifacts/release/${slug}-${ver}-linux-x86_64.tar.gz}"
fi
if [[ ! -f "${tarball}" ]]; then
	fEcho "prefix check skipped: no ${tarball##*/} (run the release lane first)"
	exit 77
fi

scratch="$(mktemp -d "${TMPDIR:-/tmp}/${slug}-prefix-check.XXXXXX")"
trap 'fSafeRm_IfThere "${scratch}"' EXIT

failures=0
fFail(){ fEcho "FAILED: $*"; failures=$((failures + 1)); }

## $1 label; stdin one path per line, directories already left out. A path
## passes when one of its parts starts with the app's name, or with the bus
## name it goes by.
fCheckNames(){
	local label="$1" path part named count=0
	local -a parts
	while IFS= read -r path; do
		path="${path#./}"; path="${path#/}"
		[[ -n "${path}" ]] || continue
		count=$((count + 1))
		named=0
		IFS=/ read -r -a parts <<<"${path}"
		for part in "${parts[@]}"; do
			case "${part}" in
				"${slug}"*|"lib${slug}"*|org.NemoAnywhere*) named=1; break ;;
			esac
		done
		((named)) || fFail "${label}: ${path} doesn't have the name ${slug}"
	done
	((count > 0)) || fFail "${label}: no files listed"
	fEcho_Clean "${label}: ${count} file(s) looked at"
	return 0
}

fEcho "Prefix check against ${tarball##*/}"

mkdir -p "${scratch}/unpacked"
tar -xzf "${tarball}" -C "${scratch}/unpacked"
prefix="$(find "${scratch}/unpacked" -mindepth 1 -maxdepth 1 -type d -print -quit)"
[[ -n "${prefix}" ]] || { fEcho "FAILED: ${tarball##*/} has no top-level folder"; exit 1; }

fCheckNames "tarball" < <(cd "${prefix}" && find . ! -type d)

deb="${tarball%.tar.gz}.deb"
if [[ -f "${deb}" ]] && command -v dpkg-deb >/dev/null 2>&1; then
	fCheckNames "deb" < <(dpkg-deb --fsys-tarfile "${deb}" | tar -t | { grep -v '/$' || true; })
else
	fEcho_Clean "no .deb or no dpkg-deb; the .deb not checked"
fi

rpm_file="${tarball%.tar.gz}.rpm"
if [[ -f "${rpm_file}" ]] && command -v rpm >/dev/null 2>&1; then
	## Directories the package owns are listed too, and are left out by mode.
	fCheckNames "rpm" < <(rpm -qp --qf '[%{FILEMODES:perms} %{FILENAMES}\n]' "${rpm_file}" 2>/dev/null | { grep -v '^d' || true; } | cut -d' ' -f2-)
else
	fEcho_Clean "no .rpm or no rpm; the .rpm not checked"
fi

## The office programs the app no longer includes, and libgsf (2026100909260549).
kind="${tarball##*/}"; kind="${kind%.tar.gz}"; kind="linux-${kind##*-linux-}"
rc=0
bash "${root}/cicd/utility/test-bundle-left-out.bash" --dir "$(dirname "${tarball}")" "${kind}" || rc=$?
[[ "${rc}" == 0 || "${rc}" == 77 ]] || fFail "bundle check on ${kind} (exit ${rc})"

## The program spawns the editor by this name out of its own bin folder, so
## the name has to be in the program and on the file.
[[ -x "${prefix}/bin/${editor}" ]] || fFail "no bin/${editor}"
LC_ALL=C grep -q -a -F -- "${editor}" "${prefix}/bin/${slug}" || fFail "bin/${slug} doesn't name ${editor}"

## A prefix somewhere it was never configured for, with a space in the path,
## and the editor swapped for a stub that says where it is.
moved="${scratch}/moved here/${slug}"
mkdir -p "${moved}/bin" "${moved}/share/${slug}"
cp "${prefix}/bin/${editor}" "${moved}/bin/"
cp -R "${prefix}/share/${slug}/layout-editor" "${moved}/share/${slug}/"
stub="${moved}/share/${slug}/layout-editor/nemo_action_layout_editor.py"
## The stub keeps the real script's first line, so a launcher that runs it by its shebang, or takes a real python off PATH, gets the box's own python, which says so.
{ head -n 1 "${prefix}/share/${slug}/layout-editor/nemo_action_layout_editor.py"; echo 'import sys; print("the real " + sys.executable)'; } >"${stub}"
chmod +x "${stub}"
want="$(realpath "${stub}")"

## Stand-in pythons. One with PyGObject prints the script it was handed; one without it says so if it's ever run.
fFakePython(){
	local path="$1" body="$2"
	mkdir -p "$(dirname "${path}")"
	printf '#!/bin/sh\n%s\n' "${body}" >"${path}"
	chmod +x "${path}"
}
# shellcheck disable=SC2016 # the stand-ins' own sh text
readonly withGi='[ "$1" = -c ] && exit 0; echo "$1"' noGi='[ "$1" = -c ] && exit 1; echo "ran the python without gi"'
fFakePython "${scratch}/py-gi/python3" "${withGi}"
fFakePython "${scratch}/py-nogi/python3" "${noGi}"
fFakePython "${scratch}/py-versioned/python3.12" "${withGi}"

## $1 label; $2 PATH ahead of the box's own; $3 the launcher. No display, in case a wrong turn starts a real editor installed on the box.
fRunLauncher(){
	local label="$1" pathAhead="$2" launcher="$3" ran
	ran="$(env -u DISPLAY -u WAYLAND_DISPLAY PATH="${pathAhead}:${PATH}" "${launcher}" 2>&1 || true)"
	[[ "$(realpath -m "${ran}")" == "${want}" ]] || fFail "${label} ran ${ran:-nothing}, not ${want}"
}

fRunLauncher "the moved launcher" "${scratch}/py-gi" "${moved}/bin/${editor}"

## Run through a link, as it is from a folder on PATH.
ln -s "${moved}/bin/${editor}" "${scratch}/${editor}"
fRunLauncher "the launcher through a link" "${scratch}/py-gi" "${scratch}/${editor}"

## FreeBSD's pkg can leave only a versioned python3.N, and macOS has a /usr/bin/python3 without PyGObject ahead of Homebrew's (2026112815520062).
fRunLauncher "the launcher with only python3.12" "${scratch}/py-versioned" "${moved}/bin/${editor}"
fRunLauncher "the launcher with a python3 without gi first" "${scratch}/py-nogi:${scratch}/py-gi" "${moved}/bin/${editor}"

if ((failures)); then
	fEcho "FAILED: prefix check, ${failures} problem(s)"
	exit 1
fi
fEcho "OK: prefix check"
