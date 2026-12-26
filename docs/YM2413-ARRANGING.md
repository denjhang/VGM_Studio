# Arranging for nine YM2413 channels

This is the workflow used for *Zoom Up* from *Spindizzy II*. It records the decisions made during listening sessions and the checks that made them reproducible. Patch numbers, pitches and gains below belong to this arrangement. Treat them as starting points for the next song.

## Start with the part each channel plays

1. Keep the source VGM intact. Mark attacks, releases, held pitch changes, bends and vibrato. Keep continuous pitch movement attached to the note that produced it.
2. Identify the instrument at each attack using the FM parameters and the saved FUI library. Check the audible carriers, algorithm, multipliers, envelopes and level. A channel name alone is ambiguous. FM6 plays a brass echo, a fifth, guitar and percussion at different times.
3. Try the author's saved patch combinations and ROM presets first. Compare an isolated attack, a sustained note and the full mix. A good solo sound may disappear under the rhythm section. Preserve the version that won the listening comparison.
4. Allocate all nine channels as melodic voices. Never enable rhythm mode in this arrangement. Check every write to register `0x0E` for a clear bit 5. FM7 through FM9 remain available for any instrument, including pitched drums, echoes and harmony.
5. Reserve a writable patch only where it improves the result. All channels using preset 00 share its current definition. Check overlapping gates and releases before reloading it. The patch sequence inside a sounding note also matters. Audition the sequence from key-on.

## Build drums from patch changes

Keep the hit time and accent. Choose the target kit's pitch, patch order, attenuation envelope and gate together. An imported FM sweep can turn a noise transient into a whistle. Begin with a fixed note for hats. Add pitch steps only when the kit needs them for its texture. A controlled snare or kick envelope can still use pitch changes.

| Listening correction | Decision in v24 | Check |
| --- | --- | --- |
| Snare wires sounded pitched | Keep the v20 Grass Maze SD2 body on FM4 and the short SD2-HF layer on FM9. | Compare the roll at 6.52–7.30 s against v21 and v22. Match the gate and noise tail. |
| FM6 chirped before the chorus | Use the FM4 hat's 06 → 04 patch sequence at a fixed A6. The regular FM4 hat starts at A♯6. Retain the FM6 kick. | Solo FM6 at 56.2–61.75 s. Check one frequency setup per low hat and listen again with FM4. |
| The second snare started with a five-octave drop | Reuse the short SD2 body at A3 on FM6. FM4 uses B3. Keep the SD2 pitch envelope and remove the previous 58-semitone jump. | Compare the paired hits near 57.7 s. End each gate after six 60 Hz ticks. |
| The interlude lost the high snare layer | Route both snare sources to FM9. Replacing the body alone left FM6 without its linked attack in v23. | Check all 90 FM4 hits and all 40 FM6 hits for sample-aligned FM9 attacks. |

When a hit still sounds pitched, sweep nearby fixed notes while holding the patch sequence and gate constant. Compare transient level and the strength of any ringing tone. Then match the level in context. Do not transpose the whole drum channel just to fix one patch.

## Turn audible FM intervals into notes

Inspect the YM2151 carrier multipliers alongside a spectrum of a held note. Check whether the apparent interval follows the played pitch across several notes. A modulator ratio alone does not establish a harmony. In the Saw Brass patch, algorithm 5 and carrier multipliers 4, 4 and 2 suggested an octave layer. The listening test favored keeping both registers.

| Part | FM5 | FM6 | FM7 | FM9 |
| --- | --- | --- | --- | --- |
| Ordinary brass | Lead | Quieter echo | Lead −12 semitones | Available between linked snare hits |
| Fifth passage | Lead | Lead −5 semitones | Lead −12 semitones | Takes the fifth when FM6 plays drums |

The fifth is seven semitones above the **lower** octave. Relative to the lead it is −12 + 7 = −5. Use plain ROM 07 Trumpet for these brass notes. Align the fifth's attacks and releases to the lead. Shorten a conflicting echo before sacrificing the fifth. In v24 FM6 plays 12 fifths, FM9 plays 74 and FM8 covers 14 when FM9 plays a snare. The same principle applies to guitar. Keep the melody clear and assign extra partials to a quieter double.

Treat a layered drum as a pair of voices when planning the arrangement. A single FUI link on the high layer can miss an alternate drum source. The additional project operation `{"op":"fm9Layer","slot":"ch6ins8","midi":57,"volume":14,"ticks":6}` follows that imported slot through moves and deletions. The compiler rejects overlapping FM9 notes. Resolve the conflict in the arrangement, then compare the final register stream and full mix.

## Mix in three passes

* **Note volume** preserves accents, articulation and phrase dynamics. Adjust individual attacks or a selected passage here.
* **Instrument gain** corrects a particular project slot wherever it plays. FM5's guitar can come forward without lifting its brass. Two slots using the same ROM number can have different gains.
* **Track gain** places the whole channel in the arrangement. Use this when all roles on that track need the same correction.

Keep these values separate in the project. For each sounding volume write, subtract the sum of the note edit, slot gain and track gain from attenuation, then clamp once to 0–15. Preserve the patch nibble and existing silence. Absolute offsets are chip steps. Their perceived effect depends on the patch and available headroom. Source VGM writes alone cannot uniquely recover the original fader settings.

Compare adjacent ordinary and fifth phrases, then compare the grouped leads with the backing in the same time windows. Solo tracks to diagnose a problem and decide in the full mix. Check the rendered peak, note boundaries, register writes, loop and shared patch conflicts. Retain the previous numbered version for A/B comparison. The [project log](PROJECT-LOG.md) records the measured results.
