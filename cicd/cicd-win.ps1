##	Purpose:
##		- Windows-native CI/CD pipeline for Nemo Anywhere. A PowerShell companion to
##		  the Linux cicd.bash. It does the same kind of work, but builds the app
##		  natively on Windows with MSYS2/MinGW-w64, meson, and ninja, rather than in
##		  a Linux container. The step containers in cicd/win/win-box.bash are how
##		  the Linux host cross-builds. Real Windows has a native GTK3 toolchain, so
##		  no Docker or wine is involved here. Doesn't touch cicd.bash or config.bash.
##		- Steps, where any error aborts before the next step:
##		   Remote sync     (fetch; fast-forward if safely behind; abort if diverged)
##		   Lints           (check-only: every checker in cicd/utility/lint.bash)
##		   Build (debug)   (meson setup -Dxmp=false + ninja, MSYS2 mingw64)
##		   Tests           (meson test suite and the installer's script tests)
##		   Smoke checks    (--version and a GUI launch of the built exe)
##		   Runtime bundle  (self-contained runtime bundle - the packer's input)
##		   Packages        (portable single-exe via Enigma Virtual Box; NSIS later)
##		   Dogfood         (drop the single exe into the synced app dir)
##		   Publish         (stash -> pull -> add -> commit -> push, current branch)
##		- Each step opens and closes with a timestamped "Step N of M" line, as in
##		  cicd.bash. A step that's turned off isn't counted; the plan lists it.
##		- Works in a run folder of its own, <HOST_TEMP>\nemo-anywhere\<stamp>_<NNN>,
##		  with TEMP and TMP pointed at it, and removes it at the end, on a
##		  failure or Ctrl+C too. Old ones a dead run left are swept. HOST_TEMP
##		  falls back to TEMP. See include/run-temp.ps1.
##		- Runs at BelowNormal priority, which the tools it starts inherit. Job
##		  counts are half the CPUs, a quarter when CPU use is over 50%, checked
##		  before each step. CICD_JOBS_PIN or CICD_MAX_JOBS set beforehand pins it.
##		- The build needs MSYS2 with the mingw64 GTK toolchain (gtk3, meson, ninja,
##		  json-glib, libexif, libarchive). A missing toolchain warn-skips the build and
##		  stage steps, so sync and publish still run, unless -BuildStrict makes it a
##		  hard failure.
##		- The staged bundle is a whole folder, since the app is a GTK prefix. It has
##		  the single exe, with the extension lib folded in, in app\, and the mingw64
##		  DLL dependency closure, pixbuf loaders, schemas, and icons under mingw64\.
##		  It's the input to the packer. The released and dogfood artifact is the
##		  single self-contained exe the packer makes, dropped as one file,
##		  nemo-anywhere.exe, beside the other by-self win64 apps. n8runfm.ps1 keeps
##		  its own stamped pool of that exe.
##		- Code signing is optional and off unless set up through env. Set
##		  NEMO_SIGN_THUMBPRINT, for an installed cert or a hardware token, or
##		  NEMO_SIGN_PFX plus NEMO_SIGN_PFX_PASSWORD to Authenticode-sign the packed
##		  exe. Without either, the sign step is a no-op so the unsigned dev flow is
##		  never blocked. Timestamp URL via NEMO_SIGN_TS_URL, signtool via NEMO_SIGNTOOL.
##		- What cicd.bash does and Windows can't: the Unix sampling profiler, the
##		  headless X harness, screenshots and demo under Xvfb, .deb and .rpm
##		  packages, and the rar version-archive step of the Linux publisher.
##		- Syntax:
##		  pwsh cicd/cicd-win.ps1 [options]
##		  The options are cicd.bash's, in PowerShell's form: -BacklogRunQuick
##		  for --backlog-run-quick, and so on.
##		  Options:
##		   -Yes, -y        run unattended, with no confirm or message prompt
##		   -Quiet, -q      quiet + unattended (implies -Yes); publish runs quiet too
##		   -Quick          skip the slow steps and any that need another box
##		                   (reserved: none run here yet, so the build, tests,
##		                   pack and dogfood all still run)
##		   -BacklogRunQuick [<area>...]
##		                   lints, build, tests, and smokes, then exit. Name areas
##		                   to run only those. Areas: format (none here; the
##		                   format check runs on Linux), lint, tests
##		   -BacklogRunFull every check of a plain run: lints, build, tests,
##		                   smokes, the runtime bundle and the pack
##		   -MergeGate      the same checks, before a merge to main. Not one of
##		                   these 3 syncs, dogfoods, publishes, or prompts, and
##		                   naming 2 of them is refused
##		   -Gate           same as -BacklogRunQuick
##		   -Ci             same as -MergeGate
##		   -List           print the steps and the test IDs the other options
##		                   given would run, and run nothing. Needs Python 3
##		   -TestList FILE  only the meson tests named in FILE, one per line, against
##		                   the build already there, then exit. The native lane
##		                   runs the ones the gate skipped this way, in a desktop
##		                   session (win/lane-box.ps1)
##		   -NoSync         skip the remote sync check (stage 0)
##		   -NoFmt          skip the lint stage
##		   -NoBuild        skip the build + tests + stage stages
##		   -NoTests        skip the tests and smoke checks, and build only. The
##		                   native lane's next box builds this way, then runs the
##		                   tests the first box left for a desktop session
##		   -NoDogfood      skip installing the staged bundle into the dogfood folder
##		   -NoPack         skip the portable single-exe pack stage
##		   -NoSign         skip Authenticode signing, which skips itself when not set up
##		   -NoPublish      skip the git publish stage
##		   -BuildStrict    a missing MSYS2 toolchain aborts instead of warn-skip
##		   -Message MSG    publish hands-off with this commit message (no editor)
##		   -KeepTemp       keep the run folder, and say where it is
##		   -Long, -Slow, -Leakcheck, -NoLeakcheck, -NoContainer, -NoRemote
##		                   taken so a command line for cicd.bash works here,
##		                   and change nothing: no step here is slow, checks
##		                   for leaks, runs in a container or needs another box
##		   -Help           show this help
##	History: At bottom of script.

##	Copyright (C) 2026 t00mietum
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

[CmdletBinding()]
param(
	[Alias('y')][switch]$Yes,
	[Alias('q')][switch]$Quiet,
	[switch]$Quick,
	[switch]$BacklogRunQuick,
	[switch]$BacklogRunFull,
	[switch]$MergeGate,
	[switch]$Gate,
	[switch]$Ci,
	## The areas after -BacklogRunQuick, as cicd.bash takes them.
	[Parameter(Position = 0, ValueFromRemainingArguments)][string[]]$Area = @(),
	[switch]$List,
	[string]$TestList = "",
	[switch]$NoSync,
	[switch]$NoFmt,
	[switch]$NoBuild,
	[switch]$NoTests,
	[switch]$NoDogfood,
	[switch]$NoPack,
	[switch]$NoSign,
	[switch]$NoPublish,
	[switch]$BuildStrict,
	[Alias('Msg', 'm')][string]$Message = "",
	[switch]$KeepTemp,
	[Alias('Slow')][switch]$Long,
	[switch]$Leakcheck,
	[switch]$NoLeakcheck,
	[switch]$NoContainer,
	[switch]$NoRemote,
	[switch]$Help
)

## Requires PowerShell 7+ (pwsh): this uses $IsWindows and PS7 semantics. Windows
## PowerShell 5.1 has no $IsWindows, so the StrictMode guard below would throw a
## cryptic error instead. Bail early with a clear pointer.
if ($PSVersionTable.PSVersion.Major -lt 6) {
	Write-Error "cicd-win.ps1 needs PowerShell 7+ (pwsh); you're on Windows PowerShell $($PSVersionTable.PSVersion). Run: pwsh -File cicd/cicd-win.ps1"
	exit 1
}

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
## We drive native tools (git, bash, the exe) by hand and read $LASTEXITCODE -
## several probes (git diff --quiet) return non-zero ON PURPOSE. Keep a non-zero
## native exit from throwing so those reads work regardless of the shell.
$PSNativeCommandUseErrorActionPreference = $false

