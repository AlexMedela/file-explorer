# Changelog

## 0.16.0

**New**
- **Pin tabs** (right-click a tab > Pin tab): a pinned tab stays on the left with a pin instead of a close button, Ctrl+W, middle-click and "Close other tabs" leave it alone, and it stays pinned after a restart. Thanks to @pr83-glitch.

- **Paste as symlink** (Ctrl+M, or right-click > Paste as symlink) links the copied files into the folder; Ctrl+Shift+drag also makes links within the same folder. Undo removes them. Thanks to @pr83-glitch.

- Quick Look **text and code**: word wrap (W or the Wrap button), select with the mouse, Ctrl+A / Ctrl+C to copy; in formatted Markdown too. Thanks to @pr83-glitch.

- Quick Look **pictures** zoom with + / - or the wheel (at the pointer), 0 fits, 1 shows 1:1, double-click toggles; drag or Shift+arrows pan. Thanks to @pr83-glitch.

- Quick Look **video and audio** can **loop** (R or the loop button, remembered). Thanks to @pr83-glitch.

- While Quick Look is open, Ctrl+C / Ctrl+Shift+C copy the file / its path, and Del / Shift+Del move it to the Trash / delete it and close Quick Look. Thanks to @pr83-glitch.

- **Alt+1 / Alt+2 / Alt+3** switch to Details / List / Grid (rebindable in Options > Keyboard). Thanks to @pr83-glitch.

- **Tooltips** on the icon buttons (navigation, tabs, split, toolbar, search options, sidebar, status bar), with their current shortcut. Thanks to @pr83-glitch.

- The **preview panel** (Ctrl+I) has a header with Quick Look, Open and Close buttons, a scrollbar you can drag, the wheel over a text scrolls the text, and a double-click on its edge resets its width. Thanks to @pr83-glitch.

- The **Command Palette** has a scrollbar and a "3 / 120" count; the wheel scrolls the list and the highlight follows the pointer. Thanks to @pr83-glitch.

- **Network** in the sidebar lists this machine's own SMB, NFS and WebDAV shares (one row per folder, its protocols in the name); "Refresh network locations" in the header's menu rescans. Thanks to @juangiler.

- File icons > System: cloud remotes keep their service logos in the sidebar and tabs, and **iCloud Drive** remotes get theirs. Thanks to @juangiler.

**Fixed**
- Typing a few letters to jump to a file no longer keeps Space (Quick Look) and / or ~ (edit the path) from working a moment later. Thanks to @pr83-glitch.
- Status bar: the - / + beside the size slider are clickable, a type filter shows ("files only"), the texts no longer overlap in a narrow window, and an empty result says it's the type filter. Thanks to @pr83-glitch.
- Long folder names in the path bar no longer run under the Git chip and the Copy path button; the crumbs show the hand pointer. Thanks to @pr83-glitch and @juangiler.
- Menus in the Trash, archives and snapshots no longer offer Cut, Paste, Rename, Delete or New where they can't work, and the Trash's menu has no duplicate entries. Thanks to @pr83-glitch.
- Ctrl+Shift+click and Ctrl+Shift+arrows add a range to the selection instead of replacing it. Thanks to @pr83-glitch.
- Renaming to a name that's taken or not allowed keeps the field open with what you typed. Thanks to @pr83-glitch.
- Batch rename: its options no longer run off a narrow window, and its list scrolls with a scrollbar and Page Up / Down. Thanks to @pr83-glitch.
- Quick Look keeps its size while stepping through files instead of flickering, and the pointer no longer changes for things under it. Thanks to @pr83-glitch.
- Ctrl+F in a normal folder goes back to a name search after a contents search. Thanks to @pr83-glitch.
- The caret in a text field scrolled sideways (a long name or path) is drawn where it really is. Thanks to @pr83-glitch.
- File icons > System: cloud mount folders no longer borrow the Google Drive folder icon. Thanks to @juangiler.

## 0.15.0

**New**
- Quick Look (Space) plays **videos and songs** with a seek bar, volume and the keys K / J / L / M, and loops **animated GIF, WebP and PNG** pictures; needs mpv's libmpv installed. Thanks to @pr83-glitch.

- Quick Look shows **PDFs** page by page, with zoom, Fit width / Fit page and a page number to type; needs poppler-glib installed. Thanks to @pr83-glitch.

