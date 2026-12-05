#!/usr/bin/env bash

##	- Purpose: Check the Linux side of the FreeBSD lane, with no FreeBSD box.
##	  A copy of lane.bash runs in a scratch repo, with an ssh and scp on PATH
##	  that run the box's side in a scratch home here, and stand-ins for the 2
##	  scripts the box would run.
##	  - What is sent is the tracked and untracked files, not the ignored ones,
##	    to a new run folder under the box's temp root, with the build dir
##	    beside them. The suite there runs with run.pid naming it and TMPDIR on
##	    that folder. The folder is gone after a pass and after a failure, or
##	    kept and named with CICD_KEEP_TEMP=1. The project's run folders there
##	    older than 2 days with no live process are swept; a young one, and
##	    one with no run.pid, stay.
##	  - --tests hands run-tests.bash its build dir and job count, and fails
##	    when the suite does. The count is half the box's own CPUs, a quarter
##	    when its load is over half of them, or NEMO_BSD_JOBS. The suite and
##	    the release build run there under nice 19.
##	  - The lane prints its steps as "FreeBSD N of M" under the 79-dot rule,
##	    with the time to the hundredth, and a step that fails closes as FAIL.
##	  - --release brings the pkg back and packs the prefix as the -bsd- tarball
##	    with the commit's stamp on every entry, so 2 runs give the same bytes
##	    whatever times the box left on the files. The sums file covers both.
##	  - The run goes through the host lock's wrap, for vmFreeBSD, and through
##	    the VM state helper's when that is on the box too.
##	  - A VM still booting is waited for. One that never responds, or a box that
##	    isn't FreeBSD, fails before anything is sent, the second without the
##	    wait. A box that isn't there, and isn't a VM here, exits 77 before the
##	    lock is taken. So does a VM that's running but doesn't respond, in
##	    seconds, unless another session holds it.
##	  - A box whose clock is hours behind, as a VM resumed from paused is,
##	    fails before anything is sent, and so does one that is ahead. One whose
##	    clock is set a moment after the resume is waited for.
##	- Needs git and python3; exit 77 without them.
##	- Runs in the lint stage.
##	- Syntax: cicd/bsd/test-lane.bash
##	- Test ID: ddmn7

##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

set -Eeuo pipefail
echo "[ Test $(sed -n 's/^##[[:space:]]*\(- \)\{0,1\}Test ID: //p' "${BASH_SOURCE[0]}") ${BASH_SOURCE[0]##*/} ]"

fEcho(){ echo "[ $* ]"; }
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# shellcheck source=../utility/include/run-temp.bash
source "${root}/cicd/utility/include/run-temp.bash"

if [[ "$(uname -o 2>/dev/null)" == "Msys" ]]; then fEcho "FreeBSD lane check skipped: Linux only"; exit 77; fi
for tool in git python3; do
	if ! command -v "${tool}" >/dev/null 2>&1; then fEcho "FreeBSD lane check skipped: no ${tool}"; exit 77; fi
done

scratch="$(mktemp -d "${TMPDIR:-/tmp}/bsd-lane-check.XXXXXX")"
trap 'fSafeRm_IfThere "${scratch}"' EXIT

failures=0
fFail(){ fEcho "FAILED: $*"; failures=$((failures + 1)); }

export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
unset GIT_CONFIG_COUNT GIT_DIR GIT_WORK_TREE

repo="${scratch}/repo"
mkdir -p "${repo}/cicd/bsd" "${repo}/cicd/utility/include" "${repo}/source"
cp "${root}/cicd/bsd/lane.bash" "${repo}/cicd/bsd/"
cp "${root}/cicd/utility/include/echo.bash" "${root}/cicd/utility/include/source-date.bash" \
	"${root}/cicd/utility/include/release-files.bash" "${root}/cicd/utility/include/box-wrap.bash" \
	"${root}/cicd/utility/include/jobs.bash" "${root}/cicd/utility/include/run-temp.bash" "${repo}/cicd/utility/include/"