if ($Help) {
	## Print only the leading Purpose..History header block (mirrors cicd.bash's
	## `sed -n '/Purpose:/,/History:/p'`), not every top-level ## comment.
	$inBlock = $false
	foreach ($line in (Get-Content -LiteralPath $PSCommandPath)) {
		if ($line -match '^##\tPurpose:') { $inBlock = $true }
		if ($inBlock) {
			if ($line -match '^##\tHistory:') { break }
			$line -replace '^##\t?', ''
		}
	}
	exit 0
}

## Windows-only: this pipeline drives MSYS2 and writes a host-side dogfood folder.
if (-not $IsWindows) {
	Write-Error "cicd-win.ps1: this pipeline only runs on Windows (use cicd/cicd.bash on Linux)."
	exit 1
}

## The run mode, as cicd.bash names it. PowerShell doesn't keep the order the
## switches came in, so cicd.bash's "the last one named wins" can't apply here,
## and 2 modes are refused instead.
$RunMode = ''
$modes = @()
if ($BacklogRunQuick -or $Gate) { $modes += '-BacklogRunQuick' }
if ($BacklogRunFull) { $modes += '-BacklogRunFull' }
if ($MergeGate -or $Ci) { $modes += '-MergeGate' }
if ($modes.Count -gt 1) { Write-Host "cicd-win.ps1: pick one of $($modes -join ' and ')"; exit 2 }
if ($modes.Count) { $RunMode = $modes[0] }
$ChecksOnly = ($RunMode -in '-BacklogRunFull', '-MergeGate')
$KnownAreas = @('format', 'lint', 'tests')
foreach ($a in $Area) {
	if ($a -like '-*') { Write-Host "cicd-win.ps1: unknown option: $a (try -Help)"; exit 2 }
	if ($RunMode -ne '-BacklogRunQuick') { Write-Host "cicd-win.ps1: '$a': areas go after -BacklogRunQuick"; exit 2 }
	if ($a -notin $KnownAreas) { Write-Host "cicd-win.ps1: unknown area: $a (areas: $($KnownAreas -join ' '))"; exit 2 }
}
## An area not named is turned off; none named is all of them.
function fAreaOff { param([string]$Name); return ($Area.Count -gt 0 -and $Name -notin $Area) }

## -Quiet implies unattended, and both turn off the preflight prompt. So does a
## run of checks only, since nobody is there to answer it.
$Unattended = ($Yes -or $Quiet -or $ChecksOnly)

