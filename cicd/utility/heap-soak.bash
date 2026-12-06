#!/usr/bin/env bash

##	- Purpose: The heap growth soak, under --leakcheck. The debug build runs on a
##	  headless display under heaptrack, with a probe preloaded that opens and
##	  closes tabs, folders, and thumbnails in a loop
##	  (source/test/test-nemo-heap-soak-probe.c). It runs N rounds and then 2N,
##	  each in a program of its own, and fails when the heap left at exit after
##	  2N is more than SOAK_MARGIN bytes above the one after N.
##	- First the same run with a planted loop that keeps SOAK_PLANT bytes a
##	  round, which has to fail, so a soak that can't see growth never passes.
##	- Plain build, in the dev image: heaptrack and ASan can't share a build.
##	- Each run's heaptrack data, report and app log are in
##	  cicd/artifacts/heap-soak/last/, and each real run also keeps its report
##	  as cicd/artifacts/heap-soak/report_<stamp>.txt, GFS-rotated.
##	- Env: SOAK_ROUNDS (N, even, default 12), SOAK_MARGIN (default 393216),
##	  SOAK_PLANT (default 98304). A leak smaller than the margin is left for
##	  the leak tests to find.
##	- The heap the probe reads during the run swung by a megabyte under load,
##	  -500 KB to 2 MB on 2026-11-29 at load 40 to 75, with nothing planted. What
##	  is left at exit after 24 rounds stayed between 7.06 and 7.20 MB from
##	  2026-11-08 on, at any load, and grew about 3 KB a round from 8 rounds to 40.
##	- --planted-only runs only the planted run, and --soak-only only the real
##	  one, for a look by hand.
##	- Syntax: cicd/utility/heap-soak.bash [--planted-only|--soak-only]
##	- Test ID: de8er
##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

set -Eeuo pipefail

case "${1:-}" in
	-h|--help) sed -n '/^##\t- Purpose:/,/^##\tCopyright/p' "${BASH_SOURCE[0]}" | sed '$d; s/^##\t\{0,1\}//'; exit 0 ;;
esac

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "${here}/../.." && pwd)"
# shellcheck source=include/echo.bash
source "${here}/include/echo.bash"
# shellcheck source=include/run-temp.bash
source "${here}/include/run-temp.bash"

rounds="${SOAK_ROUNDS:-12}"
margin="${SOAK_MARGIN:-393216}"
plant="${SOAK_PLANT:-98304}"


#••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
# In the container: one soak run, its logs on stderr and a tar of its results
# on stdout.

fInner(){
	local plantBytes="$1" rounds="$2" work disp app probe rc=0
	# shellcheck source=include/xvfb.bash
	source "${here}/include/xvfb.bash"
	command -v heaptrack >/dev/null || { echo "no heaptrack in the image" >&2; exit 77; }

	nice -n 19 ninja -C /build -j "${CICD_MAX_JOBS:-1}" src/nemo-anywhere test/libtest-nemo-heap-soak-probe.so >&2
	app=/build/src/nemo-anywhere
	probe=/build/test/libtest-nemo-heap-soak-probe.so

	work="$(mktemp -d)"
	mkdir -p "${work}/tree/pics" "${work}/home" "${work}/out"
	## Mixed sizes, so the thumbnailer scales each one.
	local i
	for i in $(seq 1 24); do
		convert -size "$((40 + i * 9))x$((30 + i * 7))" "plasma:" "${work}/tree/pics/pic-${i}.png" 2>/dev/null \
			|| printf 'P1\n2 2\n1 0 0 1\n' > "${work}/tree/pics/pic-${i}.pbm"
	done
	printf 'text\n' > "${work}/tree/note.txt"

	fXvfbStart :120 1280x900x24 "${work}/xvfb.log" >&2 || { echo "no headless display" >&2; exit 1; }
	disp="${XVFB_DISPLAY}"

	DISPLAY="${disp}" HOME="${work}/home" XDG_CONFIG_HOME="${work}/home/.config" \
		XDG_CACHE_HOME="${work}/home/.cache" XDG_DATA_HOME="${work}/home/.local/share" \
		DBUS_SESSION_BUS_ADDRESS="disabled:" NEMO_TESTGUARD_ALL_DELETES=0 \
		GLIBC_TUNABLES="glibc.malloc.tcache_count=0:glibc.malloc.arena_max=1" \
		G_SLICE=always-malloc G_DEBUG=gc-friendly \
		NEMO_SOAK_OUT="${work}/out/soak.txt" NEMO_SOAK_ROUNDS="${rounds}" NEMO_SOAK_PLANT="${plantBytes}" \
		LD_PRELOAD="${probe}" \
		timeout 900 nice -n 19 heaptrack -o "${work}/out/heaptrack" "${app}" --geometry=900x700 "${work}/tree/pics" \
		> "${work}/out/app.log" 2>&1 || rc=$?
	kill "${XVFB_PID}" 2>/dev/null || true
	echo "exit ${rc}" >> "${work}/out/soak.txt"
	local data
	for data in "${work}/out/heaptrack.zst" "${work}/out/heaptrack.gz" ""; do
		[[ ! -f "${data}" ]] || break
	done
	if [[ -n "${data}" ]]; then
		heaptrack_print --print-leaks 1 --peak-limit 20 --print-allocators 0 --print-temporary 0 \
			"${data}" > "${work}/out/report.txt" 2>&1 || true
	fi
	tar -C "${work}/out" -cf - .
}

