#!/usr/bin/env bash

##	- Purpose: Build the Windows release .zip from the cross-compiled build, so the
##	  one-liner installer has something to fetch. install.ps1 only ever looks for
##	  the contract-named zip, and until now nothing produced one.
##	- Layout is the release contract from design.md, not the developer snapshot:
##	  one top-level folder, with nemo-anywhere.exe at its root beside its DLLs, so
##	  the normal Windows DLL search finds them and no launcher or environment
##	  setup is needed. The dev snapshot's split app/ + mingw64/ tree is flattened.
##	- Runs from the cross-build container, which has both the built exe and the
##	  mingw sysroot the runtime comes from.
##	- Syntax:
##	  cicd/win/pack-zip.bash [options]
##	  Options:
##	   --out DIR   write the zip here (default: cicd/artifacts/release)

##	History: At bottom of script.

##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only


set -Eeuo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${HERE}/../.." && pwd)"
SLUG="nemo-anywhere"
BUILD="${NEMO_WIN_BUILD:-/build-win}"
SYSROOT="/opt/win-sysroot/mingw64"
OUT="${ROOT}/cicd/artifacts/release"

# shellcheck source=../utility/include/echo.bash
source "${ROOT}/cicd/utility/include/echo.bash"
# shellcheck source=../utility/include/source-date.bash
source "${ROOT}/cicd/utility/include/source-date.bash"
# shellcheck source=../utility/include/run-temp.bash
source "${ROOT}/cicd/utility/include/run-temp.bash"
# shellcheck source=win-box.bash
source "${HERE}/win-box.bash"
# shellcheck source=../utility/include/pixbuf-loaders.bash
source "${ROOT}/cicd/utility/include/pixbuf-loaders.bash"

while (($#)); do case "$1" in
	--out)     OUT="${2:?--out needs a path}"; shift 2 ;;
	--out=*)   OUT="${1#*=}"; shift ;;
	-h|--help) sed -n '/^##	- Purpose:/,/^##	History:/p' "${BASH_SOURCE[0]}" | sed '$d; s/^##	\{0,1\}//'; exit 0 ;;
	*)         fDie "unknown option: $1 (try --help)" ;;
esac; done

command -v zip >/dev/null 2>&1 || fDie "zip isn't installed"
work=""
trap 'fSafeRm_IfThere "${work}"; fStepBox_Stop' EXIT
fWinBox_Start "windows zip" || exit 1
docker exec "${CONTAINER}" test -x "${BUILD}/src/${SLUG}.exe" 2>/dev/null \
	|| fDie "no built exe at ${BUILD}/src/${SLUG}.exe - build the Windows target first"

ver="$(grep -oP "(?<![_[:alnum:]])version\s*:\s*'\K[^']+" "${ROOT}/source/meson.build" | head -1 || true)"
[[ -n "${ver}" ]] || fDie "no version in source/meson.build"

fSetSourceDate "${ROOT}"
fWarnIfSourceDateIsAGuess "${ROOT}"

## The exe was linked by a separate, manual cross build, so it can easily predate
## the commit being packed. Its PE header says which commit it came from.
pe="$(fPeTimestamp <(docker exec "${CONTAINER}" head -c 4096 "${BUILD}/src/${SLUG}.exe"))"
if [[ "${pe}" != "${SOURCE_DATE_EPOCH}" ]]; then
	fEcho "WARNING: the built exe is stamped ${pe:-unknown}, not ${SOURCE_DATE_EPOCH} - rebuild it before packing a release"
fi

name="${SLUG}-${ver}-windows-x86_64"

fEcho_Clean
fEcho "Packing ${name}.zip"


#••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
# Flatten the runtime into one folder inside the container