## Piped output goes out in the console's code page, where a code page with
## no bullet, such as 437, turns the step rule into 79 bell characters. UTF-8
## draws it as cicd.bash does. The host keeps the encoding of its first
## write, so this goes before anything is written. The console's code page is
## shared with the shell that started this, so the last finally puts it back.
$script:OutEncodingSaved = $null
if ([Console]::IsOutputRedirected) {
	try {
		$script:OutEncodingSaved = [Console]::OutputEncoding
		[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
	} catch { $script:OutEncodingSaved = $null }
}
if ($Gate) { Write-Host "[ -Gate is another name for -BacklogRunQuick ]" }
if ($Ci) { Write-Host "[ -Ci is another name for -MergeGate ]" }

## Low priority before anything starts. Windows hands BelowNormal and Idle down
## to child processes, so MSYS2, ninja, gcc, and the tests run there too. A run
## started lower than that stays where it was.
$script:PriorityRank = @{ Idle = 0; BelowNormal = 1; Normal = 2; AboveNormal = 3; High = 4; RealTime = 5 }
$script:PriorityStart = [string](Get-Process -Id $PID).PriorityClass
function fPriority {
	param([Parameter(Mandatory)][ValidateSet('Idle', 'BelowNormal')][string]$Class)
	$want = $Class
	if ($script:PriorityRank[$script:PriorityStart] -lt $script:PriorityRank[$Class]) { $want = $script:PriorityStart }
	$self = Get-Process -Id $PID
	if ([string]$self.PriorityClass -eq $want) { return }
	try { $self.PriorityClass = $want }
	catch { Write-Warning "couldn't set priority ${want}: $($_.Exception.Message)" }
}
fPriority 'BelowNormal'


#------------------------------------------------------------------------------
# Configuration, Windows-native. config.bash stays the Linux source of truth.

## Repo root = the parent of this script's cicd/ dir. Git and bash run here.
$Root    = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
. (Join-Path $PSScriptRoot "utility/include/run-temp.ps1")
$script:RunTempDir = ""
$AppName = "Nemo Anywhere"
$ExeName = "nemo-anywhere"

## MSYS2 / mingw64 toolchain. The build runs through the mingw64 login shell so its
## PATH, pkg-config, and codegen tools resolve exactly as a hand build would.
$MsysRoot = "C:\msys64"
$MsysBash = Join-Path $MsysRoot "usr\bin\bash.exe"
$MingwBin = Join-Path $MsysRoot "mingw64\bin"

## Build and staged-bundle dirs, both under the gitignored cicd/artifacts/. Relative
## forms are what the mingw64 bash gets, so paths stay POSIX inside the shell.
$BuildRel = "cicd/artifacts/build-win"
$StageRel = "cicd/artifacts/win-run"
$BuildDir = Join-Path $Root "cicd\artifacts\build-win"
$StageDir = Join-Path $Root "cicd\artifacts\win-run"

## Dogfood: the single self-contained exe dropped straight into the synced app dir
## for Windows, which Dropbox syncs to every box. It's one file per app beside the
## others, with no app subfolder or dll tree. n8runfm.ps1 reads this dir and keeps
## its own GFS-rotated pool locally, so nothing dated is written here.
## First one whose parent exists wins. Both name the same directory where the
## junction is present, but a box may have only the Dropbox name.
$DogfoodRoots = @(
	(Join-Path $HOME "synced\0-0\common\exec\app\mswin")
	(Join-Path $HOME "Dropbox\0-0\common\exec\app\mswin")
)
$DogfoodRoot = $DogfoodRoots | Where-Object { Test-Path -LiteralPath (Split-Path $_ -Parent) } | Select-Object -First 1
if (-not $DogfoodRoot) { $DogfoodRoot = $DogfoodRoots[0] }
$DogfoodExe  = Join-Path $DogfoodRoot "$ExeName.exe"

## The packer's output, the single self-contained exe from cicd/win/pack-portable.ps1.
$PortableExe = Join-Path $Root "cicd\artifacts\win-portable\$ExeName.exe"

## The single version source. meson.build has `version : '6.6.4'`, in colon form.
$VersionManifest = Join-Path $Root "source\meson.build"

## Code signing is optional, and set up only from env so nothing secret is written into
## the repo. Signing is a no-op unless a cert is set up, so the unsigned dev flow is never
## blocked.
##   NEMO_SIGN_THUMBPRINT  SHA1 thumbprint of an installed cert (store or token) - preferred
##   NEMO_SIGN_PFX (+ _PASSWORD)  a .pfx on disk (testing / self-signed)
##   NEMO_SIGN_TS_URL      RFC-3161 timestamp URL (default below)
##   NEMO_SIGNTOOL         explicit signtool.exe path (else PATH, then the Windows SDK)
$SignThumbprint = $env:NEMO_SIGN_THUMBPRINT
$SignPfx        = $env:NEMO_SIGN_PFX
$SignPfxPass    = $env:NEMO_SIGN_PFX_PASSWORD
$SignTsUrl      = if ($env:NEMO_SIGN_TS_URL) { $env:NEMO_SIGN_TS_URL } else { "http://timestamp.digicert.com" }

## Full-run transcript, gitignored, the Windows-side sibling of the Linux lint logs.
$LogDir = Join-Path $Root "cicd\artifacts\lint-win"


#------------------------------------------------------------------------------
# Output helpers, as in cicd.bash: fEcho, fEcho_Clean, and fSection

$script:WasLastEchoBlank = $false
$script:Letterbox = ([string][char]0x2022) * 79
$script:Transcribing = $false

function fEcho_Clean {
	param([string]$Msg = "")
	if ($Msg) { Write-Host $Msg; $script:WasLastEchoBlank = $false }
	elseif (-not $script:WasLastEchoBlank) { Write-Host ""; $script:WasLastEchoBlank = $true }
}
function fEcho     { param([string]$Msg = ""); if ($Msg) { fEcho_Clean "[ $Msg ]" } else { fEcho_Clean } }
function fSection  { param([string]$Msg);      fEcho_Clean; fEcho_Clean $script:Letterbox; fEcho $Msg }
function fNote     { param([string]$Msg); fEcho_Clean $Msg }
function fWarn     { param([string]$Msg); fEcho "WARNING: $Msg" }
function fDie      { param([string]$Msg); fEcho "FAILED: $Msg"; exit 1 }

## Local time to the hundredth, as YYYYmmDD-HHMMSS.NN. Invariant, or a Thai
## or Hijri calendar would print another year.
function fStamp { return [DateTime]::Now.ToString('yyyyMMdd-HHmmss.ff', [Globalization.CultureInfo]::InvariantCulture) }

## Job counts, worked out here only, the way include/jobs.bash does it for the
## Linux run: half the CPUs, a quarter on a busy box or for a hard step, never
## under 1. Windows has no load average, so busy is CPU use over 50% across
## the last second, the same line the load rule draws at half the CPUs.
$script:Jobs = 1; $script:JobsCpus = 1; $script:JobsUse = -1; $script:JobsBusy = $false
$script:JobsPin = if ($env:CICD_JOBS_PIN) { $env:CICD_JOBS_PIN } else { $env:CICD_MAX_JOBS }
function fJobs_Count {
	param([int]$Cpus, [int]$CpuUse, [switch]$Hard)
	$div = if ($Hard -or $CpuUse -gt 50) { 4 } else { 2 }
	return [int][Math]::Max(1, [Math]::Floor($Cpus / $div))
}
## -1 when Windows won't say.
function fCpuUse {
	$use = $null
	try { $use = (Get-CimInstance -ClassName Win32_Processor -ErrorAction Stop | Measure-Object -Property LoadPercentage -Average).Average }
	catch { $use = $null }
	if ($null -eq $use) { return -1 }
	return [int]$use
}
function fJobs {
	param([switch]$Hard)
	$script:JobsCpus = [Environment]::ProcessorCount
	$script:JobsUse = fCpuUse
	$script:JobsBusy = ($script:JobsUse -gt 50)
	if ($script:JobsPin) {
		if ($script:JobsPin -notmatch '^[1-9][0-9]*$') { fDie "CICD_JOBS_PIN or CICD_MAX_JOBS must be a whole number over 0, not '$($script:JobsPin)'" }
		$script:Jobs = [int]$script:JobsPin
	} else {
		$script:Jobs = fJobs_Count -Cpus $script:JobsCpus -CpuUse $script:JobsUse -Hard:$Hard
	}
	$env:CICD_MAX_JOBS = [string]$script:Jobs
}

## Steps. The plan is made first, so each header can say "Step N of M": fPlan
## <on> <name> <why off>. A step that's off isn't counted, and the plan lists
## it with its flag or reason. fStep <name> [-Hard] closes the step before it
## as PASS, checks CPU use again for the job count, and opens this one. The
## last finally block closes a step still open as FAIL.
$script:StepList = [Collections.Generic.List[string]]::new()
$script:StepOff  = [Collections.Generic.List[string]]::new()
$script:StepNow  = 0
$script:StepOpen = ""
function fPlan {
	param([bool]$On, [string]$Name, [string]$WhyOff = "")
	if ($On) { $script:StepList.Add($Name) } else { $script:StepOff.Add("$Name ($WhyOff)") }
}
function fPlan_Show {
	if (-not $List) { fEcho_Clean "Run folder ..: $($script:RunTempDir)$(if ($KeepTemp) { '  (kept, -KeepTemp)' })" }
	fEcho_Clean "Steps .......: $($script:StepList.Count)"
	if ($script:StepOff.Count -eq 0) { return }
	fEcho_Clean "Turned off ..:"
	foreach ($off in $script:StepOff) { fEcho_Clean "    - $off" }
}
function fStep_Close {
	param([Parameter(Mandatory)][string]$State)
	if (-not $script:StepOpen) { return }
	fEcho "$(fStamp): Step $($script:StepNow) of $($script:StepList.Count); $State $($script:StepOpen)"
	$script:StepOpen = ""
}
function fStep {
	param([Parameter(Mandatory)][string]$Name, [switch]$Hard)
	fStep_Close 'PASS'
	$script:StepNow++
	$script:StepOpen = $Name
	fJobs -Hard:$Hard
	## None of the steps here is hard yet; Idle is for when one is.
	fPriority $(if ($Hard) { 'Idle' } else { 'BelowNormal' })
	fEcho_Clean
	fEcho_Clean $script:Letterbox
	fEcho "$(fStamp): Step $($script:StepNow) of $($script:StepList.Count); Starting $Name"
	$planned = if ($script:StepNow -le $script:StepList.Count) { $script:StepList[$script:StepNow - 1] } else { 'none' }
	if ($planned -ne $Name) { fWarn "the plan has step $($script:StepNow) as '$planned'" }
	$why = if ($script:JobsPin) { 'pinned, ' } elseif ($Hard) { 'hard step, ' } elseif ($script:JobsBusy) { 'busy box, ' } else { '' }
	$use = if ($script:JobsUse -lt 0) { 'cpu use unknown' } else { "cpu use $($script:JobsUse)%" }
	fEcho_Clean "jobs $($script:Jobs) (${why}${use} on $($script:JobsCpus) cpus)"
}


#------------------------------------------------------------------------------
# Functions

## Convert a Windows path to the MSYS2 form the mingw64 bash expects (C:\x -> /c/x).
function fToMsysPath {
	param([Parameter(Mandatory)][string]$Path)
	$p = $Path -replace '\\', '/'
	if ($p -match '^([A-Za-z]):(.*)$') { return "/$($Matches[1].ToLower())$($Matches[2])" }
	return $p
}

## Run a command in the MSYS2 mingw64 login shell, from the repo root. The command's
## own stdout streams to the console; its exit code goes to $script:MingwRc rather
## than the return value. A function's return is its whole pipeline, so returning
## the code would fold the native stdout into it. MSYSTEM=MINGW64 and a login shell
## give the mingw64 PATH and codegen tools; CHERE_INVOKING keeps our cd instead of
## $HOME. The job count goes in by name, as SOURCE_DATE_EPOCH does in fBuild, rather
## than trusting the login shell to pass our environment on. -Quiet drops the
## output, for probes. The login shell's PATH has no pwsh, which lint's
## script tests and PowerShell lint need, so this one goes on the end.
$script:MingwRc = 0
function fMingw {
	param([Parameter(Mandatory)][string]$ShCommand, [switch]$Quiet)
	$rootU = fToMsysPath $Root
	$pwshU = fToMsysPath $PSHOME
	$env:MSYSTEM = "MINGW64"
	$env:CHERE_INVOKING = "1"
	$sh = "export CICD_MAX_JOBS=$($script:Jobs); export PATH=`"`$PATH:$pwshU`"; cd '$rootU' || exit 2; $ShCommand"
	if ($Quiet) { & $MsysBash -lc $sh *> $null }
	else        { & $MsysBash -lc $sh }
	$script:MingwRc = $LASTEXITCODE
}

## True when the mingw64 GTK build toolchain is present. Returns a reason string
## when something's missing, for a clear warn-skip, or $null when it's good to go.
function fToolchainMissing {
	if (-not (Test-Path -LiteralPath $MsysBash)) { return "MSYS2 not found at $MsysRoot" }
	fMingw "command -v gcc meson ninja pkg-config >/dev/null 2>&1 && pkg-config --exists gtk+-3.0 json-glib-1.0 libexif" -Quiet
	if ($script:MingwRc -ne 0) { return "mingw64 toolchain incomplete (need gtk3, meson, ninja, json-glib, libexif, libarchive via pacman)" }
	return $null
}

## First `version : '...'` from meson.build, the project() line. Display only.
function fVersion {
	$m = Select-String -LiteralPath $VersionManifest -Pattern "version\s*:\s*'([^']+)'" | Select-Object -First 1
	if (-not $m) { return "?" }
	return $m.Matches[0].Groups[1].Value
}

## Native build: meson setup, with -Dxmp=false the first time and --reconfigure
## after, then ninja, in the mingw64 shell. Aborts on a real build error. Warnings
## are errors, as in the Linux lanes. cicd/linux/run-tests.bash says why.
function fBuild {
	## The linker stamps the PE header with the clock unless told otherwise, which
	## makes 2 builds of the same commit differ. Set inside the snippet rather
	## than as $env:, since the mingw shell doesn't reliably pass ours on.
	## meson removes a static archive before rebuilding it everywhere but here, so
	## a thin archive still naming the object of a deleted source fails to update,
	## and ar blames the archive itself ("No such file or directory"). One ar
	## can't read is dropped; thin archives cost nothing to write again.
	## gcc runs the link-time optimization jobs through make, and with none on
	## PATH it does them one at a time with only a warning.
	$sh = @"
command -v make >/dev/null 2>&1 || { echo "no make in MSYS2, so LTO would run serially: pacman -S make"; exit 3; }
export SOURCE_DATE_EPOCH="`$(git log -1 --format=%ct 2>/dev/null || echo 0)"
SETUP_FRESH=-Dxmp=false bash cicd/utility/meson-setup.bash $BuildRel source -Dwerror=true || exit 5
bash cicd/utility/check-werror.bash $BuildRel || exit 4
find $BuildRel -name '*.a' -type f | while read -r lib; do ar t "`$lib" >/dev/null 2>&1 || { echo "dropped stale `$lib"; rm -f "`$lib"; }; done
ninja -C $BuildRel -j $($script:Jobs)
"@
	fMingw $sh
	if ($script:MingwRc -ne 0) { fDie "native build failed (exit $($script:MingwRc))" }
	$exe = Join-Path $BuildDir "src\$ExeName.exe"
	if (-not (Test-Path -LiteralPath $exe)) { fDie "build produced no exe: $exe" }
	$size = "{0:N1} MB" -f ((Get-Item -LiteralPath $exe).Length / 1MB)
	fEcho "OK: native build: $exe ($size)"
}

## Every check-only lint, through the shared bash helper cicd/utility/lint.bash.
## Each checker warn-skips when its tool isn't installed; findings abort. Runs
## in the mingw64 shell where they live.
function fLint {
	fMingw "bash cicd/utility/lint.bash"
	if ($script:MingwRc -ne 0) { fDie "lint failed (exit $($script:MingwRc))" }
}

## Native smoke: run the built exe's --version on real Windows. The extension lib is
## folded into the exe; the GTK DLLs come from the host mingw64\bin on PATH. Proves
## the build links and loads.
function fSmoke {
	param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$RuntimeBin)
	$out = ""
	$saved = $env:PATH
	$savedDialog = $env:NEMO_NO_CRASH_DIALOG
	try {
		$env:PATH = "$RuntimeBin;$env:SystemRoot\System32;$env:SystemRoot"
		## A crash here would otherwise stop the run behind a modal box.
		$env:NEMO_NO_CRASH_DIALOG = "1"
		$out = (& $Exe --version 2>&1 | Out-String).Trim()
	} finally { $env:PATH = $saved; $env:NEMO_NO_CRASH_DIALOG = $savedDialog }
	if ($LASTEXITCODE -ne 0) { fDie "smoke failed (exit $LASTEXITCODE): $Exe --version`n$out" }
	fEcho "OK: smoke: $out"
}