- Quick Look shows **Markdown** formatted (headings, lists, task boxes, quotes, tables, code; web links open on a click), the contents of **archives** as a tree with sizes, and a **font** specimen for TTF, OTF, TTC and WOFF files. Thanks to @pr83-glitch.

- **Syntax colours** for code in Quick Look and the preview pane: Python, JavaScript / TypeScript, C / C++, Rust, Go, shell, SQL, JSON, YAML and many more, scripts recognised by their `#!` line. Thanks to @pr83-glitch.

- Quick Look has an **Open** button in its header, doing what Enter does. Thanks to @pr83-glitch.

- **Noctalia** theme (Options > Theme), following the Noctalia shell's current colours. Thanks to @pr83-glitch.

- Shares and clouds wear a folder for their protocol (SMB, NFS, SSH, FTP, WebDAV, cloud), FTP and WebDAV mounts count as shares, and rclone remotes that are servers look like the share of that kind while cloud services keep their own logo. Thanks to @juangiler.

- Options > Badges > Border: a border round the app's own badges (the badge's colour darkened, the background, a colour you pick, outline only or none), thin to thick. Thanks to @juangiler.

- A tab opened from a sidebar place wears that row's icon (drives, phones, servers, clouds, backups, Home, Trash). Thanks to @juangiler.

- Git / Borg repository tags follow mounts: a drive or share mounted onto a folder in view gets its tag right away and loses it when unmounted. Thanks to @juangiler.

- `--help` lists `--pick`, the file chooser mode used by xdg-desktop-portal-termfilechooser. Thanks to @ali-falah.

**Fixed**
- Wayland is used instead of XWayland on compositors without `fifo-v1` (Umbriel and others), so the display's scale is followed and files dragged out reach Wayland apps; `SDL_VIDEODRIVER=x11` still forces XWayland. Thanks to @pr83-glitch.
- Clicking empty space hides the cursor without leaving an outline round the item clicked before, and the arrow keys go on from it; nothing unseen is opened, deleted or copied. Thanks to @zeropaulsy.
- Right-clicking a folder and opening a terminal (external or tab) opens it in that folder, not the current one.
- Borg 2 repositories from 2.0 beta 18 on are recognised again, and BorgFS mounts, remote mounts and shares are recognised through symbolic links to them. Thanks to @juangiler.
- System icons: the link and share badges use the theme's own full-colour emblems, built-in badges no longer draw a ring of the background, and a badge no longer shifts the next one on the same icon. Thanks to @juangiler.

## 0.14.0

