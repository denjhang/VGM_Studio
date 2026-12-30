# Low-rate ROM playback

[Listen to SGM guitar](http://127.0.0.1:8764/?clip=sgm-guitar&mode=smooth8000) · [Raw P25 → Economy 8 kHz → Smooth 8 kHz](../../out/YM2413-ROM-PCM/sgm-guitar/p25-eco-smooth.wav) · [All band measurements](../../out/YM2413-ROM-PCM/treble.csv) · [Spectral lines](../../out/YM2413-ROM-PCM/treble.json)

Use **Smooth 8 kHz** to suppress treble on the SGM clean guitar. For a size close to P25, **Economy 8 kHz** reduces treble by 8.2 dB while saving 4.7% of the VGZ. Economy 11.025 kHz retains more of the pick and is a useful compromise. The two guitars have different harmonic content. Fluid benefits more from the extra bandwidth. The 6 kHz settings noticeably soften the snare.

The three-way WAV concatenates the actual chip replays with 250 ms of silence on each boundary. Each part is checked sample for sample against the corresponding libvgm recording. The page's P25 → B transport uses the same gain for both sides. No treble filter is applied to playback audio, the WAV files or the comparison. Only the encoder target is filtered.

## All instruments

This section covers the original 30-solo collection. See [the drum experiment](DRUMS.md) for the expanded kits and their dedicated full-band profiles.

[Economy VGZ pack](../../out/YM2413-ROM-PCM/ym2413-eco-all-rates.zip) · [Smooth VGZ pack](../../out/YM2413-ROM-PCM/ym2413-smooth-all-rates.zip) · [Fixed grid VGZ pack](../../out/YM2413-ROM-PCM/ym2413-grid-all-rates.zip) · [Economy 6 kHz only](../../out/YM2413-ROM-PCM/ym2413-eco-6000.zip) · [Source notes](SOURCES.md)

The bank buttons switch between the two renders of the same instrument. **All four** plays 16 → 11.025 → 8 → 6 kHz, using one gain throughout. The raw WAV under Native players has a 250 ms silent gap between files. Packaging checks each segment against the corresponding replay sample for sample. The ZIPs contain the original VGZ files grouped by rate and SoundFont. They exclude the nine-channel mix.

The following figures cover all 30 solos, 54.420 s in total. Use `region=full` in [treble.csv](../../out/YM2413-ROM-PCM/treble.csv) for every instrument, including both clean guitars. The page uses the sustain for those two guitar displays. Values in dB are arithmetic means across notes. The treble column includes both useful harmonics and distortion at 4–16 kHz relative to the SF2 reference at 30–2,000 Hz. SNR compares B to full-band A. Target SNR uses the filtered target. Sizes are sums of actual VGZ bytes divided by total minutes, with saves relative to Dense.

| Profile | VGZ bytes | MB/min | Saved | Treble, dBr | SNR, dB | Target SNR, dB |
|---|---:|---:|---:|---:|---:|---:|
| Dense | 1,758,221 | 1.938 | 0% | −26.15 | 31.82 | — |
| P25 | 652,706 | 0.720 | 62.9% | −23.40 | 26.69 | — |
| Economy 16 | 996,382 | 1.099 | 43.3% | −26.80 | 25.99 | 27.21 |
| Economy 11.025 | 737,462 | 0.813 | 58.1% | −28.09 | 23.42 | 26.21 |
| Economy 8 | 600,158 | 0.662 | 65.9% | −32.68 | 19.89 | 25.49 |
| Economy 6 | 475,238 | 0.524 | 73.0% | −31.90 | 17.25 | 24.57 |
| Smooth 16 | 1,330,072 | 1.466 | 24.4% | −27.99 | 29.66 | 32.00 |
| Smooth 11.025 | 1,322,801 | 1.458 | 24.8% | −30.40 | 27.34 | 32.15 |
| Smooth 8 | 1,295,225 | 1.428 | 26.3% | −38.22 | 23.05 | 32.37 |
| Smooth 6 | 1,262,776 | 1.392 | 28.2% | −38.60 | 20.06 | 32.44 |
| Fixed grid 16 | 552,327 | 0.609 | 68.6% | −23.67 | 21.94 | 22.53 |
| Fixed grid 11.025 | 303,166 | 0.334 | 82.8% | −23.41 | 19.47 | 20.69 |
| Fixed grid 8 | 280,824 | 0.310 | 84.0% | −23.56 | 16.58 | 18.95 |
| Fixed grid 6 | 223,797 | 0.247 | 87.3% | −22.51 | 14.39 | 17.49 |

Economy 8 kHz is a useful starting point. It has lower treble than Economy 6 kHz on 27 of 30 notes. Shorter holds can reduce high-frequency errors even when the input has more bandwidth. Smooth 8 kHz removes a further 5.54 dB on average at about 2.16 times the VGZ size. A weaker top end also changes the character of some instruments. These choices apply to the tested notes and velocities.

| Listen to four Economy replays | First rate to try | Full-band SNR at that rate | Why |
|---|---:|---:|---|
| [Fluid electric piano](../../out/YM2413-ROM-PCM/fluid-epiano/eco-rates.wav) | 6 kHz | 27.9 dB | Most of the tone survives the low cutoff. |
| [SGM flute](../../out/YM2413-ROM-PCM/sgm-flute/eco-rates.wav) | 8 kHz | 25.2 dB | The pitch stays clear with a softer attack. |
| [Fluid cello](../../out/YM2413-ROM-PCM/fluid-cello/eco-rates.wav) | 8 kHz | 26.7 dB | 6 kHz loses another 5.2 dB. |
| [SGM violin](../../out/YM2413-ROM-PCM/sgm-violin/eco-rates.wav) | 11.025 kHz | 23.9 dB | The bow harmonics weaken at 8 kHz. |
| [Fluid trumpet](../../out/YM2413-ROM-PCM/fluid-trumpet/eco-rates.wav) | 16 kHz | 21.9 dB | The 8 kHz version falls to 10.0 dB. |
| [SGM alto sax](../../out/YM2413-ROM-PCM/sgm-sax/eco-rates.wav) | 16 kHz | 21.1 dB | At 6 kHz, the result is much duller at 4.8 dB. |

Long, quiet releases such as SGM vibraphone can hold a register value for more than 65,535 ticks. The writer now emits consecutive legal wait commands in that case. This preserves every event timestamp without an extra chip write.

## Where the treble comes from

P25 is a sparse register profile. Its number is a change cost in native counts. Its PCM input is still 44,100 Hz. Long holds and jumps leave distortion in the guitar sustain. The legacy 11,025 Hz register grid produces additional spectral images. A 2,312.68 Hz partial has images near 8,712 and 13,338 Hz. Measured levels at those frequencies fall from −32.25 and −34.98 dBr on the old grid to −65.01 and −64.63 dBr on Smooth 11.025 kHz. Input filtering alone cannot remove images created later by the hold and by operator feedback.

### SGM clean guitar, key 64, velocity 100

The 4–16 kHz column measures replay power during 0.25–2.30 seconds, relative to the unmodified SF2 recording's 30–2,000 Hz power over the same interval. The original's 4–16 kHz level is −41.70 dBr. The common-band SNR compares the original and replay between 30 and 2,000 Hz. Raw B is divided by the same fixed 1600/8192 gain for all measurements. Write rates and VGZ byte counts cover the entire 2.986 s file. The clock and VGM timebase stay unchanged.

| Profile | Writes/s | VGZ bytes | 4–16 kHz, dBr | Common-band SNR, dB |
|---|---:|---:|---:|---:|
| P25 | 4,934 | 25,707 | −20.02 | 25.42 |
| Legacy 11,025 Hz | 9,170 | 21,748 | −19.35 | 26.35 |
| Fixed grid 16,000 | 11,837 | 33,962 | −25.38 | 25.19 |
| Fixed grid 11,025 | 8,733 | 18,210 | −22.21 | 22.23 |
| Fixed grid 8,000 | 6,993 | 17,160 | −19.79 | 19.64 |
| Fixed grid 6,000 | 5,408 | 14,454 | −18.54 | 17.13 |
| Economy 16,000 | 11,726 | 44,147 | −31.56 | 27.78 |
| Economy 11,025 | 8,295 | 30,397 | −29.65 | 25.75 |
| Economy 8,000 | 6,767 | 24,486 | −28.22 | 24.37 |
| Economy 6,000 | 5,264 | 18,133 | −26.72 | 23.32 |
| Smooth 16,000 | 18,113 | 70,646 | −34.37 | 33.20 |
| Smooth 11,025 | 18,183 | 71,093 | −35.05 | 33.30 |
| Smooth 8,000 | 18,119 | 70,621 | −35.36 | 33.10 |
| Smooth 6,000 | 17,798 | 69,609 | −35.55 | 33.49 |

The Smooth 8 kHz common-band level differs from A by −0.02 dB. Economy 8 kHz differs by −0.10 dB. These changes are small relative to the treble reductions. Even Smooth leaves some residual noise. Lower treble can also mean the loss of desirable harmonics. The page's whole-file SNR includes that loss. See the separate targetSnr in each results.json for accuracy against the intentionally narrowed signal.

## Encoding

[lowrate.py](lowrate.py) uses a symmetric Kaiser FIR and rational polyphase conversion to create an actual lower-rate signal. The one-pass cutoff is 0.41 times the intermediate rate, giving 6,560, 4,520.25, 3,280 and 2,460 Hz respectively. The intermediate samples are reconstructed at the VGM tick rate before the chip search. Both conversions use the same prototype and compensate group delay. The sample count of the original reference determines the final duration.

- **Fixed grid** only permits new instrument/attenuation values on a schedule of rounded absolute sample positions at the selected rate. At 8,000 Hz each step is five or six VGM ticks. Repeated bytes are omitted. Priming and final key-off are separate. Each candidate is evaluated over the entire interval including ROM feedback.
- **Smooth** can use intermediate VGM ticks for smaller, more frequent steps. [smooth.h](smooth.h) penalizes both squared signal error and the squared difference between that error and a running low-pass prediction of prior error. The latter discourages rapid fluctuations. Eight paths compete with 32 decisions of history. Signals with RMS first difference below 3.5% of signal RMS use a wider search and a lower change cost. This avoids long plateaus on the two bass notes. Those settings are recorded in laneSettings.
- **Economy** uses [holds.h](holds.h) to compare variable holds of one to eight ticks and retain four chip states per endpoint. Each extension simulates feedback, level, envelope safety and resampling across every tick in the interval. A hold can continue with the same code. Backtracking recovers the register sequence. The change cost depends on the local signal level and sample rate. This gives a lower file size than Smooth while retaining adaptive timing.

All 12 versions use the original one-channel-per-stream ROM setup. Only Fixed grid couples the intermediate PCM rate to the register grid. The other two profiles use a 44,100 Hz scheduling grid with variable actual writes. A low input rate cannot establish compatibility with a physical YM2413.

## Rebuild and check

Use the [main rebuild commands](README.md) for a clean build. With the existing 13 profiles and their source files, the following PowerShell commands update just the 12 low-rate profiles and rebuild the local page. The compiler watches both additional C headers.

```powershell
$lab = 'experiments/ym2413-rom-pcm'
$python = 'C:\Python315\python.exe'
$modes = foreach ($family in 'grid','smooth','eco') {
    foreach ($rate in 16000,11025,8000,6000) { "$family$rate" }
}
& $python "$lab/build.py" --jobs 4 --modes $modes
& $python "$lab/treble.py"
& $python "$lab/package.py"
node "$lab/verify.mjs"
```

The [measurement tool](treble.py) uses Hann spectra with 75% overlap and up to 4,096 samples per window. Line measurements integrate ±15 Hz around the peak with one window spanning the sustain. The [verification report](../../out/YM2413-ROM-PCM/verification.json) includes register scheduling and nine-voice isolation. In the 0.600–0.900 s overlap window, Economy 8 kHz required 74,880 writes/s, Smooth 8 kHz required 217,557 writes/s and even Fixed grid 6 kHz required 46,620 writes/s. All exceed the physical full-transaction ceiling in this window. These are emu2413 playback results.
