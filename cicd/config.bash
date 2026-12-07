#!/bin/bash

## Every setting below is read by cicd.bash, which sources this file, so
## shellcheck sees the whole file as write-only. That's the one rule this file
## can't have on. The rest of the template's header block is gone, since none of
## it fired and a file-wide block hides real faults.
# shellcheck disable=2034  ## 'variable appears unused' - see above.

##	Purpose:
##		- Project-specific CI/CD settings for nemo-anywhere. cicd.bash stays generic,
##		  and this file names the command for each stage.
##		- The stage order, format -> build -> test -> profile -> release -> package
##		  -> dogfood -> publish, came over unchanged from the source pipeline. The
##		  toolchain is what differs. nemo-anywhere is C/GTK, built with meson/ninja
##		  inside the `nemo-build` container rather than a Rust/cargo tree.
##		- Stages nemo-anywhere can do today are live: debug build, the test suite
##		  and launch smoke, lints, release, packaging, dogfood, and git backup and
##		  publish. A stage that's still off has the original cargo-era line
##		  commented out as it was, plus a "NEEDS:" note on what a meson/C
##		  equivalent would take, and it skips itself.
##	History: At bottom of script.

##	Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only


## Check if sourced
declare -i isSourced_t6wqf=0; [[ "${BASH_SOURCE[0]}" == "${0}" ]] || isSourced_t6wqf=1
((isSourced_t6wqf)) || { echo -e "\nError in $(basename "${BASH_SOURCE[0]}"): This script is meant to be 'sourced' from within another script.\n"; exit "${ERRNUM_MSG_ALREADY_SHOWN:-3}"; }


#•••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
## Identity
APP_NAME="Nemo Anywhere"
EXE_NAME="nemo-anywhere"

## The reference Linux build runs in a container per step, from nemo-build-deps,
## built from the pinned linux/Dockerfile.dev. Each mounts the repo root at /src
## and builds into /build, a cache volume. See design.md "Building".

## Directory of this config, for finding sibling helper scripts without relying
## on cicd.bash internals.
_cfgdir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

## Wrapper that runs a shell command in the step's own container. With docker down or
## absent, or no image, it runs the command on the host if the host has the
## build stack, and stops the run with one line if not. The commands find the
## tree at CICD_SRC and build under CICD_BUILD_ROOT, which it sets for either
## place. See utility/docker-run.bash.
DOCKER_RUN="${_cfgdir}/utility/docker-run.bash"


#•••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
## Stage 1: format the source in place before anything is compiled or tested.
## Decided: no in-place formatter for the inherited tree, since a full reformat
## would bury real history in churn. The gate is the check-only lint below instead.
FMT_CMD=()
FMT_CHECK_CMD=()

## Pinned versions of the tools that run on the host, which the engine warns on
## when they drift. The lints run there. meson, ninja, gcc, and clang run in the
## build containers, and the image pins those. The command runs under bash -c.
TOOL_PINS=(
	"cppcheck|2.17.1|cppcheck --version"
	"shellcheck|0.11.0|shellcheck --version | sed -n 2p"
	"ruff|0.15.22|ruff --version"
	"PSScriptAnalyzer|1.25.0|pwsh -NoProfile -Command '(Get-Module -ListAvailable PSScriptAnalyzer | Select-Object -First 1).Version.ToString()'"
	"Pillow|11.1.0|python3 -c 'import PIL; print(PIL.__version__)'"
)