## Everything the app loads by a path relative to the exe (icons, themes, schemas,
## pixbuf loaders, thumbnailers) keeps its share/ and lib/ layout; only the split
## between the app and the sysroot goes away.
## The step's container is new, and goes at exit with its /tmp, so nothing
## there needs clearing first or after.
docker exec "${CONTAINER}" sh -c "
	set -e
	mkdir -p /tmp/${name}/lib /tmp/${name}/share
	cd ${SYSROOT}

	## Not libgsf, which a sysroot made before fetch-sysroot.bash dropped it
	## still has. Nothing in the app links it.
	for d in bin/*.dll; do
		case \"\${d##*/}\" in libgsf-*) ;; *) cp \"\$d\" /tmp/${name}/ ;; esac
	done
	## No program but the app: not gdbus.exe, and not GLib's spawn helpers
	## (2026100917220603). test-bundle-exes.ps1 refuses any other.
	cp -r lib/gdk-pixbuf-2.0 /tmp/${name}/lib/
	## Icons: hicolor only, as in the single exe. GTK looks in any Adwaita on
	## disk before hicolor, which is where the bundled sets sit, so the
	## sysroot's blue folders drew over them (2026102515500000).
	mkdir -p /tmp/${name}/share/icons
	cp -r share/icons/hicolor /tmp/${name}/share/icons/
	cp -r share/themes /tmp/${name}/share/
	[ -d share/glib-2.0/schemas ] && { mkdir -p /tmp/${name}/share/glib-2.0; cp -r share/glib-2.0/schemas /tmp/${name}/share/glib-2.0/; } || true
	[ -d etc ] && cp -r etc /tmp/${name}/ || true

	## The app's own binaries and data go on top, so a build always wins over
	## anything of the same name from the sysroot.
	cp ${BUILD}/src/${SLUG}.exe /tmp/${name}/
	find ${BUILD} -maxdepth 3 -name '*.dll' -exec cp {} /tmp/${name}/ \; 2>/dev/null || true
	if [ -d /src/source/data ]; then
		mkdir -p /tmp/${name}/share/${SLUG}
	fi
"

## The same descriptors as the native bundle, from a sysroot made before
## fetch-sysroot.bash left the gdk-pixbuf ones out too.
docker exec "${CONTAINER}" bash -c 'source /src/cicd/utility/include/thumbnailers.bash && fStageThumbnailers "$1" "$2"' \
	_ "${SYSROOT}/share/thumbnailers" "/tmp/${name}/share/thumbnailers" \
	|| fDie "thumbnailer descriptors"

## GTK needs its schemas compiled; the output is architecture-independent, so the
## container's own tool produces a file the Windows build reads fine.
docker exec "${CONTAINER}" sh -c "
	[ -d /tmp/${name}/share/glib-2.0/schemas ] &&
		glib-compile-schemas /tmp/${name}/share/glib-2.0/schemas 2>/dev/null || true
"


#••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
# Pull it out and zip it

work="$(mktemp -d)"

docker cp "${CONTAINER}:/tmp/${name}" "${work}/${name}" >/dev/null

[[ -f "${work}/${name}/${SLUG}.exe" ]] || fDie "flattened tree has no ${SLUG}.exe"
## The GTK settings and font config the single exe has. The sysroot's etc has
## neither, and without them the zip drew with Adwaita (2026101007562511).
mkdir -p "${work}/${name}/etc"
cp -r "${ROOT}/cicd/win/bundle-etc/." "${work}/${name}/etc/"
## Copied from the sysroot, where fetch-sysroot.bash only warns when it can't
## make one.
fCheckLoadersCache "${work}/${name}/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache" \
	|| fDie "the zip would have no usable gdk-pixbuf loaders.cache - rebuild the sysroot"

mkdir -p "${OUT}"
rm -f "${OUT}/${name}.zip"
## zip is the one archiver here that ignores SOURCE_DATE_EPOCH, so the mtimes have
## to be set on disk first. -X drops the unix uid/gid and high-precision time extra
## fields, and feeding a sorted list fixes the entry order that -r would take from
## readdir. Note zip's own floor is 1980, so a zero epoch is clamped to it.
find "${work}/${name}" -exec touch -h -d "@${SOURCE_DATE_EPOCH}" {} +
( cd "${work}" && find "${name}" -print | LC_ALL=C sort | zip -qX "${OUT}/${name}.zip" -@ )

fEcho "OK: ${name}.zip ($(du -h --apparent-size "${OUT}/${name}.zip" | cut -f1))"
fEcho_Clean "contents: $(unzip -l "${OUT}/${name}.zip" | tail -1 | awk '{print $2}') entries, exe at the folder root"
fEcho_Clean


##	History:
##		- 2026-08-04: Created, so the Windows one-liner installer has an asset.
##		- 2026-10-13: GTK settings and font config from cicd/win/bundle-etc.
##		- 2026-10-26: A step container of its own, not nemo-winbuild.
##		- 2026-11-11: Only hicolor from the sysroot's icons, as the single exe has.
