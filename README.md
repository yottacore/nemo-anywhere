<!-- markdownlint-disable MD007 -- Unordered list indentation -->
<!-- markdownlint-disable MD010 -- No hard tabs -->
<!-- markdownlint-disable MD033 -- No inline html -->
<!-- markdownlint-disable MD055 -- Table pipe style [Expected: leading_and_trailing; Actual: leading_only; Missing trailing pipe] -->
<!-- markdownlint-disable MD041 -- First line in a file should be a top-level heading -->
<div align="center">

[![Release](https://img.shields.io/github/v/release/yottacore/nemo-anywhere?include_prereleases&label=release)](https://github.com/yottacore/nemo-anywhere/releases)
![Made with](https://img.shields.io/badge/Made%20with-C-1f425f.svg)
![License: GPL v2](https://img.shields.io/badge/License-GPLv2-blue.svg)

</div>
<!--
[![!#/bin/bash](https://img.shields.io/badge/-%23!%2Fbin%2Fbash-1f425f.svg?logo=gnu-bash)](https://www.gnu.org/software/bash/)
[![made-with-python](https://img.shields.io/badge/Made%20with-Python-1f425f.svg)](https://www.python.org/)
[![made-with-rust](https://img.shields.io/badge/Made%20with-Rust-1f425f.svg)](https://www.rust-lang.org/)
![Go](https://img.shields.io/badge/Go-00ADD8?logo=go&logoColor=white)
![Made with](https://img.shields.io/badge/Made%20with-C%2B%2B-brightgreen?style=plastic)
![License: GPL v2](https://img.shields.io/badge/License-GPLv2-blue.svg)
![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)
![Lifecycle: Alpha](https://img.shields.io/badge/Lifecycle-Alpha-orange)
![Lifecycle: Beta](https://img.shields.io/badge/Lifecycle-Beta-yellow)
![Lifecycle: RC](https://img.shields.io/badge/Lifecycle-RC-blue)
![Lifecycle: Stable](https://img.shields.io/badge/Lifecycle-Stable-brightgreen)
![Coverage](https://img.shields.io/badge/Coverage-75%25-yellow)
![Status: Passing](https://img.shields.io/badge/Status-Passing-brightgreen)
-->

<!-- TOC ignore:true -->
# nemo-anywhere

<table style="border: none; border-collapse: collapse;">
	<tr style="border: none; border-collapse: collapse;">
		<td style="border: none; border-collapse: collapse;"><img src="assets/logo.png" alt="Logo" width="160"/></td>
		<td style="border: none;">This is the legendary Nemo file manager, ported to Windows and FreeBSD, and to any Linux desktop without needing Cinnamon. It also has a lot of new features, most of them about getting everyday file work done with fewer surprises.</td>
	</tr>
</table>

<div align="center">

![Demo](assets/demo.gif)

<!-- [![Video](https://img.youtube.com/vi/VIDEO_ID/maxresdefault.jpg)](https://www.youtube.com/watch?v=VIDEO_ID) -->

[Download](https://github.com/yottacore/nemo-anywhere/releases) | [Install](#installation) | [What's new](changelog.md) | [Report a problem](https://github.com/yottacore/nemo-anywhere/issues)

</div>

<!-- TOC ignore:true -->
## Table of contents

<!-- TOC -->

- [Why](#why)
	- [Who it's for](#who-its-for)
- [What Nemo already does well](#what-nemo-already-does-well)
- [What this fork adds or improves](#what-this-fork-adds-or-improves)
	- [Runs anywhere](#runs-anywhere)
	- [On Windows](#on-windows)
	- [Safer moves and deletes](#safer-moves-and-deletes)
	- [Archives](#archives)
	- [Links and shortcuts](#links-and-shortcuts)
	- [Thumbnails](#thumbnails)
	- [Search](#search)
	- [Views and everyday use](#views-and-everyday-use)
	- [Settings](#settings)
- [Status](#status)
- [Icon themes](#icon-themes)
	- [Add your own theme](#add-your-own-theme)
- [Installation](#installation)
- [Contributing](#contributing)
- [Longer-term roadmap](#longer-term-roadmap)
- [Copyright and license](#copyright-and-license)

<!-- /TOC -->

## Why

Nemo is one of the best file managers around. It and its ancestors have decades of development and polish behind them. But it's tied closely to the Cinnamon desktop on Linux.

Nemo Anywhere removes the Cinnamon dependency, and the Linux one too, along with any heavy desktop integration. It doesn't replace the file manager or desktop you have now. It can run beside either of them, the original Nemo included, since the two don't conflict.

- **Linux**: It runs on any desktop, or none. It doesn't need any of the Cinnamon stack, but it runs fine on Cinnamon too. It never tries to draw the desktop or take it over from whatever does.

- **Windows**: It's a real native build rather than a compatibility layer.

- **FreeBSD**: It's a native build too, with a `.pkg` package.

There's one codebase for every platform.

Nemo Anywhere is opinionated. It manages files and folders and nothing else, but it builds in more of the file work you need, the same on every platform. So nothing depends on third-party programs, plugins, or extensions that exist on only one of them.

This is an independent, unofficial hard fork of [linuxmint/nemo](https://github.com/linuxmint/nemo), taken at the 6.6.4 release. It isn't affiliated with, endorsed by, or supported by Linux Mint, the Cinnamon team, or GNOME. Report issues here, never upstream. Provenance details are in [fork.md](fork.md).

### Who it's for

It's a good fit if you want the same file manager on Linux, Windows, and FreeBSD, or you like Nemo but don't run Cinnamon.

It probably isn't the right pick yet if you need any of these:

- A file manager that draws desktop icons. That part of Nemo was removed on purpose.

- A macOS build. There isn't one yet.

- A code-signed Windows exe. Windows may warn the first time it runs.

## What Nemo already does well

These are the features that make Nemo worth porting:

- Navigation is fast and no-nonsense. Back, forward, up, and refresh are there, with breadcrumbs or a path box, whichever you pick.

- File operations show real progress, so you can see what's happening and how far along it is.

- Merging folder contents is easy to follow, so nothing gets overwritten by accident.

- Open in terminal is built in.

- It has proper bookmarks.

- Copies are near instant and take almost no extra space, where the filesystem supports copy-on-write.

## What this fork adds or improves

### Runs anywhere

- Cinnamon isn't required, and neither is Linux.

- On Windows it's one executable. The whole runtime is packed inside it, so there's nothing to install and nothing to keep in sync. Copy it where you like and run it. Starting with the release after 1.0.0-beta2 there's an installer too, for a Start menu entry.

	- It's the same idea as an AppImage or a Flatpak, without the runtime or the sandbox.

	- On Linux it stays a small folder that uses the GTK3 your distro already has. That's what a Linux user expects, and it keeps the download small.

- Each new window is its own process, so if one crashes, the rest keep going. It's a setting, on by default. If Nemo Anywhere does crash, a crash report is written next to the settings file.

- Windows environment variables and backslashes work on Linux and BSD. Linux variables, `~`, and forward slashes work on Windows.

- Copy, paste, and drag work with the platform's own file manager, in both directions.

- Features that a platform can't do are hidden or grayed out.

### On Windows

- It stays out of Explorer on purpose, so an Explorer crash can't take Nemo Anywhere down with it. Nemo Anywhere still uses the Windows shell inside its own process, which gives it most of the native Windows features.

- The Windows Recycle Bin can be browsed, restored from, and emptied.

- Alt+Enter opens the same Properties sheet Explorer shows, with tabs from other programs included.

- `.lnk` shortcuts can be made, edited, and opened the way Explorer does it. Shortcuts, symlinks, and junctions each get their own overlay, so they're easy to tell apart. Hardlinks can be made too.

- Each fixed drive shows in the sidebar with a usage bar.

- Dot files and files with the hidden attribute each have their own switch, and Ctrl+H flips both.

- The right-click menu has "Open in Windows Terminal", "Open as Administrator", "Open with Explorer", and "Copy path" with either kind of slash.

- Light or dark follows the Windows setting. There are 4 icon sets drawn to match XP, 7, 10, and 11.

- It's per-monitor DPI aware, so it stays sharp on a scaled display.

- File associations are read from the registry and never written to it. "Set as default" saves its choice in the settings file.

- Searches can use the Windows Search index to go faster. That's off by default, since the index only knows the folders it was told to watch.

### Safer moves and deletes

- A drag that moves files says what it's about to do and asks first. A drag to the wrong folder is one of the easiest ways to lose track of a file in any graphical file manager. Copies go through without asking, unless you turn that on too.

- A large delete, or one that nobody clicked or typed, asks first even with confirmation turned off.

- Every trash and delete is logged with how many items, which folder, the first name, and what started it.

- Links are never followed on a delete or a move, so only the link itself goes. Copying a link asks whether to keep it as a link or copy what it points to.

- Only a window can trash, delete, or move files. Another program on the session bus can't, which the old Nemo desktop interface allowed.

### Archives

Archive handling is built in, so there's no separate archive program to install or switch to.

- Zip, tar, and 7z are created and extracted natively. Split volumes, 7z passwords, and full rar support turn on by themselves when the 7z or rar command-line programs are installed.

- Right-click Extract reads most archive types, with real progress and a question when a file already exists. Nothing in an archive can be written outside the folder it's extracted into.

- Compress can delete the originals afterward, which is off by default. It reads the finished archive back first and checks every file and size, and only then sends the originals to the trash.

### Links and shortcuts

- "Make link" asks what to make: a symlink, a hardlink, or a Windows shortcut. On Windows, folders also get a directory junction, which is usually the better choice there.

- A symlink can use a relative or an absolute path.

- Windows `.lnk` shortcuts can be read and made on Linux and BSD too, and they behave the same as on Windows. Only Nemo Anywhere opens them there, though.

	- A shortcut stores a relative path, an absolute path, and a portable one such as `%USERPROFILE%\Documents`, so it keeps working in cases where a symlink of either kind would break.

### Thumbnails

- A folder of pictures gets all its thumbnails made as soon as it opens, from the top down, so the disk reads in order and the whole folder finishes sooner.

- A renamed file never shows the wrong thumbnail, even when another file once had the same name and size.

- Photoshop files and most camera raw files get thumbnails. If ImageMagick is installed, so do HEIC, JPEG 2000, EXR, and a few dozen more formats.

- The thumbnail cache is cleaned up in the background now and then, rather than growing forever.

- A folder that's mostly pictures opens in Image thumbnail view, at a larger size, and other folders keep their normal view. That can be turned off.

### Search

- Search results can be grouped under the folder they came from. A flat list of 30 files all called `notes.txt` doesn't tell you much, but a row per folder with the matches under it tells you where to look. It's one toggle in the search bar, and the results are the same either way.

- Search results keep the columns you pick, the order you drag them into, and how they're sorted. They open in Detailed view, whatever view the folder is in, and switching views there leaves the folder's view alone.

- Content search reads Word, Excel, PowerPoint, OpenDocument, and EPUB files by itself. It doesn't need any helper scripts or an office suite.

- Escape leaves search and goes back to the folder, from the search box or from the results. In the results a selection is cleared first, so it takes a second Escape.

### Views and everyday use

- Detailed view sizes its columns by what's in them and the space there is, so they're no longer a mess. A scrollbar shows up before a column gets too narrow to read.

- There's a new Ext column for the extension, beside File type.

- There's a fourth view, Image thumbnail view, on Ctrl+4.

- Each selected item has a faint checkmark, so it's always clear what a command will act on. The selection model is a setting, with upstream Nemo's behavior as one of the choices.

- Places and the folder tree can both be open at once. The tree lists only folders, and a folder with nothing under it gets no expander.

- Going to a network address, such as `smb://`, `sftp://`, or a `\\server\share` path, shows "Connecting to server..." in the path bar until the server responds or the attempt times out. The window fades in and out so it's clear it's busy rather than frozen, and it doesn't take input meanwhile, so nothing typed is lost. Escape stops the attempt, and other windows stay usable.

- Tabs are as wide as their title. With full paths on, a path too long to fit is shortened a step at a time, and the folder's own name is always kept.

- Alternate rows can be shaded, which is off by default. Selection and hover still show through.

- A new folder's name can be a path, such as `photos/2026/june`, and every folder in it is made.

- F2 on several files at once opens a bulk renamer. The setting comes filled in with one that's installed, such as Thunar's or KRename on Linux, or ReNamer or Ant Renamer on Windows. Any program that takes a list of files will do.

- Dozens of smaller fixes and quality-of-life changes.

### Settings

- Settings are in one plain text file you can read and edit. There's no registry, no dconf, and no compiled schema. Editing the file by hand does the same thing as changing the setting in the dialog.

- A search field at the top of Settings finds a setting as you type, including by other names for it, such as "recycle bin".

- The menu shortcuts can be changed on the Keyboard tab.

- Every folder follows one set of view defaults, unless per-folder settings are turned on. Sorting can be remembered per folder on its own.

## Status

It's in beta, for tuning options and visual polish. The core is stable and ready for everyday use.

Before a release, the code goes through static analyzers, memory and leak checks under sanitizers, fuzzing, a full regression test suite, and checks that guard against losing files. There's a profiling run as well.

Every release comes with a sha256 checksums file. Starting with the release after 1.0.0-beta2, Linux release builds are reproducible, so a rebuild of a release's tag gives the same bytes.

Current limitations:

- Prereleases turn on "Paranoid mode for move, overwrite, trash, and delete" by default. It sends every such action through a confirmation that's hard to OK by accident, even when nobody started the action by hand. That's a release rule for every prerelease, rather than a sign of a known problem. It can be turned off in Settings.

- The Windows exe isn't code-signed yet, so Windows may warn the first time it runs.

- There's no macOS build yet.

Details are in these docs:

- The development backlog: [project/backlog.md](project/backlog.md).

- Design: [project/design.md](project/design.md).

- Code style: [project/style-guide_code.md](project/style-guide_code.md).

- UX style guide: [project/style-guide_ux.md](project/style-guide_ux.md).

## Icon themes

The Windows build comes with a couple dozen icon sets, light and dark, so there's nothing to download. Linux and BSD builds use the icon themes the desktop already has. Pick one in **Settings -> Appearance**. The Style picker moves the Icons picker to match, so a Windows 11 window frame doesn't come with macOS icons unless you ask for it.

![Icon themes](assets/icon-gallery.png)

Each set is shown twice, on a light background and a dark one, because half of them are drawn for a dark desktop. The 4 Windows sets for XP, 7, 10, and 11 are drawn for this project, since there's no cleanly licensed set for any of them. The rest are trimmed to the icons a file manager uses, which keeps each set to a few hundred kilobytes. Anything a set doesn't have falls back to Adwaita.

Provenance and license for every vendored set are in [vendor/README.md](vendor/README.md).

### Add your own theme

On Linux and BSD, Nemo Anywhere uses the widget and icon themes set for the desktop, as you'd expect.

On any platform, you can also drop an icon theme folder into the `icons` folder beside your settings file, and it shows up in the picker on the next launch. That's `~/.config/nemo-anywhere/icons/` on Linux and BSD, and `%APPDATA%\nemo-anywhere\icons\` on Windows. Widget themes work the same way, in `themes` beside it. Both folders are created empty on first run.

[filesystem/README.md](filesystem/README.md) covers the layout, the 3 optional `index.theme` keys that tell the picker what to call a theme and which modes it suits, and one-line fetch commands for Buuf. Buuf is a set worth having, but its NonCommercial license rules it out of anything distributed, so it can't be bundled.

## Installation

Downloads are on the [releases page](https://github.com/yottacore/nemo-anywhere/releases): a portable Windows exe, `.deb` and `.rpm` packages, and a plain Linux tarball. A Windows installer and a FreeBSD `.pkg` start with the release after 1.0.0-beta2.

Or install with one command. It downloads the right build, checks its checksum, says what it's about to do, and waits for a yes.

On Linux, BSD, or WSL:

~~~bash
bash <(curl -fsSL https://raw.githubusercontent.com/yottacore/nemo-anywhere/main/install.bash)
~~~

On Windows, in PowerShell:

~~~powershell
& ([scriptblock]::Create((irm 'https://raw.githubusercontent.com/yottacore/nemo-anywhere/main/install.ps1')))
~~~

[install.md](install.md) has the details for each package, the script options, where everything goes, and how to remove it. To build it and work on it, see [building.md](building.md).

## Contributing

Bug reports and ideas are welcome in [issues](https://github.com/yottacore/nemo-anywhere/issues). [contributing.md](contributing.md) says how to report a bug or send a change, and the [backlog](project/backlog.md) shows what's already planned.

## Longer-term roadmap

For the widest cross-platform reach, the app eventually needs to move off GTK. GTK 3 works and looks nice, but it's no longer actively developed, it ties the code to C, and it isn't as dependable on Windows and macOS as some other toolkits. That's what the sister project [Captain Nemo](https://github.com/t00mietum/captain-nemo) is for, once this project has had a few stable releases.

## Copyright and license

The [original Nemo](https://github.com/linuxmint/nemo) is the work of the Linux Mint project and [many contributors](https://github.com/linuxmint/nemo/graphs/contributors). It's itself a hard fork, from 2012, of [GNOME Files, also known as Nautilus](https://github.com/GNOME/nautilus).

This repository is a hard fork too, and keeps all the original copyright and license notices. They're in `license.txt` (originally `COPYING`), `license-lib.txt` (originally `COPYING.LIB`), `license-docs.txt` (originally `COPYING-DOCS`), and `license-for-extensions.txt` (originally `COPYING.EXTENSIONS`).

The sound files the demo recorder mixes into its video are third-party, under their own terms, and aren't part of the application. Sources and licenses are in `cicd/utility/demo-video/sounds/LICENSES.txt`.

The design docs in `project/design_docs/` are under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) instead, as each one says at the end.

> Copyright © 2026 t00mietum (CryptogID: ปʬϝღถɔ4რఠΔթะ9ƾǝu)<br>
> Upstream code Copyrights © [Nemo authors](https://github.com/linuxmint/nemo/graphs/contributors).<br />
> Licensed under [GNU GPL v2](https://opensource.org/license/GPL-2.0) license. Most of `source/libnemo-extension/` is under the GNU LGPL v2 instead, as each file says. No warranty.
