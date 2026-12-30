# YM2413 voice and formants at variable interrupt rates

Can one melodic channel cover several partials of a voice, leaving two channels to fill gaps? On the Studio emulator, **yes for related harmonics**. They share a pitch, FM spectrum and envelope. A single channel cannot place five arbitrary peaks independently. The most convincing control is a held sound with no register changes for 1.1 seconds.

All patch numbers below are decimal. The files use ROM 01–15 in nine-channel melodic mode, with at most three channels allocated. User instrument **00 stays free for lead guitar**. There are no user-patch writes, rhythm, PCM commands, hardware CSM or writes between interrupts. A reference WAV is an offline target only. Results are provisional and specific to the tested emulator.

## WAV conversion with consonant recovery

Compare [the two-channel 60 Hz fit](http://127.0.0.1:8746/?take=zh-two-clear-60) or [three channels at 90 Hz](http://127.0.0.1:8746/?take=zh-fit-clear-90). There are three choices in the listening panel. The baseline uses joint refinement. The second version tracks peaks to reduce watery sounds. The third version revisits the consonants in that second fit. With the third version selected, A/B plays the second and third versions. Select a syllable to hear its onset in context. All three use the same playback RMS for each comparison. The [WAV converter](http://127.0.0.1:8748/?take=encode) can also compare results from the same recording, channel count and rate during one visit.

`clarity.py` starts from `flow.fit`. It detects high-frequency bursts with low spectral concentration using 20 ms windows centered on interrupt intervals. Short bursts can qualify even if there is too little time to prepare another key-on. The encoder uses no text, phoneme times or stored chip performance. For each selected span it estimates the six-band power of candidate attenuation settings using the complex spectra of the individual chip outputs, including the cross terms. A sequence search penalizes level errors, concentration into one narrow line, changes of band error and boundary discontinuities. On an existing breath lane it can also vary the pitch and the ROM patch following the onset. Several independent candidates share an offline render for speed. Each final stream uses only the requested one to three channels.

All edits retain the key schedule. A fresh forward replay checks the raw samples of each lane against the second version outside the marked intervals, allowing three samples of interpolation at the end of each interval. If a patch history changes later audio, the encoder retries with attenuation alone. The WAV uses a single peak normalization after replay. There is no extra signal mixed into the export.

### Measured changes

The Mandarin two-channel 60 Hz example marks 19 of the 97 source ticks, with 23 attenuation changes and six pitch or patch changes relative to the second version. The measures below use the exported WAV files. See [the measurements and render audit](audio/clarity.json).

| Measurement | Joint refinement | Peak tracking | Consonant recovery |
| --- | ---: | ---: | ---: |
| Band motion error (dB) | 2.882 | 2.489 | 2.492 |
| Weak-bin power (%) | 0.820 | 0.614 | 0.613 |
| Boundary excess (ppm) | 46.15 | 34.76 | 32.89 |
| hao onset, level error (dB) | -6.60 | -2.60 | -0.15 |
| shi onset, level error (dB) | -2.40 | -2.19 | -1.45 |
| jie onset, level error (dB) | -5.83 | -5.51 | -0.89 |
| jie onset, 4–11 kHz error (dB) | -6.65 | -7.56 | -1.01 |

The onset evaluation uses equal utterance AC RMS, 20 ms Hann windows and a 10 ms hop. Only the evaluator uses the Mandarin intervals 310–410, 710–800 and 1140–1190 ms. Positive errors mean excess power relative to the recording. On three channels at 90 Hz the 4–11 kHz error for the jie onset changes from -11.64 to -1.80 dB, while band motion error rises from 2.098 to 2.162 dB.

The recovery pass mainly improves consonant balance. On two channels at 60 Hz, the strongest 150 Hz band in the 100–6000 Hz range takes 55.9% of the power on the hao onset, up from 43.6% with tracking alone. The source measures 18.9%. A whistle may remain, and single-channel results can still lack high-frequency energy. The detector may classify background noise or a bright pitched sound as a consonant. These examples do not establish perceived wateriness, speech intelligibility or performance on isolated singing.

For a second phrase, "zhongwen yuyin hecheng", the settings were frozen before running the same two-channel 60 Hz conversion. An eSpeak NG Mandarin WAV generated with the settings in `source.py` gave band motion errors of 2.721, 2.164 and 2.157 dB in the same order as the table above. Weak-bin power rose from 0.442% to 0.629% and 0.642%. The pooled RMS of the automatically selected ticks relative to utterance RMS differed from the target by -6.39, -3.45 and -1.66 dB. Using the existing OPL3 playback of that phrase as input gave motion errors of 3.124, 2.623 and 2.675 dB and pooled RMS errors of -0.68, +0.33 and -0.37 dB. The latter input leaves little room for level recovery. These are additional waveform tests. There are no manually labeled consonant intervals for this phrase.

### Reproduction

Run the commands below from this experiment directory after building the peak-tracking set. The batch builder reuses the corresponding VGM register streams to save time. The regression test compares fresh WAV conversions byte for byte with the two reference exports above and checks all 15 added takes against their parents. The converter accepts an integer rate from 45 through 400 Hz.

~~~powershell
python clarity.py audio/zh-source.wav .temp/check-voice --hz 60 --lanes 2
python clarity_compare.py audio/zh-source.wav .temp/three-versions --hz 60 --lanes 2
python clarity_build.py
python clarity_check.py
python serve.py --port 8748
~~~

`clarity_compare.py` creates a new folder with all three WAV, VGM and VGZ exports, `metrics.json` and a separate `comparison.wav`. The listening reel plays the source, joint refinement, peak tracking and consonant recovery in order. It uses a constant gain per clip to match the AC RMS of the source-aligned region, with 350 ms of silence between clips. Each chip export remains independent.

## Reducing the watery sound

Try the Mandarin two-channel comparison at [60](http://127.0.0.1:8746/?take=zh-two-flow-60), [90](http://127.0.0.1:8746/?take=zh-two-flow-90), [97](http://127.0.0.1:8746/?take=zh-two-flow-97), [120](http://127.0.0.1:8746/?take=zh-two-flow-120) or [180 Hz](http://127.0.0.1:8746/?take=zh-two-flow-180). The A/B button plays the same-rate control first, then the new version. The level match applies one playback gain per file. The earlier release examples remain available unchanged. Mandarin one- and three-channel fits and both formant scores have four rates. The English three-channel cross-check has two.

The waveform controls use joint refinement from the earlier experiment, extended to the new rates. The score controls use the original parameter trajectories. At 97 Hz the 44.1 kHz sample clock gives 35 waits of 454 samples and 62 waits of 455 per second. All times remain on the exact integer grid `floor(i * 44100 / hz)`.

Three observations motivated the new search.

1. The previous fit often assigned a high partial for a single interrupt, dropped it and brought it back. For example, around 1.27–1.30 s into the Mandarin source, a line near 2.7 kHz blinks in and out. The new fit tracks sets of peaks over the utterance with dynamic programming, using a 36 ms analysis window independent of the interrupt rate. A beam retains up to three distinct register decisions at each step. Actual chip histories, waveform error, the strength of tracked components, pitch offsets, ROM changes and boundary curvature influence selection. A final dynamic program revisits attenuation. Proposals remain peak-guided. This is a bounded search.
2. An attenuation of 15 still produces sound. During source silence the previous fit held pitches near 514 and 561 Hz. The new search compares stationary ROM carriers at F-number zero. Parked lanes stay at attenuation 15. Their phase counters stop while the envelopes can continue to run. A small DC offset and transitions can remain.
3. Consonants made of a few unrelated whistles can sound like bubbles. For sufficiently long high-frequency, low-energy runs, the waveform encoder can dedicate one of two or three channels to a re-articulated ROM gesture. It uses 05 into 07 or, for stronger energy above 6 kHz, 06 into 04 followed by 07. Preparation, release and recovery take real interrupts. This heuristic can misclassify non-speech sounds. The independent score path uses its existing breath markers and 06 into 04.

The duration of preparation matters. In a separate control, 04 at zero pitch for one tick followed by 07 and a 303 Hz 05 test tone put 99.44% of the test tone's Hann power within 40 Hz of 303 Hz at 60 Hz. The same one-tick choice at 90, 97, 120 and 180 Hz gave 83.82%. Keeping 04 for at least 1/60 s restored about 99.44% at all five rates. This control probes a specific envelope history.

### Two-channel Mandarin results

Each cell lists control and revised values, in that order. See [the full measurements](audio/flow.json).

| Hz | Band motion error (dB) | Weak-bin power (%) | Boundary excess (ppm) | Spectrum cosine |
| ---: | ---: | ---: | ---: | ---: |
| 60 | 2.882 → 2.489 | 0.820 → 0.614 | 46.15 → 34.76 | 0.7508 → 0.7262 |
| 90 | 2.945 → 2.505 | 0.808 → 0.740 | 47.59 → 40.68 | 0.8058 → 0.7388 |
| 97 | 3.223 → 2.386 | 0.965 → 0.828 | 41.06 → 38.56 | 0.7895 → 0.7471 |
| 120 | 3.278 → 2.516 | 1.136 → 0.882 | 77.03 → 47.97 | 0.8223 → 0.7567 |
| 180 | 2.852 → 2.400 | 1.447 → 1.097 | 127.05 → 55.88 | 0.8661 → 0.8070 |

The new two-channel fit has less movement error, with lower full-spectrum similarity at all five rates. In the 60 Hz vowel interiors the mean absolute change in the fraction of power above 1.4 kHz fell from 5.87 to 2.73 dB per 16.67 ms window. The reference measures 0.61 dB. The measured consonants are still much more tonal than the source. On the one-channel 60 Hz fit the fricative flux actually rose from 0.247 to 0.353. Neither these metrics nor the chip checks establish a perceptual improvement. No blind speech recognition results are available.

`flow_metrics.py` uses 40 ms Hann windows every 10 ms. Band motion is the RMS difference between changes in source and output relative log power across nine bands, with a 0.001 power floor and an activity gate at 0.003 of the strongest source frame. Weak-bin power is the fraction of 75–6000 Hz output power where even the strongest source bin within ±50 Hz lies over 22 dB below that frame's source peak. The silence measurement reports raw and mean-removed RMS over 10 ms source windows with peak-to-peak amplitude below 0.0001 of the normalized input. Values are relative to output AC RMS and floored at −160 dB. The additional segment statistics use non-overlapping 735-sample windows at every rate. Flux is one minus the cosine between consecutive magnitude spectra within a segment. The peak share uses the strongest six adjacent FFT bins, about 129 Hz.

### Rebuilding the variable-rate tests

The earlier [peak-tracking converter](http://127.0.0.1:8747/?take=encode) runs alongside the listening service. From this experiment directory, after the baseline and click comparisons are built, run the following commands.

~~~powershell
python flow.py audio/zh-source.wav .temp/test-97 --hz 97 --lanes 2
python flow_build.py
python flow_check.py
python serve.py --port 8747
~~~

The converter accepts integer rates from 45 to 400 Hz. A lower rate would need additional handling of the core's 1024-sample buffer. To add another comparison, run `python flow_build.py --families zh-two --hz 113`. The two-channel search works directly from a WAV and uses no transcript or reference segment labels. Only the evaluation uses the marked intervals. The rate is an input parameter. Choosing a rate automatically is outside this experiment.

## Listen and reproduce on Windows

From the repository root in PowerShell, start a separate Chinese-language listening page.

~~~powershell
$env:Path = "D:\msys64\mingw64\bin;$env:Path"
$py = "C:\Python315\python.exe"
Set-Location .\experiments\ym2413-voice
& $py serve.py --port 8746
~~~

Open [the local lab](http://127.0.0.1:8746/). The supplied files play with Python's standard library alone. Compare the source and chip, solo channels on the harmonic and near-sine versions, or download WAV, VGM and VGZ. The local encoder accepts one uncompressed WAV at a time, up to 12 seconds and 10 MiB. Download its output before leaving the page. Uploaded files are temporary.

For a portable listening copy, run `python package_listen.py YM2413-Voice-Lab.zip` from this directory after building the comparison catalog. Extract the archive and open `index.html` directly. It starts on the 60 Hz Mandarin level correction. All listening examples, plots, scores and comparison data work locally. The offline edition omits the upload encoder.

The page pairs a spectrogram with one keyboard per allocated channel. It decodes the VGM to recover each instrument, gate, attenuation, block and F-number. The highlighted key represents the nearest equal-tempered **input** pitch. Multipliers and FM sidebands affect the audible peaks. The keyboard follows the selected chip score even while listening to the source. Use the frame arrows for events faster than the display refresh. The gain display counts up from 0 (weakest) to 15 (loudest). Expand any lane to see held-key transitions and consecutive program runs, including release ticks. The vowel quiz runs locally and does not submit scores.

Direct comparisons include [moving harmonics](http://127.0.0.1:8746/?take=vocal-harmonic-60), [moving near-sine control](http://127.0.0.1:8746/?take=vocal-sine-60), [held harmonics](http://127.0.0.1:8746/?take=held-harmonic-120) and [vowel glide](http://127.0.0.1:8746/?take=vowel-glide-120). The moving vocal reference is an analytic test with synthetic vibrato and moving resonances. No isolated human singer was tested.

For encoding and rebuilding, the tested setup was Python 3.15.1 with NumPy 2.5.5, SciPy 1.18.1, Pillow 13.0.0 and Node.js 24.14.1 on PATH. Use the repository's `web/live_opll.wasm`, `web/live-core.js` and `cli/build/live_trace.exe`. If the executable is missing in a configured Studio checkout, run `cmake --build cli/build --target live_trace` from the repository root. See `cli/CMakeLists.txt` for the libvgm and nlohmann/json prerequisites.

Run the following from the experiment directory with the same PowerShell variables. Rebuilding replaces generated files in this directory.

~~~powershell
# Optional. Recreate the two supplied speech references with the local eSpeak NG build.
# & $py source.py

node probe.mjs
node scan.mjs
& $py held.py
& $py build.py --jobs 2
~~~

- `source.py` checks the pronunciations produced by `refs/espeak-ng/build/src/espeak-ng.exe` and writes `audio/zh-source.wav` and `audio/en-source.wav`. The independent score examples use `zh_ni*.csv` and `en_hello*.csv` under `out/speech/v5/opl3/`.
- `probe.mjs` checks phase and envelope continuity. `scan.mjs` searches prefixes and repeats them after varied prior notes. Their JSON reports use read-only observations of the current wasm32 slot layout. Recheck that layout after changing the core.
- `held.py` writes the stationary control and `held-results.json`. Run it **before** `build.py`, which imports those results, generates the sweep and moving vocal references, exports clips, reruns coverage and produces plots, channel solos and [results.json](results.json). For an existing build, `--only` accepts `vowels`, `score`, `wave`, `groups` or `analysis`. The last option refreshes analysis from existing files.
- To convert another recording, give `wavefit.py` a new output stem. It refuses to replace an existing WAV, VGM or VGZ.

~~~powershell
& $py wavefit.py .\audio\zh-source.wav .\custom\example --hz 120 --lanes 3 --mode harmonic
~~~

`--hz` accepts 60 or 120, `--lanes` accepts 1–3. Defaults are 120, 3, `--mode fit` and `--start short`. Other starts are `deep` and `cold`. The `harmonic` and `sine` modes supply their own preparation. Use `--mode single --start cold` to reproduce the fixed 05 speech control.

## Why patch history matters

Changing the instrument with the key high preserves the instantaneous operator phases and envelope state on this core. The new parameters then govern the evolving note. At a 514 Hz input, a cold ROM 05 puts 83.67% of late Hann-window power within ±50 Hz of its fundamental. Preparing with 10 → 14 → 11 before 05 raises this to 99.99%. A full key-low tick before 05 brings it back to about 83.67%. See [probe-results.json](probe-results.json).

The `fast` recipe holds the gate high at attenuation 15 for four ticks. Play 07 at 4200 Hz, 02 at 19 Hz (60 Hz IRQ) or 80 Hz (120 Hz IRQ), 14 at 80 Hz, then 11 at 514 Hz. Switch to 05 at the desired pitch and level. This passed the envelope criterion in 128/128 tested histories per rate. A shorter three-step candidate passed only 9/128 and 7/128. Attenuation 15 can leak sound. See `scan-results.json` for the exact sequences.

`formants.py` places three voices at the target resonances for A, I, U, E and O. Each target uses a ±max(60.5 Hz, 6%) band. In the middle 200 ms of each vowel, all versions below located 15/15 peaks over five vowels. The table shows mean power inside the target bands relative to 65 Hz–10 kHz.

| Vowel control | 60 Hz | 120 Hz |
| --- | ---: | ---: |
| Fixed 05 | 85.98% | 85.98% |
| Fixed 04 | 89.84% | 89.84% |
| Warm 04 → 07 → 05 | 99.34% | 99.49% |
| Fast four-tick preparation → 05 | 99.9984% | 99.9984% |
| Quick 10 → 14 → 11 → 05 | 99.9984% | 99.9984% |
| Quick with re-key | 86.44% | 86.44% |

`glide` connects the vowels without re-attacking. `lines` and `reed` use the CSV score to compare three resonance tracks with a pitched source plus two tracks. These narrow-band tests measure placement. Real voiced speech also needs a harmonic source, evolving bandwidth and consonants.

## How many peaks survive the mix?

`held.py` fits an analytical 182 Hz source with 15 partials. It compares 15 near-sine candidates against a bank of 225 candidates. Both fits use three channels. The VGZ trace confirms zero writes inside the held interval. In the 120 Hz version, lane 1 changes from 14 to 07 and holds 182 Hz at attenuation 0. It matches 14 target peaks throughout the 64 measured windows. Several other lane hits overlap those same targets.

`coverage.py` checks 50 ms Hann windows every 735 samples. The source must pass a −30 dB RMS gate and a periodicity threshold of 0.45. Dense windows have at least six retained peaks. Each trace retains up to 15 peaks at 80–6000 Hz within 25 dB of its strongest bin, with 3 dB prominence and 60 Hz spacing. One clip-wide RMS gain applies to every replay lane. A match requires ±25 Hz and ±9 dB. Peak F1 pools precision and recall. Off-target power is the in-band mix power outside ±40 Hz of all retained source peaks.

| Dense windows | IRQ | Mean hits, near sine | Mean hits, harmonic | Harmonic peak F1 | Harmonic off-target |
| --- | ---: | ---: | ---: | ---: | ---: |
| Held, 64 | 60 | 3.00 | 12.31 | 0.884 | 0.21% |
| Held, 64 | 120 | 3.00 | 14.00 | 0.936 | 0.34% |
| Moving vocal, 106 | 60 | 3.00 | 9.07 | 0.721 | 2.34% |
| Moving vocal, 106 | 120 | 3.18 | 8.14 | 0.644 | 5.36% |
| Mandarin, 66 | 60 | 3.45 | 5.12 | 0.408 | 7.18% |
| Mandarin, 66 | 120 | 5.30 | 5.85 | 0.437 | 6.80% |
| English, 52 | 60 | 3.35 | 5.67 | 0.478 | 8.11% |
| English, 52 | 120 | 4.12 | 6.17 | 0.486 | 14.85% |

In `en-harmonic-120`, the best mix window centers on 0.791667 s after preparation. The three lanes match 5, 4 and 1 distinct targets, all ten retained in the sum. This is a selected example. A moving 50 ms window spans three or six IRQs. Pitch changes, leakage and phase cancellation affect peak counts. Overlapping windows are correlated. The periodicity gate excludes many transients. `segments.py` separately checks manually marked vowel and fricative interiors.

## Choosing an encoder

`fit.mjs` restores the real chip state for each trial, renders a complete interrupt and commits the selected registers. `flat` minimizes sample error. `fit` adds first differences to favor detail. `detail` refines pitches and adjusts attenuation for weak attacks. `harmonic` and `sine` use the same weighted magnitude and phase objective in `pursuit.mjs`. The former tries families of FM partials around candidate fundamentals. The latter uses prepared ROM 05. Every final score is replayed continuously.

| Speech at 120 Hz | Mandarin correlation | Mandarin spectrum | English correlation | English spectrum |
| --- | ---: | ---: | ---: | ---: |
| Fixed 05, cold | 0.675 | 0.805 | 0.679 | 0.811 |
| Flat | 0.780 | 0.877 | 0.805 | 0.875 |
| Fit | 0.758 | 0.880 | 0.775 | 0.862 |
| Near sine | 0.695 | 0.857 | 0.736 | 0.829 |
| Harmonic | 0.646 | 0.839 | 0.657 | 0.829 |

Correlation compares aligned samples after removing preparation. Spectrum is a magnitude cosine over 40 ms Hann frames at 10 ms hops. The held harmonic control at 60 Hz scores 0.9813 on spectrum and −0.8037 on correlation because harmonic phases differ. Extra peak matches can also add unwanted energy. None of these metrics measures intelligibility. The speech references are two synthetic phrases with no blind listener scores.

## Register and replay checks

`replay.py` emits only YM2413 writes, explicit waits and end-of-stream. Tick `i` starts at `floor(i × 44100 / IRQ)`, giving 735 samples at 60 Hz or alternating 367 and 368 at 120 Hz. It validates serialized commands, then imports both files with `live_trace.exe`. Both event streams must match the planned sample positions and register words exactly. `replay.mjs` plays the imported stream through Studio's core at 3,579,545 Hz. The WAV uses one gain to reach 90% peak. Solos keep that gain. Each spectrogram has its own 60 dB display range.

The baseline has 66 verified VGM/VGZ pairs. The listening comparison adds 32 pairs. Across all 98 pairs there are 56,369 writes and at most nine writes per tick. The report includes the core SHA-256. Physical bus timing, chip revisions and real-hardware envelope behavior remain untested.

To replay an existing pair and inspect raw channel peaks from PowerShell, use the experiment directory.

~~~powershell
@'
from pathlib import Path
import replay
base = Path("audio/en-harmonic-120").resolve()
words = replay._trace(base.with_suffix(".vgz"))
assert words == replay._trace(base.with_suffix(".vgm"))
print(abs(replay._play(words, 3)).max(axis=1))
'@ | & $py -
~~~

Related local code includes `refs/wavemml/work/emu_c/` and `cli/tools/wav2vgm/`. The latter defaults to `SUBSTEPS 32` in `wav2vgm.h` and schedules level ramps and waits in `core.c`. The YM2413 experiment performs its search offline and emits a single update boundary per interrupt.

## Clicks at 60 and 120 Hz

Start with the three-channel Mandarin [level correction at 60 Hz](http://127.0.0.1:8746/?take=zh-fit-level-60) and [joint refinement at 120 Hz](http://127.0.0.1:8746/?take=zh-fit-refine-120). A/B plays the original followed by the selected correction. The optional level match attenuates playback by a single constant per file, matching body RMS within each family across both rates. It leaves downloads unchanged. RMS does not measure perceived loudness.

| Mandarin fit | IRQ | Excess curvature (ppm) | Waveform correlation | Spectrum cosine |
| --- | ---: | ---: | ---: | ---: |
| Original | 60 | 150.59 | 0.7273 | 0.8278 |
| Level only | 60 | 27.15 | 0.7208 | 0.8245 |
| Joint refinement | 60 | 24.30 | 0.7335 | 0.8120 |
| Original | 120 | 1018.97 | 0.7582 | 0.8799 |
| Level only | 120 | 66.72 | 0.7369 | 0.8683 |
| Joint refinement | 120 | 32.44 | 0.7675 | 0.8734 |

`continuity.py` sums squared second differences centered at samples t−1, t and t+1 at interior IRQ boundaries. It subtracts the expected energy estimated from offsets ±5 through ±44 and divides by the aligned signal's AC energy. The result in parts per million is signed and accounts for boundary density. Negative values can occur on noisy material. Sharp consonants can also raise this diagnostic. It measures neither a count of audible clicks nor speech recognition.

Seven [rate controls](audio/rate-control.json) repeat each 60 Hz decision for two 120 Hz ticks. All seven have identical libvgm events and PCM16 to the corresponding 60 Hz take. For the original Mandarin three-channel fit, independently re-encoding at 120 Hz increases jumps of at least three attenuation steps from 27.47 to 106.14 per body second across lanes. The [single-tick test](audio/isolate.json) starts each alternative from exactly the same preceding chip history. Holding only the attenuation constant cuts raw boundary curvature from 1032.12 to 85.01 ppm in that 120 Hz take. These raw figures include background curvature. The experiment isolates local changes, with a fresh trial for each boundary.

The original fit proposes up to seven peaks per interrupt. Its typical analysis window shrinks from 27.8 ms to 13.9 ms as the IRQ doubles, and its pitch offsets scale with the IRQ. The search tests actual multi-partial ROM outputs with phase history, then selects a local combination. It has no term across adjacent frames. The candidate pitches are still peak-guided. The v1 release covered only 60 and 120 Hz.

- **Level only** fixes ROM, pitch, key state, preparation and release. Each attenuation may move up to two steps from the original. `levels.py` precomputes the output of adjacent offsets by replaying register streams. It batches independent alternatives on spare emulator channels during analysis. The exported stream uses only the requested one to three lanes. Dynamic programming minimizes waveform change and boundary curvature over the clip. The selected path must reproduce the prediction on full replay.
- **Joint refinement** uses a 27.78 ms analysis window at both rates. It ranks additional pitch and level candidates using the preceding two samples and the first three trial samples, then runs the same level optimization. Short trial renders are discarded. No register change is scheduled inside a tick.
- **60 Hz pacing** keeps the original formant score on even 120 Hz ticks and adds selected intermediate attenuation changes. See the [score controls](audio/score-rate.json) for the effects of preparation, breath timing and midpoint selection.

Run these after building the baseline to reproduce the [comparison catalog](audio/comparison.json).

~~~powershell
& $py rate_control.py
node isolate.mjs
& $py score_rate.py
& $py polish.py
node clean_check.mjs
~~~

`clean_check.mjs` independently compares every VGM with its decompressed VGZ, checks the header, register set and waits, and starts a new pinned Studio WASM instance per pair. It calls only initialization, write, render and output functions and reads the output buffer. It never restores snapshots. All 8,115,488 normalized PCM16 samples match the exported WAVs.