printf "project('nemo-anywhere', 'c', version : '9.9.9-rc1')\n" > "${repo}/source/meson.build"
printf 'cicd/artifacts/\nignored.txt\n' > "${repo}/.gitignore"
printf 'tracked\n' > "${repo}/tracked.txt"
commitDate=1790000000
fGit(){ git -C "${repo}" -c user.name=test -c user.email=test@example.invalid -c commit.gpgsign=false -c core.hooksPath=/dev/null "$@"; }
fGit init -q -b dev
fGit add -A
GIT_AUTHOR_DATE="@${commitDate}" GIT_COMMITTER_DATE="@${commitDate}" fGit commit -q -m base
printf 'untracked\n' > "${repo}/untracked.txt"
printf 'ignored\n' > "${repo}/ignored.txt"

## The box's side: a home here, a uname that says FreeBSD, and the 2 scripts
## the lane runs there swapped for stand-ins.
box="${scratch}/box"
shim="${scratch}/shim"
mkdir -p "${box}" "${shim}" "${scratch}/boxbin"
cat > "${scratch}/boxbin/uname" <<'EOF'
#!/usr/bin/env bash
case "${1:-}" in -s) echo "${FAKE_OS:-FreeBSD}" ;; -m) echo amd64 ;; *) echo "${FAKE_OS:-FreeBSD}" ;; esac
EOF
## The box's CPU count and load, as FreeBSD gives them. Only the jobs probe
## calls getconf there.
cat > "${scratch}/boxbin/getconf" <<'EOF'
#!/usr/bin/env bash
echo "${FAKE_CPUS:-12}"
EOF
cat > "${scratch}/boxbin/sysctl" <<'EOF'
#!/usr/bin/env bash
[[ "$*" == "-n vm.loadavg" ]] && { echo "{ ${FAKE_LOAD:-1.00} 0.50 0.40 }"; exit 0; }
exit 1
EOF
## FAKE_CLOCK_BEHIND=S: the box's clock is S seconds behind, for its first
## FAKE_CLOCK_READS reads, or all of them.
realDate="$(command -v date)"
cat > "${scratch}/boxbin/date" <<EOF
#!/usr/bin/env bash
if [[ -n "\${FAKE_CLOCK_BEHIND:-}" && "\${1:-}" == +%s ]]; then
	n=\$(( \$(cat "${scratch}/clock-reads" 2>/dev/null || echo 0) + 1 ))
	echo "\$n" > "${scratch}/clock-reads"
	if [[ -z "\${FAKE_CLOCK_READS:-}" ]] || (( n <= FAKE_CLOCK_READS )); then echo \$(( \$("${realDate}" +%s) - FAKE_CLOCK_BEHIND )); exit 0; fi
fi
exec "${realDate}" "\$@"
EOF
cat > "${scratch}/fake-run-tests.bash" <<'EOF'
#!/usr/bin/env bash
printf 'BUILD_DIR=%s NEMO_TEST_JOBS=%s\n' "${BUILD_DIR:-}" "${NEMO_TEST_JOBS:-}" > "${HOME}/run-tests.log"
printf 'pwd=%s tmp=%s,%s,%s pid=%s\n' "${PWD}" "${TMPDIR:-}" "${TEMP:-}" "${TMP:-}" "$( [[ "$(cat ../run.pid)" == "$$" ]] && echo ok || echo wrong)" > "${HOME}/run-tests-where.log"
[[ -z "${FAKE_PEEK:-}" ]] || cp -a . "${FAKE_PEEK}"
exit "${FAKE_TESTS_RC:-0}"
EOF
## Leaves the prefix and a pkg the way release.bash does, with whatever file
## times the box happens to have.
cat > "${scratch}/fake-release.bash" <<'EOF'
#!/usr/bin/env bash
set -Eeuo pipefail
printf '%s\n' "${SOURCE_DATE_EPOCH:-}" > "${HOME}/release-sde.log"
out="cicd/artifacts/release"
name="nemo-anywhere-9.9.9-rc1-bsd-x86_64"
mkdir -p "${out}/${name}/bin" "${out}/${name}/share/b" "${out}/${name}/share/a"
printf '#!/bin/sh\necho bsd\n' > "${out}/${name}/bin/nemo-anywhere"
chmod 755 "${out}/${name}/bin/nemo-anywhere"
printf 'a\n' > "${out}/${name}/share/a/f"
printf 'b\n' > "${out}/${name}/share/b/f"
touch -d "@$(( $(date +%s) - RANDOM ))" "${out}/${name}/share/a/f"
[[ -n "${FAKE_NO_PKG:-}" ]] || printf 'pkg\n' > "${out}/${name}.pkg"
EOF
## FAKE_SSH_DOWN=N: the first N connections time out, as on a box still booting.
cat > "${shim}/ssh" <<EOF
#!/usr/bin/env bash
if [[ -n "\${FAKE_SSH_DOWN:-}" ]]; then
	n=\$(( \$(cat "${scratch}/ssh-tries" 2>/dev/null || echo 0) + 1 ))
	echo "\$n" > "${scratch}/ssh-tries"
	if (( n <= FAKE_SSH_DOWN )); then echo "ssh: connect to host box port 22: Connection timed out" >&2; exit 255; fi
