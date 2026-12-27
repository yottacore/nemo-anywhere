# Changelog

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

<!--
## vNEXT - DATE

### Notes

### Added

### Changed

### Removed

### Other work

-->

## vNEXT - unreleased

### Notes

- The delete test guard, "Paranoid mode for move, overwrite, trash, and delete", is off by default now. It was on in beta3. It can be turned on in Settings, Behavior, Trash. A settings file that has `testguard-all-deletes` set to true keeps it on.

### Changed

- Compress always keeps the originals of a 7z or rar with a password. The "Delete originals after verification" box is grayed for one, since the archive's data can't be read back to check it.

## v1.0.0-beta3 - 2026-12-05

### Notes

- The delete test guard is on in this beta. Every trash, delete, and move asks first and shows where the request came from. It isn't a sign of a problem, and it can be turned off in Settings, Behavior, Trash.

- Settings from beta2 are converted to the new format on the first start.

- The Windows executables aren't signed yet, so Windows may warn before the first start.

### Added

- Settings has a "Remember sorting per folder" box on the Views tab, off by default. With it on, each folder keeps its own sort while the rest of the view stays the window's. A folder with no sort of its own takes the nearest parent folder's. The box is grayed while "Remember per-folder settings" is on, since that one remembers the sort too. It's `remember-folder-sort` in the settings file.

- Settings has a Blake3 checksum section on the Advanced tab, under Cache. The "Save checksums onto the files" box moved there from Preview, and it's now called "Persist across hosts via xattrs.", or "via alternate data streams." on Windows. It's grayed while the new "Cache whenever files require a full-read anyway." box is off. The new box is on by default, and while it's off no checksum is written onto a file. It's `checksum-full-reads` in the settings file. Under them, "Also on external drives." is off by default, so a checksum isn't written onto a file on a USB stick, a disk, or an SD card unless it's turned on.

- When a small file is copied on Linux, its checksum is saved in the file cache for both the source and the copy, while "Cache whenever files require a full-read anyway." is on. With "Persist across hosts via xattrs." on too, the checksum is written onto both files, the same as for a thumbnail.

- Settings has a Keyboard tab that lists the menu shortcuts by name. Click a key, or press Enter or Space on its row, then press the new keys. Backspace turns one off, an arrow puts one back to the key it started with, and Reset all puts back every one. A key another shortcut already has moves to the new one, and the other is turned off. A plain letter with no Ctrl or Alt is refused with a note saying why. Changes are saved to the `accels` file, and other open windows pick them up. Icon view's shortcuts are listed before an icon view has been opened. The keyboard shortcuts window shows the keys in use, and a shortcut that's turned off isn't listed there. Settings search finds the tab by words such as shortcut and hotkey.

- There's a fourth view, Image thumbnail view, on Ctrl+4. It shows a folder's pictures at the picture size. It's in the View menu, the toolbar, the keyboard shortcuts window, and the default view list in Settings, and it's `image-view` in the settings file. Its toolbar button has a checkbox on the Toolbar tab in Settings.

- A folder that's mostly images opens in Image thumbnail view, rather than in icon view at the picture size. Icon view keeps its own size there.

- Every move to the trash and every delete is written to the log with how many items, which folder, and the key, click, or drop that started it. One that wasn't started that way, such as one from another program, another copy of the app, or a timer, always asks first and says so. So does one of 20 items or more, even with confirmation turned off. `confirm-many-items` in the settings file sets that number.

- Each new window is its own process, so a crash in one leaves the others running, and 2 versions can be open side by side. A launch from the command line is always a fresh process too, rather than handed to a copy that's already running. `--quit` still takes every copy down. A setting under Behavior turns it off, which puts new windows back inside one process.

- `--select` opens the folder around each item given, with the item selected. Programs that ask for "show in folder" go through it.

- Search results can be grouped under the folder that contains them instead of shown as one flat list, with a toggle next to the one for recursing into subfolders. Grouped results drop the Location column, and switching either way doesn't run the search again.

- A drop that moves files asks first, naming the files and the folder they're headed for. There are 2 settings under Behavior, and by default moves ask and copies don't. The Trash keeps its own separate question rather than asking twice.

