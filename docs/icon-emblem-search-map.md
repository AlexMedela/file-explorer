# Icon and emblem search map

This table records the complete name-by-name cascade for the badges and for
share folder icons. The first match wins. **Custom** means a selected custom file
icon theme; **Desktop** means File icons > System; **Built-in** is the app's own
artwork.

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

Custom filenames are alternatives, not a priority list: the theme loader takes
the first matching `.svg` found in the theme directory. A theme should provide
only one filename per badge to avoid depending on directory order.

| Thing | Custom filenames (alternatives; first match wins) | Desktop names, in order (System only) | Built-in fallback | Folder / search method |
| --- | --- | --- | --- | --- |
| Symlink badge | `emblem-symbolic-link.svg` | `emblem-symbolic-link` -> `emblem-symbolic-link-symbolic`. The stale `symbolic-link` name is **not tried**. | Lucide link arrow | Custom theme folder direct load -> desktop badge lookup -> built-in. The desktop emblem keeps its own colours even with a picked badge colour. |
| Share badge | `emblem-shared.svg` or `emblem-symbolic-share.svg` | `emblem-shared` -> `emblem-shared-symbolic` | Built-in share icon | Custom theme folder direct load -> desktop badge lookup -> built-in. The badge follows its picked colour. `emblem-shared.svg` is claimed by share before the Borg alternatives. |
| Git badge | `emblem-git.svg` | none (no desktop name is consulted) | Bundled orange Git logo | Custom theme folder direct load -> built-in. An installed desktop `emblem-git.svg` is not used. |
| Borg badge | `emblem-borg.svg`, `backup.svg`, `emblem-mounted.svg`, `emblem-synchronizing.svg`, `emblem-shared.svg`, `emblem-backup.svg`, or `emblem-history.svg` | none (no desktop name is consulted) | Lucide rotate-ccw-clock mark | Custom theme folder direct load -> built-in. `emblem-shared.svg` is consumed by the share badge first, so it cannot become a Borg emblem. |
| SMB share folder icon | `folder-remote-smb.svg` -> `folder-remote.svg` -> `folder-publicshare.svg` -> `folder-network.svg` -> `folder-shared.svg` | `folder-remote-smb`, then the generic cascade below | Ordinary `folder.svg` plus the share badge | Custom theme folder direct load -> desktop theme lookup -> ordinary folder icon. A themed share icon suppresses the share badge. |
| NFS share folder icon | `folder-remote-nfs.svg` -> `folder-remote.svg` -> `folder-publicshare.svg` -> `folder-network.svg` -> `folder-shared.svg` | `folder-remote-nfs`, then the generic cascade below | Ordinary `folder.svg` plus the share badge | Custom theme folder direct load -> desktop theme lookup -> ordinary folder icon. A themed share icon suppresses the share badge. |
| WebDAV/public share folder icon | `folder-remote.svg` -> `folder-publicshare.svg` -> `folder-network.svg` -> `folder-shared.svg` | generic cascade below | Ordinary `folder.svg` plus the share badge | Custom theme folder direct load -> desktop theme lookup -> ordinary folder icon. A themed share icon suppresses the share badge. |

The **generic desktop cascade** used by the last three rows comes from asking
the folder-icon ids in order, each with its own freedesktop names:

1. `folder-remote`: `folder-remote` -> `folder-publicshare` -> `network-server`
2. `folder-publicshare`: `folder-publicshare` -> `folder-remote` -> `network-server`
3. `folder-network`: `folder-network` -> `network-workgroup` -> `folder-remote`
4. `folder-shared`: `folder-remote`

The generic **custom** cascade has the same id order, with `folder-shared.svg`
last. A custom theme may therefore override `folder-remote.svg`,
`folder-publicshare.svg`, `folder-network.svg`, or `folder-shared.svg` directly;
they are loaded as ordinary icon overrides and win in that order.

Badge lookup order is independent of stacking order: share sits at the bottom,
then symbolic link, then Git or Borg.
