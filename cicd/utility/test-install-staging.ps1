#!/usr/bin/env pwsh

##	Purpose:
##		- Check that an install.ps1 install that fails after its staging folder
##		  exists leaves nothing beside the install folder, and the old install
##		  where it was. It can fail 3 ways: the copy into staging fails partway,
##		  the old folder can't be moved aside, or the final rename fails.
##		- On Windows the copy fails on a source file held open, and the old
##		  folder on a file held open inside it, which must not split the old
##		  install in 2. The final rename, and on unix the move aside and the
##		  rename, are refused by a stand-in for the call. On unix the copy
##		  fails on a source file nobody can read.
##		- install.ps1's own functions are lifted out through the parser and its
##		  main body run on an archive made here, as a user install with the
##		  profile and temp folders pointed into a scratch folder. The system
##		  target is never run. Besides the stand-ins and the unix launcher, only
##		  the registry PATH read and write are swapped for a variable.
##		- Also an install into a prefix that's a link, which goes where it points
##		  and keeps the link. On Windows -Uninstall then empties that folder.
##		- Runs in cicd-win.ps1's test stage, and in the lint stage elsewhere.
##	Syntax:
##		pwsh -NoProfile -File cicd/utility/test-install-staging.ps1
##	Test ID: ddgch

##	Copyright (C) 2026 t00mietum
##	Licensed under the GNU General Public License, version 2 only.
##	SPDX-License-Identifier: GPL-2.0-only

[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidOverwritingBuiltInCmdlets', '',
	Justification = 'The copy has to fail partway, on a source file held open while Copy-Item runs.')]
param()

Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'include/run-temp.ps1')
$ErrorActionPreference = "Stop"
$ProgressPreference    = "SilentlyContinue"
$PSNativeCommandUseErrorActionPreference = $false
Write-Host "[ Test $((Select-String -LiteralPath $PSCommandPath -Pattern '^##\s+Test ID: (\S+)$').Matches[0].Groups[1].Value) $(Split-Path -Leaf $PSCommandPath) ]"

$onWindows = $IsWindows
if (-not $onWindows -and "$(& id -u)" -eq "0") {
	## root reads the unreadable file, so the copy wouldn't fail.
	Write-Host "[ install.ps1 staging check skipped: running as root ]"; exit 77
}

$installer = Join-Path $PSScriptRoot "../../install.ps1"
$tokens = $null
$parseErrors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($installer, [ref]$tokens, [ref]$parseErrors)
if ($parseErrors) { Write-Host "[ FAILED: install.ps1 doesn't parse: $($parseErrors[0].Message) ]"; exit 1 }

## Every function and the settings fMain reads, but not the entry block, which
## would run the installer with this script's arguments.
$settings = @("Repo", "InstallerVersion", "AppName", "ExeName", "state")
foreach ($stmt in $ast.EndBlock.Statements) {
	$isSetting = $stmt -is [System.Management.Automation.Language.AssignmentStatementAst] -and
		$stmt.Left -is [System.Management.Automation.Language.VariableExpressionAst] -and
		$settings -contains $stmt.Left.VariablePath.UserPath
	if ($isSetting -or $stmt -is [System.Management.Automation.Language.FunctionDefinitionAst]) {
		. ([scriptblock]::Create($stmt.Extent.Text))
	}
}
if (-not (Get-Command fMain -CommandType Function -ErrorAction SilentlyContinue)) {
	Write-Host "[ FAILED: install.ps1 has no function fMain ]"; exit 1
}

$script:fakePath = ""
function fPathRead {
	param([string]$Scope)
	$null = $Scope
	return $script:fakePath
}
function fPathWrite {
	param([string]$Scope, [string]$Value)
	$null = $Scope
	$script:fakePath = $Value
}

## $HOME can't be redirected, and the unix symlink goes under it. Every case stops before then; this makes sure of it.
function fInstallLauncher { fFail "the install went on past the swap" }
## What sits at the real ~/.local/bin/nemo-anywhere, such as a dogfood link, would stop -Yes before the swap, and the symlink is never reached here.
function fSymlinkOther { return "" }

$script:Release   = "stable"
$script:Target    = "user"
$script:NoVerify  = $false
$script:Uninstall = $false
$script:Yes       = $true
$script:case      = ""

