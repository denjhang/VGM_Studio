# VGM Studio project log

## 2026-12-26 — Start YM2413 conversions with the hand-tuned library

The [Oily Way audition folder](../out/Spindizzy_II/33%20Oily%20Way/ins/) contains **85 hand-picked FUI files** at its top level. The author auditioned all 210 ordered pairs of different ROM patches (15 × 14). The files retain 73 distinct opening pairs, including variations in articulation. Of the 85 files, 83 have two Wave steps and two have three. The [audition index](opll-patch-corpus.json) records all 137 rejected pairs. Keep this collection separate from the song exports in `from_fur/`.

For each new song, start with the paired YM2151 and YM2413 instruments from *Grass Maze* and *Oily Way*, then search the full audition collection. Compare the attack, sustained tone, release and level in context. Keep the complete Wave, volume, pitch, timing and percussion settings together. Read the macro from the file because a filename can disagree with its contents.

Use custom patch 00 when the saved sounds leave a specific gap. The YM2413 can switch that patch over time. All simultaneous users share one set of registers.

### Library inventory

The [renamed library](../instruments/) maps 212 input records to 148 playable FUI files, including 34 YM2151 and 114 YM2413 voices. It includes the 85 audition files, 72 source and target slots from the two reference songs, 37 earlier exports from their `from_fur` folders and 18 slots from *Arsys Logo* v4. Keep the original projects intact so their slot references remain valid.

The lead, echo and coda in *Arsys Logo* share [Custom - Mellow Brass](../instruments/YM2413/Custom%20-%20Mellow%20Brass.fui). Its eight YM2413 registers are `21 21 26 07 71 F1 81 4F`. Keep the **Custom** prefix in the filename and library name for patch 00.

### Zoom Up v3

Labeled all 35 source slots. FM5 moves from Saw Brass at 29.89 s to Brass Fifth at 33.16 s, Electric Guitar at 35.03 s, Electric Guitar - Fast Release at 37.37 s and Saw Brass again at 38.76 s. FM7 doubles the line. FM6 plays a delayed version and later switches to percussion. Slot changes drive the track labels, while note selection controls the editor. The YM2413 VGM remains byte-identical to v2.
