# VGM Studio FM instruments

Open **Edit instrument → Library** on the YM2151 or YM2413 side. Search by name, original filename stem or Wave sequence such as `15 → 11 → 4`. **Load** updates the selected slot and the project saves the edit automatically. The two chip folders also contain standalone Furnace instruments.

## Reuse the white noise kit

Search for **White Noise** for all eight sounds, or **Quadrant** for the four FM2 variants from track 08. Each uses a fixed G3 and changes ROM patch 06 to 04 with the key held. The pitch changes and volume sequence belong to the instrument. The source notes keep their original pitch.

| Source | Instrument | Arpeggio | Volume at 60 Hz |
| --- | --- | --- | --- |
| 03 Paradise v173 FM6 | White Noise SD | 0 58 59 | 13 13 12 11 10 0 |
| 05 CLUSTER v7 FM2 | White Noise Hat | 0 58 59 | 13 13 8 4 0 0 |
| 08 Quadrant 2 v221 FM2 | WN Tick | 0 58 59 | 0 14 9 0 |
| 08 Quadrant 2 v221 FM2 | WN Snap | 0 54 55 | 0 14 12 10 8 6 4 0 |
| 08 Quadrant 2 v221 FM2 | WN Mid | 0 58 59 | 0 14 13 12 12 11 11 0 |
| 08 Quadrant 2 v221 FM2 | WN Low | 0 57 58 | 0 14 13 13 12 12 11 10 10 9 9 8 |
| 09 Ramp Run v8 FM2 | Closed Hat | 0 58 59 | 0 14 7 0 |
| 09 Ramp Run v8 FM2 | Open Hat | 0 58 59 | 0 13 11 9 8 7 6 5 4 3 0 |

Studio can use a gap before the note for the silent first tick of the four Quadrant voices and Closed Hat. **Load** restores that slot setting from the index. Standalone FUI files carry the instrument macros only. On a busy channel, compare White Noise Hat for a soft percussive onset.

The [index](index.json) lists each file, its aliases and every source that contributed to it. A single patch can serve different musical roles. For example, the same 11 → 10 macro appears as both electric guitar and electric bass. The source references retain both names. Song IDs 31, 33 and 01 refer to *Grass Maze*, *Oily Way* and *Arsys Logo* v4. Paths with filenames are relative to the Spindizzy II album output folder.

## How the library is built

Run `python web/build_instruments.py` at the repository root with the native Studio tools installed. The builder reads the two reference arrangements, their earlier `from_fur` exports, the [85 hand-picked FUI files](../docs/PROJECT-LOG.md), the reproducible *Arsys Logo* v4 arrangement and the exported FUI files pinned in `NOISE`. Paths beginning with `out/` are relative to the repository root. For a new approved variation, pin its exported FUI, source slot and pre-roll setting, rebuild and check its decoded macros before reusing it.

Names and slot prefixes do not determine equality. The comparison includes the active macros, timing, pitch, volume, release and link settings. YM2151 and custom YM2413 patches retain their operator data. ROM voices ignore inactive operator copies. A Wave macro starting immediately can replace the initial preset, but its carrier ratio still matters for pitch conversion. Every generated instrument is decoded again and checked before writing the bank.

**Custom** marks a voice that needs the writable YM2413 patch. The [Mellow Brass patch](YM2413/Custom%20-%20Mellow%20Brass.fui) is shared by three slots in *Arsys Logo*. The studio preserves performance tags inside the FUI name when needed for conversion. Filenames and editor labels omit them.
