#!/usr/bin/env bash

##	- Purpose: The FreeBSD lane, run from the Linux box. Sends the working tree
##	  to the FreeBSD box and runs one of these there:
##	  --tests     build with -Dwerror=true, the suite on an X server of its own,
##	              then --version, through linux/run-tests.bash, which runs there too
##	  --release   the release build and pkg file (bsd/release.bash). The prefix
##	              comes back and is packed here as the -bsd- tarball install.bash
##	              looks for, with the same stamp and order as the Linux one; the
##	              pkg comes back beside it, and the sums file is rewritten.
##	- What goes over is the files git knows about, tracked and untracked but not
##	  ignored, as they are in the working tree, the way release-arm64.bash sends
##	  them. They go to a run folder of this run's own on the box,
##	  <temp>/nemo-anywhere/<YYYYmmDD-HHMMSS>_<NNN>/src, with the build dir
##	  beside them, and the folder is removed at the end, a failure included,
##	  along with the project's stale ones there (include/box-wrap.bash). The
##	  build there was never incremental, since the reconfigure rebuilt it all.
##	  --keep-temp on cicd.bash keeps it.
##	- The box is shared, so it is taken for the run through the VM state helper
##	  or the host lock, whichever is on this box (include/box-wrap.bash). The
##	  helper starts a VM that is off, waits for its ssh, and puts it back after.
##	  The lane then waits for its own user to log in, since that can lag right
##	  after a boot, and for its clock to agree with this one, since a VM
##	  resumed from paused keeps the time it stopped at. A box that doesn't
##	  respond in time, or whose clock stays off, is an error. One that doesn't
##	  respond at all exits 77, a skip, unless it's a paused or off VM here, or
##	  another session holds it. A VM that's running with no network is a skip.
##	- The build and the suite run there under nice 19, with jobs worked out
##	  from that box's own CPU count and load, the same way as for a step here
##	  (include/jobs.bash), right before they start.
##	- Its steps print the way cicd.bash's do, as "FreeBSD N of M", since the
##	  lane is itself one step of that run.
##	- NEMO_BSD_HOST is the ssh target (default bsdtest@vmFreeBSD), NEMO_BSD_LOCK
##	  its lock name (default vmFreeBSD), NEMO_BSD_JOBS pins the build and test
##	  jobs, NEMO_BSD_READY_WAIT the seconds to wait for the login (default 600).
##	- Syntax: lane.bash --tests|--release

##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

set -Eeuo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SLUG="nemo-anywhere"
OUT="${ROOT}/cicd/artifacts/release"
bsdHost="${NEMO_BSD_HOST:-bsdtest@vmFreeBSD}"
lockName="${NEMO_BSD_LOCK:-vmFreeBSD}"
jobsPin="${NEMO_BSD_JOBS:-}"
readyWaitSec="${NEMO_BSD_READY_WAIT:-600}"
## A cold build plus the suite runs past the lock's default lease.
lockWaitSec=1800

# shellcheck source=../utility/include/echo.bash
source "${ROOT}/cicd/utility/include/echo.bash"
# shellcheck source=../utility/include/run-temp.bash
source "${ROOT}/cicd/utility/include/run-temp.bash"
# shellcheck source=../utility/include/source-date.bash
source "${ROOT}/cicd/utility/include/source-date.bash"
# shellcheck source=../utility/include/release-files.bash
source "${ROOT}/cicd/utility/include/release-files.bash"
# shellcheck source=../utility/include/box-wrap.bash
source "${ROOT}/cicd/utility/include/box-wrap.bash"
lockTool="$(fBoxWrap_Tool)"

## 8s was too short for a VM that had just booted on a busy host.
sshOpts=(-o ConnectTimeout=30 -o BatchMode=yes -o LogLevel=ERROR)

## FreeBSD has no ionice.
remoteNice="nice -n 19"

## Set by fSend, once the box has its run folder.
remoteDir=""

## The step closes first, so its line says how the work went, not the cleanup.
fOnExit(){
	local rc=$?
	trap - EXIT INT TERM HUP
	fLaneStep_OnExit "${rc}"
	fBoxWrap_RunDirDone "${bsdHost}" "${sshOpts[@]}" || true
	exit "${rc}"
}

## Every remote command is put together on this side.
# shellcheck disable=SC2029
fSend(){
	local rc=0
	fLaneStep "Box ready"
	## Runs there.
	# shellcheck disable=SC2016
	fBoxWrap_WaitReady "${bsdHost}" "${readyWaitSec}" 'test "$(uname -s)" = FreeBSD || exit 3' "${sshOpts[@]}" || rc=$?
	case "${rc}" in
		0) ;;
		3) fDie "${bsdHost} is not a FreeBSD box" ;;
		*) fDie "${bsdHost} did not answer as that user in ${readyWaitSec}s" ;;
	esac
	fBoxWrap_ClockReady "${bsdHost}" "${sshOpts[@]}" || fDie "${bsdHost} has the wrong time, and meson would stop on it"
	fLaneStep "Send"
	fBoxWrap_RunDir "${SLUG}" "${bsdHost}" "${sshOpts[@]}" || fDie "couldn't make a run folder on ${bsdHost}"
	remoteDir="${boxRunDir}/src"
	ssh "${sshOpts[@]}" "${bsdHost}" "mkdir ${remoteDir}"
	## --ignore-failed-read: a file deleted in the tree but not yet in git is
	## still listed, and the Linux build wouldn't see it either.
	( cd "${ROOT}" && git ls-files -z --cached --others --exclude-standard \
		| tar --null -T - --ignore-failed-read -cf - ) \
		| ssh "${sshOpts[@]}" "${bsdHost}" "tar -xf - -C ${remoteDir}"
	fEcho_Clean "sent $(cd "${ROOT}" && git ls-files --cached --others --exclude-standard | wc -l) files to ${bsdHost}:${remoteDir}"
}

