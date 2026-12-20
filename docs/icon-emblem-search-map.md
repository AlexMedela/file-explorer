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
| SMB/Samba share root (local or mounted) | `folder-remote-smb.svg` -> generic cascade below | `folder-remote-smb`, then generic desktop cascade below | `folder-server`, or `folder-shared` when the built-in theme draws the server folder as the ordinary folder | Samba config and SMB/CIFS mount types; local SMB wins if a path is also configured as NFS. |
| SSH/SFTP share root (mounted) | `folder-remote-ssh.svg` -> generic cascade below | `folder-remote-ssh`, then generic desktop cascade below | `folder-server`, or `folder-shared` when the built-in theme draws the server folder as the ordinary folder | SSHFS mount type. |
| FTP share root (mounted) | `folder-remote-ftp.svg` -> generic cascade below | `folder-remote-ftp`, then generic desktop cascade below | `folder-server`, or `folder-shared` when the built-in theme draws the server folder as the ordinary folder | FTP filesystem mount types, including curlftpfs. |
| NFS share root (local export or mounted) | `folder-remote-nfs.svg` -> generic cascade below | `folder-remote-nfs`, then generic desktop cascade below | `folder-server`, or `folder-shared` when the built-in theme draws the server folder as the ordinary folder | Local exports/etab and NFS mount types. A path below the export root is not itself a share root. |
| rclone server mount root in the file pane (SFTP, FTP, SMB, WebDAV, HTTP) | as the share root of that protocol above | as the share root of that protocol above | as the share root of that protocol above | Decided by the remote's rclone type; file-pane mount roots only. Cloud row/tab icons use the rows below. |
| rclone/cloud service mount root in the file pane | `folder-cloud.svg` -> generic cascade below | `folder-cloud` and its desktop aliases, then generic desktop cascade below | `folder-shared` | Cloud services (Google Drive, OneDrive, iCloud, Dropbox, S3...) and rclone mounts of an unknown remote; folders inside a cloud root are ordinary folders. File-pane mount roots only. |
| WebDAV share root | generic cascade below | generic desktop cascade below | `folder-public` | Apache DAV directories and `davfs` mount types; no protocol-specific candidate. |
| Other detected share | generic cascade below | generic desktop cascade below | `folder-shared` | A mounted remote with no recognised protocol-specific candidate (for example 9p, AFS, Ceph, Gluster, S3, GVfs). |
| Generic network location in tab and sidebar | `network-server.svg` -> selected network icon | `network-server` aliases, then selected network icon | Built-in network icon | Both surfaces use the same helper and candidate order. |
| Mapped cloud service row/tab (rclone type in `g_cloud_types`) | `folder-cloud.svg` -> service logo | service logo (skips the `folder-cloud` folder cascade) | service logo | Google Drive, iCloud Drive, OneDrive, Dropbox, S3, Azure, Google Cloud, crypt, local; sidebar and tab share selection. |
| rclone server remote row/tab (SFTP, FTP, HTTP, SMB) | `network-server.svg` (generic icons only) -> protocol logo | `network-server` aliases -> protocol logo if none draw | protocol logo (`server`, `network`, `nas`) | System routes these generic server remotes through `network-server`; built-in and custom themes keep the protocol's logo or `network-server` override. |
| WebDAV rclone remote row/tab | `network-server.svg` -> generic network logo | `folder-remote` -> `folder-cloud` -> generic desktop cascade -> cloud logo | generic network logo | System uses the cloud fallback chain and never tries `folder-gdrive`; built-in and custom themes keep the generic network treatment. |
| Unmapped rclone type row/tab (for example `b2`, `box`, `mega`) | `folder-cloud.svg` -> generic cloud logo | `folder-remote` -> `folder-cloud` -> generic desktop cascade -> cloud logo | generic cloud logo | System uses the same fallback chain as WebDAV, never `folder-gdrive`; built-in and custom themes keep the cloud-folder/service-logo treatment. |

The **generic shared-folder cascade** is attempted in this order until one
candidate draws:

1. `folder-remote`
2. `folder-publicshare`
3. `folder-network`
4. `folder-shared`

In System mode, each folder-icon id has its own freedesktop name cascade, and
the cloud row/tab fallback has a separate chain:

1. `folder-remote`: `folder-remote` -> `folder-publicshare` -> `network-server`
2. `folder-publicshare`: `folder-publicshare` -> `folder-remote` -> `network-server`
3. `folder-network`: `folder-network` -> `network-workgroup` -> `folder-remote`
4. `folder-shared`: `folder-remote` -> `folder`
5. System cloud row/tab fallback for WebDAV and unmapped rclone types:
   `folder-remote` -> `folder-cloud` (never `folder-gdrive`).

Type-specific SMB, SSH, FTP, and NFS desktop names are exact candidates with no
generic alias; if one is missing or cannot draw, the shared-folder cascade is
tried. `folder-cloud` for file-pane mount roots keeps its existing desktop
aliases (`folder-cloud` -> `folder-gdrive` -> `folder-remote` -> `folder-network`)
before that cascade. Mapped cloud service rows/tabs skip the folder cascade
and draw their service logos directly; System WebDAV and unmapped rclone
rows/tabs use the separate `folder-remote` -> `folder-cloud` chain above.

The generic **custom** cascade uses the same order. A custom theme may provide
`folder-remote.svg`, `folder-publicshare.svg`, or `folder-network.svg` as extra
icons, and `folder-shared.svg` as a regular icon override.

Built-in themes add a final protocol name after the generic cascade instead of
stopping at `folder-shared`:

1. SMB, NFS, SSH, and FTP: `folder-server`. When the selected built-in theme
   draws `folder-server` as the ordinary folder (Symbols and Monokai),
   `folder-shared` is used instead so the row still reads as a share.
2. WebDAV (and rclone WebDAV / HTTP remotes): `folder-public`.
3. Cloud services and any other detected share: `folder-shared`.

Protocol-specific extras are still tried before this final name, so custom
themes and System keep their existing behavior. Built-in and custom icon names
use dashes (`folder-server.svg`, `folder-remote-smb.svg`); underscores are not
aliases.

Badge lookup order is independent of stacking order: share sits at the bottom,
then symbolic link, then Git or Borg.