## The built exe opened on a scratch folder, its window found and left up a few
## seconds, then ended. Over ssh the window is made but never shown, and the
## script allows for that.
function fGuiSmoke {
	param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$RuntimeBin)
	$test = Join-Path $Root "cicd\win\gui-launch-smoke.ps1"
	& pwsh -NoProfile -File $test -Exe $Exe -RuntimeBin $RuntimeBin
	$rc = $LASTEXITCODE
	fTestLine $test $rc
	if ($rc -ne 0) { fDie "GUI launch smoke failed (exit $rc)" }
}

## One "PASS|FAIL|SKIP <id> <name>" line for a script test, as the Linux runs
## print, with the ID from the script's own "Test ID:" line.
function fTestLine {
	param([Parameter(Mandatory)][string]$Script, [int]$Rc)
	$m = Select-String -LiteralPath $Script -Pattern '^#+\s+(- )?Test ID: ([0-9a-z]+)$' | Select-Object -First 1
	$id = if ($m) { $m.Matches[0].Groups[2].Value } else { '?' }
	$state = switch ($Rc) { 0 { 'PASS' } 77 { 'SKIP' } default { 'FAIL' } }
	fEcho_Clean "$state $id $(Split-Path -Leaf $Script)"
}

## The meson suite against the debug build. The mingw64 shell has the GTK DLLs on
## PATH. A crash would otherwise stop the run behind a modal box.
function fTests {
	param([string[]]$Names = @())
	## The login shell keeps only the system folders of the Windows PATH, so a
	## test that looks for an installed program, ImageMagick say, never found it.
	$savedPathType = $env:MSYS2_PATH_TYPE
	$env:MSYS2_PATH_TYPE = "inherit"
	## Each test gets a HOME and temp dir of its own under a temp dir for the
	## run, and the test library refuses a delete outside them (jail.bash). A
	## test that leaves something behind is named here.
	$runDir = Join-Path ([IO.Path]::GetTempPath()) ("nemo-suite-" + [IO.Path]::GetRandomFileName())
	New-Item -ItemType Directory -Path $runDir -Force | Out-Null
	$runDirU = fToMsysPath $runDir
	$jail = "$(fToMsysPath $Root)/cicd/linux/jail.bash"
	## meson starts the wrapper as a Windows program, and that search tries
	## System32 before PATH, so a bare bash is WSL's.
	$wrapBash = $MsysBash -replace '\\', '/'
	$only = ($Names | ForEach-Object { " '$($_ -replace "'", "'\''")'" }) -join ''
	try {
		## Each result line becomes "PASS|FAIL|SKIP <id> <name>", as on Linux.
		fMingw "set -o pipefail; NEMO_NO_CRASH_DIALOG=1 TMPDIR='$runDirU' meson test -C $BuildRel --no-rebuild --num-processes $($script:Jobs) --print-errorlogs --wrapper '$wrapBash $jail'$only | awk -f cicd/utility/include/result-lines.awk"
	} finally { $env:MSYS2_PATH_TYPE = $savedPathType }
	if ($script:MingwRc -ne 0) { fDie "test suite failed (exit $($script:MingwRc)); anything a test left is in $runDir, which -KeepTemp keeps" }
	$left = @(Get-ChildItem -LiteralPath $runDir -Force -ErrorAction SilentlyContinue)
	if ($left.Count -gt 0) {
		## jail.bash writes what a test left into its cell, and the run folder
		## goes with the gate's folder, so print it here.
		foreach ($cell in $left) {
			$list = Join-Path $cell.FullName 'left'
			if (Test-Path -LiteralPath $list) { Get-Content -LiteralPath $list | Select-Object -First 40 | ForEach-Object { "  $_" } }
		}
		fDie "tests left these behind in ${runDir}: $(($left | ForEach-Object Name) -join ', ')"
	}
	Remove-Item -LiteralPath $runDir -Force
	fEcho "OK: test suite"
	if ($Names.Count -gt 0) { return }
	## The installer's in-use check needs a real process to find, so it runs
	## here rather than beside the other script tests in lint.
	$test = Join-Path $Root "cicd\win\test-install-holders.ps1"
	& pwsh -NoProfile -File $test
	$rc = $LASTEXITCODE
	fTestLine $test $rc
	if ($rc -ne 0) { fDie "install.ps1 in-use check failed (exit $rc)" }
	## Needs Windows ACLs to read, so it sits here for the same reason.
	$test = Join-Path $Root "cicd\win\test-install-acl.ps1"
	& pwsh -NoProfile -File $test
	$rc = $LASTEXITCODE
	fTestLine $test $rc
	if ($rc -ne 0) { fDie "install.ps1 ACL check failed (exit $rc)" }
	## Needs Windows file locking, and lint doesn't run it here.
	$test = Join-Path $Root "cicd\utility\test-install-staging.ps1"
	& pwsh -NoProfile -File $test
	$rc = $LASTEXITCODE
	fTestLine $test $rc
	if ($rc -ne 0) { fDie "install.ps1 staging check failed (exit $rc)" }
}