## Stand-ins that fail one step on purpose and pass every other call through.
function Copy-Item {
	[CmdletBinding()]
	param([string]$LiteralPath, [string]$Destination, [switch]$Recurse, [switch]$Force)
	$held = $null
	if ($script:case -eq "copy" -and $Destination -like "*.new.*") {
		$held = [System.IO.File]::Open((Join-Path $LiteralPath "share\icons\icon.txt"), "Open", "Read", "None")
	}
	try {
		Microsoft.PowerShell.Management\Copy-Item @PSBoundParameters
	} finally {
		if ($held) { $held.Dispose() }
	}
}
$realRename = ${function:fRenameFolder}
function fRenameFolder {
	param([string]$From, [string]$To)
	if ($script:case -eq "swap" -and $From -like "*.new.*") { throw "rename refused" }
	& $realRename -From $From -To $To
}
$realSh = ${function:fSh}
function fSh {
	param([Parameter(Mandatory)][string[]]$Argv, [switch]$Soft)
	if ($Argv[0] -eq "cp" -and $Argv[-1] -like "*-install.*" -and $script:case -eq "copy") {
		& chmod 000 (Join-Path $Argv[-2] "share/icons/icon.txt")
	}
	if ($Argv[0] -eq "mv" -and $Argv[-1] -like "*.old.*" -and $script:case -eq "aside") { fFail "$($Argv -join ' ') refused" }
	if ($Argv[0] -eq "mv" -and $Argv[1] -like "*-install.*" -and $script:case -eq "swap") { fFail "$($Argv -join ' ') refused" }
	& $realSh -Argv $Argv -Soft:$Soft
}

$failures = 0
function fProblem {
	param([string]$Msg)
	Write-Host "[ FAILED: $Msg ]"
	$script:failures++
}

$root    = Join-Path ([System.IO.Path]::GetTempPath()) "test_install-staging_$(Get-Date -Format 'yyyyMMdd-HHmmssff')"
$temp    = Join-Path $root "temp"
$exeRel  = if ($onWindows) { "nemo-anywhere.exe" } else { "bin/nemo-anywhere" }
$pack    = Join-Path $root "pack/nemo-anywhere-0.0.0-$(if ($onWindows) { 'windows' } else { 'linux' })-x86_64"
New-Item -ItemType Directory -Path $temp, (Join-Path $pack "share/icons"), (Split-Path -Parent (Join-Path $pack $exeRel)) -Force | Out-Null
Set-Content -LiteralPath (Join-Path $pack $exeRel) -Value "new"
Set-Content -LiteralPath (Join-Path $pack "share/icons/icon.txt") -Value "icon"
if ($onWindows) {
	$archive = "${pack}.zip"
	Compress-Archive -LiteralPath $pack -DestinationPath $archive
	$parent = Join-Path $root "local/Programs"
	$prefix = Join-Path $parent "Nemo Anywhere"
} else {
	$archive = "${pack}.tar.gz"
	& tar -czf $archive -C (Split-Path -Parent $pack) (Split-Path -Leaf $pack)
	if ($LASTEXITCODE -ne 0) { Write-Host "[ FAILED: couldn't make the test archive ]"; exit 1 }
	$parent = Join-Path $root "data"
	$prefix = Join-Path $parent "nemo-anywhere"
}
$script:From = $archive

