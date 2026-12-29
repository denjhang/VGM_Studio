# Arranging for nine YM2413 channels

This is the workflow used for *Zoom Up* from *Spindizzy II*. It records the decisions made during listening sessions and the checks that made them reproducible. Patch numbers, pitches and gains below belong to this arrangement. Treat them as starting points for the next song.

## The approved Zoom Up reference

**Use v37, which reproduces v32.** The project state and exported VGM match byte for byte. The final bass edit was reverted. For percussion use v20 as the listening reference and v25 as the routing reference. The later lead balance is local to specific phrases. Earlier v23 and v24 mixes are retained only for comparison.

Before porting the next song, preserve the current working version and identify each source patch independently of the old target labels. Compare the original and target stems at the same timestamps. Check the pitched peak against the written note, the attack and release, and the relative loudness of the part in the mix. A group of delayed unison parts can be an echo. Keep the original offsets and check the loop tail before adding harmony.

For the first pass, use existing FUI sequences and ROM presets. Leave the custom slot free. Preserve the source timing, including off-grid hits and arpeggiation. Record the version used as a base, intentional changes, uncertain classifications and audio checks in the project log.

## Start with the part each channel plays

1. Keep the source VGM intact. Mark attacks, releases, held pitch changes, bends and vibrato. Keep continuous pitch movement attached to the note that produced it.
2. Identify the instrument at each attack using the FM parameters and the saved FUI library. Check the audible carriers, algorithm, multipliers, envelopes and level. A channel name alone is ambiguous. FM6 plays a brass echo, a fifth, guitar and percussion at different times.
3. Try the author's saved patch combinations and ROM presets first. Compare an isolated attack, a sustained note and the full mix. A good solo sound may disappear under the rhythm section. Preserve the version that won the listening comparison.
4. Allocate all nine channels as melodic voices. Never enable rhythm mode in this arrangement. Check every write to register `0x0E` for a clear bit 5. FM7 through FM9 remain available for any instrument, including pitched drums, echoes and harmony.
5. Reserve a writable patch only where it improves the result. All channels using preset 00 share its current definition. Check overlapping gates and releases before reloading it. The patch sequence inside a sounding note also matters. Audition the sequence from key-on.

## Build drums from patch changes

