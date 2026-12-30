# Drum playback at five input rates

[SGM snare · Lite](../../out/YM2413-ROM-PCM/sgm-snare/drumLite-rates.wav) · [SGM snare · Full](../../out/YM2413-ROM-PCM/sgm-snare/drum-rates.wav) · [Both families at every rate · 200 VGZ files](../../out/YM2413-ROM-PCM/kits/ym2413-drums-all-rates.zip)

**All five** plays 44.1 → 16 → 11.025 → 8 → 6 kHz for the selected drum family. The 44.1 kHz files keep their original IDs, `drumLite` and `drum`. Lower rates append the input rate in Hz, such as `drumLite8000` or `drum16000`. A family switch retains the current rate when supported. The ten-hit player and individual WAV, VGM and VGZ links follow the selection. The SF2 reference can be selected separately.

Each lower-rate target uses the [same anti-alias filter](lowrate.py) as other comparisons. The cutoff is 41% of the intermediate sample rate. The drum search keeps its own change cost, attack protection, width, tilt and pole. All output replays use a 44.1 kHz VGM timebase. Higher input rates preserve more of the snare and cymbal spectrum. The following three-way checks and measurements refer to the original 44.1 kHz drum modes.

[Drum kit](http://127.0.0.1:8764/?clip=sgm-snare&mode=drumLite) · [Snare comparison](../../out/YM2413-ROM-PCM/sgm-snare/drum-check.wav) · [Closed hi-hat comparison](../../out/YM2413-ROM-PCM/sgm-closedhat/drum-check.wav) · [60 VGZ files](../../out/YM2413-ROM-PCM/kits/ym2413-drums.zip) · [Drum verification](../../out/YM2413-ROM-PCM/verification-drums.json)

Each comparison plays Economy 6 kHz, Drum Lite and Drum Full in sequence. The kit player presents the following isolated hits in order. Each hit uses one melodic YM2413 channel. The 250 ms gaps are added only to the listening reels. Each B segment is checked against the unmodified libvgm replay. The reference reels use the same fixed 1600/8192 gain as the chip target.

| SoundFont | SF2 | Economy 6 kHz | Drum Lite | Drum Full |
|---|---|---|---|---|
| SGM-V2.01 | [A](../../out/YM2413-ROM-PCM/kits/sgm-reference.wav) | [6k](../../out/YM2413-ROM-PCM/kits/sgm-eco6000.wav) | [Lite](../../out/YM2413-ROM-PCM/kits/sgm-drumLite.wav) | [Full](../../out/YM2413-ROM-PCM/kits/sgm-drum.wav) |
| Fluid R3 GM | [A](../../out/YM2413-ROM-PCM/kits/fluid-reference.wav) | [6k](../../out/YM2413-ROM-PCM/kits/fluid-eco6000.wav) | [Lite](../../out/YM2413-ROM-PCM/kits/fluid-drumLite.wav) | [Full](../../out/YM2413-ROM-PCM/kits/fluid-drum.wav) |

Both banks use bank 128, program 0. The snare comes from the [base manifest](../../out/YM2413-ROM-PCM/source/manifest.json). The [drum manifest](../../out/YM2413-ROM-PCM/source/drums.json) records all other zones, layers, envelopes and release lengths. The complete Fluid crash recording lasts 8.673 s.

| Hit | Key | Velocity | Gate, ms |
|---|---:|---:|---:|
| Kick drum | 36 | 108 | 100 |
| Acoustic snare | 38 | 112 | 120 |
| Side stick | 37 | 100 | 80 |
| Hand clap | 39 | 104 | 100 |
| Closed hi-hat | 42 | 96 | 80 |
| Open hi-hat | 46 | 96 | 180 |
| High tom | 50 | 108 | 120 |
| Low tom | 45 | 108 | 120 |
| Ride cymbal | 51 | 100 | 200 |
| Crash cymbal | 49 | 100 | 200 |

## Encoding

At 44.1 kHz the target is the original waveform. A 4 kHz high-pass detector estimates local brightness over 352 samples of the chosen target. The ratio of high-band RMS to total RMS reduces the cost of a register change by up to 52% in amplitude before squaring. Both encoders multiply the squared change cost by 0.06 in the first 65 ms. This protects the drum attack and allows further changes during a bright cymbal decay. The detector never feeds the output.

The search predicts the YM2413 feedback and resampler state on every VGM tick. It penalizes waveform error and rapid changes in that error. Drum Lite keeps six candidates and uses a larger change cost. Drum Full keeps nine with a lower change cost. The same ROM restrictions apply to the entire kit. Every B WAV is the emulator replay with no added noise, filtered output or mixed reference signal.

## Results

The 20 recordings total 33.669 s, excluding the extra gaps on the listening reels. File sizes sum individual VGZ files. SNR columns average per-hit dB values. Attack covers 65 ms. In the 4–16 kHz band, level difference compares B power to A power. SNR compares A power to the power of B minus A. This distinguishes preserved cymbal detail from unrelated high-frequency energy. Both measurements use full clips, fixed alignment and the original analytical gain.

| Profile | VGZ bytes | SNR, dB | Attack SNR, dB | 4–16 kHz level difference, dB | 4–16 kHz SNR, dB |
|---|---:|---:|---:|---:|---:|
| Dense | 1,031,389 | 24.32 | 24.08 | +0.04 | 17.98 |
| Balanced | 716,226 | 24.14 | 24.10 | +0.06 | 17.75 |
| Economy 6 kHz | 141,072 | 7.75 | 7.56 | −26.73 | −0.11 |
| Drum Lite | 411,478 | 22.20 | 24.59 | +0.09 | 16.94 |
| Drum Full | 671,514 | 24.92 | 25.93 | +0.02 | 19.43 |

Drum Lite saves 60.1% against Dense. It retains the SGM snare's high band within 0.02 dB and the closed hi-hat's within 0.14 dB. Very quiet tails can become grainy. Use Drum Full for sustained cymbals or for the SGM low tom, where high-band error is more apparent in Lite. The results describe emu2413 at 44,100 Hz. No hardware capture was made.

The close level match applies specifically to 4–16 kHz. Above 16 kHz the SGM snare has little source energy. Its SF2 level is −41.44 dBr, while Lite measures −30.49 dBr and Full measures −32.11 dBr, all relative to SF2 power at 30–2,000 Hz. The additional high-frequency error is measurable even with a well-matched attack. See the `topADb`, `topDb` and `topErrorDb` fields in [treble.csv](../../out/YM2413-ROM-PCM/treble.csv).

## Rebuild

With the original instrument set in place, run these commands from the repository root. The original snare is included by the drum build. For a clean rebuild see [the main instructions](README.md).

```powershell
$lab = 'experiments/ym2413-rom-pcm'
$python = 'C:\Python315\python.exe'
& $python "$lab/sources.py" --drums
& $python "$lab/build.py" --drums --jobs 4
& $python "$lab/treble.py"
& $python "$lab/package.py"
node "$lab/verify.mjs" --drums-only
```