## Path to the freshly built exe for the in-place smoke. The extension lib is folded
## in, so nothing else needs to sit beside it. Returns the exe path.
function fPrepInPlaceSmoke {
	return (Join-Path $BuildDir "src\$ExeName.exe")
}

## Stage the self-contained runtime bundle through the shared bash helper, which
## needs ldd and the mingw64 tree, then smoke it again using only the bundle's own
## runtime, so a missing dll shows up here rather than on another box.
function fStage {
	fMingw "bash cicd/win/stage-native.bash $BuildRel $StageRel"
	if ($script:MingwRc -ne 0) { fDie "staging failed (exit $($script:MingwRc))" }
	$exe = Join-Path $StageDir "app\$ExeName.exe"
	if (-not (Test-Path -LiteralPath $exe)) { fDie "staged bundle missing its exe: $exe" }
	fEcho "OK: staged runtime bundle -> $StageRel"
	fSmoke -Exe $exe -RuntimeBin (Join-Path $StageDir "mingw64\bin")
}

## Dogfood: drop the single packed exe into the synced app dir as one file. Needs
## the packer's output, so it runs after stage 5. Also retires what earlier layouts
## left in the by-self folder this drop used to go in.
function fDogfood {
	if (-not (Test-Path -LiteralPath $PortableExe)) { fWarn "no portable exe to dogfood (pack skipped or failed); skipping"; return }
	New-Item -ItemType Directory -Path $DogfoodRoot -Force | Out-Null
	## The launcher runs its own local copy, but someone may have started this one
	## directly, and Windows won't overwrite a running exe anyway.
	$running = Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path -ieq $DogfoodExe }
	if ($running) { fWarn "$DogfoodExe is running; left as is"; return }
	Copy-Item -LiteralPath $PortableExe -Destination $DogfoodExe -Force
	fEcho "OK: dogfood -> $DogfoodExe"
	fRetireOldDogfood
}


## The drop used to go to the by-self win64 folder, and before that as a whole
## nemo-anywhere\ bundle inside it. Both are dead weight once the app dir above is
## the source the launcher reads, and neither goes away on its own.
function fRetireOldDogfood {
	$oldRoot = "C:\opt\0-0\common\exec\synced\util\mswin\gui\by-self\win64"
	foreach ($stale in @((Join-Path $oldRoot "$ExeName.exe"), (Join-Path $oldRoot $ExeName))) {
		if (-not (Test-Path -LiteralPath $stale)) { continue }
		if (Remove-SafeTree -LiteralPath $stale -Under $oldRoot) { fNote "retired the old dogfood drop: $stale" }
		else { fWarn "couldn't remove $stale" }
	}
}

## True when a signing identity is configured (thumbprint or pfx).
function fSignConfigured { return [bool]($SignThumbprint -or $SignPfx) }

## Locate signtool.exe: explicit override, then PATH, then the newest x64 build under
## the Windows 10/11 SDK. $null when none found.
function fFindSigntool {
	if ($env:NEMO_SIGNTOOL -and (Test-Path -LiteralPath $env:NEMO_SIGNTOOL)) { return $env:NEMO_SIGNTOOL }
	$onPath = Get-Command signtool.exe -ErrorAction SilentlyContinue
	if ($onPath) { return $onPath.Source }
	$kits = "C:\Program Files (x86)\Windows Kits\10\bin"
	if (Test-Path -LiteralPath $kits) {
		$cand = Get-ChildItem -LiteralPath $kits -Directory -ErrorAction SilentlyContinue |
			Sort-Object Name -Descending |
			ForEach-Object { Join-Path $_.FullName "x64\signtool.exe" } |
			Where-Object { Test-Path -LiteralPath $_ } |
			Select-Object -First 1
		if ($cand) { return $cand }
	}
	return $null
}

