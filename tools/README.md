<!--
  Project: Wyrm OS
  Date: 2026-12-03
  Authors: kwan, oda, sokpheng001
-->

# `tools/`

Host tools used by the build (compiled with the host's C compiler into `build/host/`).

- `mkdisk.c`: makes the bootable PC disk image for `make BOARD=pc image`. The disk has a GUID
  Partition Table (UEFI 2.10, chapter 5) with a protective MBR and a backup table at the end,
  and one EFI system partition from 1 MiB, formatted FAT32, holding the given files in
  folders. The same inputs give the same image (fixed GUIDs, serial number and dates).
  Usage: `mkdisk IMAGE SIZE_MIB DEST=SOURCE...`.

- `mkvhd.c`: turns that image into a fixed-size VHD for VirtualBox (`wyrm-pc.vhd`), from
  Microsoft's Virtual Hard Disk Image Format Specification 1.0: the sectors unchanged, then a
  512-byte footer with the size, the CHS geometry from the specification's appendix, a
  checksum and a unique ID hashed from the image (new for each image, the same for the same
  image). Usage: `mkvhd IMAGE VHD`. Checked by `tests/vhd_test.sh`.
- `mkstroke.c`: the letter skeletons of Wyrm Sans (lines, quadratic curves and superellipse
  bowls) and the program that flattens them into `lib/stroke_font.c`: the fixed-width
  Wyrm Sans for the console and the proportional families (Wyrm Sans, Wyrm Rounded, Wyrm
  Serif, whose serifs are hairlines: strokes half as wide, and Wyrm Simple), each glyph moved and given its
  advance.
  Usage: `make stroke-font` (or `mkstroke OUTPUT.c`). `tests/stroke_test.sh` fails if the
  committed file differs from what it makes.
- `mkfont.c`: a Wyrm OS font family and weight as a TrueType file (.ttf) for other
  systems, from the same stroke data the kernel draws with: the outline around the ink
  the kernel's strokes cover, traced on a 2-unit grid (marching squares) and simplified to
  straight lines within 0.75 units (Douglas-Peucker), so no two contours overlap. Usage:
  `make fonts` (all eight in `build/fonts/`) or `mkfont sans|rounded|serif|simple
  regular|bold OUT.ttf`. Checked by `tests/mkfont_test.sh` with fontTools, against the
  kernel's own drawing.
- `mkzip.py`: packs files into a zip that is the same byte for byte each time (fixed
  date, one folder); `make fonts-zip` uses it for `build/wyrm-fonts.zip`, the fonts with
  `fonts/README.md` and `fonts/OFL.txt`, which `.github/workflows/release.yml` attaches
  to the GitHub release of every version tag.
- `slhsign.c`: the boot chain's SLH-DSA-SHAKE-256s keys and signatures, with the same
  `lib/slhdsa.c` the loader verifies with. `slhsign keygen PUBLIC SECRET` makes a key pair
  from `/dev/urandom` (the secret key file is mode 0600 and never overwritten);
  `slhsign sign SECRET FILE SIG` signs a file deterministically with the context
  "Wyrm OS kernel"; `slhsign verify PUBLIC FILE SIG` exits 0 only for a valid signature;
  `slhsign pubkey-c PUBLIC OUT` writes the public key as C source, which the `pc` build
  compiles into the loader. The `pc` build signs the kernel with it (`board/pc/README.md`).
  Secret keys must never be committed. Checked by `tests/slhsign_test.sh`.

`tests/gpt_test.sh` checks the kernel's GPT reader on images it makes. The FAT32 test disk is
made by `tests/mkfat32.c`.