- Content search ("Containing:") reads Word, Excel, and PowerPoint documents in both their old and new formats, OpenDocument files, and EPUB books, on every platform. The converters are built in, so nothing else needs installing.

- Windows `.lnk` shortcuts work on Linux. One to a folder changes to that folder, and one to a file opens the file, started in the shortcut's "Start in" folder or else the file's own. Each shows its target's icon. The Windows path is matched to a drive by its volume serial, or to a share by server and name, whether the kernel or gvfs mounted it. A share that isn't mounted opens as `smb://` where gvfs can. When nothing matches, a message names the path instead of a guess.

- On Windows, a shortcut is drawn at every view size with the icon the shell would give it, which is its target's. Explorer doesn't have to be running.

- On Windows, Properties on a shortcut shows its target, arguments, start-in folder, and comment, and each can be edited in place, the way a `.desktop` launcher can on Linux. A file dropped on the target or start-in field fills it in.

- On Windows, "Set as default" in Open With works. The choice is kept in the settings file, as a command line with `%1` for the file, and is used ahead of the registry. The registry itself is only ever read, the way Explorer reads it. Reset takes the choice away again.

- On Windows, a switch in Settings makes searches use the Windows Search index for folders it covers. It's off by default. Folders outside the index, and content searches by pattern or by case, are still searched directly.

- A new `--reset` flag clears the settings and the bookmarks and puts everything back to defaults. It won't run while the app is open.

- On Windows, a first start fills the bookmark list with the drive, Desktop, Documents, Downloads, Pictures, Videos, and AppData. Anything left behind by a config copied from a Linux machine is dropped at the same time.

- Typed locations understand `~` for the home folder and environment variables, written either `%NAME%` or `$NAME`, on any platform. A folder whose name contains one of those characters still opens as itself.

- Settings has an Appearance page for Light, Dark, or follow the system, plus a style and an icon theme to draw with. Both lists only offer themes drawn for the mode you're in, and picking one half of a light/dark pair follows the pair when the mode changes.

- The Windows build includes a set of themes so the app looks like something out of the box. There are Windows 11, Windows 10, Windows 7, Windows XP, and macOS window styles, and 24 icon sets, including Windows XP, 7, 10, and 11 sets drawn for this project. Linux keeps using whatever the desktop has.

- Themes can be dropped in on any platform. Put a GTK theme folder in `themes`, or an icon theme in `icons`, beside the settings file and it shows up in the lists.

- A small panel shows while Windows starts the app, saying what it's doing, so a launch that takes a moment doesn't look like nothing happened. It goes away the instant the real window has drawn.

- The list view has 2 more owner columns. Owner name is the owner's display name, and Owner - name shows both. On Windows the name is the local account's full name. A domain account doesn't have one.

- A new checkbox under Behavior sets whether a rename starts with the extension selected too. On by default, as before.

- A new checkbox under Behavior keeps the tab bar showing with only one tab open. It's off by default.

- Every other row in the list view can be shaded, from the Display page. It's off by default. The shade comes from the theme's `nemo_row_shading` color when it has one, or a faint tint of the text color, and `row-shading-color` in the settings file overrides both.

- "Edit link..." changes where a symlink or junction points, and its name. On a Windows shortcut it shows the absolute, relative, and portable paths, any of which can be changed or left empty to drop it. The shortcut's arguments, Start in folder, and icon are kept. It's only shown when one link is selected.

- A new folder's first name can be a path, such as `photos/2026/june`, and each folder in it is made, nested. Folders already there along the way are used as they are. `/` works everywhere, and `\` on Windows too. On Windows `/` only counts while "Accept a forward slash as a separator in typed locations" is on. Undo takes away the folders it made, deepest first, as long as each is still empty.

- Settings has a "File and folder selection model" dropdown on the Advanced tab, for how items get selected and what a command acts on. Nemo Anywhere is the default. Nemo Classic is upstream Nemo's behavior, and Nemo Anywhere v1 is how this fork worked before. A settings file that doesn't name a model gets Nemo Anywhere.