case "${1:-}" in
	--inner) fInner "${2:?}" "${3:?}"; exit 0 ;;
esac


#••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
# On the host

out="${root}/cicd/artifacts/heap-soak"
last="${out}/last"
mkdir -p "${out}"

## heaptrack_print's "7.11M" as bytes. Its units go by 1000.
fBytes(){
	awk '{ v = $1; u = substr(v, length(v)); n = substr(v, 1, length(v) - 1); m = 1
		if (u == "K") m = 1e3; else if (u == "M") m = 1e6; else if (u == "G") m = 1e9; else if (u != "B") { n = v }
		printf "%d\n", n * m }' <<< "$1"
}

## One program run of 2 x <probe rounds>. Prints the heap left at exit, or fails with why.
fRun(){
	local name="$1" plantBytes="$2" probeRounds="$3" dir="${last}/$1" left
	fSafeRm_Under "${root}/cicd/artifacts" "${dir}"; mkdir -p "${dir}"
	# shellcheck disable=SC2016  ## expanded in the step's container
	bash "${here}/docker-run.bash" "heap soak ${name}" \
		"bash /src/cicd/utility/heap-soak.bash --inner ${plantBytes} ${probeRounds}" | tar -C "${dir}" -xf - \
		|| { fEcho "FAILED: ${name}: the soak run itself failed" >&2; return 2; }
	grep -q '^done$' "${dir}/soak.txt" 2>/dev/null \
		|| { fEcho "FAILED: ${name}: the probe didn't finish; last lines of the app:" >&2; grep '^FAIL' "${dir}/soak.txt" >&2; tail -5 "${dir}/app.log" >&2; return 2; }
	left="$(sed -n 's/^total memory leaked: \([0-9.]*[BKMG]\)$/\1/p' "${dir}/report.txt" 2>/dev/null)"
	[[ -n "${left}" ]] || { fEcho "FAILED: ${name}: no total left at exit in its report" >&2; return 2; }
	fBytes "${left}"
}

## Prints how much more is left at exit after 2N rounds than after N.
fGrowth(){
	local name="$1" plantBytes="$2" short long
	short="$(fRun "${name}-short" "${plantBytes}" "$((rounds / 2))")" || return 2
	long="$(fRun "${name}" "${plantBytes}" "${rounds}")" || return 2
	fEcho_Clean "${name}: ${short} bytes left at exit after ${rounds} rounds, ${long} after $((2 * rounds)), $((long - short)) more (margin ${margin})" >&2
	echo "$((long - short))"
}

echo "[ Test $(sed -n 's/^##[[:space:]]*\(- \)\{0,1\}Test ID: //p' "${BASH_SOURCE[0]}") ${BASH_SOURCE[0]##*/} ]"
## Counts only, before any arithmetic or the container's command line sees them.
for n in "${rounds}" "${margin}" "${plant}"; do [[ "${n}" =~ ^[0-9]{1,12}$ ]] || fDie "SOAK_ROUNDS, SOAK_MARGIN and SOAK_PLANT take a count, not ${n}"; done
((rounds >= 2 && rounds % 2 == 0)) || fDie "SOAK_ROUNDS has to be even and at least 2, not ${rounds}"
failed=0

if [[ "${1:-}" != "--soak-only" ]]; then
	fSection "Heap soak: planted growth of ${plant} bytes a round"
	grew="$(fGrowth planted "${plant}")" || failed=1
	if ((! failed)) && ((grew <= margin)); then
		fEcho "FAILED: the soak missed a planted growth of ${plant} bytes a round"
		failed=1
	fi
fi

if [[ "${1:-}" != "--planted-only" ]] && ((! failed)); then
	fSection "Heap soak: ${rounds} rounds, then $((2 * rounds))"
	if grew="$(fGrowth soak 0)"; then
		((grew <= margin)) || { fEcho "FAILED: the heap left at exit grew ${grew} bytes, over the margin of ${margin}"; failed=1; }
		stamp="$(date +%Y%m%d-%H%M%S)"
		cp -f "${last}/soak/report.txt" "${out}/report_${stamp}.txt" 2>/dev/null || true
		# shellcheck source=include/gfs-rotate.bash
		source "${here}/include/gfs-rotate.bash"
		gfs_rotate "${out}" report txt >/dev/null 2>&1 || true
	else
		failed=1
	fi
fi

if ((failed)); then
	echo "FAIL de8er heap growth soak"
	fDie "heap soak"
fi
echo "PASS de8er heap growth soak"
fEcho "OK: heap soak"
fEcho_Clean