**New**
- GNOME-style window buttons: round, in the corner and order your desktop's button layout says, and in your GTK theme's colours (Catppuccin and other themes that colour them, else Adwaita's look), like Nautilus and other GNOME apps. On by default on GNOME; Options > Appearance > Window button style switches between GNOME and Windows. Thanks to @zeropaulsy.

- Title bar: two modes, System (the desktop's own title bar) and Default (Explorer's own, the same on every desktop); Default draws minimise / maximise / close with your desktop's artwork (KDE window decoration, icon theme, else Adwaita). Thanks to @juangiler.

- Icon view: names without spaces (`ghidra_11.0.1_PUBLIC`, `steam-42700.log`) wrap onto the second line like in GNOME Files, broken after `-` and `_` or before the extension, and a name still too long is shortened in the middle so its end stays visible. Thanks to @zeropaulsy.

- Options > Context menus hides entries you don't use from the file and folder right-click menu. Thanks to @ItsZariep.

- Visit location (search results) and Follow link (symbolic links) in the right-click menu and on Ctrl+Shift+L: show the file selected in its own folder, or go to the link's target. Thanks to @ItsZariep.

- Folder badges for shared, symbolically linked and Git / Borg repository folders, on the corner of the folder artwork; Options > Badges gives each kind its own colour (grey by default) and styles the repository tag (full, icon alone or hidden). Mounted BorgFS / BorgBase repositories open as folders. Thanks to @juangiler.

- Samba and NFS shares use the icon theme's `folder-remote-smb` / `folder-remote-nfs`; with File icons > System, the badges take the desktop's own emblems.

- When the Trash can't be used (turned off, read-only or full drive), the failed card offers Delete permanently…, after asking. Thanks to @ItsZariep.

- Faster with big folders and many pictures: thumbnails read the shared thumbnail cache and decode JPEGs at reduced size with libjpeg-turbo when it's installed; repository detection, contents search, sorting by date groups, the disk usage map, drag and drop, Ctrl+P, folder sizes and text drawing do much less work, and settings, the trash, the sidebar and drive checks no longer read the disk on the UI thread.

**Fixed**
- The launcher icon comes back when switching from File Icon to Default. Thanks to @teraflop09-web and @juangiler.
- A click on an open dialog's or menu's close button over the title bar closes it instead of starting a window move. Thanks to @juangiler.
- The Connect to server dialog scrolls in a short window instead of being cut off, and its fields read Icon / Display / Name. Thanks to @juangiler.
- Cloud (rclone) remotes stay under Cloud while connecting instead of moving to Network for a moment, and only a remote's own folder wears the shared icon. Thanks to @juangiler.
- Options shows the desktop's accent next to "Desktop's accent colour", and the Blue preset stays blue with the System theme. Thanks to @juangiler.
- Dropping onto any row of an expanded folder in the tree view drops into that folder.
- The trash icon is no longer near-black on light themes, and the desktop's window-control icons are drawn as large as the built-in ones.

## 0.13.1

0.13.0 was withdrawn: its AppImage and packages closed at start. This release has everything 0.13.0 brought, and the fix.

**New**
- Custom actions in the right-click menu: `*.action` files (Nemo's `.nemo_action` files work too) add commands for the selected files, with groups, icons and conditions; Options > Actions creates and edits them in the app, shows the command that will run and says why one failed. File names are passed without a shell. See [Integration](docs/integration.md). Thanks to @ItsZariep.

- More details everywhere: new columns Date accessed, Group, Link target, CRC32 and SHA-256 (hashes of visible local files up to 1 GB, computed in the background and cached); the details panel (Ctrl+I) shows what Properties does: created / accessed, owner, group, permissions, link target and media details, scrolling when long. Thanks to @F3llFr0mTh3Sky.

- Optical drives and disc images: CDs, DVDs and Blu-rays show up under Devices (eject opens the tray); double-clicking an `.iso` / `.img` mounts it read-only, and an ISO can be browsed without mounting. Thanks to @F3llFr0mTh3Sky.

- Disk temperature and health: Devices shows a dot when a drive is hot or SMART reports a warning or failure, with the facts in its tooltip and the details panel. Thanks to @F3llFr0mTh3Sky.

- Android phones over ADB: with `adb` and `adbfs` installed, a phone with USB debugging on is listed as "‹model› (ADB)" and a click mounts its whole storage, also what MTP doesn't show. Not yet tested with many phones - reports welcome. Thanks to @F3llFr0mTh3Sky.

- An optional ribbon (Options > Appearance > Ribbon): a row of icons for common actions, grouped with dropdowns, placed above / below the path bar, at the bottom or on a side (drag its grip), with what doesn't fit in a "…" menu, wrapped or scrolled. The path bar also gets a copy-path button. Thanks to @F3llFr0mTh3Sky.

- Options > Appearance > Path as text shows the path bar as plain text; a click edits it. Thanks to @F3llFr0mTh3Sky.

- Options > Advanced > Renderer says which backend Automatic picked, e.g. "Automatic (OpenGL)". Thanks to @F3llFr0mTh3Sky.

- Only the AppImage checks for and installs updates; installs from a package manager just show the version and ask GitHub nothing. Thanks to @F3llFr0mTh3Sky.

- Tabs show where they are: a pie for Disk usage, the snapshots clock for Snapshots, the share / cloud / phone / backup icon anywhere inside one, and the sidebar's name for a place ("OCI VM", not `sftp:host=…`).

- More appearance options: the path and search fields' brightness and a transparent path bar, the navigation selection's strength and its marker, Classic or Pills tabs, a custom app icon and title bar icon (File-Icon mode uses the current file icons' folder, also for the launcher), an animated text caret, and Apply / Auto buttons that confirm with a toast. Thanks to @juangiler.

- Zooming the files with Ctrl+wheel past the smallest or largest size steps between Grid, List and Details; the drag card and transfer cards have a flat look with icons matching the view. Thanks to @juangiler.

- One Terminal executable field in Options instead of several. Thanks to @juangiler.

- A Fedora 45 repository. Thanks to @juangiler.

**Fixed**
- 0.13.0 closed right after starting ("buffer overflow detected") in the AppImage and distro packages.
- The Trash lists, restores, counts and empties items deleted on other drives too, not only those in the home trash, and a name trashed again no longer shows the earlier one's origin and date.
- The dot of the i in Properties and the bullets of lists were missing from interface icons.
- Pale icons stay readable on light sidebars and headers (coloured icon sets keep their colours), labels like the Trash's and free space have more contrast, toasts show above open dialogs, the sidebar edge is one line, and dialogs and transfers use the full-trash icon when the trash has items. Thanks to @juangiler.

## 0.12.1

**Fixed**
- With Theme "System" on a light desktop, the window opens light, not dark for a moment first. Thanks to @pr83-glitch.

## 0.12.0

**New**
- Quick Look: Space shows the file under the cursor large over the window, like macOS, Windows' Peek and GNOME's Sushi: pictures fitted to the window, text with line numbers, else its icon. ← / → go to the previous / next file, Space or Esc closes it. The preview panel moved to Ctrl+I alone. Thanks to @pr83-glitch.

- The Save dialog remembers where you saved each type of file: the next PDF starts in the folder the last PDF went to, the next photo where the last photo went. Thanks to @pr83-glitch.

- Properties of a photo (JPEG) shows its EXIF in the Media card: when it was taken, the camera and lens, the exposure (f/1.8 · 1/120 s · ISO 100 · 6.9 mm) and where (GPS coordinates), read directly, no extra tools needed.

- Properties of an archive shows what it holds: files, folders and the unpacked size (and how much it saves), counted in the background and updated as it goes, so big compressed archives don't make you wait.

- Properties has a Media card for images, videos, music and PDFs: dimensions ("1920 × 1080 pixels"), length, the video and audio codecs, frame rate, stereo / 5.1 and sample rate, a song's bit rate and title / artist / album, a PDF's pages, title and author. Image sizes are read directly; the rest through `ffprobe` (ffmpeg) and `pdfinfo` (poppler) when they're installed, in the background. Thanks to @pr83-glitch.

- Theme > System can use any theme: Options > Appearance > **Light theme** and **Dark theme** pick the ones it switches between as the desktop goes light or dark (Light and Dark by default). Thanks to @pr83-glitch.

- The Snapshots view lists Timeshift snapshots in rsync mode too (on any drive, e.g. ext4), with when each was taken, its comment and its tags (daily, boot…). Timeshift snapshots of either mode now also show up next to Snapper's (a Tool column then says which took each), and can be created or deleted from the view: Timeshift runs as administrator and asks for the password each time. Thanks to @teraflop09-web.

- Browse BorgBackup repositories: folders that are Borg repositories (Borg 1, and Borg 2 beta) get a "Borg backup" pill; opening one shows its backups as dated folders, read-only (through `borg mount`, which needs borg's FUSE support, e.g. `python-pyfuse3`). Encrypted repositories ask for the passphrase, which can be kept in the system keyring. Inside a backup, "Compare with now" and "Restore…" work like in snapshots; copy or drag out anything else. Repositories in SFTP folders are read by borg on the server. "Add to sidebar" keeps a repository under a new Backups section, with its own name and icon, opened with a click; Borg 2 ones can stay mounted until you quit. Thanks to @teraflop09-web.

- Run AppImages, programs and scripts: opening an executable file asks "Run", "Run in terminal", "Open" (scripts, also `.sh` files without `#!`) or "Cancel", with "Don't ask again" (Options > Behaviour > Programs). A downloaded AppImage without the executable bit offers "Make executable and run". Right-click > Run / Run in terminal too.

- Compress to tar.xz, tar.zst and 7z as well as ZIP and tar.gz: right-click > Compress to lists the formats, and Custom… picks the archive's name, its format and how hard to compress (Fast / Normal / Best, or the exact level), remembered for next time. xz and zstd use every core. Thanks to @teejee2008.

- "Folders first" can be turned off, to mix folders and files (Sort menus, Options > Views); with it on, Group by date puts the folders in their own group on top. The toolbar's sort button offers the same choices as the right-click Sort by. Thanks to @teraflop09-web.

- A refreshed look: the colours and accent follow the desktop's light / dark setting (KDE colour schemes too); Options > Appearance can unify the surfaces, make the sidebar, header, file area, preview and status bar lighter or darker, hide the separator lines, set the selection's strength and the scrollbar colour; tabs come as cards or pills and their row hides while a panel has one tab; the window buttons sit in the tab row, with the "Explorer" label and logo optional; Views, Sort by and Group by are submenus; text fields select with the mouse and long labels show in full on hover. Thanks to @juangiler.

- Network lists saved servers, mounted shares, the SMB / NFS shares of this computer and rclone remotes together; a server can be connected through GVfs, KDE's KIO Fuse or a system mount, remembered per server, and stays listed to reconnect after unmounting. Thanks to @juangiler.

- Smooth scrolling everywhere: Options, Properties, Open with, menus, Quick Look text and the rename list ease like the file panes; a quick run of wheel notches scrolls further each time, and a touchpad follows the fingers and glides on after a flick.

- Compare with… opens a small dialog with both folders: the other one can be typed or edited, with folder suggestions as you type, instead of a fixed list of tabs and recent folders.

- Menu switches with an icon (View, Features, Cloud's Connect at login…) show "on" by turning the icon accent-coloured instead of a check mark.

**Fixed**
- Inside a Timeshift snapshot the bar with "Compare with now" and "Restore…" shows, as it does for Snapper and ZFS.
- Dragging files to other apps on Wayland: a drag can switch workspaces (Super / Alt hands it to the desktop, so a workspace shortcut no longer drops it where the pointer is), and after a drop into an app that never says it's done, clicks no longer start a selection box that follows the mouse (Esc also ends such a drag). Thanks to @pr83-glitch.
- In the Save dialog (when used as the system file chooser), Ctrl+L / F6 edits the path while the file name has the keyboard, and Alt+←/→/↑, Ctrl+H and F5 work there without losing the typed name. Thanks to @pr83-glitch.
- In the Save dialog, selecting a file puts its name in the file name field (its name without the extension selected), to save over it or name the new file after it; a name typed afterwards stays until another file is selected. The name can also be a path (`sub/name`, as a file in the tree view fills in, or a full one) into a folder that exists. Thanks to @pr83-glitch.
- Extract here with several archives selected unpacks every one of them (each into its own folder), not only the last one clicked; the menu says how many. Thanks to @pr83-glitch.
- With the terminal panel (F4) open, the status bar keeps the folder's item count, size slider and view buttons (it showed the terminal's details over them, while clicks still went to the hidden buttons), and a prompt that starts with an empty line (starship's `add_newline`) starts on the panel's top row.
- On small or scaled screens (e.g. 200% on a Surface) a window snapped to half the screen fits: the minimum window size is capped at half the display. Thanks to @zeropaulsy.
- Empty Trash works whichever panel is active and its icon shows whether the trash is full; a cancelled copy or move stays at the progress it reached, marked cancelled; failed compressions say why and leave no half-written archive, and non-ASCII names inside archives are kept; the free space of `/` is right; network mounts whose path has spaces no longer show up twice; text on Vulkan no longer flickers or garbles. Thanks to @juangiler.
- Split right / down no longer squeezes a panel below a usable size: the split goes to a panel that has room, or the button dims and says so when none has.
- The search field in Options no longer looks active as soon as it opens: it takes the keyboard when clicked or typed into.
- No more silent quits when a helper program (an archiver, `ffprobe`…) exits before it has read everything sent to it.
- The AppImage shows its icon in file managers and AppImage catalogs.

## 0.11.2

**New**
- Rounded window corners and a drop shadow, like GTK apps (Options > Appearance > Rounded corners, off by default, takes a restart). Square and without shadow when maximised or snapped. On X11 it needs a compositor. Thanks to @zeropaulsy.
- Open folders with other apps: right-click a folder → "Open with…", or empty space → "Open this folder with…" for the folder you are in, to open a project in your editor, terminal or game engine. The app starts inside the folder. "Open with" is a submenu (also for files): the apps you picked for that type before through "Other app…" come first, then the apps for that type. Thanks to @pr83-glitch.
- The terminal panel has a close button (×, top right) and a "Hide terminal panel" entry in its right-click menu, so it can be closed without F4. Thanks to @pr83-glitch.

**Fixed**
- "Open in external terminal" opens in that folder with every terminal, also Ghostty and terminals that hand the window to one already running (the folder is passed with the terminal's own option, e.g. `--working-directory`). Thanks to @pr83-glitch.
- The scrollbars in Options, Open with and Properties can be dragged (and clicking beside the thumb jumps a page), not only scrolled with the wheel. Thanks to @juangiler.

## 0.11.1

**New**
- Ctrl+wheel over the files makes them bigger or smaller and keeps the view, instead of switching between Details, List and icons. Details and List get bigger icons (with thumbnails from 32 px) and taller rows; the grid's icons grow in finer steps. A size slider in the status bar, next to the view buttons, does the same. Each view keeps the size you last picked for it (also in new tabs and after a restart) until you change it.
- A ⋯ button next to the type filter opens the folder's menu (new folder, paste, view, sort, properties…), handy when the folder is so full there's no empty space left to right-click. Its "Properties", "Copy path", "Pin this folder" and "Paste" are about the folder itself, also when something is selected.

**Fixed**
- Dragging files out to other apps on X11 (LXQt, Xfce, MATE, ...) when the press on the file is also the click that brings the window to the front: the drag no longer stops at the window's edge and lands in the wrong app, or nowhere.
- Folders on network drives (SSH/SFTP, SMB, NFS, cloud) get their sizes too instead of showing "…" forever. In SSH folders the server measures them itself (one quick `du` over the connection); elsewhere they're counted in the background by one gentle thread. A folder that can't be measured shows "—". Thanks to @pr83-glitch.

## 0.11.0

**Changed**
- The automatic renderer is OpenGL: resizing the window no longer lags behind the pointer, and fewer blinks. `renderer=vulkan` in the settings file brings Vulkan back (it can take less memory on Mesa).

**New**
- Starting File Explorer again from the app menu or a dock opens a new window instead of bringing the old one to the front (a window hidden in the tray still comes back). Folders opened from other apps still become tabs in the running window.
- The card next to the pointer while dragging shows what you're dragging: up to three items with their icons and names, "+ N items" for the rest, and what the drop will do.
- The pointer turns into a grabbing hand as soon as you drag files, a tab or a sidebar place (from your cursor theme).
- Drag files out of the window into other apps: upload in a browser or chat app, open in an editor, drop into another file manager (move / copy / link by the same keys and drop setting). Flatpak and Snap apps get the files through the desktop's document portal. The item card keeps following the pointer outside the window. Works on Wayland and X11.
- Terminal panel (F4), like Dolphin's: a shell under the folder, one per tab, that follows the folder both ways - open a folder and the shell goes there (quietly in bash, zsh and fish: the prompt just updates, nothing is typed), `cd` in the shell and the folder follows. Ctrl+Shift+F4 moves the keyboard between them; drag the line above it to resize; tabs that had it open get it back after a restart. Terminal tabs moved to Shift+F4.
- Dropping files can ask what to do: turn on Options > Behaviour > "Ask what to do when dropping files" for a Move / Copy / Link here menu after each drop. Ctrl+Shift while dropping makes links.
- Options > Updates: the version, how this copy updates, and "Check now". The AppImage updates itself: a card offers a new version once, "Update now" downloads and checks it, "Restart now" switches to it (or turn on downloading by itself).

**Fixed**
- No more blink when opening a folder or going back up through the address bar: the list switches once, with sizes and dates already filled in.

## 0.10.1

**New**
- The file chooser shows the Cloud section too: open from or save to an rclone remote directly.
- Tree view: right-click a folder to create a new folder or file inside it.
- Persian, Arabic and Hebrew names read right to left with joined letters; Indic scripts and combining marks are shaped properly.

**Fixed**
- Less blinking: refreshes keep folder sizes and scroll position, and X11 no longer bypasses the compositor.
- The taskbar icon no longer turns into the app's name on LXQt, and window titles with non-ASCII characters reach X11 panels.

## 0.10.0

**Changed**
- Views stay with the tab while browsing, and new tabs open in the default view. To get the old behaviour back (each folder keeps its own view), turn it on in Options.

**New**
- Paste a copied image (a screenshot, or "Copy image" in a browser) into the current folder as a new file.
- Drag folders onto a panel edge to open them in a new split, or onto the empty part of a tab bar to open them as tabs.
- Git status in SFTP folders and on sshfs mounts: git runs on the server over ssh. Connecting with a password or passphrase works without an ssh agent.
- Tree view: Ctrl+V pastes into the selected folder, a selected row drags the whole selection, and items can be dropped onto the tab's own folder.
- A hand pointer over everything clickable and an I-beam over text fields.

**Fixed**
- Disk usage of `/` on btrfs measures the other subvolumes (`/home`, ...) again.
- Disk usage of a compressed btrfs drive also shows how much it really takes up on disk.
- Folders on `/proc`, `/sys` and other kernel filesystems show no size instead of 128 TiB.
- Drives appear in the sidebar right away instead of after the phone scan.
- Resizing a column moves only the edge you grab.
- A saved server whose address includes a folder opens that folder instead of the server's root.
- Clicking a drive's usage bar opens the drive, and the bar no longer grows on hover.

## 0.9.0

First public release.