## Authenticode-sign one file with a SHA-256 digest and an RFC-3161 timestamp, then
## verify the chain. Prints a note and does nothing when signing isn't set up, so
## an unsigned build still goes out. A missing signtool warns and leaves the exe
## unsigned. A real signing error aborts, since a half-signed release mustn't go out.
function fSignFile {
	## The password arrives as plaintext from the environment either way. This
	## turns it into a SecureString to import the cert, which is the safer of
	## the 2 ways to hand it to signtool. See the note further down.
	[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
		'PSAvoidUsingConvertToSecureStringWithPlainText', '')]
	param([Parameter(Mandatory)][string]$Path)
	if (-not (fSignConfigured)) { fNote "signing not configured (set NEMO_SIGN_THUMBPRINT or NEMO_SIGN_PFX); leaving exe unsigned"; return }
	$signtool = fFindSigntool
	if (-not $signtool) { fWarn "signtool.exe not found (install the Windows SDK, or set NEMO_SIGNTOOL); leaving exe unsigned"; return }

	$signArgs = @("sign", "/fd", "sha256", "/tr", $SignTsUrl, "/td", "sha256", "/v")
	$imported = $null

	if ($SignThumbprint) {
		$signArgs += @("/sha1", $SignThumbprint)
	} elseif ($SignPfxPass) {
		## Import into this user's store and sign by thumbprint rather than
		## handing signtool /p: a password on a command line is readable by every
		## other process on the box for as long as the process lives. The cert is
		## removed again below.
		$secure = ConvertTo-SecureString -String $SignPfxPass -AsPlainText -Force
		$imported = Import-PfxCertificate -FilePath $SignPfx `
			-CertStoreLocation Cert:\CurrentUser\My -Password $secure
		$signArgs += @("/sha1", $imported.Thumbprint)
	} else {
		$signArgs += @("/f", $SignPfx)
	}
	$signArgs += $Path

	try {
		& $signtool @signArgs
	} finally {
		if ($imported) {
			Remove-Item -LiteralPath ("Cert:\CurrentUser\My\" + $imported.Thumbprint) -Force -ErrorAction SilentlyContinue
		}
	}
	if ($LASTEXITCODE -ne 0) { fDie "signing failed (exit $LASTEXITCODE): $Path" }
	## /pa = default authenticode policy; a self-signed/test cert verifies only if it's
	## trusted on this box, so treat a verify miss as a warning, not a hard fail.
	& $signtool @("verify", "/pa", "/v", $Path) | Out-Null
	if ($LASTEXITCODE -ne 0) { fWarn "signed, but chain verify failed (untrusted/self-signed cert?): $Path" }
	fEcho "OK: signed $Path"
}

## Pack: the staged bundle -> one self-contained exe, through
## cicd/win/pack-portable.ps1 and Enigma Virtual Box, then sign it, which does
## nothing unless a cert is set up. Without EVB the plan turns the step off, since
## the single exe is the release and dogfood artifact.
function fEvbFound {
	return (Test-Path -LiteralPath "C:\Program Files (x86)\Enigma Virtual Box\enigmavbconsole.exe") -or
		(Test-Path -LiteralPath "C:\Program Files\Enigma Virtual Box\enigmavbconsole.exe") -or
		[bool](Get-Command enigmavbconsole -ErrorAction SilentlyContinue)
}
function fPack {
	& pwsh -File (Join-Path $Root "cicd\win\pack-portable.ps1")
	if ($LASTEXITCODE -ne 0) { fDie "portable pack failed (exit $LASTEXITCODE)" }
	if ($NoSign) { fNote "signing skipped (-NoSign)" }
	else { fSignFile -Path $PortableExe }
}

## Stage 0: remote sync, as fRemoteSync in the Linux gate does. Make sure the local
## branch can be safely refreshed before spending the build, so what publish pushes
## is what got built and tested. Behind-only fast-forwards inside a stash, diverged
## aborts now, and offline warns.
function fRemoteSync {
	& git rev-parse --abbrev-ref '@{u}' 2>$null | Out-Null
	if ($LASTEXITCODE -ne 0) {
		$branch = (& git rev-parse --abbrev-ref HEAD).Trim()
		fNote "no upstream for ${branch}; nothing to sync"
		return
	}
	& $script:GitExe @script:GitPre fetch --quiet 2>$null
	if ($LASTEXITCODE -ne 0) { fWarn "git fetch failed (offline?); continuing with the local tree"; return }
	$ahead  = [int](& git rev-list --count '@{u}..HEAD')
	$behind = [int](& git rev-list --count 'HEAD..@{u}')
	if ($behind -eq 0) {
		if ($ahead) { fEcho "OK: up to date with upstream ($ahead ahead)" }
		else        { fEcho "OK: up to date with upstream" }
		return
	}
	if ($ahead -gt 0) { fDie "diverged from upstream ($ahead ahead, $behind behind) - reconcile first, or rerun with -NoSync" }
	& git diff --quiet;          $dirtyTracked = ($LASTEXITCODE -ne 0)
	& git diff --cached --quiet; $dirtyStaged  = ($LASTEXITCODE -ne 0)
	$untracked = (& git ls-files --others --exclude-standard)
	$didStash = $false
	if ($dirtyTracked -or $dirtyStaged -or $untracked) {
		$before = @(& git stash list).Count
		fEcho_Clean "git stash push --include-untracked ..."
		fRun "git stash" "git" @("stash", "push", "--include-untracked", "-m", "auto-stash")
		$after = @(& git stash list).Count
		$didStash = ($after -gt $before)
	}
	fEcho_Clean "git pull --ff-only ..."
	fRun "git pull" $script:GitExe ($script:GitPre + @("pull", "--ff-only"))
	if ($didStash) {
		fEcho_Clean "git stash pop ..."
		## A conflicting pop leaves the stash in place and the tree half-merged.
		## Abort saying where the work is: a rerun with sync off would otherwise
		## build and commit a tree missing it, conflict markers and all.
		& git stash pop
		if ($LASTEXITCODE -ne 0) {
			fEcho_Clean
			fEcho "Your changes are still in the stash (git stash list)."
			fEcho "Resolve the conflicts, then: git stash drop"
			fEcho "Or start over:               git checkout -- . ; git stash pop"
			fDie "stash pop conflicted after the pull"
		}
	}
	fEcho "OK: fast-forwarded $behind commit(s) from upstream"
}

## The unattended commit message comes from the one helper the Linux side uses,
## through MSYS2's bash, so both platforms word it alike. "Updated" without it.
function fAutoMessage {
	if (-not (Test-Path -LiteralPath $MsysBash)) { return "Updated" }
	$suggest = & $MsysBash -lc "cd '$(fToMsysPath $Root)' && bash cicd/utility/git-auto-msg.bash --suggest" 2>$null
	if ($LASTEXITCODE -eq 0 -and $suggest) { return ([string]($suggest | Select-Object -Last 1)).Trim() }
	return "Updated"
}

## Git that talks to the remote goes through gitsby where it's installed, so the
## fetch, pull, and push use the key and account this repo belongs to.
$script:GitExe = "git"
$script:GitPre = @()
if (Get-Command gitsby -ErrorAction SilentlyContinue) { $script:GitExe = "gitsby"; $script:GitPre = @("raw", "git") }

## Run a native command from the repo root, and abort on a non-zero exit.
function fRun {
	param([Parameter(Mandatory)][string]$What, [Parameter(Mandatory)][string]$File, [string[]]$CmdArgs = @())
	& $File @CmdArgs
	if ($LASTEXITCODE -ne 0) { fDie "$What failed (exit $LASTEXITCODE): $File $($CmdArgs -join ' ')" }
}

## Publish: the host-side half of the Linux backup and publish, without the rar
## version archive, which only the Linux n8git_backup-and-publish makes. stash if
## dirty -> pull --ff-only if there's an upstream -> pop -> add -> commit -> push.
## $Msg empty means "let git open its editor".
function fPublish {
	param([Parameter(Mandatory)][AllowEmptyString()][string]$Msg)
	$branch = (& git rev-parse --abbrev-ref HEAD).Trim()
	fNote "branch: $branch"

	& git diff --quiet;          $dirtyTracked = ($LASTEXITCODE -ne 0)
	& git diff --cached --quiet; $dirtyStaged  = ($LASTEXITCODE -ne 0)
	$untracked = (& git ls-files --others --exclude-standard)
	$didStash = $false
	if ($dirtyTracked -or $dirtyStaged -or $untracked) {
		$before = @(& git stash list).Count
		fEcho_Clean "git stash push --include-untracked ..."
		fRun "git stash" "git" @("stash", "push", "--include-untracked", "-m", "auto-stash")
		$after = @(& git stash list).Count
		$didStash = ($after -gt $before)
	}

	& git rev-parse --abbrev-ref '@{u}' 2>$null | Out-Null
	$hasUpstream = ($LASTEXITCODE -eq 0)
	if ($hasUpstream) {
		## ff-only, like fRemoteSync and the Linux publisher: a diverged branch
		## should stop here, not get a fabricated merge pushed to it.
		fEcho_Clean "git pull --ff-only ..."
		fRun "git pull" $script:GitExe ($script:GitPre + @("pull", "--ff-only"))
	}
	if ($didStash) {
		fEcho_Clean "git stash pop ..."
		## A conflicting pop leaves the stash in place and the tree half-merged.
		## Abort saying where the work is: a rerun with sync off would otherwise
		## build and commit a tree missing it, conflict markers and all.
		& git stash pop
		if ($LASTEXITCODE -ne 0) {
			fEcho_Clean
			fEcho "Your changes are still in the stash (git stash list)."
			fEcho "Resolve the conflicts, then: git stash drop"
			fEcho "Or start over:               git checkout -- . ; git stash pop"
			fDie "stash pop conflicted after the pull"
		}
	}

	fEcho_Clean "git add --all ..."
	fRun "git add" "git" @("add", "--all")

	& git diff --cached --quiet; $hasStaged = ($LASTEXITCODE -ne 0)
	if ($hasStaged) {
		if ($Msg) {
			fRun "git commit" "git" @("commit", "-m", $Msg)
			fEcho "OK: committed (`"$Msg`")"
		} else {
			& git commit
			if ($LASTEXITCODE -ne 0) { fDie "git commit failed or was aborted (empty message?)" }
			fEcho "OK: committed (via editor)"
		}
	} else {
		fNote "nothing to commit"
	}

	if (-not $hasUpstream) {
		fEcho_Clean "git push -u origin HEAD ..."
		fRun "git push" $script:GitExe ($script:GitPre + @("push", "-u", "origin", "HEAD"))
		fEcho "OK: pushed $branch (upstream set)"
	} else {
		$ahead = (& git log '@{u}..' --oneline)
		if ($ahead) {
			fEcho_Clean "git push origin ..."
			fRun "git push" $script:GitExe ($script:GitPre + @("push", "origin"))
			fEcho "OK: pushed $branch"
		} else {
			fNote "up to date with upstream; nothing to push"
		}
	}
}


## What each step runs, for -List: the bodies of the functions it calls, read
## from this file as written, less comments. So the list follows the code
## that runs, and a copy with those functions stubbed still lists them.
$script:StepFuncs = @{
	'Remote sync'    = @('fRemoteSync')
	'Lints'          = @('fLint')
	'Build (debug)'  = @('fBuild')
	'Tests'          = @('fTests')
	'Smoke checks'   = @('fSmoke', 'fGuiSmoke')
	'Runtime bundle' = @('fStage', 'fSmoke')
	'Packages'       = @('fPack', 'fSignFile')
	'Dogfood'        = @('fDogfood', 'fRetireOldDogfood')
	'Publish'        = @('fPublish')
}
$script:StepAst = $null
function fStep_Cmd {
	param([Parameter(Mandatory)][string]$Name, [string[]]$Names = @())
	## Only the named tests, the way fTests passes them to meson.
	if ($Name -eq 'Tests' -and $Names.Count) { return "meson test$(($Names | ForEach-Object { " '$_'" }) -join '')" }
	## Parsed once for all the steps.
	if (-not $script:StepAst) {
		$tokens = $null; $errs = $null
		$script:StepAst = [Management.Automation.Language.Parser]::ParseFile($PSCommandPath, [ref]$tokens, [ref]$errs)
	}
	$ast = $script:StepAst
	$text = foreach ($fn in $script:StepFuncs[$Name]) {
		$def = $ast.Find({ param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -eq $fn }, $true)
		if ($def) { $def.Body.Extent.Text }
	}
	return (@(($text -join "`n") -split "`n" | Where-Object { $_ -notmatch '^\s*#' }) -join ' ')
}