$saved = @{}
foreach ($name in @("LOCALAPPDATA", "APPDATA", "TEMP", "TMP", "TMPDIR", "XDG_DATA_HOME")) {
	$saved[$name] = [Environment]::GetEnvironmentVariable($name)
}
try {
	$env:LOCALAPPDATA  = Join-Path $root "local"
	$env:APPDATA       = Join-Path $root "roaming"
	$env:TEMP          = $temp
	$env:TMP           = $temp
	$env:TMPDIR        = $temp
	$env:XDG_DATA_HOME = $parent

	foreach ($way in @("copy", "aside", "swap")) {
		## A fresh old install each time, and nothing else beside it.
		if (-not (Remove-SafeTree -LiteralPath $parent)) { throw "couldn't clear $parent" }
		$oldExe  = Join-Path $prefix $exeRel
		$oldIcon = Join-Path $prefix "share/icons/icon.txt"
		New-Item -ItemType Directory -Path (Split-Path -Parent $oldExe), (Split-Path -Parent $oldIcon) -Force | Out-Null
		Set-Content -LiteralPath $oldExe -Value "old"
		Set-Content -LiteralPath $oldIcon -Value "old"

		$script:case = $way
		$held = $null
		if ($way -eq "aside" -and $onWindows) {
			## A file below the exe, so a move file by file would take the exe first.
			$held = [System.IO.File]::Open($oldIcon, "Open", "Read", "ReadWrite")
		}
		$failedWith = ""
		try {
			fMain 6>$null
		} catch {
			$failedWith = fInnerMessage $_
			if (-not $failedWith -or $failedWith -eq "installer-abort") { $failedWith = "failed" }
		} finally {
			if ($held) { $held.Dispose() }
			$script:case = ""
			if ($state.work) {
				if (-not $onWindows) { & chmod -R u+rwX $state.work 2>$null }
				Remove-SafeTree -LiteralPath $state.work | Out-Null
				$state.work = $null
			}
		}

		if (-not $failedWith) { fProblem "${way}: the install didn't fail"; continue }
		$left = @(Get-ChildItem -LiteralPath $parent -Force | Where-Object { $_.Name -ne (Split-Path -Leaf $prefix) })
		foreach ($item in $left) { fProblem "${way}: left behind beside the install: $($item.Name)" }
		$kept = $true
		foreach ($file in @($oldExe, $oldIcon)) {
			$now = if (Test-Path -LiteralPath $file) { (Get-Content -LiteralPath $file -Raw).Trim() } else { "missing" }
			if ($now -ne "old") { fProblem "${way}: the old install was not kept whole ($(Split-Path -Leaf $file) reads: ${now})"; $kept = $false }
		}
		if ($left.Count -eq 0 -and $kept) { Write-Host "  ${way}: failed as it should ($failedWith), nothing left behind" }
	}

	## A prefix that's a link, as when the folder was moved to another disk and
	## linked back: the swap is done where it points, and the link stays. On
	## Windows, where the install runs to the end, -Uninstall then empties that
	## folder and leaves it and the link.
	if (-not (Remove-SafeTree -LiteralPath $parent)) { throw "couldn't clear $parent" }
	$real = Join-Path $root "disk2/$(Split-Path -Leaf $prefix)"
	New-Item -ItemType Directory -Path $parent, (Join-Path $real "share") -Force | Out-Null
	Set-Content -LiteralPath (Join-Path $real "share/old.txt") -Value "old"
	New-Item -ItemType $(if ($onWindows) { "Junction" } else { "SymbolicLink" }) -Path $prefix -Target $real | Out-Null
	$linkedOk = $true
	foreach ($pass in @("install") + @(if ($onWindows) { "uninstall" })) {
		$script:Uninstall = $pass -eq "uninstall"
		try { fMain 6>$null } catch { $null = $_ } finally {
			$script:Uninstall = $false
			if ($state.work) { Remove-SafeTree -LiteralPath $state.work | Out-Null; $state.work = $null }
		}
		$link = Get-Item -LiteralPath $prefix -Force -ErrorAction SilentlyContinue
		if (-not $link -or -not ($link.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) { fProblem "linked ${pass}: the prefix isn't a link any more"; $linkedOk = $false }
		$inReal = @(Get-ChildItem -LiteralPath $real -Force -Recurse -File -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
		if ($pass -eq "install" -and ($inReal -contains "old.txt" -or -not (Test-Path -LiteralPath (Join-Path $real $exeRel)))) { fProblem "linked install: the new install isn't where the link points ($($inReal -join ', '))"; $linkedOk = $false }
		if ($pass -eq "uninstall" -and (-not (Test-Path -LiteralPath $real) -or $inReal.Count)) { fProblem "linked uninstall: didn't empty where the link points, or removed it ($($inReal -join ', '))"; $linkedOk = $false }
		foreach ($item in @(Get-ChildItem -LiteralPath (Split-Path -Parent $real), $parent -Force | Where-Object { $_.Name -ne (Split-Path -Leaf $prefix) })) { fProblem "linked ${pass}: left behind: $($item.Name)"; $linkedOk = $false }
	}
	if ($linkedOk) { Write-Host "  linked: installed where the link points, and the link kept" }
} finally {
	foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) }
	if (-not $onWindows) { & chmod -R u+rwX $root 2>$null }
	Remove-SafeTree -LiteralPath $root | Out-Null
}

if ($failures) {
	Write-Host "[ FAILED: install.ps1 staging check, ${failures} problem(s) ]"
	exit 1
}
Write-Host "[ OK: install.ps1 staging check ]"
exit 0
