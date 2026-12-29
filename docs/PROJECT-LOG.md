# VGM Studio project log

## 2026-12-30 — Shared song instruments and legacy project checks

The YM2413 song bank uses a stable instrument ID for each patch. Channel slots keep routing and level settings. A shared patch can serve both a lead and a delayed echo without putting a channel number into the instrument name. Explicit sharing preserves independent variations, including entries whose parameters happen to be identical.

The v0.6.0 migration preserved 990 edit records across 39 histories, including gaps in version numbering and each parent revision. Two reference tracks without edit histories also compiled unchanged. The 112 portable snapshots retained their source and target VGM bytes. Paradise v3 through v5 predate the held-arpeggio default. Their original target logs match only with the old behavior, which is now explicit in those projects. For unmarked imports, accept a different arpeggio default only when the entire target VGM matches.

The release includes EasyDizzy v6 and URANUS v36. Keep FM9 snare routing on the slot when sharing patches. In URANUS, FM5 carries the hand-edited lead, FM6 supplies the echo and FM7 doubles the lead with a softer patch pair.

## 2026-12-26 — Start YM2413 conversions with the hand-tuned library

The [Oily Way audition folder](../out/Spindizzy_II/33%20Oily%20Way/ins/) contains **85 hand-picked FUI files** at its top level. The author auditioned all 210 ordered pairs of different ROM patches (15 × 14). The files retain 73 distinct opening pairs, including variations in articulation. Of the 85 files, 83 have two Wave steps and two have three. The [audition index](opll-patch-corpus.json) records all 137 rejected pairs. Keep this collection separate from the song exports in `from_fur/`.

For each new song, start with the paired YM2151 and YM2413 instruments from *Grass Maze* and *Oily Way*, then search the full audition collection. Compare the attack, sustained tone, release and level in context. Keep the complete Wave, volume, pitch, timing and percussion settings together. Read the macro from the file because a filename can disagree with its contents.

Use custom patch 00 when the saved sounds leave a specific gap. The YM2413 can switch that patch over time. All simultaneous users share one set of registers.

### Library inventory

The [renamed library](../instruments/) maps 212 input records to 148 playable FUI files, including 34 YM2151 and 114 YM2413 voices. It includes the 85 audition files, 72 source and target slots from the two reference songs, 37 earlier exports from their `from_fur` folders and 18 slots from *Arsys Logo* v4. Keep the original projects intact so their slot references remain valid.

The lead, echo and coda in *Arsys Logo* share [Custom - Mellow Brass](../instruments/YM2413/Custom%20-%20Mellow%20Brass.fui). Its eight YM2413 registers are `21 21 26 07 71 F1 81 4F`. Keep the **Custom** prefix in the filename and library name for patch 00.

### Zoom Up v3

Labeled all 35 source slots. FM5 moves from Saw Brass at 29.89 s to Brass Fifth at 33.16 s, Electric Guitar at 35.03 s, Electric Guitar - Fast Release at 37.37 s and Saw Brass again at 38.76 s. FM7 doubles the line. FM6 plays a delayed version and later switches to percussion. Slot changes drive the track labels, while note selection controls the editor. The YM2413 VGM remains byte-identical to v2.

### Zoom Up v4

The first YM2413 pass uses saved FUI macros and stock presets only. From the unchanged labeled v3, run `python web/zoom_up.py --arrange` against the local server. The script checks the source and history before committing. It refuses to replace later edits.

| Time | FM5 role | YM2413 Wave sequence (decimal) |
| --- | --- | --- |
| 29.89 s | Saw Brass | 7 |
| 33.16 s | Brass Fifth | 15 → 14 |
| 35.03 s | Electric Guitar | 14 → 10 |
| 37.37 s | Electric Guitar - Fast Release | 15 → 6 → 4 |
| 38.76 s | Saw Brass | 7 |

Compare the attack, sustain and release at the actual pitches, then check the doubled line and echo in the full mix. FM4 follows the original drum levels during the opening crescendo. FM9 adds 90 linked snare hits on B only. The source note starts are unchanged. Across 100 ms windows of mono audio, the median absolute level difference from the source fell from 2.13 dB in v3 to 1.39 dB in v4. This measures dynamics only.

The export contains no patch 00 selections or custom register writes. The command stream loops at sample 660,021 and ends at 4,943,206. For projects with note or tempo edits, the preview writer now splits waits at the loop sample and trims late macro releases. Voice-only conversions retain the historical encoding for reference comparisons.

### Zoom Up v5

Keep the original Hi-Hat FUI and v4 for comparison. Both v4 slots used 11 → 4 at C8 with a silent first volume step. A scan covered all 225 ordered pairs of ROM presets, including unchanged controls, at twelve pitches. Follow-up trials varied the pitch per step and extended promising pairs to three and four steps. Compare both lanes together from 56.30 s.

| Lane | Fixed note | Wave (decimal) | Arpeggio (semitones) | Volume |
| --- | --- | --- | --- | --- |
| FM4 Bright | A#6 | 6 → 4 | 0, 15, 11, 16, 9 | 15, 11, 9, 5, 2, 1, 0 |
| FM6 Low | F6 | 11 → 4 → 13 → 4 | 0, -3, 20, 5, 2 | 15, 13, 12, 10, 7, 1, 0 |

Use one step per 60 Hz tick, key-off at the end of the macro and the v4 mixer gains. Raise FM4 hi-hat note volumes by three steps, capped at 15. FM6 retains its original v4 note levels. Both sounds use melodic channels. Neither uses the dedicated rhythm-mode hi-hat.