# shellcheck disable=SC2029
fTests(){
	fEcho_Clean ""
	fEcho "FreeBSD build and suite on ${bsdHost}"
	fLaneStep_Plan FreeBSD "Box ready" "Send" "Build and suite"
	fSend
	fLaneStep "Build and suite"
	fBoxWrap_Jobs "${jobsPin}" "${bsdHost}" "${sshOpts[@]}" || fDie "couldn't read the CPU count and load on ${bsdHost}"
	ssh "${sshOpts[@]}" "${bsdHost}" "$(fBoxWrap_RunCmd) BUILD_DIR=${boxRunDir}/build NEMO_TEST_JOBS=${boxJobs} ${remoteNice} bash cicd/linux/run-tests.bash"
}

# shellcheck disable=SC2029
fRelease(){
	local ver name started secs

	ver="$(grep -oP "(?<![_[:alnum:]])version\s*:\s*'\K[^']+" "${ROOT}/source/meson.build" | head -1 || true)"
	[[ -n "${ver}" ]] || fDie "no version in source/meson.build"
	fSetSourceDate "${ROOT}"
	fWarnIfSourceDateIsAGuess "${ROOT}"

	fEcho_Clean ""
	fEcho "FreeBSD release build on ${bsdHost}"
	fLaneStep_Plan FreeBSD "Box ready" "Send" "Release build" "Bring back"
	fSend
	fLaneStep "Release build"
	fBoxWrap_Jobs "${jobsPin}" "${bsdHost}" "${sshOpts[@]}" || fDie "couldn't read the CPU count and load on ${bsdHost}"
	started="$(date +%s)"
	ssh "${sshOpts[@]}" "${bsdHost}" "$(fBoxWrap_RunCmd) SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH} CICD_MAX_JOBS=${boxJobs} ${remoteNice} bash cicd/bsd/release.bash"
	secs=$(( $(date +%s) - started ))

	fLaneStep "Bring back"

	## The arch is whatever the box built for.
	name="$(ssh "${sshOpts[@]}" "${bsdHost}" "cd ${remoteDir}/cicd/artifacts/release && ls -d ${SLUG}-${ver}-bsd-*.pkg" | sed 's/\.pkg$//' | head -1 || true)"
	[[ "${name}" == "${SLUG}-${ver}-bsd-"* ]] || fDie "no ${SLUG}-${ver}-bsd-*.pkg on ${bsdHost}"

	mkdir -p "${OUT}"
	fSafeRm_Under "${OUT}" "${OUT}/${name}" "${OUT}/${name}.tar.gz" "${OUT}/${name}.pkg"
	scp -q "${sshOpts[@]}" "${bsdHost}:${remoteDir}/cicd/artifacts/release/${name}.pkg" "${OUT}/${name}.pkg"
	ssh "${sshOpts[@]}" "${bsdHost}" "tar -cf - -C ${remoteDir}/cicd/artifacts/release ${name}" | tar -xf - -C "${OUT}"
	[[ -x "${OUT}/${name}/bin/${SLUG}" ]] || fDie "the prefix that came back has no bin/${SLUG}"
	## Same flags as linux/release.bash, so the same commit packs to the same bytes.
	tar -czf "${OUT}/${name}.tar.gz" -C "${OUT}" \
		--owner=0 --group=0 --numeric-owner --sort=name --mtime="@${SOURCE_DATE_EPOCH}" \
		"${name}"
	fSafeRm_Under "${OUT}" "${OUT}/${name}"

	fWriteReleaseSums "${OUT}" "${SLUG}" "${ver}"

	fEcho_Clean "FreeBSD build took $(( secs / 60 ))m $(( secs % 60 ))s on ${bsdHost}"
	fEcho_Clean "$(cd "${OUT}" && sha256sum "${name}.tar.gz" "${name}.pkg")"
}

fMain(){
	local mode=""
	case "${1:-}" in
		--tests|--release) mode="$1" ;;
		-h|--help) sed -n '/^##	- Purpose:/,/^##	Copyright/p' "${BASH_SOURCE[0]}" | sed '$d; s/^##	\{0,1\}//'; return 0 ;;
		*) fDie "need --tests or --release (try --help)" ;;
	esac
	if [[ "${2:-}" != "--locked" ]] && ! fBoxWrap_IsThere "${lockName}" "${bsdHost}" "${lockTool}" "${sshOpts[@]}"; then
		fEcho "SKIP: ${bsdHost} isn't there"
		exit 77
	fi
	if [[ "${2:-}" == "--locked" || ! -f "${lockTool}" ]]; then
		trap fOnExit EXIT
		trap 'exit 130' INT; trap 'exit 143' TERM; trap 'exit 129' HUP
		case "${mode}" in
			--tests)   fTests ;;
			--release) fRelease ;;
		esac
		return
	fi
	bash "${lockTool}" wrap "${lockName}" --wait "${lockWaitSec}" -- bash "${BASH_SOURCE[0]}" "${mode}" --locked
}

fMain "${@}"


##	History:
##		- 2026-10-07: Created.
##		- 2026-10-27: Takes the box through the VM state helper when it is here,
##		  so a VM that is off is started and waited for.
##		- 2026-10-28: Waits for its own login too, and a longer connect timeout.
##		  A box that isn't there is a skip. A box whose clock is off fails
##		  before the send.
##		- 2026-10-28: Prints its steps as cicd.bash does. The jobs come from the
##		  box's own CPU count and load, and its side runs under nice 19.
##		- 2026-11-04: Works in a run folder under the box's temp root, removed
##		  at the end, rather than a fixed folder in its home.