## Python 3, for test-id.py: one on PATH that isn't the Store's stub, then a
## python.org install, then MSYS2's.
function fPython {
	$found = Get-Command python3, python -CommandType Application -ErrorAction SilentlyContinue |
		Where-Object { $_.Source -notmatch '[\\/]WindowsApps[\\/]' } | Select-Object -First 1
	if ($found) { return $found.Source }
	$found = Get-ChildItem -Path 'C:\Python3*\python.exe' -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
	if ($found) { return $found.FullName }
	foreach ($p in (Join-Path $MsysRoot 'usr\bin\python3.exe'), (Join-Path $MingwBin 'python3.exe')) {
		if (Test-Path -LiteralPath $p) { return $p }
	}
	return $null
}

## -List: the plan, and each step with the test IDs it would run, as
## cicd.bash --list prints them. Nothing has run by here: no run folder,
## sweep, CPU or toolchain probe, or log.
function fList {
	param([string[]]$Names = @())
	fSection "$AppName -List$(if ($RunMode) { " $RunMode" })$(if ($Area.Count) { " $($Area -join ' ')" })"
	fPlan_Show
	fEcho_Clean
	if ($script:StepList.Count -eq 0) { return }
	$py = fPython
	if (-not $py) { fDie "-List needs Python 3, for cicd/utility/test-id.py" }
	$steps = @(foreach ($s in $script:StepList) { "$s`t$((fStep_Cmd -Name $s -Names $Names) -replace '[\t\r\n]', ' ')" })
	$savedUtf8 = $env:PYTHONUTF8
	try {
		$env:PYTHONUTF8 = '1'
		$steps | & $py (Join-Path $Root 'cicd/utility/test-id.py') --list
		$rc = $LASTEXITCODE
	} finally { $env:PYTHONUTF8 = $savedUtf8 }
	if ($rc -ne 0) { fDie "couldn't list the steps' test IDs" }
	$script:WasLastEchoBlank = $false
	fEcho_Clean
}


#------------------------------------------------------------------------------
# Entry point

