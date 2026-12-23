<!--
  Project: Wyrm OS
  Date: 2026-12-23
  Authors: kwan, oda, sokpheng001
-->

# Wyrm OS fonts

The four font families of Wyrm OS, each in Regular and Bold, as TrueType files you can
install on macOS, Windows and Linux. They are made from the same letter data the
system draws its own text with (`tools/mkfont.c`).

| Family | Files | Character |
|---|---|---|
| Wyrm Sans | `sans-regular.ttf`, `sans-bold.ttf` | the system font: clear, flat stroke ends |
| Wyrm Rounded | `rounded-regular.ttf`, `rounded-bold.ttf` | round stroke ends, rounder bowls |
| Wyrm Serif | `serif-regular.ttf`, `serif-bold.ttf` | round bowls, fine hairline serifs |
| Wyrm Simple | `simple-regular.ttf`, `simple-bold.ttf` | circles and straight lines, a light stroke |

They cover the printable ASCII characters (space to `~`).

## Installing

- **macOS:** double-click a file and choose *Install Font* (Font Book).
- **Windows:** right-click a file and choose *Install* (or *Install for all users*).
- **Linux:** copy the files to `~/.local/share/fonts/` and run `fc-cache -f`.

## Building them yourself

`make fonts` builds all eight in `build/fonts/`; `make fonts-zip` packs them with this
file and the licence as `build/wyrm-fonts.zip`, the file attached to each release.

## Licence

Copyright 2025 Kim Enterprise. The fonts are licensed under the SIL Open Font License, Version 1.1 (`OFL.txt`): free to
use, study, change and share, also bundled with other software, but not sold on their
own. Documents made with them are not affected by the licence.