#•••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
## Stage 2: debug build - READY. Configure (or reconfigure) and build in-container.
## The wrapper starts the container, so a stopped box doesn't fail the stage. This is what the smoke runs
## against.
## -j isn't optional. Left alone, ninja takes cores+2, and the engine works out
## CICD_MAX_JOBS so a pipeline run leaves the box usable.
## It's escaped so the container reads it when the step runs, since the count
## is checked again before each step.
## Warnings are errors in every pipeline build; linux/run-tests.bash says why.
DEBUG_BUILD_CMD=(bash "${DOCKER_RUN}" "debug build" "
	bash \${CICD_SRC:-/src}/cicd/utility/meson-setup.bash \${CICD_BUILD_ROOT:-}/build \${CICD_SRC:-/src}/source -Dwerror=true && bash \${CICD_SRC:-/src}/cicd/utility/check-werror.bash \${CICD_BUILD_ROOT:-}/build && ninja -C \${CICD_BUILD_ROOT:-}/build -j \${CICD_MAX_JOBS:-2}
")

## Stage 3: regression tests - READY. The meson suite, then a headless launch and
## --version. Both run inside the container under its own Xvfb; see
## linux/run-tests.bash, which also does the build, since gate mode has no build
## stage of its own and would otherwise test whatever was last left in /build.
## -j is passed through for the same reason as above. Same wrapper.
TEST_CMD=(bash "${DOCKER_RUN}" "tests" "NEMO_TEST_JOBS=\${CICD_MAX_JOBS:-2} bash \${CICD_SRC:-/src}/cicd/linux/run-tests.bash")
## Long-lived boxes, limited to CICD_MAX_JOBS cores each, with a low CPU share,
## since the run's own CPU cap and nice don't apply inside them. None now:
## every step has a container of its own, with the same flags, from
## utility/include/step-box.bash.
CICD_CONTAINERS=()
## At the end of a run, remove the run's labeled containers, other than the ones
## above, and the project's dangling and older images. The build cache is the
## daemon's to trim, through builder.gc, since every project shares it.
DOCKER_SWEEP=1

## Stage 3 (after tests): lints - READY. cicd/utility/lint.bash runs the C check
## and shellcheck over the project's own scripts. The C check takes the changed
## C files on a feature branch, and the whole tree on dev and main. Nothing is
## rewritten. Each checker warns and skips on a box without its tool, so the
## probe only has to say that a shell exists. The cppcheck probe that used to be
## here took the whole stage down with it, Bash check included.
LINT_PROBE=(bash --version)
LINT_CMD=(bash cicd/utility/lint.bash)

## Stage 3 (after lints): fuzz the parsers that read outside input - READY.
## Bounded on purpose: each target gets FUZZ_SECS of search, and the budget
## running out is a clean result rather than a failure. A real find exits 86 and
## leaves the input that caused it under the build dir's findings/.
## Needs clang and the libFuzzer runtime inside the container; without either the
## probe fails and the stage skips with a warning. The ordinary gcc build still
## compiles the same targets and replays their seed corpus as tests, so nothing
## rots when this stage is skipped. Left out of the gate. The targets run up to
## 4 at a time, so 60 s a target comes to about 3 minutes for the lot. --quick
## runs FUZZ_QUICK_CMD instead, 5 s a target, under a minute.
FUZZ_SECS=60
FUZZ_PROBE=(bash "${DOCKER_RUN}" "fuzz probe" "bash \${CICD_SRC:-/src}/cicd/linux/fuzz.bash --probe")
FUZZ_CMD=(bash "${DOCKER_RUN}" "fuzz" "FUZZ_SECS=${FUZZ_SECS} NEMO_TEST_JOBS=\${CICD_MAX_JOBS:-2} bash \${CICD_SRC:-/src}/cicd/linux/fuzz.bash")
FUZZ_QUICK_CMD=(bash "${DOCKER_RUN}" "fuzz" "FUZZ_SECS=5 NEMO_TEST_JOBS=\${CICD_MAX_JOBS:-2} bash \${CICD_SRC:-/src}/cicd/linux/fuzz.bash")

## Stage 3 (after fuzzing): the suite again, built with the address and undefined
## behavior sanitizers, leak checks on - READY. It builds into a directory of its
## own, so /build is left alone. About a minute cold at 16 jobs and half that
## warm. --quick keeps it and the gate leaves it out; --no-sanitize skips it. Leaks in the
## libraries under GTK are listed in linux/sanitizers.supp.
SANITIZE_CMD=(bash "${DOCKER_RUN}" "sanitizers" "NEMO_TEST_JOBS=\${CICD_MAX_JOBS:-2} bash \${CICD_SRC:-/src}/cicd/linux/test-sanitizers.bash")

## Stage 5 (after the cross build): gcc's -fanalyzer and the clang analyzer over
## both compile lists. Fails on a finding left unsuppressed, a stale entry in
## utility/analyze-vendored.txt, a file cut off at the cap, a tracked .c that
## neither build compiles, a missed planted fault, or an analyzer missing from
## its image. Left out of --quick and the gate. Backlog
## 2026101619020505.
## A plain run cuts a file off at 2 min, --long at 15. The few files gcc can't
## finish in 15 at the build's flags (blake3's SIMD ones and the 2 that build
## SHCL) are run as utility/analyze-slow.txt says. Our slowest other file takes
## about 40 s.
ANALYZE_CMD=(env "ANALYZE_TU_TIMEOUT=${ANALYZE_TU_TIMEOUT:-120}" bash cicd/utility/analyze.bash)
ANALYZE_LONG_CMD=(env "ANALYZE_TU_TIMEOUT=${ANALYZE_TU_TIMEOUT:-900}" bash cicd/utility/analyze.bash)

## The heap growth soak, under --leakcheck: the debug build under heaptrack
## opens and closes tabs, folders and thumbnails, and fails on growth from
## round N to 2N. About 2 min, the planted run included. Backlog
## 2026102114400593.
HEAP_SOAK_CMD=(bash cicd/utility/heap-soak.bash)

## The clang analyzer across files, over both compile lists, after the heap
## soak: with --long, or --leakcheck named. About 20 min, so not in a plain
## run. Fails on a missed planted pair, a finding left, or a file cut off.
## 10 min a file, since following calls takes about 3 times the per-file run.
## Backlog 2026110920250275 and 2026110920251244.
ANALYZE_CTU_CMD=(env "ANALYZE_TU_TIMEOUT=${ANALYZE_TU_TIMEOUT:-600}" bash cicd/utility/analyze.bash --ctu)

## CodeQL over both compile lists and the Python, after the cross-file run,
## by the same rule. About 12 min at 8 jobs. Fails on a missed planted leak or
## null dereference, and on any finding left. Backlog 2026110920250293 and
## 2026112310062942.
CODEQL_CMD=(bash cicd/utility/codeql.bash)

## Stage 3 (after lints): dependency policy for licenses and advisories. NOT READY - unset.
## NEEDS: a C-world equivalent if wanted, since there's no Cargo.lock to check.
## Likely not applicable until there are vendored deps.
#	Rust-era original (reference only):
#	DENY_PROBE=(cargo deny --version)
#	DENY_CMD=(cargo deny check)

## Stage 3 (last): a headless behavioral harness. NOT READY - unset.
## NEEDS: an app-specific harness. The source project drove a terminal-scroll
## regression, and nemo-anywhere doesn't have one yet.
#	Rust-era original (reference only):
#	SCROLL_HARNESS=(cicd/tests/scroll/run.bash)
#	SCROLL_HARNESS_WAYLAND=1


#•••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
## Stage 5: native release build - READY.
## release.bash owns the whole lane: it builds from nemo-build-jammy so the glibc floor
## stays at 2.35, stages the relocatable prefix, writes the versioned tarball and the
## sums file, and leaves the staged tree at cicd/artifacts/dogfood/ for stage 7 and
## the launcher. Every run builds from an empty dir, about a minute here.
## RELEASE_NATIVE_BIN is the wrapper inside that tree. The engine only checks that
## it exists, and stage 7 installs the tree around it rather than the file itself.
RELEASE_ENABLE=1
RELEASE_NATIVE_CMD=(bash cicd/linux/release.bash)
RELEASE_NATIVE_BIN="cicd/artifacts/dogfood/${EXE_NAME}/bin/${EXE_NAME}"
RELEASE_NATIVE_OSARCH="linux-x86_64"

## Stage 5: cross-release targets. On, so the Windows .zip in stage 6 packs an exe
## built from the commit being run rather than whatever was cross-built by hand last.
## --no-cross leaves it out; --quick keeps it, since it takes under 2 minutes. The Windows box still builds and dogfoods its
## own packed exe through cicd-win.ps1; this only keeps the zip current.
## build-cross.bash leaves the exe at the artifact path, since the engine checks
## for it on the host, and the cross build dir lives only in its cache volume.
## Then the exe is opened under wine and its main window looked for, about 20
## seconds, since nothing else here ever starts the Windows build's GUI.
## Linux arm64 is built on an arm64 box over ssh, not cross-compiled, and takes about an hour on the emulated one, so it runs only with --long or --include-arm. Its tarball name has the version in it; the engine fills in @VER@. The lane also reads the arm64 .deb's dependencies on that box, for the arm64 packages in stage 6.
BUILD_CROSS=1
CROSS_TARGETS=(
	"Windows x86_64 (mingw)|windows-x86_64|cicd/artifacts/cross/nemo-anywhere.exe|rm -f cicd/artifacts/cross/nemo-anywhere.exe && bash cicd/win/build-cross.bash && bash cicd/win/win-run.bash 'gui smoke' 'bash /src/cicd/win/gui-smoke.bash'"
	"Linux arm64 (arm64 box)|linux-arm64|cicd/artifacts/release/${EXE_NAME}-@VER@-linux-arm64.tar.gz|bash cicd/linux/release-arm64.bash"
)
## Cross targets that start alongside the local steps, from the debug build on,
## by label. The Windows one has a step container and cache volume of its own,
## and reads only the source, so its 4 minutes come off the run's length. Its
## step stays where it was, waits for it, and shows its log. arm64
## stays in line, since its box is emulated on this one.
CROSS_ALONGSIDE=("Windows x86_64 (mingw)")
#	Rust-era original (reference only - cargo/zig cross, not applicable to meson):
#	CROSS_TARGETS=(
#		"Windows x86_64 (mingw)|windows-x86_64|target/x86_64-pc-windows-gnu/release/${EXE_NAME}.exe|cargo build --release --target x86_64-pc-windows-gnu"
#		"Linux ARM64 (zig)|linux-arm64|target/aarch64-unknown-linux-gnu/release/${EXE_NAME}|cargo zigbuild --release --target aarch64-unknown-linux-gnu"
#		"Windows ARM64 (zig)|windows-arm64|target/aarch64-pc-windows-gnullvm/release/${EXE_NAME}.exe|cargo zigbuild --release --target aarch64-pc-windows-gnullvm"
#	)

## FreeBSD, on the FreeBSD box, on every full run, left out by --quick or
## --no-bsd. It needs that box and its host lock, and adds a build and the
## suite there plus a release build. The test command runs in stage 3 after the
## sanitizer suite. The release command
## runs in stage 5 after the cross targets and brings back the -bsd- tarball and
## the pkg file; the sums from stage 6 on cover both. See bsd/lane.bash.
BSD_TEST_CMD=(bash cicd/bsd/lane.bash --tests)
BSD_RELEASE_CMD=(bash cicd/bsd/lane.bash --release)

## The native Windows gate, cicd-win.ps1 -BacklogRunQuick from a bundle of the
## commit, on every full run, left out by --quick, --no-win, or --no-remote. b29w is
## another machine, so the side command runs alongside the local steps from the
## debug build on, and is waited for before the packages. When it finds no box
## (77), the other command runs then, in that step, since vm925w is a VM here
## and shares this box's CPUs. The same goes when b29w's gate passes and
## leaves its windowed tests (75), since b29w's screen is the laptop's own:
## vm925w builds the same commit, without lints, tests, or smokes, then runs
## only those tests in wintest's session there, which never locks. See
## win/lane.bash.
WIN_GATE_SIDE_CMD=(bash cicd/win/lane.bash b29w)
WIN_GATE_CMD=(bash cicd/win/lane.bash vm925w)

## Stage 5 (after builds): collect versioned artifacts and sha256sums.
## The artifacts themselves come from the per-platform release lanes rather than
## this engine stage. cicd/linux/release.bash writes the Linux tarball and the sums
## file here, and the Windows exe is built and signed by the release-win workflow.
## Setting the dir lets utility/release.bash verify and attach them.
## The dir is still where the sums file is written and where utility/release.bash
## reads from, but the engine must not collect into it. Its collector wipes the dir
## and copies bare RELEASE_NATIVE_BIN binaries back under Cargo-style names, which
## would throw away the tarball release.bash wrote.
RELEASE_ARTIFACT_DIR="cicd/artifacts/release"
RELEASE_COLLECT=0
## Every cut has these, as <name>-<ver>-<suffix>. A plain --merge-gate leaves arm64 out, so run it with --include-arm or --long before a cut.
RELEASE_REQUIRED_FILES=(
	linux-x86_64.tar.gz linux-x86_64.deb linux-x86_64.rpm
	linux-arm64.tar.gz linux-arm64.deb linux-arm64.rpm
	bsd-x86_64.tar.gz bsd-x86_64.pkg
	windows-x86_64-setup.exe windows-x86_64.zip
)
## Hosted builds started by the release tag. utility/release.bash --publish waits
## for each, downloads its release-files artifact and makes the release with those
## files and its own in one go. A hosted build never makes or edits a release.
RELEASE_WORKFLOWS=(release-win.yml)
## The account releases are published as. --publish refuses to run when gh is
## signed in as anyone else. Empty skips the check.
RELEASE_GH_LOGIN="t00mietum"
VERSION_MANIFEST="source/meson.build"
#	Rust-era original (reference only):
#	RELEASE_ARTIFACT_DIR="cicd/artifacts/release"
#	VERSION_MANIFEST="source/Cargo.toml"


#•••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
## Stage 6: distributable packages - READY.
## Each PACKAGE_CMDS entry is "label|shell command"; a failure warns and the rest
## still run. PACKAGE_CHECKS entries run after them, the same way, but a failure
## stops the run before dogfood and publish; exit 77 only warns.
## Both steps work from what the per-platform release lanes already produced, so
## nothing is rebuilt here:
##   - .deb and .rpm are made from the Linux release tarball, and install the same
##     relocatable prefix under /opt plus a launcher, menu entry and icons. The
##     .deb's dependency versions are read in the Ubuntu release container so the
##     package claims the same floor the binary was built against.
##   - The arm64 .deb and .rpm are made here the same way, from the tarball the
##     arm64 lane brought back, with the dependency line it read in the release
##     container on the arm64 box. The engine runs the entries with arm64 in
##     them, that step and its prefix check, only when the arm64 build ran, so
##     never on a stale one.
##   - The Windows .zip is flattened out of the cross-build, with the exe at the
##     folder root beside its DLLs, which is the layout install.ps1 expects.
##   - The Windows setup exe is made from that zip with makensis, in the
##     cross-build container, so it installs exactly what install.ps1 does.
##   - Both installers then install, reinstall, and uninstall the Linux tarball in
##     a scratch home, offline.
##   - Every file the tarball, .deb, and .rpm install has to have the app's name,
##     and the action layout editor's launcher has to work from a moved prefix.
##   - The FreeBSD pkg, made on that box by the FreeBSD lane, is checked
##     against the tarball beside it when there is one for this version.
##   - The setup exe is run under wine in the cross-build container: install,
##     update, uninstall.
##   - The zip has the GTK settings and font config the single exe has.
##   - No bundle has libgsf, the gsf-office thumbnailer, or the old search
##     converters, and no package depends on libgsf. The prefix check runs
##     that on the Linux files of its arch.
## Deferred: macOS .pkg, AppImage, and Flatpak, with no toolchain here yet.
PACKAGE_ENABLE=1
PACKAGE_CMDS=(
	"Linux .deb + .rpm|bash cicd/linux/package.bash"
	"Linux arm64 .deb + .rpm|bash cicd/linux/package.bash --arch arm64"
	"Windows .zip|bash cicd/win/pack-zip.bash"
	"Windows setup exe|bash cicd/win/pack-setup.bash"
)
PACKAGE_CHECKS=(
	"Installer check|bash cicd/linux/test-installers.bash"
	"Prefix check|bash cicd/linux/test-prefix.bash"
	"Prefix check (arm64)|bash cicd/linux/test-prefix.bash --arch arm64"
	"FreeBSD package check|bash cicd/bsd/test-pkg.bash"
	"Windows bundle check|bash cicd/utility/test-bundle-left-out.bash windows"
	"Windows bundle exe check|(command -v pwsh >/dev/null 2>&1 || exit 77; pwsh -NoProfile -File cicd/utility/test-bundle-exes.ps1)"
	"Windows bundle settings check|(command -v pwsh >/dev/null 2>&1 || exit 77; pwsh -NoProfile -File cicd/utility/test-bundle-settings.ps1)"
	"FreeBSD bundle check|bash cicd/utility/test-bundle-left-out.bash bsd"
	"Setup exe check|bash cicd/win/win-run.bash --no-build-win 'setup check' 'bash /src/cicd/win/test-setup.bash'"
)

## Stage 6, after the packages: builds that need another box's OS or signing
## material, kept in a private repo. They run only when that repo is checked out at
## this path. Its runner takes --public <this repo>, waits for its own boxes, skips
## one that is off or busy, and exits 1 only when a job ran and failed. Its output
## stays in the private repo, apart from a dogfood drop for a platform this box
## can't build (PRIVATE_DOGFOOD). Empty, or --no-private, to skip.
PRIVATE_RUNNER="${NEMO_PRIVATE_RUNNER-$(cd "${root}/../.." && pwd)/nemo-anywhere-private/repo/cicd/run.bash}"
## "<dir under the private repo>|<dogfood dests array>". The dir is the build to
## publish, with @VER@ for the version. It is used only when the runner made it
## during this run, so a build left from an earlier run is never published again.
PRIVATE_DOGFOOD=(
	"dist/@VER@/macos/dogfood/${EXE_NAME}|DOGFOOD_DESTS_MACOS"
)


#•••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
## Stage 4: profiler, a flamegraph that doesn't fail the run - READY.
## profile-run.bash browses a generated folder tree on a private headless display
## while sampling every thread, and renders a flamegraph. It samples by attaching
## a debugger rather than with perf, because perf needs a privileged sysctl on this
## box. The cost is wall-clock samples, so a blocked thread shows as waiting.
## flame-report.py knows that and reports busy time separately.
## It profiles the stage 2 debug build, because the release binaries are stripped,
## and a flamegraph without function names is useless.
PROFILE_ENABLE=1
PROFILE_SECS=15
PROFILE_CMD=(bash cicd/utility/profile-run.bash)
## Ask the sampler itself, so its tool list stays in one place. The probe used to be
## a bare `gdb --version`, which let a missing flamegraph renderer through and turned
## an unprofilable box into an aborted run.
PROFILE_PROBE=(bash cicd/utility/profile-run.bash --probe)
PROFILE_OUT_DIR="cicd/artifacts/profiling"
PROFILE_STRICT=0
## Unused by the current profiler; the engine's preflight still prints them.
PROFILE_WORKLOAD_SCRIPT=""
PROFILE_WORKLOAD_ARGS=""

## Pre-publish README screenshot refresh: NOT READY - off.
## NEEDS: a headless screenshot hook for the file-manager UI if wanted later.
SHOTS_ENABLE=0

## Demo video and README gif: READY, but off unless --demo is passed. The 2
## recordings take about 6 minutes, and the result only changes when the interface
## or the demo script does, so it isn't worth a full run every time.
DEMO_ENABLE=0

## Full-run output is tee'd to this gitignored dir so warnings from any stage can be
## reviewed after the fact. READY - kept.
LINT_LOG_DIR="cicd/artifacts/lint"


#•••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
## Stage 7: dogfood, publishing the native release to the synced app dir - READY.
## The app is a relocatable prefix, not one binary, so DOGFOOD_PREFIX_SRC names the
## staged tree stage 5 left behind and the stage publishes that whole tree under the
## program's own name.
##
## One drop, nothing else. utility/n8runfm.ps1 reads this dir on every launch, keeps
## its own GFS-rotated pool of dated versions locally, and points a symlink at the
## newest. So the pipeline has no reason to write dated copies or names on PATH.
DOGFOOD_PREFIX_SRC="cicd/artifacts/dogfood/${EXE_NAME}"
## One list per platform, first existing and writable wins. Both spellings resolve to
## the same directory here, but a box usually has only one of them. A run only ever
## writes its own platform's list. The other 2 are here so the layout is in one
## place, and because this engine runs on macOS too.
DOGFOOD_DESTS_LINUX=(
	"${HOME}/synced/0-0/common/exec/app/linux"
	"${HOME}/.synced/Dropbox/0-0/common/exec/app/linux"
)
DOGFOOD_DESTS_MSWIN=(
	"${HOME}/synced/0-0/common/exec/app/mswin"
	"${HOME}/.synced/Dropbox/0-0/common/exec/app/mswin"
)
DOGFOOD_DESTS_MACOS=(
	"${HOME}/synced/0-0/common/exec/app/macos"
	"${HOME}/.synced/Dropbox/0-0/common/exec/app/macos"
)
case "$(uname -s)" in
	Darwin) DOGFOOD_FIXED_DESTS=("${DOGFOOD_DESTS_MACOS[@]}") ;;
	*)      DOGFOOD_FIXED_DESTS=("${DOGFOOD_DESTS_LINUX[@]}") ;;
