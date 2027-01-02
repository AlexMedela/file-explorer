# Keyboard and mouse

[README](../README.md) · [Install](install.md) · [Keys](keys.md) · [Settings](settings.md) · [Integration](integration.md) · [Building](building.md) · [Architecture](architecture.md)

Every shortcut can be changed in Options → Keyboard (Ctrl+,).

| Key | Action |
|---|---|
| ↑ ↓ PgUp PgDn Home End | Move (Shift = extend selection, Ctrl = move without selecting) |
| Enter / double-click | Open folder or file with its default app (`mimeapps.list`; console apps such as nvim in a terminal; text files without a known type in the text editor; `xdg-open` otherwise) |
| Backspace, Alt+↑ | Parent folder |
| Alt+← / Alt+→, mouse back/forward | History |
| Ctrl+L, F6, or type `/` `~` | Edit path (Ctrl+Backspace removes a component) |
| Copy button at the end of the path bar | Copies the folder's path |
| Typing | Jump to file by name |
| Ctrl+A / Ctrl+Space / Esc | Select all / toggle / clear |
| Ctrl+H | Show hidden files |
| F5, Ctrl+R | Refresh (also measures folder sizes again from scratch) |
| Click column header | Sort (click again to reverse) |
| Drag on empty space / outside a name | Rubber-band select (Ctrl = add), auto-scrolls at edges |
| Click empty space | Clears the selection and hides the outline of the last item; the arrow keys go on from that item and show it again (Enter, Delete... act on nothing until then) |
| Ctrl+T / Ctrl+W / Ctrl+Shift+T | New tab / close tab / reopen closed tab (in the active panel; when its tab bar is full the new tab goes to the panel with the most room, and when every bar is full + dims and nothing opens) |
| Ctrl+Tab, Ctrl+PgUp/PgDn, Ctrl+1…9 | Switch tabs within the active panel (Ctrl+9 = last) |
| (tab icons) | A tab's icon says what it shows: a pie for **Disk usage**, the snapshots clock (accent colour) for **Snapshots**, else the icon of the network share, cloud remote, phone or backup it is in (at any depth), else the folder's own. At the top of one of those places the tab is named like the sidebar ("OCI VM", not the mount folder's name) |
| Middle-click folder or place, Ctrl+Enter | Open folder in a new tab |
| Middle-click tab / double-click tab bar | Close tab / new tab |
| Ctrl+\ / Ctrl+Shift+\, F3, panel split button | **Panels** (like File Pilot): split the active panel right / down (when it is too narrow / short to halve, or halving it would squeeze its tabs, the widest / tallest panel with room is split instead; when none has room the button dims and nothing happens); each panel has its own tabs; splits nest; drag dividers to resize |
| Drag a tab | Onto a tab bar = reorder/move, onto a panel = move there, onto a panel edge = new split (snap overlay); Ctrl+drag duplicates |
| Shift+F5 / Shift+F6 | Copy / move the selection to the previously active panel |
| Ctrl+N | New window |
| Right-click a tab | Duplicate, pin/unpin (kept on the left, protected from closing), close others/left/right, move to split, open in new window, reopen closed |
| Tab / Shift+Tab | Next / previous panel |
| Ctrl+C / Ctrl+X / Ctrl+V / Ctrl+M | Copy / cut / paste / paste as symlink (interoperates with Nautilus, Dolphin, Thunar…); pasting a copied image (screenshot, browser "Copy image") saves it as a new file |
| F2 | Rename inline (stem pre-selected) |
| Del / Shift+Del | Move to Trash (freedesktop spec) / delete permanently (asks) |
| Ctrl+Z | Undo rename, move, copy, trash, new folder/file |
| Ctrl+J, ⇅ in the status bar, click a progress card | **Transfer queue**: every copy, move, sync and delete in order, each with its bar, speed and time left. Big transfers take turns (Options → "Big transfers": one / two / four at a time, or all at once; small ones never wait); ↑ ↓ pick a row, Ctrl+↑ ↓ (or the arrows) move it in the queue, Space (or ⏸) pauses / resumes, Del cancels (a canceled row keeps its progress and its last item, in red, marked "Canceled"), Esc closes. "Verify after copy" here or in Options reads each copied file back from the disk and compares checksums (XXH64): a copy that differs is removed and reported, and a move then keeps its original |
| Pasting onto existing items | **Conflicts** are asked about together before anything is copied: each name with whether yours is newer or older, then **Skip**, **Overwrite** (folders: Merge), **Rename existing** (what's there becomes `name (2)`), **Newer only** (folders merge file by file) or **Keep both** (the new one becomes `name (2)`) for all of them - or **One by one** (with "do this for the rest"). ↑ ↓ or 1-5 pick, Enter applies; the last answer is offered first next time. Moving a folder newer-only leaves the source in place when some of its files were older |
| Ctrl+Shift+N / Ctrl+Alt+N | New folder / new file (then rename) |
| Ctrl+Shift+C | Copy full path(s) as text |
| Ctrl+Shift+L, right-click → Visit location / Follow link | In search results: show the file (or folder) in its own folder, selected. On a symbolic link: go to its target (into a linked folder; a linked file is shown selected in its folder) |
| F4 | **Terminal panel** under the folder (like Dolphin's): show / hide. Each tab has its own; it follows the folder both ways (going somewhere moves the shell there, a `cd` typed there moves the folder - only while the shell waits at its prompt; bash, zsh and fish move quietly, keeping what you typed, other shells get a `cd` typed); drag the line above it to resize; the × at its top right (or right-click → "Hide terminal panel") hides it like F4, `exit` closes it |
| Ctrl+Shift+F4 | Keyboard to the terminal panel and back to the folder (shows it if hidden); a click in either side does the same |
| Shift+F4 | Open a terminal tab here (an SSH session in SFTP folders); right-click → "Open in external terminal" for your terminal app (pick it in Options > Integration > Terminal app) |
| Right-click, Menu key, Shift+F10 | Context menu (an icon per action). Views, Sort by and Group by are submenus: hover or → opens one, ← / Esc goes back |
| Drag a file by its name | Move onto a folder, pane, or sidebar place (Ctrl = copy, Shift = move, Ctrl+Shift = link; other drives copy by default); several selected items drag together, grabbed anywhere on a selected row. With Options > Behaviour > "Ask what to do when dropping", a drop without Ctrl/Shift opens Move / Copy / Link here |
| Drag folders by their name | Onto a panel edge (top, bottom, left, right) = open them in a new split there (snap overlay); onto the empty part of a tab bar = open them as new tabs |
| Drag files out of the window | Into other apps: a browser or chat upload, an editor, a terminal, another file manager (which moves or copies by the same keys and "Ask what to do when dropping" setting; Ctrl+Shift = link). Bring them back over the window and it's a drop inside again. X11 and Wayland |
| Drop files from other apps | Copy into the folder under the cursor (Shift = move, Ctrl+Shift = link; or the drop menu, see above) |
| Ctrl+P | Go to anything: fuzzy match over every folder and file under ~ and mounts (hidden ones skipped), recent folders, places, tabs. Enter on a file shows it in its folder, Ctrl+Enter opens it |
| Ctrl+Shift+P (or type `>`) | Command palette |
| Ctrl+F | Search bar at the bottom of the pane (like File Pilot). Default: instant fuzzy **filter of this folder**; turn on **Exact match** (Alt+E, remembered) to require unbroken text. Matched letters highlighted. Wildcards (`*.pdf`) work too. Enter = go to the list, Esc = clear |
| **Exact match** switch / Alt+E | Switch filename search between fuzzy letter matching (default) and exact substring matching (remembered across sessions) |
| **Subfolders** switch / Alt+R | Expanded search: this folder and everything below, streamed in (adding letters narrows instantly; broader queries rescan after a 300 ms pause) |
| Ctrl+Shift+F, **Contents** switch / Alt+T | **Search inside files** (this folder, and below with Subfolders): each matching file with its count and folder, its matching lines under it (line number, match highlighted). ← / → or the chevron fold a file's lines (right-click: fold / unfold all); Enter on a line opens your editor at it; Space / the preview panel shows the file at the match. `in:*.c` in the query limits the files. Options: **Aa** match case (otherwise case only matters when you type a capital), **ab** whole word, **.\*** regular expression (Alt+C / Alt+W / Alt+X). Right-click a folder → "Search inside files here…" |
| Space | **Quick Look**: the file under the cursor large over the window (pictures fitted, text with line numbers to scroll, else its icon); ←/→ (↑/↓) the previous / next file, Page Up / Down or the wheel scroll a text, Enter (or the Open button) opens it, Space / Esc / a click beside it closes it. Ctrl+C / Ctrl+Shift+C copy the file / its path (selected text first, when there is some); Del / Shift+Del move it to the Trash / delete it and close Quick Look. A **picture** can be zoomed with + / − or the wheel (0 fits, 1 shows 1:1, double-click toggles fit / zoom) and panned by dragging or Shift+arrows; the bar under it has − / + / Fit / 1:1. A **video or song** plays (with mpv installed: libmpv), at the volume last used: K or a click on the picture plays / pauses, J / L seek 10 s, Shift+← / → seek 5 s, R toggles loop, M mutes; the bar under it has play / pause, the time, a bar to seek by clicking or dragging, loop, mute and the volume (loop, mute and volume are remembered). An **animated GIF, WebP or PNG** plays in a loop (also with libmpv), silent; a click or K pauses it. A **PDF** shows its pages one under another (with Poppler installed: poppler-glib): Page Up / Down or the wheel scroll, Ctrl+Page Up / Down turn a page, + / − or Ctrl+wheel zoom, 0 fits the page; drag a page to move it; the bar under it has the same, Fit width / Fit page, and a click on the page number takes one typed. A **Markdown** file shows formatted: headings, bold / italic, code, lists and task boxes, quotes, tables; a click on a web link opens it. An **archive** (zip, tar, 7z, rar...) lists what it holds as a tree with sizes, and the counts and unpacked size under its name (comic books keep their cover); the wheel or Page Up / Down scroll. **Code** (Python, JavaScript / TypeScript, Lua, C / C++, Rust, Go, Java / Kotlin, C#, Swift, Zig, PHP, Ruby, shell, SQL, GDScript, shaders, JSON, YAML, TOML / INI, HTML / XML, CSS, Makefile, CMake, Dockerfile, diff; scripts by their #! line) shows in syntax colours, also in the preview pane. A **font** (TTF, OTF, TTC, WOFF) shows its name, then at 16, 32 and 64 pt a sentence and the digits and symbols (a CJK / Korean font also a line of its own characters); the wheel or Page Up / Down scroll |
| Ctrl+I | Preview panel: images, SVGs, text (line numbers), folders, video/PDF/etc. via installed thumbnailers; under it the details Properties shows (dates, owner, group, permissions, link target, dimensions, length, camera…); the wheel over a text scrolls it; drag its edge to resize, double-click to open |
| Ctrl+D | Pin/unpin the folder (under the cursor, or the current one) in Quick Access |
| Sidebar | **Quick Access groups**: drag folders to reorder or onto a group header to pin; right-click to rename, move to another group, new/delete group; click a header to collapse, double-click to rename |
| Ctrl+Shift+E, right-click empty space → Views → Tree view | **Tree view** in Details: → expands a folder in place, ← collapses / jumps to the parent, click the chevron; Ctrl+V pastes into the selected folder (or the folder of the selected file); dragging onto any row of an expanded folder drops into that folder (its whole section is outlined); right-click a folder → **New folder inside** / **New file inside** |
| Ctrl+, | **Options**: theme (Dark, Light, Black, Monokai, Nord, Noctalia: the Noctalia shell's current colours, read at start; your JSON schemes), accent colour, icons, font, size, row spacing, behaviour, defaults, **keyboard shortcuts** (any command, two-step sequences like `Ctrl+K Ctrl+T`), **saved layouts** |
| Ctrl+P → "Layout: …" | Switch to a saved layout (panels, splits, tabs) |
| Ctrl+Shift+A (or `@` in the palette) | **Search tabs**: every open tab in every panel + recently closed ones |
| Sidebar → Devices | USB drives, SD cards, unmounted partitions and discs (CD / DVD / Blu-ray): click to mount and open, ⏏ to eject (udisks2; a disc's tray opens) |
| Hover a drive in the sidebar | Its disk: model, temperature, health (SMART via udisks2), hours powered on (a line each); an amber / red dot before the free space when it runs hot, warns or is failing. The details panel (Ctrl+I) at a drive's top folder lists the same |
| Double-click an `.iso` / `.img` (or right-click → Mount) | Opens the image read-only as a drive under Devices (named after the file); ⏏ there closes it. An ISO's menu also has Browse without mounting (like an archive) |
| Sidebar → Devices (phones) | Phones and cameras on a USB cable (built-in iPhone / MTP / PTP connector, GVfs as a fallback): click to connect and open, ⏏ when done |
| Sidebar → Network, `smb://` / `sftp://` in the path bar | Network locations (GVfs, sshfs, CIFS, NFS); typing a URI mounts it; ⏏ disconnects |
| Ctrl+= / Ctrl+- / Ctrl+0, Ctrl+wheel outside the files | Zoom the whole UI |
| Alt+1 / Alt+2 / Alt+3, Ctrl+Shift+1…6, status-bar buttons, right-click empty space → Views | **Views**: Details, List, Grid (small → extra large icons with thumbnails) |
| Ctrl+wheel over files, the size slider in the status bar | **Size** of the content in the current view: Ctrl+wheel past the smallest or largest size steps to the next view (Grid ↔ List ↔ Details), the slider stays in the view; grid icons 32–256 px, Details / List icons 16–64 px with taller rows (thumbnails from 32 px). Each view keeps its own size, also for new tabs and after a restart, until you change it |
| Right-click a column header | Show/hide columns (Date created, Date accessed, Extension, Permissions, Owner, Group, Link target, CRC32 and SHA-256 of local files up to 1 GB…), size bars, alternating rows; drag headers to reorder, drag edges to resize |
| Right-click empty space → Sort by | Name, dates, type, size (permissions and owner while their column is shown); **Ascending** / **Descending** set the direction; **Folders first** (on by default, for every folder; also Options > Views) keeps folders above files whatever the sort, off mixes them. Clicking a column header sorts by it too (again: the other way round) |
| Right-click empty space → Group by | Group by date / type / size; click a group header to collapse it |
| Right-click empty space → Views | A tab keeps its **view** (Details, List, icon size) while you browse; new tabs open in the default view (Options → Views; "Each folder keeps its own view" remembers it per folder instead). Sort and grouping are remembered **per folder**; "Use this view in subfolders" / "everywhere" / "Reset folder view" |
| Right-click a file or folder → Open with…, right-click empty space → Open this folder with… | Pick an app (with icons), optionally make it the default (for files). The **Open with** submenu lists the apps you picked for that type before through "Other app…" (**Recent**, newest first), then the apps for that type (**Suggested**, the default first); "Other app…" opens the full list; → / ← open and leave a submenu. A folder opens with the app started inside it, so terminals and editors open it as a project. Console apps (`Terminal=true`, e.g. vim, htop) open in a terminal |
| Enter / double-click an AppImage, program or script, right-click → Run / Run in terminal | Executable files run instead of opening as documents. Opening asks first (Run, Run in terminal, Open, Cancel; "Don't ask again" keeps the answer, Options → Behaviour → Programs changes it); a program not yet executable (a downloaded AppImage) asks "Make executable and run" |
| Alt+Enter, right-click → Properties | Size (live totals), an Archive card (files, folders, unpacked size, counted in the background), a Media card for images, videos, music and PDFs (dimensions; a photo's date taken, camera, lens, exposure and GPS location from its EXIF; length, codecs, frame rate, audio; title / artist / album; pages, through `ffprobe` / `pdfinfo` when installed), dates, owner, editable permissions, opening app, MD5/SHA-256 |
| F2 with several selected | Batch rename: `{name} {ext} {n} {n:3} {date} {time} {parent} {orig}`, find/replace, case, live preview + conflicts, undo |
| Sort button in the toolbar (bars + ↕) | The same as Sort by in the folder's menu: sort field, **Ascending** / **Descending**, **Folders first**; hidden in a narrow split, after back / forward / up (Alt+← / Alt+→ / Alt+↑ still work; the folder's menu still has Sort by) |
| Funnel button in the toolbar | Type filter: files/folders only, hide extensions (popup stays open) |
| ⋯ button in the toolbar | The folder's menu, the same as right-clicking empty space (New folder, Paste, view, sort, Properties of the folder…), without losing the selection; for full folders with no empty space to right-click; in a very narrow split it and the funnel make room for the path |
| Sidebar → Trash | Trash view, one for all drives (items deleted on a USB stick or another disk are listed too while it's mounted, and go back to it on Restore): original location + deletion date, Restore, Delete permanently, Empty Trash (also from the Trash's right-click menu in the sidebar, or the palette, from any folder; asks first). Its bin shows full while anything is in it, even empty files, also when another program fills or empties it |
| Enter on a zip/tar.*/7z/rar/iso… | Browse it like a (read-only) folder; drag items out or "Extract…" to extract; files open via a cache copy |
| Right-click → Compress to → ZIP / tar.gz / tar.xz / tar.zst / 7z, Extract here | Create / unpack archives (zip-slip safe; Extract here on several selected archives unpacks each into its own folder). Compress to → **Custom…** picks the archive's name, its format and the compression (Fast / Normal / Best, or the exact level with − / +: 1–9, zstd 1–22; the menu's formats use Normal) and offers the same choice next time; Tab moves between name, format and compression, ←/→ picks, +/− steps the level. Also in the palette ("Compress to …"). Names keep their accents and spaces; files that can't be read are left out and named when it's done (only a failed write, like a full disk, fails it) |
| Eye button → Git status | **Git status** in repositories: changed files get a letter (M modified, U untracked, A added, R renamed, D deleted, ! conflict), folders a dot for changes inside, ignored items are dimmed; the status bar shows the branch, ↑ahead ↓behind and the number of changes |
| Branch pill next to a folder's name | The folder is a Git repository: its current branch (or the commit when detached), then its remote (`origin`, else the first one) shortened to `host/owner/repo`; in the grid a branch mark on the icon. Read straight from `.git/HEAD` and `.git/config` - no git runs for it |
| Branch chip at the end of the path bar | In a repository: branch, ↑ahead ↓behind, a dot (orange: uncommitted changes, green: clean). Click for the details - repository, folder, upstream, what's to push/pull, changes, stashes, last commit, remotes - and Open remote in browser, Copy remote URL / branch name, Go to repository root, Refresh |
| Ctrl+Shift+U, right-click a drive / folder → Disk usage… | **Disk usage**: what takes the space, as a **treemap** (nested boxes sized by size, coloured by type) or a **sunburst** (rings outwards from the folder in the middle), with the biggest items listed beside it. Hover for name, size and share; click to select (Delete, Copy, Properties... work as usual), double-click or Enter to go into a folder, Backspace / the middle of the sunburst to go up. Files under 1% of their folder are grouped as "small files". Drives and folders open it in a new tab; Ctrl+Shift+U switches the current tab |
| Ctrl+Shift+K, right-click → Compare with…, a tab's menu → Compare with current tab | **Folder compare**: the two panels side by side are compared, subfolders included. Each side marks its items: **+** only here, **▲** newer here, **▼** older here, **≠** same date but different, **!** a file on one side and a folder on the other, a dot: differences inside; what's the same is dimmed (**Differences only** hides it). Going into a folder on one side takes the other side along. **Sync…** in the bar under each panel: copy new and newer to the other side, both ways, or mirror (the other side's extra items go to the Trash) - with a list of what will happen first. **Compare with…** asks for the two folders: this one on the left (both can be changed), on the right the other panel's or any path you type - folders come up as you type (under a path starting with / or ~, else matching names from everywhere), Tab completes. A folder not shown yet opens in a panel beside this one. With two panels Ctrl+Shift+K compares them straight away |
| "Retry as administrator" on a failed copy / move / delete, "Do it as administrator" when a rename or new folder isn't allowed | Runs just that operation as root through **pkexec** (polkit asks for your password; it's remembered for a few minutes). What already worked isn't repeated; the system's files can't go to your Trash, so a failed Move to Trash offers **Delete as administrator…** (asks first). When the Trash itself can't be used (turned off by a file in its place, a read-only or full drive), the card offers **Delete permanently…** instead (asks first, not as administrator) |
| Properties → **Previous versions** | Older versions of a file or folder kept in snapshots - **Snapper** (btrfs), **Timeshift** (btrfs and rsync) and **ZFS** - newest first, one row per different version (with how many older snapshots have the same one). **Open** the old one, **Restore…** (Replace moves the current one to the Trash, or Keep both puts the old one next to it), and for folders **Compare** opens the old folder next to the current one in a folder compare. Snapshots only root can read (Snapper's default): **Show as administrator** |
| Right-click a drive → **Snapshots…** (or a folder's background menu → Views → Snapshots of this drive) | All the drive's snapshots (Snapper, Timeshift in btrfs or rsync mode, ZFS), newest first: Snapper's before/after pairs around updates marked, descriptions. **Open** one to browse it read-only - a bar under the list says which snapshot it is, with **Compare with now** (the folder as it was next to how it is, in a folder compare) and **Restore…** (the selection, or the folder, back to where it lives now; the current one goes to the Trash first). **What changed** lists the files an update (a before/after pair), two picked snapshots (Ctrl+click) or one and now differ in (`snapper status`); Enter shows a file in the snapshot. **Create…** / **Delete…** (Del) for Snapper, and for Timeshift (it runs as administrator: the password is asked each time, never kept). Timeshift's snapshots show while its backup drive is mounted - always when it's the system drive (`/timeshift`); in rsync mode `/home` is often empty in them, as Timeshift leaves users' files out by default. Snapper's snapshots are root-only by default: **Allow me to browse snapshots** asks for the password once and adds you to the config's `ALLOW_USERS` (with `SYNC_ACL`) |
| F12 | Frame-time overlay |

Every shortcut above that runs a command can be changed in Options → Keyboard; menus and the palette show the
current keys.

The eye button next to the gear in the status bar switches the features that otherwise only have a key:
preview panel, tree view, hidden files, folder sizes, Git status, size bars, alternating rows and the load times ("listed in … ms") on the right of the status bar.

Git status runs `git status` (needs `git`) for the whole repository on its own threads, so every folder of a repository
you've visited shows its badges immediately; it runs again when a folder reloads, when the window gets focus, when
`.git` changes (checked every 2 s) and - so files saved by other apps in folders you aren't looking at show up too -
every 2 s while a repository is on screen (about 2 ms of CPU for a typical project; big repositories are checked less
often, 50x as long as git takes there, and nothing runs while the window is minimised). In SFTP folders (connected
servers, `sftp://`, sshfs mounts) git runs on the server over `ssh` (needs `git` there; `~/.ssh/config` applies):
connecting a server also opens one ssh connection with the password or passphrase you gave, which git reuses until
you disconnect, so nothing is asked again. Folders connected some other way (sshfs, or before the app started) need a
login without prompts (an `ssh-agent`, or a key without a passphrase); disconnecting and connecting again is enough. It is skipped on other network locations, in archives and in the Trash. `core.fsmonitor` is turned off so a repository's config can't start programs.
`git_status=0` in settings (or Options → Behaviour) turns it off.

Disk usage measures on its own threads (the map fills in while it runs) and stays on the drive it started on: other
drives, network mounts, `/proc` and snapshots show in the list as "other drive" and aren't counted, while btrfs subvolumes
of the same disk (`/home` on CachyOS) are. Sizes are space on disk (allocated blocks, hard links once). On a compressed btrfs drive files take less than that (the
sizes are before compression); measuring a whole drive then also shows what it really holds, "115 GB on disk (compressed)". Going into a
folder reuses the measurement; after Move to Trash / Delete the map updates right away, and when files arrive it says
so - F5 measures again. `disk_usage_style=treemap|sunburst` and `disk_usage_list=0|1` in settings remember the view.

Folder compare goes by date and size (dates 2 s apart count as the same, like FAT keeps them); "Compare contents" in
the Sync… menu also reads files of the same size byte by byte. A sync copies dates along, replaces older copies, merges
folders and never deletes anything except with Mirror, which moves to the Trash. After a copy or a sync in a compared
folder it compares again; F5 does too.

The administrator helper is this program run by pkexec with `--admin-op` (copy, move, delete, sync, rename, mkdir,
listing versions, or adding you to a Snapper config's ALLOW_USERS); `install.sh` installs a polkit action (`dev.fileexplorer.policy`) so the password prompt says what
it's for. Nothing runs as root otherwise.

Opening a matching line from a contents search: if the default app for the file is an editor that takes line numbers
(VS Code / VSCodium / Cursor, Zed, Sublime Text, Kate, KWrite, GNOME Text Editor, gedit, Geany, gVim, Emacs...) it opens
at the line and column; otherwise a terminal editor in `$VISUAL` / `$EDITOR` (nvim, vim, helix, micro, nano, kak, emacs)
opens in a terminal tab at the line; otherwise the file opens normally.

Text fields (path bar while typing a path, inline rename, search, the palette, Options and dialog fields): a click
places the caret, dragging selects, Shift+click extends the selection, a double-click selects a word (a password field:
all of it), a triple-click the whole field. In a dialog, clicking another field moves the keyboard there.

Resting the mouse on a name or label cut off with "…" (file names in every view, sidebar, tabs, dialogs, menus) shows
its full text in a tooltip.