function fMain {
	Set-Location -LiteralPath $Root
	$stamp = [DateTime]::Now.ToString('yyyyMMdd-HHmmss', [Globalization.CultureInfo]::InvariantCulture)
	## -List runs nothing, so the plan takes the toolchain as there.
	$toolMiss = $null
	if (-not $List) {
		## The last finally block removes it, whatever the outcome.
		try { $script:RunTempDir = New-RunTemp -Project $ExeName -Stamp $stamp }
		catch { fDie "couldn't make a run folder: $($_.Exception.Message)" }
		Remove-StaleRunTemp -Project $ExeName -Keep $script:RunTempDir
		fJobs
		$toolMiss = fToolchainMissing
	}

	## Named tests only, against the build already there.
	if ($TestList) {
		$names = @(Get-Content -LiteralPath $TestList -Encoding utf8 | ForEach-Object { $_.Trim() } | Where-Object { $_ })
		if ($names.Count -eq 0) { fDie "no test names in $TestList" }
		fPlan $true 'Tests' ''
		if ($List) { fList -Names $names; return }
		if (-not (Test-Path -LiteralPath (Join-Path $BuildDir 'build.ninja'))) { fDie "no build to test in $BuildDir" }
		fSection "$AppName tests: $($names.Count) named"
		fPlan_Show
		fStep 'Tests'
		fTests -Names $names
		fStep_Close 'PASS'
		fEcho_Clean
		return
	}

	## -BacklogRunQuick: lint + build + tests + smoke, or the areas named,
	## then exit. Nothing is staged or published.
	if ($RunMode -eq '-BacklogRunQuick') {
		if ($toolMiss -and $BuildStrict) { fDie "gate: $toolMiss" }
		$why = if ($toolMiss) { 'toolchain missing' } else { '' }
		if ($Area -contains 'format') { fPlan $false 'Format check' 'none on Windows; it runs on Linux' }
		$lintWhy = if ($NoFmt) { '-NoFmt' } elseif (fAreaOff 'lint') { 'area not named' } else { $why }
		$buildWhy = if (fAreaOff 'tests') { 'area not named' } else { $why }
		$testWhy = if ($buildWhy) { $buildWhy } elseif ($NoTests) { '-NoTests' } else { '' }
		fPlan (-not $lintWhy) 'Lints' $lintWhy
		fPlan (-not $buildWhy) 'Build (debug)' $buildWhy
		fPlan (-not $testWhy) 'Tests'        $testWhy
		fPlan (-not $testWhy) 'Smoke checks' $testWhy
		if ($List) { fList; return }
		fSection "$AppName gate"
		fPlan_Show
		if ($toolMiss) {
			fWarn "toolchain missing: $toolMiss"
			fSection "$AppName gate: SKIPPED"
			fEcho_Clean
			return
		}
		if (-not $lintWhy) { fStep 'Lints'; fLint }
		if (-not $buildWhy) {
			fStep 'Build (debug)'
			fBuild
			if (-not $testWhy) {
				fStep 'Tests'
				fTests
				fStep 'Smoke checks'
				fSmoke -Exe (fPrepInPlaceSmoke) -RuntimeBin $MingwBin
				fGuiSmoke -Exe (fPrepInPlaceSmoke) -RuntimeBin $MingwBin
			}
		}
		fStep_Close 'PASS'
		fSection "$AppName gate: PASSED."
		fEcho_Clean
		return
	}

	## Resolve the publish commit message: -Message wins, then the same helper the
	## Linux side asks when unattended; interactive runs capture it at the preflight prompt below.
	$publishMsg = ""
	if     ($ChecksOnly)                   { }
	elseif ($Message)                      { $publishMsg = $Message }
	elseif ($Unattended -and -not $List)   { $publishMsg = fAutoMessage }

	## The steps this run takes, in order, and the ones turned off with why. A
	## missing toolchain turns off everything that needs it, so sync and publish
	## still run, unless -BuildStrict makes the build step fail on it. A run of
	## checks only changes nothing, so sync, dogfood, and publish are off.
	$syncWhy  = if ($ChecksOnly) { $RunMode } elseif ($NoSync) { '-NoSync' } else { '' }
	$lintWhy  = if ($NoFmt) { '-NoFmt' } elseif ($toolMiss) { 'toolchain missing' } else { '' }
	$buildWhy = if ($NoBuild) { '-NoBuild' } elseif ($toolMiss -and -not $BuildStrict) { 'toolchain missing' } else { '' }
	$testWhy  = if ($buildWhy) { $buildWhy } elseif ($NoTests) { '-NoTests' } else { '' }
	$packWhy  = if ($NoPack) { '-NoPack' } elseif ($buildWhy) { $buildWhy } elseif (-not (fEvbFound)) { 'Enigma Virtual Box not installed' } else { '' }
	$dogWhy   = if ($ChecksOnly) { $RunMode } elseif ($NoDogfood) { '-NoDogfood' } elseif ($packWhy) { "no pack: $packWhy" } else { '' }
	$pubWhy   = if ($ChecksOnly) { $RunMode } elseif ($NoPublish) { '-NoPublish' } else { '' }
	fPlan (-not $syncWhy)   'Remote sync'    $syncWhy
	fPlan (-not $lintWhy)   'Lints'          $lintWhy
	fPlan (-not $buildWhy)  'Build (debug)'  $buildWhy
	fPlan (-not $testWhy)   'Tests'          $testWhy
	fPlan (-not $testWhy)   'Smoke checks'   $testWhy
	fPlan (-not $buildWhy)  'Runtime bundle' $buildWhy
	fPlan (-not $packWhy)   'Packages'       $packWhy
	fPlan (-not $dogWhy)    'Dogfood'        $dogWhy
	fPlan (-not $pubWhy)    'Publish'        $pubWhy
	if ($List) { fList; return }

	## Preflight summary.
	fEcho_Clean
	fEcho_Clean "$AppName Windows CI/CD (native MSYS2/mingw64)$(if ($RunMode) { ", $RunMode" })"
	fEcho_Clean
	fEcho_Clean "Repo root ...: $Root"
	fEcho_Clean "Version .....: $(fVersion)  (source/meson.build)"
	fEcho_Clean "Toolchain ...: $(if ($toolMiss) { "MISSING - $toolMiss" } else { "mingw64 GTK toolchain OK" })"
	fEcho_Clean "Build jobs ..: $(if ($script:JobsPin) { "$($script:Jobs) (pinned)" } else { "half of $($script:JobsCpus) cpus, a quarter on a busy box or for a hard step; $($script:Jobs) now" })"
	fEcho_Clean "Priority ....: $([string](Get-Process -Id $PID).PriorityClass), which the tools it starts inherit"
	fEcho_Clean "Signing .....: $(if ($NoSign) { '(skipped)' } elseif (fSignConfigured) { 'Authenticode (configured)' } else { '(none configured)' })"
	if (-not $dogWhy) { fEcho_Clean "Dogfood .....: $DogfoodExe" }
	if (-not $pubWhy) {
		if ($publishMsg) { fEcho_Clean "Publish .....: commit + push current branch (hands-off: `"$publishMsg`")" }
		else             { fEcho_Clean "Publish .....: commit + push current branch (will prompt; blank = editor)" }
	}
	fPlan_Show
	fEcho_Clean
	fEcho_Clean "Fail-fast: any error aborts before the next step."
	fEcho_Clean

	## Capture the commit message up front so the run finishes unattended. Ctrl+C
	## here aborts on the common (publish) path.
	## No tty means Read-Host returns immediately at EOF and the run would sail
	## on to a git commit with no editor and nothing to type into it.
	if (-not $Unattended -and -not $pubWhy -and -not $publishMsg) {
		if ([Console]::IsInputRedirected) {
			throw "Publish needs a commit message: pass -Message, or -Yes, or run interactively."
		}
		$m = Read-Host "Publish commit message (blank = editor; Ctrl+C aborts)"
		$script:WasLastEchoBlank = $false
		if ($m) { $publishMsg = $m }
	}

	## Start the transcript once past the preflight. A run without one is worth
	## saying out loud, since the log is where a failure gets read afterwards.
	New-Item -ItemType Directory -Path $LogDir -Force | Out-Null
	## Same GFS rotation as the Linux logs, done before this run's file is open,
	## since Windows can't rename a file in use.
	if (Test-Path -LiteralPath $MsysBash) {
		fMingw -Quiet "source cicd/utility/include/gfs-rotate.bash && gfs_rotate cicd/artifacts/lint-win run log"
		if ($script:MingwRc -ne 0) { fWarn "log rotation failed (exit $($script:MingwRc)); old logs kept" }
	}
	try {
		Start-Transcript -LiteralPath (Join-Path $LogDir "run_$stamp.log") | Out-Null
		$script:Transcribing = $true
	} catch {
		fWarn "no transcript for this run: $($_.Exception.Message)"
	}

	if (-not $syncWhy) { fStep 'Remote sync'; fRemoteSync }

	## Check-only; the shared helper warn-skips without cppcheck.
	if (-not $lintWhy) { fStep 'Lints'; fLint }

	if (-not $buildWhy) {
		fStep 'Build (debug)'
		if ($toolMiss) { fDie "build: $toolMiss" }
		fBuild
		if (-not $testWhy) {
			fStep 'Tests'
			fTests
			fStep 'Smoke checks'
			fSmoke -Exe (fPrepInPlaceSmoke) -RuntimeBin $MingwBin
			fGuiSmoke -Exe (fPrepInPlaceSmoke) -RuntimeBin $MingwBin
		}
		fStep 'Runtime bundle'
		fStage
	}

	## The portable single-exe (Enigma Virtual Box), then sign it (no-op unless
	## a cert is configured).
	if (-not $packWhy) { fStep 'Packages'; fPack }

	## The packed single exe into the synced app dir, so it needs the packer's output.
	if (-not $dogWhy) { fStep 'Dogfood'; fDogfood }

	if (-not $pubWhy) { fStep 'Publish'; fPublish -Msg $publishMsg }

	fStep_Close 'PASS'
	fSection "$AppName Windows CI/CD: done."
	fEcho_Clean
}

## A step still open here was stopped by fDie, a throw or Ctrl+C.
try {
	fMain
} finally {
	if ($script:StepOpen) { fStep_Close 'FAIL'; fEcho_Clean }
	if ($script:RunTempDir -and [IO.Directory]::Exists($script:RunTempDir)) {
		if ($KeepTemp) { fEcho "kept the run folder: $($script:RunTempDir)"; fEcho_Clean }
		elseif (-not (Remove-SafeTree -LiteralPath $script:RunTempDir)) { fWarn "could not remove the run folder $($script:RunTempDir)"; fEcho_Clean }
	}
	if ($script:Transcribing) { Stop-Transcript | Out-Null }
	if ($script:OutEncodingSaved) { try { [Console]::OutputEncoding = $script:OutEncodingSaved } catch { $null = $_ } }
}


##	History:
##		- 2026-11-06: Takes cicd.bash's flags, in PowerShell's form: -BacklogRunQuick
##		  with its areas, -BacklogRunFull, -MergeGate, -List, and the ones that
##		  change nothing here. -Gate and -Ci are other names. Piped output is
##		  UTF-8, so the step rule is bullets, not bell characters.
##		- 2026-11-04: -NoTests builds without the tests and smoke checks.
##		- 2026-11-03: A run folder of its own, removed at the end; -KeepTemp
##		  keeps it, and stale ones are swept.
##		- 2026-10-31: -TestList runs only the meson tests it names, against the
##		  build already there.
##		- 2026-10-28: BelowNormal priority, which the tools it starts inherit, and
##		  job counts from one place, a quarter when CPU use is over 50%. Each step
##		  opens and closes with a timestamped "Step N of M" line under a 79-dot
##		  rule, and the plan lists the steps turned off.
##		- 2026-10-22: The test wrapper names MSYS2's bash by path, not WSL's.
##		- 2026-10-19: Each test runs with a HOME and temp dir of its own, behind
##		  the test library's delete fence.
##		- 2026-09-26: Stage 3 and the gate also run the installer's in-use check and
##		  a GUI launch smoke of the built exe.
##		- 2026-09-15: The gate runs the meson suite too, between build and smoke.
##		- 2026-09-15: Stage 3 runs the meson suite ahead of the --version smoke.
##		- 2026-08-04: Optional Authenticode signing of the packed exe (stage 5, after
##		  pack), configured entirely by env (NEMO_SIGN_*); no-op/warn when unconfigured
##		  or signtool is absent, so unsigned dev builds still go out. -NoSign to skip.
##		- 2026-08-04: Dogfood is now the single packed exe, dropped as one file in the
##		  by-self win64 folder (its own stage 6, after pack); the old robocopy of the
##		  app\+mingw64\ bundle into a nemo-anywhere\ subfolder is gone.
##		- 2026-08-02: Stage 1 wired: check-only cppcheck lint over the changed C
##		  files (cicd/utility/lint-c.bash); the gate runs it too (now 3 steps).
##		- 2026-07-30: Created. Windows-NATIVE companion to cicd.bash: MSYS2/mingw64
##		  meson+ninja build, native --version smoke, self-contained runtime bundle
##		  staged (cicd/win/stage-native.bash) and dogfooded to the synced folder,
##		  native git sync + publish (rar step dropped). No container/wine. Profiler,
##		  Linux packages, and the rar archive don't apply here; NSIS packaging is a
##		  later stage.