- Settings has a "Where pasted and new items go" dropdown on the Advanced tab, under the selection model. It matters in the list view, where a selection can be spread over several folders. Nemo Anywhere, the default, pastes into a selected expanded folder, and otherwise into the lowest common parent folder of the selection. Nemo Classic is upstream Nemo's rule, and macOS/Dolphin always uses the viewed folder. Paste, New folder, New file, and Open in terminal follow it. Create link, Compress, and Extract here put what they make next to the selected items, except under Nemo Classic. Ctrl+Shift+V pastes into the viewed folder under Nemo Anywhere and into the one selected folder under macOS/Dolphin, and Nemo Classic has no key for it.

- With the Nemo Anywhere model, each selected item has a dim checkmark, so it's always clear what a command will act on. In the list view the marks go in a thin column left of Name, which can't be hidden or moved. The icon view puts the mark on the icon's top-left corner, and the compact view puts it left of the name. The folder tree has a column of its own for the selected folder.

- Under Nemo Anywhere, a drag in the list view that starts in the checkmark column always draws a band, even on a selected row, and so does one that starts below the rows. A plain drag from the rest of a row drags files, as before. Ctrl, Shift, and right drags draw a band from empty space or from an item that isn't selected, in every view. Every band with Ctrl held adds to the selection, the right and middle buttons included. A Shift press on a selected item leaves the selection alone until the button comes up, so a Shift drag takes what was already selected. A band leaves the focus on the last item it touched.

- Under Nemo Anywhere, there's no focus outline except after Ctrl+Up or Ctrl+Down has moved the focus off the selection, as in Explorer. Ctrl+Left and Ctrl+Right do the same in the icon views. Ctrl+Space then adds or removes the focused item, and Ctrl+Shift with an arrow adds the run from the anchor. Plain arrows, Page Up, and Page Down count from the ends of the selection, as a text editor does, or from the focus after a Ctrl move. Escape clears the selection and the focus.

- Select none in the Edit menu clears the selection, under the Nemo Anywhere model. The status bar reads "Ready to act on N items selected" while something is selected.

- Under Nemo Anywhere, F2 starts a rename with the name picked and the extension left out, and Shift+F2 picks the whole name. A folder's whole name is picked either way. The Behavior checkbox for the extension counts only under the other 2 models. Under this one, "Swap behavior of F2 and Shift+F2" takes its place, so F2 picks the whole name and Shift+F2 leaves the extension out.

- The folder tree has a focus of its own under Nemo Anywhere. Ctrl+Up and Ctrl+Down move it without opening anything, Ctrl+Space opens the focused folder, and Escape puts the focus back. With the tree focused, Ctrl+C, Ctrl+X, Ctrl+V, Delete, and Shift+Delete act on the tree's selected folder rather than on what's selected in the main view, and F2 renames it in place. The tree's right-click menu has Rename too.

- A search field across the top of Settings lists matches as you type, each with the setting's path and the matched letters marked, and picking one goes to the setting. Labels that contain the text come first, then other names a setting is known by, such as "zebra stripes" or "recycle bin", then looser matches. Ctrl+F goes to the field.

- Zooming from the keyboard or the View menu resizes the window too, so about the same files stay in view. "On contents zoom, change window size too" on the Views tab turns it off.

### Changed

- On Windows a folder lists faster. A file's owner and group are read only when a column, a caption or Properties shows them, since each name is a call to the local security service, and the Owner column is off by default there.

- Keyboard shortcuts are saved in `accels` beside the settings file. They used to go to upstream Nemo's `~/.gnome2/accels/nemo`, and only where that folder was already there, so never on Windows. Custom shortcuts in that file are read once on the first start, and it's no longer written. `--reset` clears them too.

- The row under the pointer, in the list and both sidebars, is tinted with a faint wash of the theme's selection color instead of gray, so it no longer looks like a shaded row. It's kept fainter than a shaded row and well short of a selected one, light or dark. A theme whose selection is gray gets a soft blue. `row-hover-color` in the settings file, or a `nemo_row_hover` color in the theme, overrides it. `transparent` turns it off.

- A Windows shortcut to a folder sorts with the folders when folders come first.

- The list and icon views share one sort. A list sorted by size shows its icons by size too, and so does a picture folder opened from it, which turns to icons by itself.

- Ctrl+Shift+T opens a new tab when no folder is selected. With folders selected it opens them in new tabs, as before, and a selected file no longer opens in its program.

