# Icon and emblem search map

This table records the complete name-by-name cascade for badges, shared folders,
and network/cloud locations. A folder candidate is used only if it can actually
draw; a missing or unavailable candidate does not stop the cascade. **Custom**
means a selected custom file icon theme; **Desktop** means File icons > System;
**Built-in** is the app's own artwork.

Custom themes are read from `$XDG_CONFIG_HOME/file-explorer/icons/<Theme>/` (or
`~/.config/file-explorer/icons/<Theme>/`) as flat `.svg` files. Filenames are
lower-cased before matching, so spelling case does not matter. A selected custom
theme always wins before any desktop or built-in badge.

Desktop names are looked up by `sysi_lookup()` in the selected desktop theme
under `$XDG_DATA_HOME/icons`, `~/.icons`, and each `$XDG_DATA_DIRS/icons`,
following theme inheritance and closest size, then `hicolor`, then
`/usr/share/pixmaps`. The desktop link emblem keeps its own colours even with a
picked badge colour; the share badge is tinted by its picked colour. Desktop
folder icons use the theme's colours.

For badges, custom filenames are alternatives rather than a priority list: the
theme loader takes the first matching `.svg` found in the theme directory. A
theme should provide only one filename per badge to avoid depending on directory
order. Folder icon rows below are ordered candidates; the next candidate is
tried if the previous one is unavailable or cannot draw.

| Thing | Custom filenames (alternatives; first match wins) | Desktop names, in order (System only) | Built-in fallback | Folder / search method |
| --- | --- | --- | --- | --- |
| Symlink badge | `emblem-symbolic-link.svg` | `emblem-symbolic-link` -> `emblem-symbolic-link-symbolic`. The stale `symbolic-link` name is **not tried**. | Lucide link arrow | Custom theme folder direct load -> desktop badge lookup -> built-in. The desktop emblem keeps its own colours even with a picked badge colour. |
| Share badge | `emblem-shared.svg` or `emblem-symbolic-share.svg` | `emblem-shared` -> `emblem-shared-symbolic` | Built-in share icon | Custom theme folder direct load -> desktop badge lookup -> built-in. The badge follows its picked colour. `emblem-shared.svg` is claimed by share before the Borg alternatives. |
| Git badge | `emblem-git.svg` | none (no desktop name is consulted) | Bundled orange Git logo | Custom theme folder direct load -> built-in. An installed desktop `emblem-git.svg` is not used. |
| Borg badge | `emblem-borg.svg`, `backup.svg`, `emblem-mounted.svg`, `emblem-synchronizing.svg`, `emblem-shared.svg`, `emblem-backup.svg`, or `emblem-history.svg` | none (no desktop name is consulted) | Lucide rotate-ccw-clock mark | Custom theme folder direct load -> built-in. `emblem-shared.svg` is consumed by the share badge first, so it cannot become a Borg emblem. |
| SMB/Samba share root | `folder-remote-smb.svg` (a share configured here) -> generic cascade below | `folder-remote-smb` (configured here or mounted), then generic desktop cascade below | generic cascade below | Samba config and SMB/CIFS mount types; local SMB wins if a path is also configured as NFS. |
| NFS share root | `folder-remote-nfs.svg` (an export configured here) -> generic cascade below | `folder-remote-nfs` (exported here or mounted), then generic desktop cascade below | generic cascade below | Local exports/etab and NFS mount types. A path below the export root is not itself a share root. |
| SSH/SFTP share root (mounted) | generic cascade below | `folder-remote-ssh`, then generic desktop cascade below | generic cascade below | SSHFS mount type. |
| FTP share root (mounted) | generic cascade below | `folder-remote-ftp`, then generic desktop cascade below | generic cascade below | FTP filesystem mount types, including curlftpfs. |
| rclone/cloud root | generic cascade below | `folder-cloud` and its desktop aliases, then generic desktop cascade below | generic cascade below | Cloud remote roots and rclone mounts; folders inside a cloud root are ordinary folders. |
| WebDAV share root | generic cascade below | generic desktop cascade below | generic cascade below | Apache DAV directories and `davfs` mount types; no protocol-specific candidate. |
| Other detected share | generic cascade below | generic desktop cascade below | generic cascade below | A mounted remote with no recognised protocol-specific candidate (for example 9p, AFS, Ceph, Gluster, S3, GVfs). |
| Generic network location | Sidebar: `network-server.svg` -> selected network icon. Tab: selected network icon | `network-server` aliases, then selected network icon (sidebar and tab) | Sidebar: the desktop theme's `network-server` -> selected network icon. Tab: selected network icon | |
| Cloud location | Sidebar: `folder-cloud.svg` -> provider icon. Tab: provider icon | `folder-cloud` aliases -> generic desktop cascade (sidebar and tab) | Sidebar: the desktop theme's `folder-cloud` -> provider icon. Tab: provider icon | Sidebar-only dimming and status dots remain. |

The **generic shared-folder cascade** is attempted in this order until one
candidate draws:

1. `folder-remote`
2. `folder-publicshare`
3. `folder-network`
4. `folder-shared`

In System mode, each folder-icon id has its own freedesktop name cascade:

1. `folder-remote`: `folder-remote` -> `folder-publicshare` -> `network-server`
2. `folder-publicshare`: `folder-publicshare` -> `folder-remote` -> `network-server`
3. `folder-network`: `folder-network` -> `network-workgroup` -> `folder-remote`
4. `folder-shared`: `folder-remote` -> `folder`

Type-specific SMB, SSH, FTP, and NFS desktop names are exact candidates with no
generic alias; if one is missing or cannot draw, the shared-folder cascade is
tried. `folder-cloud` keeps its existing desktop aliases before that cascade.

The generic **custom** and **built-in** cascade uses the same order. A custom
theme may provide `folder-remote.svg`, `folder-publicshare.svg`, or
`folder-network.svg` as extra icons, and `folder-shared.svg` as a regular icon
override; the built-in sets end on their own `folder-shared`. Only System icons
give a share a folder by its protocol: the built-in and custom sets keep one
shared-folder look for every share (a Samba / NFS share configured on this
machine still takes a custom theme's `folder-remote-smb.svg` / `folder-remote-nfs.svg`).
Icon names use dashes (`folder-remote-smb.svg`); underscores are not aliases.

Badge lookup order is independent of stacking order: share sits at the bottom,
then symbolic link, then Git or Borg.
