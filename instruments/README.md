# VGM Studio FM instruments

Open **Edit instrument → Library** on the YM2151 or YM2413 side. Search by name, original filename stem or Wave sequence such as `15 → 11 → 4`. **Load** puts the instrument in the editor for auditioning. **Apply** saves the change. The two chip folders also contain standalone Furnace instruments.

The [index](index.json) lists each file, its aliases and every source that contributed to it. A single patch can serve different musical roles. For example, the same 11 → 10 macro appears as both electric guitar and electric bass. The source references retain both names. Song IDs 31, 33 and 01 refer to *Grass Maze*, *Oily Way* and *Arsys Logo* v4. Paths with filenames are relative to the Spindizzy II album output folder.

## How the library is built

Run `python web/build_instruments.py` at the repository root with the native Studio tools installed. The builder reads the two reference arrangements, their earlier `from_fur` exports, the [85 hand-picked FUI files](../docs/PROJECT-LOG.md) and the reproducible *Arsys Logo* v4 arrangement. Automatic ROM guesses, diagnostic probes and historical song snapshots are excluded.

Names and slot prefixes do not determine equality. The comparison includes the active macros, timing, pitch, volume, release and link settings. YM2151 and custom YM2413 patches retain their operator data. ROM voices ignore inactive operator copies. A Wave macro starting immediately can replace the initial preset, but its carrier ratio still matters for pitch conversion. Every generated instrument is decoded again and checked before writing the bank.

**Custom** marks a voice that needs the writable YM2413 patch. The [Mellow Brass patch](YM2413/Custom%20-%20Mellow%20Brass.fui) is shared by three slots in *Arsys Logo*. The studio preserves performance tags inside the FUI name when needed for conversion. Filenames and editor labels omit them.