esac
## The launcher owns the local pool now.
DOGFOOD_ROTATING_DESTS=()
DOGFOOD_PREFIX=""
DOGFOOD_TAG=""
## Cross-built binaries for another box to pick up over the sync layer. Empty: what a
## Windows box dogfoods is the packed single exe, and only Windows can pack it, so
## DOGFOOD_DESTS_MSWIN is written by that box's own pipeline rather than from here.
## A macOS build comes from the private runner, through PRIVATE_DOGFOOD.
DOGFOOD_CROSS_DESTS=()
## Run after the installs. Keeps the launcher and its wrappers in step with the
## synced copies people run.
DOGFOOD_HOOK=(bash cicd/utility/deploy-launcher.bash)
## The packed Windows exe, built on whichever Windows box is up, under the shared
## host lock. Off under --quick. Without it the mswin drop only moved when someone
## ran cicd-win.ps1 by hand, and it sat 18 days behind before anyone noticed.
DOGFOOD_REMOTE=(bash cicd/utility/win-dogfood.bash)


#•••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••••
## Stage 8: backup and publish to git, run from the repo root. READY.
GIT_PUBLISH=(cicd/utility/n8git_backup-and-publish)

## Set non-empty to publish hands-off. It skips the prompt and gives the commit
## message, so `git commit` won't open an editor. Empty = interactive unless -m/-y.
PUBLISH_AUTO_MESSAGE=""

## Extra rar excludes for the version backup are in cicd/rar-excludes.conf rather than
## here, because the publisher reads that file itself, so the excludes apply when it's
## run standalone too. GIT_BACKUP_AND_PUBLISH_RAR_EXCLUDES stays available for one-off additions.


##	History:
##		- 2026-07-18: Adapted from the source pipeline's config.bash for nemo-anywhere
##		  (meson/container build). Ready: build, smoke test, publish. Rest disabled
##		  with NEEDS notes; nothing ported.