- "Make symlink" is now "Make link...", and asks what to make. Folders get a junction or a symlink on Windows, files a symlink or a hardlink, and either can be a Windows `.lnk` shortcut, called a Shortcut there. A symlink's path can be relative or absolute. A hardlink asks once more first, saying what can go wrong with one. Every open starts from the defaults: a junction for folders on Windows, else a symlink, and an absolute path. On Windows without the symlink privilege the item stays on, since a junction, a hardlink, and a shortcut don't need it. A shortcut can have an absolute path, a relative one, and a portable one with a Windows variable such as `%USERPROFILE%` in it. A new one starts with all 3, and is followed by the first that works. Windows follows a shortcut made on another platform through its portable path, and a target on a Windows share keeps its `\\server\share` path there. Nemo Anywhere follows any of them, on any platform. A drop that makes links opens the same dialog, in place of the drop question. A link made beside its original is named for its kind, such as "photo - symlink.jpg" or "photo.jpg - shortcut.lnk", and one made in another folder keeps the original's name.

- When a copy finds links, the choices now say what happens to each: "Copy link as-is" or "Copy contents", or "Copy as a junction" and "Copy as a symlink" where one kind can become the other. A move says "Move" in place of "Copy".

- The settings file is read with SHCL 3. A backslash in a value is now a plain backslash, quoted or not, so a Windows path can be typed as it is. A tab or a newline is written as a name between 2 marks, such as `◉TAB◉`. A settings file from an earlier beta that has a network path may read it wrong. Delete it and start again. The file now ends with a short block naming its format, so a later version knows what it is reading.

- Lists in the settings file are written in brackets now, as in `default-visible-columns: [name, size, type]`. A file from v1.0.0-beta2, or written by hand for any SHCL release before 3, is converted on the first start, with the old one kept beside it.

- The settings file now ends with a commented list of everything you haven't set, each line with the value used instead and, where the name isn't obvious, a short note. Uncomment a line to change it. Sizes, positions, and other things the app remembers for itself are left off the list.

- The thumbnail cache is cleaned up every few hours, at a quiet moment, rather than growing forever. A thumbnail whose file is gone goes first, then anything not drawn for longer than the age allowed, then the least recently drawn until the rest fit in the size allowed. Both limits are on the Preview page and either can be turned off. The shared freedesktop thumbnail folder is no longer touched.

- Camera raw files get thumbnails, from the preview the camera stores in each one: DNG, CR2, CR3, NEF, ARW, RAF, RW2, ORF, PEF, SRW, and most others built on TIFF. Nothing else needs installing, and the sensor data itself is never read.

- With ImageMagick installed, JPEG 2000, HEIC, AVIF, EXR, and other picture formats get thumbnails too. It's looked for, never required, and run only on a fixed list of picture formats.

- The list view no longer shrinks a column past what it shows. Name keeps the width that shows all but the widest tenth of the names in the folder, which is a setting under list-view. A type or owner column the width that shows most of its distinct values, and a date or a size is never cut at all. Type gives a little further, down to twice the Ext column, and past that the view scrolls sideways.

- Search results give the Name and Location columns only the width their contents need, leaving the rest of the row empty. Where the two don't both fit they shrink in proportion to what each asked for, and neither ends more than twice the width of the other. Dragging either column still pins a split of the whole row.

- `--existing-window` opens the URIs as tabs in one new window. There is no window of ours left to join, since every launch is its own process.

- Properties on a folder shows folders and files on lines of their own, each with how many more are hidden, in place of one Contents count. The Help button is gone from the dialog.

- On Windows, bookmarks are kept beside the settings in the roaming profile, so they follow the settings between machines. A list from an earlier version is picked up from the old place on first start.

- The search helpers' `Priority` field is honored, and one helper runs per file rather than every helper that claims the type.

- The bundled icon themes are trimmed to the icons a file manager asks for. The Windows 11 set went from 1.8 MB to around 300 KB. Anything not included falls back the way icon themes are meant to.

- Settings are now kept where each platform expects them: `%APPDATA%\nemo-anywhere` on Windows, `~/Library/Application Support/nemo-anywhere` on macOS, and `~/.config/nemo-anywhere` on Linux and BSD as before. An existing settings folder is moved to the new place on first run, so nothing is lost. Drop-in themes are unaffected.