fi
while [[ "\${1:-}" == -* ]]; do shift; [[ "\${1:-}" != -* ]] && shift; done
shift
cmd="\$*"
printf '%s\n' "\$cmd" >> "${scratch}/ssh-cmds.log"
cmd="\${cmd//bash cicd\/linux\/run-tests.bash/bash ${scratch}/fake-run-tests.bash}"
cmd="\${cmd//bash cicd\/bsd\/release.bash/bash ${scratch}/fake-release.bash}"
cd "${box}" && env -u HOST_TEMP TMPDIR="${box}/tmp" HOME="${box}" PATH="${scratch}/boxbin:\${PATH}" bash -c "\$cmd"
EOF
cat > "${shim}/scp" <<EOF
#!/usr/bin/env bash
args=(); for a in "\$@"; do case "\$a" in -q) ;; *) args+=("\$a") ;; esac; done
set -- "\${args[@]}"
while [[ "\${1:-}" == -o ]]; do shift 2; done
## The lane's run folder is a whole path; a path in its home isn't.
from="\${1#*:}"; [[ "\$from" == /* ]] || from="${box}/\${from}"
cp "\$from" "\$2"
EOF
cat > "${shim}/lock.bash" <<EOF
#!/usr/bin/env bash
case "\${1:-}" in check) exit 1 ;; status) echo "  \${2:-vmFreeBSD}  free"; exit 0 ;; esac
printf '%s\n' "\$*" >> "${scratch}/lock.log"
while [[ "\${1:-}" != -- ]]; do shift; done
shift
exec "\$@"
EOF
## The VM state helper: its status row says whether the box is a VM here.
cat > "${shim}/x_vm-state.bash" <<EOF
#!/usr/bin/env bash
if [[ "\${1:-}" == status ]]; then printf 'host guest state note\n%s %s %s\n' "\$2" "\$2" "\${FAKE_VM_STATE:--}"; exit 0; fi
printf '%s\n' "\$*" >> "${scratch}/vm-state.log"
while [[ "\${1:-}" != -- ]]; do shift; done
shift
exec "\$@"
EOF
## Beside the helper, as on the box, so the lane can ask who holds it. FAKE_HELD: someone else.
cat > "${shim}/x_windows-host-lock.bash" <<'EOF'
#!/usr/bin/env bash
case "${1:-}" in
	check) exit 1 ;;
	status) if [[ -n "${FAKE_HELD:-}" ]]; then echo "  vmFreeBSD  held by someone since 08:00"; else echo "  vmFreeBSD  free"; fi; exit 0 ;;
esac
exit 2
EOF
chmod +x "${shim}/ssh" "${shim}/scp" "${scratch}/boxbin/"*

fLane(){ (cd "${repo}" && env -u SOURCE_DATE_EPOCH PATH="${shim}:${PATH}" WINDOWS_HOST_LOCK="${shim}/lock.bash" bash cicd/bsd/lane.bash "$@") >"${scratch}/lane.log" 2>&1; }

## The box's temp root, with run folders left from earlier runs: an old one
## whose run is gone, a young one, and an old one no run made.
boxTemp="${box}/tmp/nemo-anywhere"
## One date for the young folder's name and its run.pid, so a second ticking over can't split them.
youngDir="${boxTemp}/$(date +%Y%m%d-%H%M%S)_009"
mkdir -p "${boxTemp}/20200101-000000_001" "${boxTemp}/20200101-000000_002" "${youngDir}"
printf '999999999\n' | tee "${boxTemp}/20200101-000000_001/run.pid" > "${youngDir}/run.pid"
## The run folder the last run named, and none left under the temp root but those above.
fRunDir(){ sed -n 's/^work folder bsdtest@vmFreeBSD://p' "${scratch}/lane.log" | tail -1; }
fNoneLeft(){ local left; left="$(find "${boxTemp}" -mindepth 1 -maxdepth 1 ! -name '20200101-000000_002' ! -name '*_009' | sort)"; [[ -z "${left}" ]] || { fFail "$1: left ${left}"; return 1; }; }

## The sent tree, looked at from the suite's stand-in before the folder goes.
if FAKE_PEEK="${scratch}/sent" fLane --tests; then fEcho "OK: --tests ran"; else fFail "--tests failed: $(tail -3 "${scratch}/lane.log")"; fi
runDir="$(fRunDir)"
src="${scratch}/sent"
[[ -f "${src}/tracked.txt" && -f "${src}/untracked.txt" ]] || fFail "tracked or untracked file not sent"
[[ ! -e "${src}/ignored.txt" ]] || fFail "an ignored file was sent"
if [[ "${runDir}" =~ ^${boxTemp}/[0-9]{8}-[0-9]{6}_001$ ]]; then fEcho "OK: the lane worked in a run folder under the box's temp root"; else fFail "run folder '${runDir}'"; fi
[[ ! -e "${runDir}" ]] || fFail "the run folder was left after a pass"
[[ "$(cat "${box}/run-tests-where.log" 2>/dev/null || true)" == "pwd=${runDir}/src tmp=${runDir},${runDir},${runDir} pid=ok" ]] \
	|| fFail "the suite ran with '$(cat "${box}/run-tests-where.log" 2>/dev/null || true)'"
[[ ! -e "${boxTemp}/20200101-000000_001" ]] || fFail "an old run folder whose run is gone wasn't swept"
[[ -e "${boxTemp}/20200101-000000_002" ]] || fFail "an old folder with no run.pid was swept"
compgen -G "${boxTemp}/*_009" > /dev/null || fFail "a young run folder was swept"
grep -q -F "removed stale bsdtest@vmFreeBSD:${boxTemp}/20200101-000000_001" "${scratch}/lane.log" || fFail "no line for the stale folder swept"
fNoneLeft "after a pass" && fEcho "OK: the run folder is gone after a pass, and the stale one swept"
## 12 cpus, load 1.00: half.
if [[ "$(cat "${box}/run-tests.log" 2>/dev/null || true)" == "BUILD_DIR=${runDir}/build NEMO_TEST_JOBS=6" ]]; then
	fEcho "OK: run-tests.bash got its build dir and jobs"
else
	fFail "run-tests.bash got '$(cat "${box}/run-tests.log" 2>/dev/null || true)'"
fi
grep -q -F 'NEMO_TEST_JOBS=6 nice -n 19 bash cicd/linux/run-tests.bash' "${scratch}/ssh-cmds.log" \
	|| fFail "the suite didn't run under nice 19 there: $(grep -F run-tests "${scratch}/ssh-cmds.log" || true)"
grep -q -F 'jobs 6 (load 1.00 on 12 cpus on bsdtest@vmFreeBSD)' "${scratch}/lane.log" || fFail "no jobs line for the box"

## The step lines: each step opens under the rule and closes, with the time.
rule="$(printf '•%.0s' {1..79})"
stamp='[0-9]{8}-[0-9]{6}\.[0-9]{2}'
fSteps(){
	local want="$1" log="$2" got opens rules
	got="$(grep -E -o "^\[ ${stamp}: FreeBSD [0-9]+ of [0-9]+; (Starting|PASS|FAIL) [^]]*\]\$" "${log}" | sed -E "s/^\[ ${stamp}: //; s/ \]\$//" | paste -sd '|' -)"
	[[ "${got}" == "${want}" ]] || { fFail "step lines: got '${got}', want '${want}'"; return 1; }
	opens="$(grep -c -E "^\[ ${stamp}: FreeBSD [0-9]+ of [0-9]+; Starting " "${log}")"
	rules="$(grep -A1 -x -F "${rule}" "${log}" | grep -c -E "^\[ ${stamp}: FreeBSD [0-9]+ of [0-9]+; Starting " || true)"
	[[ "${rules}" == "${opens}" ]] || { fFail "${opens} steps, ${rules} of them under a 79-dot rule"; return 1; }
}
fSteps "FreeBSD 1 of 3; Starting Box ready|FreeBSD 1 of 3; PASS Box ready|FreeBSD 2 of 3; Starting Send|FreeBSD 2 of 3; PASS Send|FreeBSD 3 of 3; Starting Build and suite|FreeBSD 3 of 3; PASS Build and suite" \
	"${scratch}/lane.log" && fEcho "OK: --tests prints its steps"

## A busy box gets a quarter, and NEMO_BSD_JOBS pins it.
rm -f "${box}/run-tests.log"
if FAKE_LOAD=6.01 fLane --tests && grep -q 'NEMO_TEST_JOBS=3$' "${box}/run-tests.log" && grep -q -F 'jobs 3 (busy box, load 6.01 on 12 cpus' "${scratch}/lane.log"; then
	fEcho "OK: a busy box gets a quarter"
else
	fFail "a busy box: '$(cat "${box}/run-tests.log" 2>/dev/null || true)' $(grep '^jobs' "${scratch}/lane.log" || true)"
fi
rm -f "${box}/run-tests.log"
if NEMO_BSD_JOBS=5 FAKE_LOAD=6.01 fLane --tests && grep -q 'NEMO_TEST_JOBS=5$' "${box}/run-tests.log" && grep -q -F 'jobs 5 (pinned, ' "${scratch}/lane.log"; then
	fEcho "OK: NEMO_BSD_JOBS pins the count"
else
	fFail "NEMO_BSD_JOBS=5: '$(cat "${box}/run-tests.log" 2>/dev/null || true)'"
fi
if NEMO_BSD_JOBS=many fLane --tests; then fFail "--tests passed with NEMO_BSD_JOBS=many"; else fEcho "OK: a pin that isn't a count fails"; fi
grep -q -E -- '^wrap vmFreeBSD .*-- bash .*lane\.bash --tests --locked$' "${scratch}/lock.log" \
	|| fFail "--tests didn't go through the lock's wrap for vmFreeBSD: $(cat "${scratch}/lock.log")"

## With both tools on the box and neither named, the VM state helper is the one
## used, since only it starts a VM that is off.
toolDir="${scratch}/home/synced/0-0/common/exec/util/linux/bash"
mkdir -p "${toolDir}"
cp "${shim}/x_vm-state.bash" "${toolDir}/x_vm-state.bash"
sed "s|lock\.log|host-lock.log|" "${shim}/lock.bash" > "${toolDir}/x_windows-host-lock.bash"
if (cd "${repo}" && env -u SOURCE_DATE_EPOCH -u WINDOWS_HOST_LOCK -u BOX_WRAP_TOOL HOME="${scratch}/home" PATH="${shim}:${PATH}" \
	bash cicd/bsd/lane.bash --tests) >"${scratch}/lane.log" 2>&1; then
	if grep -q -E -- '^wrap vmFreeBSD ' "${scratch}/vm-state.log" 2>/dev/null && [[ ! -e "${scratch}/host-lock.log" ]]; then
		fEcho "OK: the VM state helper is picked over the bare host lock"
	else
		fFail "the VM state helper wasn't the one used"
	fi
else
	fFail "--tests through the VM state helper failed: $(tail -3 "${scratch}/lane.log")"
fi

## A VM booting, then up: the lane waits rather than failing on the first try.
vmTool="${shim}/x_vm-state.bash"
rm -f "${scratch}/ssh-tries"
if BOX_WRAP_TOOL="${vmTool}" FAKE_VM_STATE=off FAKE_SSH_DOWN=2 BOX_READY_POLL=0 fLane --tests; then
	if grep -q 'answered after' "${scratch}/lane.log"; then fEcho "OK: a box still booting is waited for"; else fFail "no line saying the box was waited for"; fi
else
	fFail "--tests failed on a box that came up on the third try: $(tail -3 "${scratch}/lane.log")"
fi

## Never responds, or isn't FreeBSD: both fail before the send.
rm -f "${scratch}/ssh-tries"
if BOX_WRAP_TOOL="${vmTool}" FAKE_VM_STATE=off FAKE_SSH_DOWN=99 BOX_READY_POLL=1 NEMO_BSD_READY_WAIT=1 fLane --tests; then fFail "--tests passed on a box that never answered"
elif ! grep -q 'did not answer' "${scratch}/lane.log"; then fFail "no reason for a box that never answered: $(tail -3 "${scratch}/lane.log")"
else fEcho "OK: a box that never answers fails"
fi
rm -f "${scratch}/ssh-tries"
startedAt=${SECONDS}
if FAKE_OS=Linux BOX_READY_POLL=5 NEMO_BSD_READY_WAIT=30 fLane --tests; then fFail "--tests passed on a box that isn't FreeBSD"
elif ! grep -q 'is not a FreeBSD box' "${scratch}/lane.log"; then fFail "no reason for a box that isn't FreeBSD: $(tail -3 "${scratch}/lane.log")"
elif ((SECONDS - startedAt >= 5)); then fFail "a box that isn't FreeBSD was waited on"
else fEcho "OK: a box that isn't FreeBSD fails without the wait"
fi
fSteps "FreeBSD 1 of 3; Starting Box ready|FreeBSD 1 of 3; FAIL Box ready" "${scratch}/lane.log" && fEcho "OK: a step that fails closes as FAIL"
fNoneLeft "a run folder on a box that failed the check"

## Resumed from paused with its old clock: fails before the send, rather than
## meson stopping on clock skew there. Ahead fails the same way.
for behind in 60941 -3600; do
	rm -f "${scratch}/clock-reads"
	if BOX_WRAP_TOOL="${vmTool}" FAKE_VM_STATE=paused FAKE_CLOCK_BEHIND="${behind}" BOX_CLOCK_WAIT=1 BOX_READY_POLL=1 fLane --tests; then fFail "--tests passed on a box ${behind}s off"
	elif ! grep -q 'has the wrong time' "${scratch}/lane.log" || ! grep -q -E 's (behind|ahead), still after' "${scratch}/lane.log"; then fFail "no reason for a box ${behind}s off: $(tail -3 "${scratch}/lane.log")"
	else fEcho "OK: a box ${behind}s off fails"
	fi
done
fNoneLeft "a run folder on a box with the wrong time"

## Its clock set a moment after the resume: waited for, then the suite runs.
rm -f "${scratch}/clock-reads" "${box}/run-tests.log"
: > "${scratch}/vm-state.log"
if BOX_WRAP_TOOL="${vmTool}" FAKE_VM_STATE=paused FAKE_CLOCK_BEHIND=60941 FAKE_CLOCK_READS=2 BOX_READY_POLL=0 fLane --tests; then
	if ! grep -q 'clock is right after' "${scratch}/lane.log"; then fFail "no line saying the clock was waited for"
	elif ! grep -q -E -- '^wrap vmFreeBSD ' "${scratch}/vm-state.log" || [[ ! -f "${box}/run-tests.log" ]]; then fFail "the suite didn't run inside the VM state helper's wrap"
	else fEcho "OK: a clock set after the resume is waited for"
	fi
else
	fFail "--tests failed on a box whose clock was set after 2 reads: $(tail -3 "${scratch}/lane.log")"
fi

## Not there, and not a VM here: a skip, before the lock.
rm -f "${scratch}/ssh-tries"
locks="$(wc -l < "${scratch}/lock.log")"
rc=0; FAKE_SSH_DOWN=99 fLane --tests || rc=$?
if [[ "${rc}" != 77 ]]; then fFail "a box that isn't there gave exit ${rc}, not 77: $(tail -3 "${scratch}/lane.log")"
elif ! grep -q "SKIP: bsdtest@vmFreeBSD isn't there" "${scratch}/lane.log"; then fFail "no SKIP line for a box that isn't there"
elif [[ "$(wc -l < "${scratch}/lock.log")" != "${locks}" ]]; then fFail "the lock was taken for a box that isn't there"
else fEcho "OK: a box that isn't there is a skip"
fi
fNoneLeft "a run folder on a box that isn't there"

## A VM that's running but never responds, and nobody else has it: a skip in
## seconds, rather than the helper's boot wait.
rm -f "${scratch}/ssh-tries"
: > "${scratch}/vm-state.log"
startedAt=${SECONDS}
rc=0; BOX_WRAP_TOOL="${vmTool}" FAKE_VM_STATE=running FAKE_SSH_DOWN=99 BOX_READY_POLL=1 NEMO_BSD_READY_WAIT=2 fLane --tests || rc=$?
if [[ "${rc}" != 77 ]]; then fFail "a running VM with no answer gave exit ${rc}, not 77: $(tail -3 "${scratch}/lane.log")"
elif [[ -s "${scratch}/vm-state.log" ]]; then fFail "the helper's wrap ran for a running VM with no answer"
elif ((SECONDS - startedAt >= 5)); then fFail "a running VM with no answer was waited on"
else fEcho "OK: a running VM with no answer is a skip"
fi
## The same, held by another session: may be mid-reboot there, so it waits its turn.
rm -f "${scratch}/ssh-tries"
rc=0; BOX_WRAP_TOOL="${vmTool}" FAKE_VM_STATE=running FAKE_HELD=1 FAKE_SSH_DOWN=99 BOX_READY_POLL=1 NEMO_BSD_READY_WAIT=1 fLane --tests || rc=$?
if [[ "${rc}" == 77 ]]; then fFail "a running VM held elsewhere was skipped"
elif ! grep -q -E -- '^wrap vmFreeBSD ' "${scratch}/vm-state.log"; then fFail "a running VM held elsewhere didn't go to the helper's wrap"
else fEcho "OK: a running VM held elsewhere isn't skipped"
fi
fNoneLeft "a run folder on a running VM with no answer"

if FAKE_TESTS_RC=1 fLane --tests; then fFail "--tests passed with a failing suite"; else fEcho "OK: a failing suite fails --tests"; fi
fSteps "FreeBSD 1 of 3; Starting Box ready|FreeBSD 1 of 3; PASS Box ready|FreeBSD 2 of 3; Starting Send|FreeBSD 2 of 3; PASS Send|FreeBSD 3 of 3; Starting Build and suite|FreeBSD 3 of 3; FAIL Build and suite" \
	"${scratch}/lane.log" && fEcho "OK: a failing suite closes its step as FAIL"
runDir="$(fRunDir)"
[[ -n "${runDir}" && ! -e "${runDir}" ]] || fFail "the run folder '${runDir}' was left after a failing suite"
fNoneLeft "after a failing suite" && fEcho "OK: the run folder is gone after a failing suite"
if CICD_KEEP_TEMP=1 fLane --tests && runDir="$(fRunDir)" && [[ -d "${runDir}/src" ]] && grep -q -F "[ kept the run folder: bsdtest@vmFreeBSD:${runDir} ]" "${scratch}/lane.log"; then
	fEcho "OK: CICD_KEEP_TEMP=1 keeps the run folder and names it"
else
	fFail "CICD_KEEP_TEMP=1: $(tail -3 "${scratch}/lane.log")"
fi
[[ -n "${runDir}" && -d "${runDir}" ]] && fSafeRm "${runDir}" > /dev/null

art="${repo}/cicd/artifacts/release"
name="nemo-anywhere-9.9.9-rc1-bsd-x86_64"
sums=()
for run in 1 2; do
	if ! fLane --release; then fFail "--release run ${run} failed: $(tail -3 "${scratch}/lane.log")"; continue; fi
	sums+=("$(sha256sum "${art}/${name}.tar.gz" | cut -d' ' -f1)")
done
grep -q -F 'CICD_MAX_JOBS=6 nice -n 19 bash cicd/bsd/release.bash' "${scratch}/ssh-cmds.log" \
	|| fFail "the release build didn't get the box's jobs under nice 19: $(grep -F release.bash "${scratch}/ssh-cmds.log" || true)"
fSteps "FreeBSD 1 of 4; Starting Box ready|FreeBSD 1 of 4; PASS Box ready|FreeBSD 2 of 4; Starting Send|FreeBSD 2 of 4; PASS Send|FreeBSD 3 of 4; Starting Release build|FreeBSD 3 of 4; PASS Release build|FreeBSD 4 of 4; Starting Bring back|FreeBSD 4 of 4; PASS Bring back" \
	"${scratch}/lane.log" && fEcho "OK: --release prints its steps"
fNoneLeft "after --release" && fEcho "OK: --release leaves no run folder"
[[ "$(cat "${box}/release-sde.log" 2>/dev/null || true)" == "${commitDate}" ]] || fFail "the box was not handed the commit's stamp"
[[ -f "${art}/${name}.pkg" ]] || fFail "no pkg brought back"
[[ ! -e "${art}/${name}" ]] || fFail "the prefix that came back was left in the release dir"
if [[ "${#sums[@]}" == 2 && "${sums[0]}" == "${sums[1]}" ]]; then fEcho "OK: two release runs give the same tarball"
else fFail "the tarball differs between runs: ${sums[*]}"
fi
python3 - "${art}/${name}.tar.gz" "${name}" "${commitDate}" <<'EOF' || fFail "tarball contents"
import sys, tarfile
path, top, stamp = sys.argv[1], sys.argv[2], int(sys.argv[3])
with tarfile.open(path) as tar:
    members = tar.getmembers()
names = [m.name for m in members]
bad = [m.name for m in members if m.mtime != stamp or m.uid != 0 or m.gid != 0]
problems = []
if bad:
    problems.append("not at the commit's stamp and owner 0: %s" % bad[:3])
if names != sorted(names):
    problems.append("entries not sorted: %s" % names)
if not all(n == top or n.startswith(top + "/") for n in names):
    problems.append("not all under one top folder %s" % top)
if top + "/bin/nemo-anywhere" not in names:
    problems.append("no bin/nemo-anywhere")
for p in problems:
    print("[ FAILED: tarball %s ]" % p)
sys.exit(1 if problems else 0)
EOF
sumsFile="${art}/nemo-anywhere-9.9.9-rc1-sha256sums.txt"
for f in "${name}.tar.gz" "${name}.pkg"; do
	grep -q -F "  ${f}" "${sumsFile}" 2>/dev/null || fFail "no sums line for ${f}"
done
if (cd "${art}" && sha256sum -c --quiet "${sumsFile##*/}"); then fEcho "OK: sums file verifies"; else fFail "sums file doesn't verify"; fi

## A release build that leaves no pkg says so.
if FAKE_NO_PKG=1 fLane --release; then fFail "--release passed with no pkg made"
elif ! grep -q -F 'no nemo-anywhere-9.9.9-rc1-bsd-*.pkg on bsdtest@vmFreeBSD' "${scratch}/lane.log"; then fFail "no reason given for a missing pkg: $(tail -3 "${scratch}/lane.log")"
else fEcho "OK: a missing pkg is named"
fi
fNoneLeft "after a release with no pkg"

## With no version to read, the lane says so rather than stopping without a reason.
cp "${repo}/source/meson.build" "${scratch}/meson.build.keep"
printf "project('nemo-anywhere', 'c')\n" > "${repo}/source/meson.build"
if fLane --release; then fFail "--release passed with no version"
elif ! grep -q -F 'no version in source/meson.build' "${scratch}/lane.log"; then fFail "no reason given for a missing version: $(tail -3 "${scratch}/lane.log")"
else fEcho "OK: a missing version is named"
fi
cp "${scratch}/meson.build.keep" "${repo}/source/meson.build"

if ((failures)); then fEcho "${failures} FreeBSD lane check(s) failed"; exit 1; fi
fEcho "FreeBSD lane checks passed"
