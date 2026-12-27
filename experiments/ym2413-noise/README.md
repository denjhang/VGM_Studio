# YM2413 melodic noise tests

The goal is a snare wire sound on one melodic channel. No rhythm mode, user patch, sample playback, additional oscillator or mixed-in noise is used. All preset numbers are decimal. The recordings use Studio's libvgm emu2413 WASM core at 3,579,545 Hz. Hardware verification is still open.

## Listening

Open `Listen.html` offline or play `ABCD.wav`. Each section starts three seconds after the previous one. Eight gated hits play per section. The WAVs use one constant gain per example to match the RMS of the active 50 ms. The VGMs contain the original register levels.

| Start | Test | Recipe |
|---|---|---|
| 0 s | A · Paradise v154 | First White Noise SD hit as a control. Presets 10, 11, 13, retrigger on tick 1. |
| 3 s | B · Steady pitch | C#8, preset 01 Violin for one tick, then 04 Flute. Hold the key. |
| 6 s | C · Pitch steps | G3, preset 06 Oboe for one tick, then 04 Flute. ARP 0, +58, +59 gives G3, F8, F#8. Hold the key. |
| 9 s | D · Fast | Pseudorandom 13 Synth Bass and 11 Harpsichord with a new F-number every 15 samples. Hold the key. VGM only. |

**For Studio, try C first.** Import the FUI into a YM2413 melodic slot at 60 ticks per second. B and C have volume 15, 15, 15, 0 and key off at tick 4. Their embedded note directives lock the base pitch in Studio. In other trackers play the specified note manually. The separate S instrument extends B to half a second to expose any residual pitch. D keeps block 7 and F-number bit 8 set. It varies the low byte from 0 to 255 at 2,940 updates per second. It only writes the patch register on changes. A 60 Hz FUI cannot reproduce this schedule.

## Evidence

| Test | Spectral flatness ↑ | Mean short-window flatness ↑ | Peak autocorrelation ↓ |
|---|---:|---:|---:|
| A | 0.022 | 0.020 | 0.930 |
| B | 0.834 | 0.363 | 0.193 |
| C | 0.854 | 0.349 | 0.155 |
| D | 0.906 | 0.532 | 0.107 |
| Gaussian reference | 0.969 | 0.571 | 0.065 |

The first and third columns reward a broad spectrum and weak repetition. The second helps penalize a series of pitched tones that only looks broad when averaged. D is closest here. The sound is deterministic and still has spectral coloration. These tests do not establish statistical whiteness.

The more useful result is a two-register timbre change at ordinary tracker rates. In libvgm's emu2413, `set_patch` swaps parameter pointers and requests an update. The key gate remains open. The modulation operator in `calc_slot_mod` feeds back its two previous outputs. Preset 04 has feedback 7. Entering it from a different envelope state changes the result dramatically. In a cold-start C#8 test, the 01 to 04 transition scored 0.160 peak autocorrelation. Retriggering at the transition scored 0.946. Starting on 04 alone scored 0.993. This is evidence for a state-dependent effect in this emulator.

In an isolated application of B and C to the existing FM6 part in Paradise v154, all 116 hits were present. Mean peak autocorrelation was 0.929 for the original, 0.206 for B and 0.160 for C. This check includes earlier notes, changing levels and the channel's phase history. It does not replace listening.

## Which state matters?

Run `python experiments/ym2413-noise/probe.py` from the repository root with GCC, Python and NumPy installed. This separate control test uses the native core directly. Play 06 at G3 for 829 chip samples, switch to 04 and hold F8 for 2,205 chip samples to isolate the transition. The listening kit instead steps to F#8 on the third tick. Do not compare the two sets of absolute numbers directly.

| Change at the switch | Peak autocorrelation |
|---|---:|
| Keep state | 0.166 |
| Start on 04 instead of 06 | 0.991 |
| Clear both feedback samples | 0.149 |
| Zero both phases | 0.139 |
| Replace only the modulator envelope attenuation with the direct 04 value | 0.992 |
| Key off and back on | 0.978 |
| Rewrite an already active key | 0.166 |

The modulator enters the switch with attenuation 0 after 06 and 56 after 04. Replacing just that value removes most of the noise-like character. Clearing feedback history once leaves the noise-like character intact. Feedback remains enabled throughout. Rewriting the active key produces identical samples here. The state substitutions are diagnostic operations inside the emulator.

State belongs to the operators on a channel. Switching back to a previous preset does not restore a private copy of its old envelope. Compare the following cores at the project's pinned libvgm revision.

* [YM2413 preset selection](https://github.com/ValleyBell/libvgm/blob/c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb/emu/cores/emu2413.c#L643-L667) changes the patch pointers. A key transition enters a separate [envelope and phase path](https://github.com/ValleyBell/libvgm/blob/c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb/emu/cores/emu2413.c#L862-L876).
* [YM2151 TL](https://github.com/ValleyBell/libvgm/blob/c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb/emu/cores/ym2151.c#L1142-L1144) changes attenuation. [KEY_ON](https://github.com/ValleyBell/libvgm/blob/c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb/emu/cores/ym2151.c#L687-L703) handles the phase reset and attack separately.
* [OPN FM level writes](https://github.com/ValleyBell/libvgm/blob/c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb/emu/cores/fmopn.c#L1163-L1173) use the existing envelope. [FM_KEYON](https://github.com/ValleyBell/libvgm/blob/c5c03a2c2514d38d2ab7b7e8dbd021af0b8292cb/emu/cores/fmopn.c#L770-L786) restarts phase on a fresh key event. These similarities do not imply that the same recipe works on another chip.

## Reproduction

Run `python experiments/ym2413-noise/search.py` in VGM Studio with NumPy and Node.js installed. It scores 136,800 fixed-note trials including single-preset controls, 37,800 pitch-step trials and 18,225 faster trials. Repeated presets and clipped pitches can produce duplicate trials. Candidate batches use separate channels and no shared patch writes. Use `python experiments/ym2413-noise/pack.py` to build the listening kit with the Windows studio and live_trace executables. It runs independently of the song library and the candidate cache. The three FUI files are encoded and decoded before playback. Every exported VGM is parsed again and checked against the scheduled writes.

Measurements use the first 2,205 samples at 44.1 kHz with the mean removed. Spectral flatness is the geometric mean divided by the arithmetic mean of power, Hann windows of 256 samples with 128-sample hop, bins 2 to 88. Peak autocorrelation is the largest absolute linear autocorrelation at lags 4 to 661 divided by zero-lag energy. The analysis-only reference uses 256 Gaussian windows. The final two entries for chip sounds in `metrics.json` are the strongest bin's power share and raw RMS.