- The single-file Windows build starts far faster. Nearly all of its startup time went to extracting the couple of thousand loose theme and icon files it included. Those are now inside the executable itself. How themes are chosen or dropped in hasn't changed.

- The window appears at the size and place you left it as soon as it exists, rather than waiting for the first folder to finish loading.

- The Owner column shows the user name alone. The name with the display name after it moved to the new Owner - name column.

- Preferences is called Settings now, in the Edit menu and on its window.

- The window title puts the folder first and the program name after it, as `Documents - Nemo Anywhere`. A name or path with a space in it is put in double quotes.

- Tabs never take the keyboard focus, in Settings, Properties, About, or the keyboard shortcuts window. Tab goes past them, and Ctrl+Page Up and Ctrl+Page Down, or Ctrl+Tab and Ctrl+Shift+Tab, step through the pages from anywhere in the window.

- Under the default Nemo Anywhere model, Ctrl+I inverts the selection, the same as Ctrl+Shift+I, and Properties is on Alt+Enter. Nemo Classic and Nemo Anywhere v1 keep Ctrl+I for Properties.

- List view is called Detailed view. The views go in the order Detailed, Compact, Icon, in the View menu, the toolbar, the keyboard shortcuts window and Settings, and Ctrl+1, Ctrl+2 and Ctrl+3 follow that order. Icon view used to be first, on Ctrl+1.

### Fixed

- When a file or link that the installers didn't make is at `~/.local/bin/nemo-anywhere`, or at `/usr/local/bin/nemo-anywhere` for a system install, they name it in the plan and replace it only after a yes. With `--yes` they stop instead. A folder there stops them before the plan. Before, it was replaced without any warning.

- On Windows, a file dragged in from a program other than Explorer was often refused, since only Explorer's own kind of file drag was read. A drag that only allows a copy was refused too, wherever a move would have been picked. Both drop now.

- On Windows, moving files by dragging them in from some other programs let that program delete the originals while Nemo Anywhere was still copying them to another drive. The program is now told the move is done in Nemo Anywhere, so it leaves them alone.

- An owner whose account has an empty display name showed as the user name followed by a stray " - ".

- The bottom scrollbar flashed at every step of a resize, could stay after one when nothing needed it, and now and then strobed along with the vertical one.

- On Windows, a first start with a fresh roaming profile moved the local data folder, with its actions and scripts, into the settings folder, mistaking it for settings left by an older version. Only a folder that has a settings file is moved now.

- On Windows the window opened behind whatever you were already looking at, so a launch could look like nothing had happened until you noticed the taskbar button. It comes to the front now.

- With the tab bar set to show for a single tab, closing a tab down to one hid it anyway.

- When another program removed files one after another, the status bar could go on counting a few that were already gone.

- Marking an empty launcher as trusted wrote a byte past the end of a buffer, which could crash the app.

## v1.0.0-beta2 - 2026-08-04

### Notes

- Settings from beta1 aren't brought over. Configuration moved out of GSettings, and nothing can read the old store once its schema is gone, so the first run after upgrading starts from defaults.

### Added

- Linux packages: a `.deb`, an `.rpm`, and a portable `.tar.gz`. They are built against glibc 2.35, so they run on Ubuntu 22.04+, Debian 12+, Mint 21+, Fedora 36+, and anything newer.

- A Windows `.zip` beside the single executable. This is the archive the PowerShell installer looks for, so the one-liner install works now.

### Changed

- Settings are kept in one readable file. It's `~/.config/nemo-anywhere/settings.shcl`, or `%LOCALAPPDATA%\nemo-anywhere\settings.shcl` on Windows. Only the values you changed are written, each with a short comment saying what it is, and editing the file while the app is running applies straight away.

### Removed

- GSettings and dconf, along with the compiled schema that used to be installed system-wide.

### Other work

- The local build pipeline gained packaging, profiling, and a remote-sync step.

## v1.0.0-beta1 - 2026-08-04

### Notes

- This was the first public beta. Windows was released as a single self-contained executable, and Linux was source-only at this point.