The project author has repeatedly tested held-key patch changes on hardware. In [emu2413](https://github.com/ValleyBell/libvgm/blob/c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb/emu/cores/emu2413.c#L600-L667), changing the patch replaces both operator parameter sets while key edges control retriggering. The current envelope and phase affect the next sound. Preserve step timing, order, pitch and volume when comparing patches. See also the [YM2413 application manual, III-1-8](https://www.smspower.org/maxim/Documents/YM2413ApplicationManual) and [little-scale's 2010 instrument change envelope experiments](https://little-scale.blogspot.com/2010/01/on-extending-instrumentation-of-ym2413.html).

### Zoom Up v6

Compare 29.65–39.15 s for the lead and 7.35–11.35 s for the bass. FM6 and FM7 retain v5's echo and doubling. Both hi-hat patches stay unchanged.

| Slot | Role | Wave (decimal) | Adjustment |
| --- | --- | --- | --- |
| FM5.2 | Saw Brass | 00 → 6 | Hold the custom attack for ten ticks at 60 Hz, then drop two volume steps. |
| FM5.4 | Electric Guitar | 14 → 10 | Keep v5's patch and lower the loud phrase around 50–52 s by one step. The 1 → 10 trial lost level on repeated notes. |
| FM5.5 | Electric Guitar - Fast Release | 10 → 1 | Replace 15 → 6 → 4 and raise note levels by two steps. |
| FM3.2 | Slap Bass | 13 → 15 | Lower note levels by one step. Check low-end weight against v5. |
| FM3.3 | Slap Bass - Pop | 10 → 11 | Extend the volume envelope to keep repeated accents audible. |
| FM1.2 and FM8.2 | Bell Strike and Bell Echo | 00 → 3 | Give each attack nine ticks before switching to ROM. |

The custom register sets are `21 21 18 07 D1 F1 62 4C` for brass, `01 02 09 00 F7 F4 F5 F7` for the bell and `01 02 0A 02 F7 F4 F5 F7` for the echo. The export loads them at samples 1,318,355, 1,462,291 and 1,473,447, then restores brass at 1,709,520. The two bells overlap while only one lane uses patch 00 at a time. All pitch and key register writes match v5.

### Zoom Up v7

The author's Acid Bass in *Grass Maze* maps from YM2151 FM4.1 and FM6.1 to [Synth Bass](../instruments/YM2413/Synth%20Bass.fui) and [Synth Bass - Soft](../instruments/YM2413/Synth%20Bass%20-%20Soft.fui). Both use ROM 10 and a −12 arpeggio step. Their volume macros are 14 and 11. Preserve these macros when reusing the files. Check the final F-number and block per note because the lowest block can limit downward pitch changes.

In *Zoom Up*, FM3 carries the bass line. The pop accents and the quieter FM7 bass double sit one octave higher. Compare the first bass groove at 7.35–11.35 s. At 37.37 s the FM5 guitar keeps the 14 → 10 lead sound, FM7 doubles it one octave up, and the quieter, delayed FM6 carries 10 → 1. The lead, double and harmonic echo land near 390, 783 and 1,174 Hz respectively. Key edges, custom register writes, brass, bells and percussion remain unchanged from v6.

### Zoom Up v8

Keep Acid Bass for the main line and restore the author's preferred v6 Slap Bass - Pop (10 → 11) on FM3.3. The register writes during all 182 pop notes match v6. Other bass slots and the guitar arrangement retain v7.

For Brass Fifth, preserve the 15 → 14 Wave macro on all three parts. FM5 carries the root, seven semitones below its v7 pitch. FM7 keeps the fifth one volume step quieter than in v7. FM6 echoes the fifth two steps quieter than in v7. Compare 40.85–44.85 s. Leave the separate Saw Brass patch unchanged.

### Zoom Up v9

FM5.3 now plays 13 → 6. At 41.10 s the old patch put the second harmonic about 15 dB above the root. The new patch brings the 390 Hz root forward while leaving the fifth on FM7 and its quieter echo on FM6. The 225 ROM pairs were compared against the existing lead sound. Reusing the custom Saw Brass attack would compete with the bell for the shared user patch at 33.16 s. The only changed register is 0x34.

### Zoom Up v10

Separate the drum pass from the bass experiment for A/B playback. Remove the silent first volume step on both kicks and snares. The two kicks use 10 → 2 with separate pitch and volume envelopes. The FM4 snare uses 11 → 4 for the wires and triggers a linked 2 → 14 body on FM9 near 250 Hz. The second snare uses 14 → 4 on FM6. Both hi-hats retain their earlier macros. Compare 7.35–11.35 s and 57.40–61.75 s.

### Zoom Up v11 (reverted after listening)

The author preferred the v10 Pop Bass. Restore v10 as the working version and keep FM3.3 on 10 → 11 with the v6 volume envelope. The v11 trial brought H2 and H3 closer to the source, but the listening comparison favored v10. Keep the v10 drums and v9 brass.

FM3.3 is the only changed slot. The first screening used nine pop events and 390 ROM macro trials. Full-song checks covered 182 notes, including 23 legato continuations. Keep patch 10 for one tick and 11 for five ticks, then select 14 at 100 ms. The volume macro at 60 Hz is `15 15 15 15 15 15 14 13 13 13 13 13 12 11`. Earlier transitions caused a level bump in the middle of the note. Compare the pop and Acid Bass interplay at 7.35–11.60 s. Use v10 to hear the earlier 10 → 11 pop with the same drums.

The v10 and v11 exports have identical notes and identical writes outside 0x32. The effective patch and attenuation match for the first 100 ms of each of the 159 key attacks. The complete v11 libvgm render peaks at 0.8603 of full scale with no clipped samples. These are software measurements. The preferred balance still needs a listening test.

Run `python web/zoom_audit.py 9 10 11` with the local Zoom Up history and the Studio render tools available. The Markdown report in `out/studio/02` covers all 29 pitched slots and seven percussion slots. Read the harmony columns against the lead pitch. FM6.3 and FM7.3 carry the brass fifth, FM6.5 carries the guitar's third harmonic, and FM7.5 doubles the guitar at the octave.

### YM2413 keyboard and FM5 brass trial

The FM5.2 Saw Brass macro (00 → 06) overrode manual ROM selections during audition. Choosing a preset now clears the patch sequence in the draft. Undo restores it along with the previous preset. Intentional macro switching remains available in Performance macros.

The instrument keyboard takes physical keys from Furnace's `DEFAULT_NOTE_KEYS`. Z and Q play C in adjacent octaves. Mouse and keyboard presses start the note immediately and release it on key-up. The browser plays melodic YM2413 presets, custom patches and simple volume, arpeggio and patch sequences locally. Other systems and unsupported macros use the native renderer. Rebuild the bundled MIT-licensed emu2413 module with `python web/build_opll.py` using Clang, wasm-ld and the Furnace reference sources. Run `node --test web/test_opll.mjs` to check preset selection, macro playback and keyboard behavior.

Compare the separate ROM 07 trial against v10 at 29.65–33.16 s. Only FM5.2 changes to Trumpet. The 66 affected notes retain their pitches, levels and timing. FM6.2 and FM7.2 already use Trumpet. The independent FM5.3 lead and its two fifth parts are unchanged.

### Zoom Up v12 and v13

Starting from v10, v12 replaces the FM5.2 custom attack and the FM5.3 patch sequence with ROM 07. Version 13 also switches FM5.1 to Trumpet. The lead now uses one preset from its entrance at 15.07 s through the last brass note at 33.84 s. Electric guitar enters at 35.03 s. Later uses of the same three slots follow this choice.

All 299 notes in those slots use preset 07 with no patch sequence. FM5.2 retains its volume envelope. FM6 and FM7 retain their separate timbres, fifths and echoes. Pitch, gate timing, guitar, drums and bass are unchanged. The complete v13 render peaks at 0.8603 of full scale without clipping.

### Zoom Up v14

Remove the inherited FM5.2 volume macro. It added two attenuation steps after ten ticks (about 167 ms) on held notes. All three FM5 brass slots now use unmodified ROM 07 with their original per-note levels. Only register 0x34 differs from v13. The full mix is sample-identical until the FM5.2 entry at 29.89 s. Compare 29.65–33.16 s.

### Zoom Up v15

Raise the Saw Brass and Brass Lead parts on FM5 by one octave. Move the FM6 and FM7 doubles and fifths with them to preserve the intervals. The 435 affected notes keep their original gate timing, levels and patches. The first Saw Brass note now plays at 584 Hz instead of 292 Hz. This is a listening preference for the arrangement. The opening Trumpet already had zero transposition, and the mix before 29.89 s remains sample-identical to v14. Compare 29.62–35.50 s.

### Zoom Up v16

The YM2151 Saw Brass uses algorithm 5 with carrier multipliers 4, 4 and 2. For both brass parts starting at 29.89 s, keep the v15 FM5 lead, place FM7 an octave below it and use FM6 for a quieter unison echo. All three play ROM 07 without macros. This replaces the separate fifth on the Brass Lead. Preserve the original note timing, fine tuning and levels. The median FM7 delay is about 18 ms and the FM6 echo follows about 350 ms later. FM6 keeps its drum part in the ending. The v16 render peaks at 0.8978 of full scale without clipping.

### Zoom Up v17

Restore the fifth in the Brass Fifth phrases as editable notes seven semitones above FM5. Keep FM7 one octave below FM5. Each part uses ROM 07 with no patch or volume sequence. FM6 plays the first 12 fifths in sync with FM5. Three preceding echo tails were shortened and seven overlapping echo notes were removed to free those attacks. During the drum passage after 97.13 s, FM9 plays the remaining 88 fifths in the space after its last linked snare hit. All 100 fifth notes have the same start and end as the corresponding lead notes. The v17 render peaks at 0.8978 of full scale.

Independent YM2413 notes on FM9 can be edited. Linked notes are still controlled by their source. Added notes may record a registerOffset in semitones so the piano roll retains the imported key scale while the renderer receives the sounding MIDI key. For Zoom Up the tail uses a 14-semitone offset shared with the lead's chip pitch. The score interval remains seven semitones.

### Zoom Up v18

Measure the fifth from the lower octave on FM7. Keep FM5 at the lead pitch, FM7 at −12 and the fifth at −5 semitones relative to FM5. Lower all 12 FM6 and 88 FM9 harmony notes one octave from v17. Only registers 0x25 and 0x28 changed. The three parts retain ROM 07, their levels and gate timing. The first chord measures approximately 466, 698 and 925 Hz from low to high.

### Zoom Up v19

Match the fifth passages to the ordinary brass by raising FM5 from 12 to 14, FM6 from 9 to 11 and FM7 from 11 to 12. FM9 takes the fifth at 13 instead of 11 to match FM6 after channel gain. Only note attenuation changed. Compare the first 400 ms of the sustained brass entries at 29.895 / 33.164 s, 38.765 / 41.100 s and 63.514 / 66.781 s. The mono brass mix measured within 0.2 LU across each pair, down from differences of 5.3–5.7 LU in v18. The full render peaked at 0.8978 of full scale without clipping.

### Zoom Up v20–v22 snare candidates

Compare the roll at 6.52–8.30 s. Each candidate replaces the FM4 and linked FM9 snare on the same 90 hits. The v19 FM4 attack had a pronounced 5.58 kHz peak and dropped 47 semitones after one tick. All three candidates remove that jump. The separate FM6 drum kit and FM9 trumpet notes are unchanged.

| Version | Candidate | FM4 | FM9 |
| --- | --- | --- | --- |
| v20 | A | Grass Maze SD2, B3, 10 → 4 → 5 → 12 → 8 | Grass Maze SD2-HF, B3, 8 → 4 → 4 → 4 |
| v21 | B | Short SD2 with a softer decay | D4, 11 → 4 for a short noise layer |
| v22 | C | G♯4, 5 → 4 for a longer noise layer | B3, 2 → 14 for the drum body |

A retains both patch sequences and pitch macros from the author's Grass Maze Furnace project, with shortened volume envelopes and gates. C uses a fixed pitch for the noise layer and fades to zero after eight ticks at 60 Hz. These are ROM patch combinations. The source project and instrument library remain intact. All three full renders passed the clipping check.

### Zoom Up v23 and VGM Studio v0.2.0

The listening session selected v20. Restore the short Grass Maze SD2 body and linked high layer, keeping v21 and v22 for comparison. On FM6 use the ordinary 06 → 04 hat at fixed A6 with six ticks per gate. Replace the 58-semitone snare dive with the short SD2 body at A3. The 198 hats each have a single frequency setup. All 40 snares and 79 kicks retain their attack times. Register 0x0E never enables rhythm mode. The [nine-channel arranging guide](YM2413-ARRANGING.md) explains the listening decisions.

Apply the following instrument offsets in chip steps. Keep all v20 track gains, note edits, fifths, octave layers and 88 added FM9 notes. No drum inherits a guitar adjustment.

| Slots | FM5 | FM6 | FM7 |
| --- | ---: | ---: | ---: |
| 01, opening lead group | +3 | +1 | +3 |
| 04 and 05, guitars | +2 | +1 | +1 |
| 06, low hat | 0 | +2 | 0 |
| 08, short snare | — | −1 | — |

Compare median 400 ms momentary loudness at 200 ms intervals using the mono sum of FM5–7 against the remaining mix. The 15.07–29.85 s lead moved from 5.9 LU below the backing to 1.4 LU above it. Electric guitar rose by 4.6–5.2 LU in the passages starting at 35.03, 37.37, 42.97, 50.44, 68.65 and 76.65 s. The last of those passages still sits 1.4 LU below the backing. A louder test clipped at 80.3 s. The selected full stereo render peaked at 0.9958 of full scale with zero clipped samples.

The timeline and piano roll now have independent time and row zoom, horizontal and vertical scrollbars, and wheel panning. Ctrl-click adds or removes tracks in the roll. Unisons share the same pitch row with separate hit areas. Pitch FX, note edits and quantization follow the active track. The local selection API exposes both the active channel and the visible group.

### Zoom Up v24 — restore the FM6 snare layer

The v23 snare replacement left the high layer linked only to FM4. Trigger the same FM9 patch from all 40 FM6 snare attacks at A3, with a six-tick gate. Preserve the 90 existing FM4 links. The extra layer follows the source note during editing. Compare 56.2–61.75 s in v23 and v24.

Fourteen of the 88 late fifths overlap these attacks. Move those 14 notes to FM8, adjust 17 plucked-key gates there and compensate for the two-step track gain difference. All 88 fifths retain their previous pitch, timing and effective level. FM1–FM7 are unchanged. Only FM8 and FM9 registers differ, with no rhythm-mode writes or clipping. The v24 project and VGM ship with VGM Studio v0.2.0.

### Zoom Up v25 — restart from v20

Use the saved v20 project as the explicit edit base. Its FM4 snare and FM9 high layer are the listening reference. Keep the original track gains and leave the lead and guitar levels alone. The v23 and v24 gain changes do not carry over.

* FM4 retains its entire v20 register stream. Its high hat continues after 97.13 s.
* FM6 uses the ordinary 06 → 04 hat at fixed A6 and the v20 SD2 patch and pitch sequence at A3. Keep the v20 FM6 volume macros, accents and kick.
* FM8 gives up FM1 echoes when the brass needs the channel. Move all 12 earlier fifths from FM6 and all 88 later fifths from FM9. Omit 95 conflicting echo notes and shorten 23. Compensate for FM8's existing gain at the note level so the sounding attenuation is unchanged. Preserve the frequency writes of the long vibrato near 41 s.
* Reserve FM9 for snare high frequencies throughout the song. Retain all 90 original FM4 links and add 40 FM6 links. The existing FM4 and FM9 balance is unchanged.

Compare v20 and v25 near 56.2 s and 94.8 s. The complete render peaks at 0.921 of full scale. This project uses the updated compiler's imported-note channel routing. The v0.2.0 binary predates that feature.

### Zoom Up v26 — Brass fifths in the first interlude

Use v25 as the base. For the ten marked trumpet attacks from 33.16 to 55.98 s, FM5 plays the root, FM7 its lower octave, FM8 the upper fifth (+7 semitones) and FM6 the fifth one octave below it (−5). Restore the original v20 FM6 part, including the vibrato around 41 s. Only FM8 adds a new voice. Leave the later brass and all 130 FM9 snare layers intact.

Raise the FM5 lead guitar notes by two volume steps in the phrases starting at 35 and 43 s and by one at 50.44 s. Preserve the guitar harmony, patches and track gains. The full render peaks at 0.973 of full scale. The register writes before 33.16 s and from 56.01 s onward match v25.

### Zoom Up v27 — Reuse the closing trumpet voicing and balance the guitar reprise

The closing brass at 97.13 s uses ROM trumpet 07 on FM8 at a perfect fifth above the lower root (root + 7 − 12 semitones). Match its onset, gate and attenuation on the 51 earlier ordinary brass notes. Keep each new harmony note at a fixed pitch while the lead handles bends. Omit 66 overlapping FM1 echoes on FM8 and shorten four. Preserve all 100 previous FM8 trumpet notes, including the ten four-part attacks from v26.

Raise the 37 FM5 guitar notes from 68.65 to 82.19 s by two steps, including the sustained vibrato at 76.59 s. The median 400 ms loudness of the melody channels from 72.85 to 76.58 s rises from −23.8 to −20.3 LUFS. Only FM5 volume and FM8 writes change. All writes from 82.2 s onward match v26. The full render peaks at 0.973 of full scale.

### Zoom Up v28–v30 — Closing run and sustained guitar

The author's v28 edit uses ROM 11 Harpsichord for the 20 short FM2 notes near 1:51. Its short, bright attack fits the rapid transition. The v29 label correction on both chips produces a byte-identical target VGM.

At 1:16.59 the original YM2151 guitar decays as the vibrato continues. In v30, stagger the level changes on FM5 (15 → 14 → 13), FM6 (10 → 9 → 8 → 7) and FM7 (11 → 10 → 9). The combined guitar level around 1:21.54 drops by about 6 dB relative to v29. Only the attenuation nibbles change during this hold. Keep all key edges, pitch writes, patches, other notes and mix gains intact.

Volume curves use the existing legato blocks of an imported note. Each point is a pair of sample offset from the note start and absolute note volume (0–15). The first point starts at zero. Place later steps on block boundaries. The inspector shows the compiled levels and accepts edits to each step. Changing the note's overall volume shifts the curve within the chip limits.

### Live YM2413 comparison

FamiStudio's `AudioPlayer.AudioBufferFillCallback` consumes a bounded queue of emulated frames. Furnace's `DivEngine::nextBuf` advances the tracker and acquires samples from chip dispatches. In the browser, the AudioWorklet advances one shared YM2413 per playing version and Web Audio mixes its nine outputs. A worker builds checkpoints outside the render callback. The native libvgm player parses each VGM and sends timed writes, keeping the sample clock and parser shared with the export path.

Checkpoints retain the operator states, shared patch, register cursor and resampler phase. The five most recent jobs can share checkpoints through their first differing write. For songs up to three minutes, checkpoints are 250 ms apart. Longer songs use a one-second interval. Preload the preceding version after indexing the working version. When comparing an older version, preload the working version instead.

On the local Windows build, Zoom Up v30 used 513,960 bytes of live events versus a 177,955,576-byte native target stream. All nine output channels matched the cached stereo stems at every one of the 4,943,206 sample positions. A cold seek to 76 s in a Node test took 1.46 s including trace retrieval. Switching from v30 to v29 at the same point took 32 ms with shared checkpoints. These figures exclude project metadata, UI redraw and device latency. Native PCM playback remains available for unsupported timelines and devices.

### Volume automation and default playback

The arrangement marks automated notes in amber. On B, the active channel's Volume FX lane shares the piano roll clock with Pitch FX. Use the Note inspector's Volume FX shortcut to frame the first automated note. Zoom Up v30 has one guitar envelope each on FM5, FM6 and FM7 near 1:16.6. These displays use existing project levels without altering the mix or creating a song version.

Play the intro once, then loop indefinitely from the embedded VGM loop point. Zoom Up returns to sample 660,021 of 4,943,206. Arsys Logo has no loop point and repeats in full. A selected range takes priority. The YM2413 worklet captures state while crossing the loop point, including when it falls inside a render quantum. The Event Editor uses the same rule for main playback and keeps clip lists finite.

### Full libvgm WebAssembly player

The Event Editor worker uses libvgm's VGMPlayer and streams 32,768-frame stereo blocks. Native libvgm still indexes device events and renders exports. Build with SNDEMU__ALL and REALLY_NEED_CXX14 to include the YM2414 ymfm core. The compiled module exposes 48 devices and 65 core entries. The upstream ES5505/ES5506 declaration has no core. The registry counts do not imply note extraction or a VGM command mapping for every device.

On Windows, both Zoom Up files (YM2151 source and YM2413 v30) and three Grand Piano channel probes (OPL3, OPM, OPN) matched native 16-bit stereo output sample for sample. The compressed v30 import yielded 151 worker blocks. Before distributing this bundle, review the individual upstream core licenses, including the GPL-covered Nuked OPLL implementation, and include the applicable notices and corresponding sources.

### v0.3.0 - Ensoniq and session restore

The former ES5505/ES5506 placeholder now connects libvgm to Furnace's vgsound_emu fork. Clock bit 31 selects OTTO or OTIS independently of the output count. The libvgm CMake hook generates the adapted sources in the build tree. The ES5505 path ticks each active voice, and the ES5506 path ticks one whole frame. Both respect ACT changes, banked sample memory, stereo mixing and voice mute. Furnace's ES5506 exporter is enabled for one or two instances. The host now includes this system in Compose.

Both native and WebAssembly device tests exercise a nonzero ROM bank, 32-bit byte-latched ES5506 writes, 16-bit ES5505 writes, a rate change, channel isolation, mute, loop and reset. Single and dual ES5506 logs exported by Furnace each rendered 88,200 frames. WebAssembly matched native libvgm exactly in both tests. The ES5505 test uses device calls. A real-world ES5505 log is still needed for an independent end-to-end comparison.

The main editor stores only the song ID and optional comparison version in local browser storage. A missing comparison falls back to the working version. A missing song opens the first bundled song.

### Zoom Up v31 and v32

In v31, restore the v26 FM8 part inside v30. Remove the 51 lower fifths that v27 added to ordinary Saw Brass. Restore 66 displaced echoes and four shortened echoes. All 100 remaining FM8 fifths start exactly on the original FM5 Brass Fifth attacks. Comparing v30 and v31 through logtrace shows changes only in YM2413 registers 17, 27 and 37 (hex).

In v32, use the FM1 Muted Electric Guitar patch on both FM1 and the FM2 guitar slot. Keep the 11 to 10 patch sequence and add a one-shot volume macro with levels 15, 14, 12, 10, 8, 6, 4, 2, 0 at 60 Hz. Preserve the intro mallet, bells, Harpsichord runs, FM8 echoes, melody and drum balance. Only registers 30 and 31 (hex) differ from v31.

### Zoom Up v37 and the next conversion

The last bass experiment was reverted. The v37 project state and exported VGM match v32. Use the [arranging notes](YM2413-ARRANGING.md) for the approved drum balance, brass voicings, local guitar levels and muted envelopes. Distinguish a recognizable source role from a similar target patch name before reusing any of those decisions.

### Paradise v3 and v4

The source has eight distinct FM timbres across 16 slots. The English names describe inferred roles. No exact YM2151 patch match was found in the saved library. Preserve v1 and v2, retain the original clock and avoid global quantization.

* **v3** uses ROM patches and saved FUI sequences. FM1–3 play staggered chord plucks on 02. FM4 uses 02 and 14 with delayed copies on FM7 and FM8. FM5 adapts Light Square Pad (10 → 05) with a lower register and a short volume envelope.
* **FM6** has 72 metallic hats (11 → 04), 116 broadband bursts (05 → 04 from Noise - Clarinet Attack) and six descending tom hits (14). The original YM2151 writes zero to register 0x0F at startup and never enables hardware noise. Strong feedback and high operator ratios produce the noise-like texture. Keep separate fixed pitches for hats and bursts, and preserve the bends on the two fills at 00:09.37 and 00:29.04. Forcing a six-tick gate on the fills created 48 extra key-on edges. Using the source gates removed them. FM9 stays idle.
* **v4** changes only FM4, FM7 and FM8 plus the shared patch registers. The original algorithm 2 voices have feedback 6 and a 1× carrier. Their modulation and decay rates vary. The custom patch uses a 3× modulator, 1× carrier and feedback 6. Its bytes in register order are `03 01 1C 06 F7 E3 66 66`. Pluck has a faster software decay, Sustain uses the carrier envelope and Chime starts on ROM 06 for three ticks before returning to 00. Each exported Custom FUI stores one articulation. The two echoes retain their source offsets of about 230 and 333 ms.

The native render measured FM6 at −33.6 dBFS RMS against −33.4 for the source. Sampled noise bursts averaged about 9.15 kHz in spectral centroid against 9.49 kHz. The bright lead attack remains a little brighter than the source. The v4 stereo render averaged to mono measured −18.3 dBFS RMS and peaked at 0.61 of full scale. These are engineering checks. Listening approval is pending.

Both exports preserve all 994 source key-on timestamps by channel, 1,314,237 samples and the loop at sample 13,691. Neither enables rhythm mode. Other channel register streams match between v3 and v4. The song selector now opens a searchable dropdown beneath the current title. A new project link can also create FM9 from a previously unedited imported slot.

### Paradise v173 and Studio v0.5.0

The release includes the 143 available Paradise edits, with gaps in numbering from earlier undo branches and history limits. The current arrangement uses FM4 for the lead and FM7 and FM8 for echoes. The three custom articulations have independent parameters. Priority affects the chip's shared registers only during overlap.

On FM6, v154 preserves the original SD for comparison. In v155 the new SD uses 06 followed by 04 with no retrigger, fixed G3 and ARP 0, 58, 59. The final v173 envelope is 13, 13, 12, 11, 10, 0. Preserve this hand-tuned envelope when reusing the release instrument. The [noise study](../experiments/ym2413-noise/README.md) includes the dry candidates, a fast VGM-only experiment and a modulator envelope isolation test.

Both sides of Convert now use live chip synthesis. Renames preserve the current stream. The history database stores a compressed baseline and subsequent differences, with a complete replay check before replacing old saves.

### 04 Woo!! v3

The [editable snapshot](../out/04-Woo/Woo-v3.vgms.zip) and [YM2413 VGM](../out/04-Woo/Woo-v3.vgm) capture the approved first pass over v2. All 23 slots have source labels and target voices. FM1–3 share the 14 → 05 pulse sound. FM5 plays the 07 → 09 brass lead, with quieter echoes on FM7 and FM8. FM4 alternates between bass and percussion. Hollow Bass and Metallic Crash share patch 00 at different times.

The export preserves all 1,298 key-on timestamps on their original channels, a duration of 921,974 samples and a loop start at sample 13. Rhythm mode stays off and FM9 remains free. The mono mix measured −18.34 dBFS RMS against −18.43 dBFS for the original stereo downmix. The [arranging notes](YM2413-ARRANGING.md#what-changed-on-woo) cover the drum variations and ending.

### 05 CLUSTER v7

The [editable snapshot](../out/05-CLUSTER/CLUSTER-v7.vgms.zip) and [YM2413 VGM](../out/05-CLUSTER/CLUSTER-v7.vgm) keep the v3 lead and echo on FM5 and FM6. The [seven FUI voices](../out/05-CLUSTER/YM2413/) include a 4:1 custom lead with a decaying modulator, two bass articulations and the stronger kick from v6. All 790 attacks keep their original channel and sample position. The loop starts at sample 15,684.

The hi-hat uses the Paradise C noise recipe on FM2. Keep the G3 base, Wave 06 → 04 → 04 and ARP 0, 58, 59 together. The shorter volume envelope 13, 13, 8, 4, 0, 0 brings the first 100 ms of each hit to −34.18 dBFS RMS across 113 hits, compared with −34.06 dBFS on the source. The time to 90% of the hit energy fell from 64 ms to 33 ms. The original takes 22 ms. The patch change still costs one tick, so compare the transient as well as the average level when reusing this sound.

### 06 Tutorial v30

The [editable snapshot](../out/06-Tutorial/Tutorial-v30.vgms.zip) and [YM2413 VGM](../out/06-Tutorial/Tutorial-v30.vgm) preserve all 2,137 original key-on times. FM9 adds 94 snare wire attacks at the same samples as the snare on FM2. The loop starts at sample 10,451 of 2,353,240. The [instrument folder](../out/06-Tutorial/YM2413-v30/) contains 14 distinct Furnace voices.

FM4 plays low electric guitar with open and muted articulations. FM3 and FM7 use separate lead and echo patches. The v4 lead switches ROM 14 to 10. In v5 the louder FM3 lead uses a custom 2:1 patch based on the Evolution electric guitar. The source pitch curve supplies bends and vibrato. Adding the instrument's own repeating pitch macro would double that motion.

The author adjusted the modulator on FM3, bringing TL from 21 to 17 and AR from 15 to 12, enabling AM and turning off EGS by v29. Feedback stays at 6. At 00:12.18, compare the sustained note with v5. The last edit in v30 raises the instrument gain for the lead from -1 to 0. Over the 92 lead notes, RMS went from -20.95 to -17.94 dBFS. The other eight channels match v29 sample for sample. The mix peaks at -0.11 dBFS in the libvgm render.

### 07 HURRY UP! v7

The [project](../out/07-Hurry-Up/Hurry-Up-v7.vgms.zip), [VGM](../out/07-Hurry-Up/Hurry-Up-v7.vgm) and [ten Furnace instruments](../out/07-Hurry-Up/YM2413-v7/) preserve the layered v5 arrangement. The v6 experiment used a single SD5 voice. Version 7 branches directly from v5 and keeps all 679 source key-ons at their original sample positions. FM9 contributes 19 additional wire attacks aligned with FM2. The loop starts at sample 3,327 of 783,845 at 44.1 kHz.

The FM2 and FM3 snares use Wave 15, 04, 05 and a shorter decay. The percussive bass switches from custom noise to preset 13. Neither preset 11 nor 12 appears in the exported register stream. FM1 and FM9 still match v5 sample for sample. The mono mix peaks at -2.85 dBFS in the Studio WASM render.

### 08 Quadrant 2 v221

The [project](../out/08-Quadrant-2/Quadrant-2-v221.vgms.zip) and [VGM](../out/08-Quadrant-2/Quadrant-2-v221.vgm) use guitar A again at the end of the loop. In v187 the arrangement dropped the D variants on FM5, FM6 and FM8. The closing notes now follow edits to the opening guitar, echo and double. The eight user patch registers match at the end and the loop point in v221.

### 09 Ramp Run v8

The [project](../out/09-Ramp-Run/Ramp-Run-v8.vgms.zip), [VGM](../out/09-Ramp-Run/Ramp-Run-v8.vgm) and [12 Furnace voices](../out/09-Ramp-Run/YM2413-v8/) accompany the v0.5.4 Windows build. The loop starts at sample 8,254 of 1,831,242. Version 4 corrected the bass, v5 restored the lead octave, and v6 and v7 explored the snare layers. Version 8 brightens the second synth lead and both delays. All pitch and key writes match v7.

## 2026-12-29 — Carry proven sounds into the next project

Start each arrangement by auditioning the closest saved instrument in the new channel's actual note sequence. Keep the patch order, fixed pitch, arpeggio, volume, gate and pre-roll together. Compare the attack and tail with the original before changing one parameter at a time. Record the source version and slot when adding a successful variation to the library. Keep experimental edits in the song until reviewed.

The [white noise kit](../instruments/README.md#reuse-the-white-noise-kit) adds eight voices from Paradise v173, CLUSTER v7, Quadrant 2 v221 and Ramp Run v8. For short and long noise hits, audition all four FM2 variants from Quadrant 2 first. WN Tick, WN Snap, WN Mid and WN Low switch from ROM patch 06 to 04 while the key stays down. Their pitch and decay differ. Studio can use a gap before a hit for the silent first tick. The library now has 156 voices across both chips.

### 09 Ramp Run v76 in VGM Studio v0.5.5

The [editable project](../out/09-Ramp-Run/Ramp-Run-v76.vgms.zip), [YM2413 VGM](../out/09-Ramp-Run/Ramp-Run-v76.vgm) and [21 Furnace instruments](../out/09-Ramp-Run/YM2413-v76/) preserve the hand-tuned lead and drum layers. The Windows build includes versions 1 through 76. The loop still starts at sample 8,254 of 1,831,242 at 44.1 kHz.

Versions 34 and 35 brought the 14 → 10 electric guitar from Quadrant 2 to FM1, FM3 and FM7. Version 44 restored the v42 lead and lowered those channels by one, one and two steps respectively. Version 46 freed FM6 from patch 00. Version 56 raised only the first FM5 instrument by one step. After further manual edits through v75, v76 matched each FM8 patch to its FM5 counterpart. The 132 attacks on each channel retain their original timing. The shared patch needed 22 register writes, down from 144 in v75.

Keep the FM2 snare attack, its continuation and the linked FM9 body as three separate slots. The [arranging guide](YM2413-ARRANGING.md#layering-the-lead-and-snare-in-ramp-run-v76) explains why the first block needs its own trigger and how to check the echo after editing a lead.

### 10 Split Up v30

The [project](../out/10-Split-Up/Split-Up-v30.vgms.zip) branches from v29. Only the FM2 hat changes. The 11 to 04 transition in v29 produced an audible chirp. Start with WN Tick from Quadrant 2 and use the audible first tick from CLUSTER's White Noise Hat to keep the attack on time on a busy channel. WN Hat uses fixed G3, Wave `06 04 04`, Arpeggio `0 58 59` and Volume `13 13 8 0 0 0` at 60 Hz without pre-roll.

Across 189 hits, the first 100 ms measured about 2 dB quieter than v29. The second tick's spectral flatness rose from 0.366 to 0.482 against 0.471 on the YM2151. The snare register writes are unchanged. Residual FM2 state shifted the combined snare level by about +0.02 dB.

### 11 Lavalite v120

The [project](../out/11-Lavalite/Lavalite-v120.vgms.zip), [YM2413 VGM](../out/11-Lavalite/Lavalite-v120.vgm) and [31 instruments](../out/11-Lavalite/YM2413-v120) capture the last manual edits to Synth Bass and Drive Lead Return. The version history in the Windows package preserves the earlier experiments.

FM5 carries the opening guitar. FM7 and FM8 repeat its line with median delays of about 82 ms and 165 ms. V55 moved FM7 to ROM combinations, v62 set the FM7 and FM8 track trims to +4 and +1, and v63 gave only the first 28 FM7 notes the softer double from Quadrant 2. Keep the 14 → 10 patch sequence and the 13 → 15 volume sequence together. The FUI reader holds the final volume by default. This can repeat identical register writes without changing the effective patch or level.

FM6 uses the 13 → 15 bass selected by ear after the v66 experiment. It plays the return guitar from 35.55 to 43.26 seconds. The 171 bass notes keep their own pitch macro. The guitar returns to FM5 at the loop transition. For the snare, FM9 supplies a short 13 → 04 attack while FM4 brings in 06 → 04 → 04 noise on the next tick.

### 12 Gargoyle v4

Check hand-tuned instruments in the latest approved projects before designing a new patch. Match the lead and echo parts by their onset delays. In Gargoyle, FM8 follows FM5 by about 64 ms and FM6 by 343 ms. Ramp Run uses similar delays with FM6 and FM8 in the opposite roles.

| Gargoyle part | Instrument from Lavalite v120 | Adaptation |
| --- | --- | --- |
| FM5 Drive A and FM6 echo | FM5 Drive Lead | Keep the custom patch and use the original pitch register. |
| FM5 Drive B and FM6 echo | FM6 Drive Lead Return | Keep the custom patch and use a −12 semitone instrument macro. |
| FM8 guitar doubles | FM7 EG Soft | Keep 14 → 10 with volume 13 → 15. Match each lead's pitch macro. |

FM5 has priority on the shared patch. FM6 follows it and FM8 uses ROM pairs on all four parts. The two other FM5 sounds retain their v3 settings. The v4 register trace preserves all 1,532 source attacks and 52 linked FM9 attacks. Check the latter against the FM2 snare attack slot, which is separate from its continuation blocks.

### 12 Gargoyle v39

Keep three roles distinct when revising a layered lead. FM5 owns the custom patch. FM6 echoes its latest settings about 343 ms later. FM8 adds a complementary ROM pair about 64 ms after the lead. Compare the saved FM6 operators with FM5 after manual edits, since simultaneous playback can hide a stale echo patch.

V39 keeps the hand-edited v38 Drive B multipliers (2 and 5) and copies them to the FM6 echo. FM8 uses 14 → 10 on both guitars, 07 → 09 from Woo!! on brass, and 13 → 09 on Glass Lead. For the fast brass phrase, 02 → 01 introduced a percussive attack and the temporary single 07 lost the extra layer. The v5 volume curves remain intact.

### 12 Gargoyle v102 and Studio v0.5.7

The [editable snapshot](../out/12-Gargoyle/Gargoyle-v102.vgms.zip), [VGM](../out/12-Gargoyle/Gargoyle-v102.vgm), [VGZ](../out/12-Gargoyle/Gargoyle-v102.vgz) and [23 instruments](../out/12-Gargoyle/YM2413-v102) capture the hand edits through v102.

When changing a preset, check the arpeggio macro separately. In v67 all three keyboard voices used Harpsichord, but FM7 still played two octaves above FM3. V68 lowered only FM7. All 117 paired attacks keep the source timing and the small tuning difference where the chip can represent it. V102 retains the -24 semitone macro on FM1, FM3 and FM7. The hand-tuned WAVE sequences now switch 14 to 12 on FM1 and FM7 and 01 to 03 on FM3. Inspect the active macro when comparing these sounds, since the preset selector alone does not show the sequence.

Each published VGM should have a matching standalone VGZ on the same release page. Compress the exact published bytes, including the loop and GD3 metadata. Check that decompression reproduces the VGM and verify the uploaded digest. The first eleven releases now carry all 15 matching VGZ files. The v0.5.7 page also links to each of them and provides the 102 Gargoyle revisions in one VGZ archive.

### 12 Gargoyle v104

The [v104 project](../out/12-Gargoyle/Gargoyle-v104.vgms.zip) changes only the FM5 Drive B modulator decay rate. OP1 DR went from 3 in v102 to 0 in v103 and settled at 1 in v104. The FM6 echo and FM8 double keep their v102 settings.

[VGZ](../out/12-Gargoyle/Gargoyle-v104.vgz) | [VGM](../out/12-Gargoyle/Gargoyle-v104.vgm) | [23 YM2413 instruments](../out/12-Gargoyle/YM2413-v104)