For a noise hit, audition the [saved white noise kit](../instruments/README.md#reuse-the-white-noise-kit) on the destination channel first. Start with the four FM2 articulations from *Quadrant 2* v221. Keep their fixed pitch, Wave, arpeggio and gate together. Adjust the volume envelope first. Compare adjacent hits because the previous instrument can affect the next attack. Record the donor version and promote approved variations into the library so the next arrangement can use them.

Keep the hit time and accent. Choose the target kit's pitch, patch order, attenuation envelope and gate together. An imported FM sweep can turn a noise transient into a whistle. Begin with a fixed note for hats. Add pitch steps only when the kit needs them for its texture. A controlled snare or kick envelope can still use pitch changes.

| Listening correction | Decision retained in v37 | Check |
| --- | --- | --- |
| Snare wires sounded pitched | Keep the v20 Grass Maze SD2 body on FM4 and the short SD2-HF layer on FM9. | Compare the roll at 6.52–7.30 s against v21 and v22. Match the gate and noise tail. |
| FM6 chirped before the chorus | Use the FM4 hat's 06 → 04 patch sequence at a fixed A6. The regular FM4 hat starts at A♯6. Retain the FM6 kick. | Solo FM6 at 56.2–61.75 s. Check one frequency setup per low hat and listen again with FM4. |
| The second snare started with a five-octave drop | Reuse the short SD2 body at A3 on FM6. FM4 uses B3. Keep the SD2 pitch envelope and remove the previous 58-semitone jump. | Compare the paired hits near 57.7 s. End each gate after six 60 Hz ticks. |
| The interlude lost the high snare layer | Reserve FM9 for the high snare patch. Link both snare sources. Keep the v20 FM4 and FM9 balance, the FM6 accents and the kick. | Check all 90 FM4 hits and all 40 FM6 hits for sample-aligned FM9 attacks. Recheck the late hats after 01:35. |

When a hit still sounds pitched, sweep nearby fixed notes while holding the patch sequence and gate constant. Compare transient level and the strength of any ringing tone. Then match the level in context. Do not transpose the whole drum channel just to fix one patch.

## Turn audible FM intervals into notes

Inspect the YM2151 carrier multipliers alongside a spectrum of a held note. Check whether the apparent interval follows the played pitch across several notes. A modulator ratio alone does not establish a harmony. In the Saw Brass patch, algorithm 5 and carrier multipliers 4, 4 and 2 suggested an octave layer. The listening test favored keeping both registers.

| Part | FM5 | FM6 | FM7 | FM8 |
| --- | --- | --- | --- | --- |
| Ordinary brass | Lead | Quieter echo | Lead −12 semitones | Original FM1 echo |
| Four-part fifth passage | Lead | Lead −5 semitones | Lead −12 semitones | Lead +7 semitones |
| Later fifth with FM6 occupied | Lead | Existing part | Lead −12 semitones | Lead −5 semitones |

The lower fifth is seven semitones above the **lower** octave. Relative to the lead it is −12 + 7 = −5. Use plain ROM 07 Trumpet without an added volume macro. Align fifth attacks to the original Brass Fifth patch. In v31 the 51 extra fifths on ordinary Saw Brass were removed. All 100 FM8 harmony attacks follow the source patch, including ten four-part voicings. FM8 may give up an echo to accommodate the interval. FM9 stays on snare duty. These track numbers apply to Zoom Up only.

## Match articulation before raising the mix

* Keep the main electric guitar distinct from the harmonic double. Balance its lead notes locally at 00:35, 00:43, 00:50 and 01:08–01:22. Preserve the brass and the drum blend.
* At 01:16.59 the guitar decays while vibrato continues. Use note-level Volume FX for the long hold. FM5 goes 15 → 14 → 13, FM6 goes 10 → 9 → 8 → 7 and FM7 goes 11 → 10 → 9. Keep the original pitch changes and key edges.
* For short muted guitar on FM1 and FM2, use 11 → 10 and a one-shot 60 Hz volume macro of 15, 14, 12, 10, 8, 6, 4, 2, 0. Preserve the separate FM2 mallet and the short 01:51 run on ROM 11 Harpsichord.
* Compare the bass accents separately from held bass notes. Keep the approved Slap Bass Pop when changing Acid Bass. A brighter candidate can mask another part.

Treat a layered drum as a pair of voices when planning the arrangement. A single FUI link on the high layer can miss an alternate drum source. The additional project operation `{"op":"fm9Layer","slot":"ch6ins8","midi":57,"volume":14,"ticks":6}` follows that imported slot through moves and deletions. The compiler rejects overlapping FM9 notes. Resolve the conflict in the arrangement, then compare the final register stream and full mix.

## Mix in three passes

**Balance lead parts with fixed gain.** Keep the existing attack, sustain, decay and note dynamics intact. Add or reshape a lead volume macro or automation curve only when the arranger explicitly requests it. If two lead patches differ in level, adjust the quieter slot first and check the transition before changing any supporting channels.

* **Note volume** preserves accents, articulation and phrase dynamics. Adjust individual attacks or a selected passage here.
* **Instrument gain** corrects a particular project slot wherever it plays. FM5's guitar can come forward without lifting its brass. Two slots using the same ROM number can have different gains.
* **Track gain** places the whole channel in the arrangement. Use this when all roles on that track need the same correction.

Keep these values separate in the project. For each sounding volume write, subtract the sum of the note edit, slot gain and track gain from attenuation, then clamp once to 0–15. Preserve the patch nibble and existing silence. Absolute offsets are chip steps. Their perceived effect depends on the patch and available headroom. Source VGM writes alone cannot uniquely recover the original fader settings.

Compare adjacent ordinary and fifth phrases, then compare the grouped leads with the backing in the same time windows. Solo tracks to diagnose a problem and decide in the full mix. Check the rendered peak, note boundaries, register writes, loop and shared patch conflicts. Retain the previous numbered version for A/B comparison. The [project log](PROJECT-LOG.md) records the measured results.

## What changed on Paradise

* Compare the attack and tail separately. In the bright lead variant the second harmonic briefly dominates. Playing the entire note an octave higher loses the return to the fundamental. Give the transient its own patch sequence and check the sustained sound across pitches.
* Group by operator settings and envelope behavior. A single shared OPLL patch can support multiple articulations through volume and program macros. Keep its eight register bytes identical across simultaneous echoes.
* Check whether a noise-like sound actually uses the noise generator. On Paradise, FM6 alternates metallic hats, broadband noise and pitched fills. A dedicated snare layer would obscure the contrast. FM9 is available for other uses.
* Check key-on edges in the output log. A fixed gate on a segmented pitch bend can retrigger the drum at each segment. Retain the source gate for pitched fills. Compare onset timestamps including any duplicates, then listen across the loop boundary.

## What changed on Woo!!

* Group matching source patches across channels before choosing ROM pairs. Compare the attack and sustain at several pitches. FM1–3 share one pulse voice here, while FM5, FM7 and FM8 share the brass articulation with different levels and onset times.
* Inspect the strongest partials before choosing a bass. The fifth and seventh harmonics stand out on FM4. A 6:1 modulator-to-carrier ratio produces both sidebands. Check the whole timeline for other patch 00 users before assigning a second custom voice to the ending.
* Keep the original Paradise snare intact. Woo!! uses two variants with separate volume envelopes. The high snare keeps G3, Wave 06 → 04 → 04 and ARP 0, 58, 59. The low snare starts at C3 with Wave 02 → 06 → 04 → 04 and ARP 0, 0, 65, 66. Both reach the same two high pitches. Keep the original gates for the rapid hits.
* Check the final half-second in isolation. If the last note has no key-off before the loop, verify that the chip receives the volume writes. The final Bell Splash and Metallic Crash use explicit gates of 35 and 22 ticks at 60 Hz so their tails decay independently.

## What changed on Tutorial

* Listen to the attack and release before classifying a low part as bass. On FM4 the open and palm-muted notes are two articulations of a low electric guitar. Keep them in separate slots so the muted notes can end quickly without shortening the open notes.
* Give the loudest lead first use of patch 00. FM3 uses the [Evolution guitar](../out/06-Tutorial/YM2413-v30/Custom%20-%20Evolution%20Electric%20Guitar.fui) and FM7 keeps its own ROM patch sequence. This lets the echo overlap the lead without rewriting its custom patch.
* For the sustained note at 00:12.18, compare the attack and tail with the source pitch curve enabled. The hand-tuned modulator uses multiplier 2 against carrier 1, TL 17, AR 12, AM on and EGS off, with feedback 6. Leave the pitch macro empty when the source already supplies the bend and vibrato.
* Change the lead's instrument gain after matching the tone. The final step from −1 to 0 raised the FM3 lead by 3 dB. Check the other eight channel renders against the preceding version and check the peak of the full mix before adding any more gain.

## What changed on HURRY UP!

* Solo the drum body, its echo and the wires separately. The ringing on FM2 and FM3 came from switching to preset 12 after the first tick. A second keyboard attack came from preset 11 between the custom noise and the bass. Check the program writes on every layer, including the echoes.
* Match the onset and the decay separately. Switching from a quiet first tick to noise delayed the apparent hat attack by about 17 ms. Starting on custom noise fixes the onset. The short, tight and open hats share patch 00 with separate volume envelopes.
* For the snare, compare the first 100 ms across repeated hits. The 15 to 04 to 05 sequence leaves room for FM9 to carry the wires. A single SD5 works as an alternate take in v6. The preferred v7 keeps the layered groove from v5.
* A pitch macro on every hit made the middle fills sound like slides. The source has two distinct downward slides on FM4 near the end, doubled on FM7 and echoed on FM6. Keep the original curves and check all six register sequences for a twelve-semitone fall.

## Checking the octave and attack on Ramp Run

* On FM4, switching 11 to 13 moved the strongest bass peaks to 122, 144 and 163 Hz. The 10 to 09 combination restored the source peaks near 98, 116 and 131 Hz. Check several pitches after the first macro tick.
* Compare FM5, FM6 and FM8 separately. The source carrier already doubles the register frequency. An additional +12 arpeggio pushed all three Lead B voices up an octave. Keep the carrier fixed while matching the upper harmonics. In v8 the modulator uses multiplier 1, TL 9, half-wave mode and feedback 2.
* In v8 the FM2 snare uses the 08 to 04 switch from Zoom Up. Its pitch macro falls four semitones from B3 to G3. FM9 triggers once per attack and adds the 15 to 04 body from v5. Both layers peak near 194 Hz.

## Layering the lead and snare in Ramp Run v76

Start with the [v76 project](../out/09-Ramp-Run/Ramp-Run-v76.vgms.zip). Solo the parts first, then check them together at the same playback position. All nine channels use melodic mode.

| Section | FM5 custom modulator / carrier multipliers | FM6 ROM layer | FM8 |
| --- | --- | --- | --- |
| A, opening | 3 / 2 | 07 Trumpet, volume macro 13 | Echo A |
| B, about 00:18 | 1 / 1 | 15 → 06 | Echo B |
| C, about 00:30 | 2 / 1 | 10 → 09 | Echo C |

**Give each part a job.** FM5 supplies the lead and has first priority on patch 00. Use FM6 to fill gaps in the lead spectrum without competing for the shared registers. Test the shortest notes on their own. In B, 24 of the 68 FM6 notes end within one tick at 60 Hz. Only the first preset can contribute to those attacks.

**Recheck the echo after every lead edit.** FM8 has a separate saved instrument for each section. Copy the lead's operator settings, waveform, feedback and macros while keeping the echo timing, name and gain. Priority resolves overlaps only. A stale patch can still be heard when the lead rests. Compare the eight custom registers at each FM5 attack and check the exposed FM8 tails. Recheck the loop boundary.

**Balance by section.** Match the lead and its two layers before adjusting the accompaniment. Compare FM1, FM3 and FM7 as a group and individually. In this arrangement FM7 was the loudest guitar. Lowering it by two steps and the other guitars by one left room for the lead. A separate one-step lift on Synth Lead A kept B and C at their previous levels. Remeasure after changing the operators.

**Trigger the second snare layer once.** The first FM2 attack starts at sample 16,444 and its first block lasts just five samples. The Snare Attack variant starts on B3 with Wave 08 → 04 and ARP 0, −4. The continuation has its own fixed B3 and ARP −10 with volume 15, 14, 11, 7, 3, 0 followed by silence. FM9 links to the attack slot only and plays 15 → 04 on G3 for 11 ticks. Check for 28 aligned attacks on FM9. Linking all 56 continuation blocks would retrigger the body.

**Keep the hats distinct.** Both hats use G3, Wave 06 → 04 → 04 and ARP 0, 58, 59. The closed hat uses a silent lead-in when space permits and volume 0, 14, 7, 0. The open hat has an eleven-step envelope. Test successive hits on FM2 so a preceding kick or snare contributes its real chip state.

## Sharing a patch with an echo

In Convert, switch to B and pick the echo channel. Select the numbered slot that plays the phrase. In **Song bank**, choose the lead instrument by its song-wide number and name. The list shows every channel using that instrument. The previous instrument stays in the list as **Unused** if it has no other references. **Make unique** gives the selected slot a separate copy before a local edit or FUI import.

Editing a shared patch changes its operators, preset, performance macros and name everywhere it is used. The timing, pitch curves, track gain and slot trims remain local. FM9 keeps its own trigger link. The A chip keeps its original voices. Older projects expose the same bank on load and store explicit references on the first assignment. Identical parameter values alone never link two instruments.

**Channel settings** controls register ownership. For example, `P00 · FM6 · #2 · FOLLOW` gives FM6 second priority. If an active higher-priority custom voice takes over preset 00, Follow keeps the borrowed patch through the echo's remaining gate. Resume lets the echo reclaim its own patch when the higher-priority voice releases. A new attack can use its own patch again. Ownership and instrument identity are separate. Set both the bank assignment and the channel policy when a delayed voice should track a lead.

For automation, read `instrumentBank` and `voices[slot].instrumentId` from the song view. Send `{"op":"assignInstrument","slot":"ch6ins1","instrumentId":"7"}` with the ID from this song, or use `"copy"` to detach. Use `{"op":"channelFollow","channel":6,"enabled":true}` for every current slot on FM6. The `customPriority` operation takes a permutation of channels 1 through 9, highest first.

## Replacing an instrument across a phrase

Treat a hand-drawn time range as a pointer to the intended phrase unless the editor requests exact boundaries. Check the original channel on both sides of the selection. Include pickups, sustained notes and their pitch changes. Stop at the next program change or a clear phrase boundary. Check the first and last notes after the edit and keep later repetitions independent.

On URANUS, the FM5 selection covered 28 notes. The original Drive Lead passage ran from 21.63 to 43.93 seconds, with two pickup notes and 33 more notes before Drive Fifth. Version 39 uses the same Drive A patch and gain across all 63 notes.

## URANUS listening reference

Compare the original, v3 and the manually adjusted v35 from 13.12 to 18.62 seconds. Match levels separately for FM5 alone and for the full mix. The sustained note at 14.03 seconds exposes the difference. The operator multipliers changed from 1/5 to 3/2 and the modulator TL from 13 to 17. The modulator also gained a decay stage. The volume and arpeggio macros stayed the same.

Listen for the bright attack giving way to a rounder sustain. In a 100 ms window 600 ms into this note, the share of FM5 energy above 2 kHz was about 35% in the original, 73% in v3 and 34% in v35. At 1.5 s the values were 21%, 69% and 8%. Check the late tail and the space it leaves for the rhythm parts. A single spectrum at the attack can miss the change entirely.

For the snare, start from Lavalite's white noise and the short CLUSTER hat technique. FM2 uses a silent preparation tick, Wave 06 → 04 → 04 and ARP 0, 58, 59. FM9 adds a single audible tick at C♯4. EasyDizzy uses a different sound with two fixed pitches and a longer body. Keep both recipes available.
