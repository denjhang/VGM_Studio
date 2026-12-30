# Phase-controlled PCM on one YM2413 voice

[Listen to the closed hi-hat](http://127.0.0.1:8764/digifm/index.html?clip=sgm-closedhat) · [Kick](http://127.0.0.1:8764/digifm/index.html?clip=sgm-kick) · [Snare](http://127.0.0.1:8764/digifm/index.html?clip=sgm-snare) · [Guitar](http://127.0.0.1:8764/digifm/index.html?clip=sgm-guitar)

**Play A–D** runs the SF2 reference, previous encoder, Pitch + ROM and Hybrid with 250 ms gaps. If the browser blocks scripted playback, press the audio control or open the A–D WAV. Diagnostic files can have large DC offsets and loud high-frequency noise. They are excluded from this sequence.

## Five actual input rates

[Compare kick sizes and play all five rates](http://127.0.0.1:8764/digifm/index.html?clip=sgm-kick&rate=44100&mode=plus) · [Strict updates](http://127.0.0.1:8764/digifm/index.html?clip=sgm-kick&rate=6000&mode=grid) · [Every measured file size](http://127.0.0.1:8764/digifm/compare.csv)

The rate selector chooses the target PCM sampling frequency. Each of six SF2 sounds has 14 methods at **44,100 / 16,000 / 11,025 / 8,000 / 6,000 Hz**. The page shows VGM and VGZ sizes in bytes from the files on disk, the percentage saved by gzip and the VGZ change relative to 44,100 Hz. A negative saving indicates a larger file. Five-rate comparison WAVs play from high to low with 250 ms gaps. A–D always uses the current rate. Method changes affect the five-rate table.

| SGM kick, Joint Plus | VGM bytes | VGZ bytes | Saved by gzip | Strict grid VGM bytes | Strict grid VGZ bytes |
|---:|---:|---:|---:|---:|---:|
| 44,100 Hz | 16,389 | 7,304 | 55.4% | 28,854 | 11,422 |
| 16,000 Hz | 11,365 | 5,296 | 53.4% | 12,625 | 5,376 |
| 11,025 Hz | 9,575 | 4,573 | 52.2% | 9,370 | 3,646 |
| 8,000 Hz | 7,635 | 3,695 | 51.6% | 7,931 | 3,215 |
| 6,000 Hz | 6,299 | 3,117 | 50.5% | 6,702 | 2,743 |

The source is always the original 44.1 kHz dry mono SF2 render. [rates.py](rates.py) uses a symmetric Kaiser FIR at 0.41 times the selected rate, downsamples the source, then interpolates that PCM back onto the VGM timeline for scoring. It exports the low-rate signal as a separate 16-bit mono input WAV for inspection. The search uses floating point samples. The rate-matched A uses the original active interval with silence outside it. VGM time and all replay WAVs remain at 44,100 Hz. The chip model advances at approximately 49.716 kHz. No audio filtering is applied after chip playback.

- **Updates** counts distinct VGM ticks with an effective state change. **Writes/s** counts register commands, including multiple addresses written together. Both use the original note-on through its last nonzero sample. The full-file byte counts include setup, tail and shutdown.
- **Strict grid** in [grid.c](grid.c) permits a new command only at the nearest tick to each input sample boundary. Index j maps to 4410 + floor((44100 × j + rate / 2) / rate). The score includes every intermediate OPLL cycle and output tick in the hold. The audit checks every active write. Other methods can update on any VGM tick to minimize error against the band-limited input.
- **Block + AM** in [blocks.c](blocks.c) models all eight blocks, 19-bit phase, key scaling, vibrato, modulator feedback, envelope timing and the time-varying amplitude of ROM 12. With the low frequency byte fixed at zero, only registers 0x20 and 0x30 carry changes in the active span. The key remains on. The search never writes user patch 00.
- **Joint Plus** adds seven further pitch choices. Its write costs are 3, 5, 6, 8 and 10 in descending rate order. A rate-dependent error derivative penalty reduces rapid residual changes. Its rate sweep therefore includes a write-budget change. Hybrid keeps the same search cost at every rate, which isolates the effect of PCM rate. On the 44.1 kHz kick Joint Plus reaches 44.32 dB at 7,304 compressed bytes. Block + AM reaches 39.40 dB at 4,997 bytes.
- **SNR** uses the full-band original, including treble removed by downsampling. **Target** uses the rate-matched PCM. Judge bandwidth loss with the former, coding accuracy with the latter. Drum Lite and Adaptive keep their original algorithms when re-encoded at low rates. The comparison WAVs contain raw chip sections whose sample payloads are checked against the individual replays.

## What carries over from the SID

The [SounDemoN method explained by Linus Åkesson](https://linusakesson.net/music/platform-hopping/index.php) uses the high frequency byte to control how far the 24-bit SID phase accumulator advances after TEST resets it. At 128 clocks a triangle can cover its rising half. Briefly enabling that waveform samples the level. Deselecting all waveforms lets the output hold the level while the next phase is prepared. Timing errors affect the resulting amplitude. Other SID methods use the volume register or the pulse-width comparator. See the [C=Hacking discussion of PWM](https://www.neperos.com/article/pqo01d1e63da482f).

The neighboring spfm_sid6581 checkout contains WebSID's `third_party/websid/src/digi.cpp` (functions `recordFreqSample` and `handleFreqModulationDigi`) and libreSIDfp's `WaveformGenerator.cpp` and header. WebSID recognizes a control sequence, extracts sample bytes and mutes the synthesizer voice. This decoder is useful evidence about the SID protocol. The OPLL player here has no such decoder.

In the [YM2413 application manual](https://www.waveguide.se/?article=46&file=ym2413am.pdf#page=17), the melodic interface exposes a nine-bit frequency number, a block, key state, sustain, instrument and four-bit attenuation. The [local emu2413 implementation](../../../refs/libvgm/emu/cores/emu2413.c) advances both phases with nonnegative increments. A key transition starts an envelope sequence. There is no equivalent per-voice instruction for resetting a phase while holding the previous analog level. An F-number of zero stops phase movement, but feedback can still change the next output. Multiple writes on the same VGM tick do not provide a positive hold interval.

## Original 44.1 kHz comparisons

All values are measured waveform SNR in dB after replay. Previous uses Drum Lite on percussion and Adaptive on pitched sounds. The two libraries are SGM-V2.01 and Fluid R3 GM. The last column gives note-on to note-off time. The waveforms include the release and silence.

| Source | Previous | Pitch + ROM | Hybrid Lite | Hybrid | Hybrid Fine | Bank / program / key / velocity | Gate |
|---|---:|---:|---:|---:|---:|---|---:|
| SGM kick | 31.57 | 31.51 | 36.21 | 38.57 | 40.94 | 128 / 0 / 36 / 108 | 100 ms |
| SGM snare | 26.28 | 23.11 | 29.22 | 32.45 | 34.92 | 128 / 0 / 38 / 112 | 120 ms |
| SGM closed hi-hat | 14.43 | 16.57 | 23.05 | 26.61 | 28.32 | 128 / 0 / 42 / 96 | 80 ms |
| Fluid piano | 31.66 | 25.36 | 32.30 | 35.70 | 38.12 | 0 / 0 / 60 / 108 | 800 ms |
| SGM electric guitar | 29.29 | 18.33 | 24.91 | 28.07 | 32.51 | 0 / 27 / 64 / 100 | 2350 ms |
| Fluid bass | 33.64 | 27.44 | 33.83 | 37.28 | 40.41 | 0 / 33 / 40 / 104 | 750 ms |
| **Total VGZ bytes** | **138426** | **264301** | **112891** | **148715** | **202777** | | |

Hybrid is a useful default for this set. On the hi-hat it uses 5,898 bytes against 5,848 for Drum Lite. Error above 10 kHz falls from −47.38 to −60.86 dBFS relative to the original SF2 scale. Lite saves 18.4% overall compared with Previous, though the guitar loses 4.38 dB. Use Fine for the sustained guitar or keep the original Adaptive if the size matters. These are six isolated tests and the choice can depend on the sound.

The **Pitch disabled** control shares the start phases, search width, ROM set, level selection and change cost of **Hybrid Fine**. Allowing eight pitches adds 2.15–12.81 dB across these six sounds. Summed VGZ size grows from 144,735 to 202,777 bytes. The pitch benefit is measurable even with an identical level search.

### Does pitch alone work?

- Direct byte maps the PCM sample to unsigned 0–255 and writes it to F-number low with ROM 04 fixed. All six results are below −14 dB. This produces frequency modulation with the waveform integrated into phase.
- Pitch only searches frequencies on ROM 04 with phase and feedback tracking. The standard kick test scores 7.20 dB. The other five fall below 0 dB. The optional [20-run kick screen](http://127.0.0.1:8764/digifm/screens/summary.json) tries five fixed ROMs with two start states, all 512 choices on ROM 04 with a wider beam, seven periodic ROM patterns and two adaptive pairs. The all-512 run reaches 8.33 dB. None of the fixed patterns reaches 0 dB. Adaptive 04/06 reaches 12.48 dB. These tests leave open the possibility of a better search.
- The pulse-density trial selects between 03 and 08 with stationary phases, fixed attenuation and error feedback. Loud switching noise remains at this time resolution. No reconstruction filter is applied. The multilevel ROM-only control is better, with 4.13–16.81 dB.
- Low byte + ROM changes just the low pitch byte and the high nibble of the instrument register after setup. Pitch + ROM also allows the ninth pitch bit. The latter scores 16.57–31.51 dB. On the kick it makes 4,528 pitch changes and **zero attenuation changes** during the note. Longer decays reveal residual noise. It costs more space than Hybrid.
- Hybrid, Lite and Fine also search attenuation. The pitch grid spacing is 64, 128 and 73 respectively, starting at zero. Fine's 73 gives fractional sine-table steps across successive phase advances. The change costs are 6, 10 and 3 in native output counts. Multiple addresses count separately.

## Reproduction and scope

From the project root, use the environment in the [parent experiment](../README.md#rebuild-in-powershell). If the parent SF2 references and baseline VGM, VGZ and WAV files already exist, run only the second block. The first block regenerates existing parent outputs.

```powershell
$lab = 'experiments/ym2413-rom-pcm'
$python = 'C:\Python315\python.exe'
& $python "$lab/sources.py"
& $python "$lab/sources.py" --drums
& $python "$lab/build.py" --ids sgm-kick sgm-snare sgm-closedhat --modes drumLite
& $python "$lab/build.py" --ids fluid-piano sgm-guitar fluid-bass --modes adaptive
```

```powershell
$lab = 'experiments/ym2413-rom-pcm'
$python = 'C:\Python315\python.exe'
& $python -B "$lab/digifm/run.py" --jobs 4
& $python -B "$lab/digifm/screen.py"
```

Start the parent server with `& $python "$lab/serve.py" --port 8764` if needed. The new files live under `out/YM2413-ROM-PCM/digifm`. Use `--report-only` to recheck a complete build. Use `--modes fine frozen --rates 11025 6000` to regenerate a subset after a full build. The five-rate matrix is produced by [rates.py](rates.py) via the same run.py entry point. The 44.1 kHz previous files are read from the parent experiment.

1. [run.py](run.py) reads the original mono 44.1 kHz SF2 notes and their zone metadata. Key-on at tick zero on ROM 08 lets the operators settle. Two optional seven-tick bursts on ROMs 05 and 06 set the phases before tick 4,410. At the end an eight-tick burst on attenuated ROM 08 parks the carrier in the silent half of its sine table before key-off.
2. [phase.c](phase.c) tracks both phases, the last two modulator outputs, key scaling, vibrato, feedback, envelope boundaries and the resampler. It evaluates one or two native samples per VGM tick at block 7, with a 32-tick decision history. The original encoder omits ROM 12 because of amplitude modulation. The two block-aware methods model it explicitly. Percussive ROMs are gated out when their envelopes would advance. The search runs offline and only the selected register writes go into each file.
3. The VGM 1.71 stream uses one 3,579,545 Hz YM2413. Channel 1 has registers 0x10, 0x20 and 0x30. There are no custom instruments, rhythm mode, test flags, other chips, audio data blocks or host PCM. Consecutive 0x51 commands share a tick. Low and high F-number bytes can be written together. Unchanged bytes are suppressed in the active span. All VGZ files use gzip level 9.
4. Both VGM and VGZ are replayed by libvgm with emu2413. [verify.mjs](verify.mjs) decompresses the VGZ, audits the register timeline and checks each sample against Studio's live OPLL WASM. The matrix has 420 VGM/VGZ pairs plus 20 optional screening runs. The audit requires exact samples, eight silent channels and zero rail hits. These implementations share emulator behavior. Active changes are measured from the first configured sample through the last nonzero SF2 sample. Setup and shutdown count toward total writes.
5. The A listening track uses a fixed gain of 1600/8192. Each B file is the unprocessed replay. SNR uses the complete file at zero lag and this same fixed conversion, with no DC subtraction or gain fit. Attack covers the first 65 ms. [CSV](http://127.0.0.1:8764/digifm/compare.csv) gives sizes, rates and errors. [Results](http://127.0.0.1:8764/digifm/summary.json) include SF2 details and alternate core measurements. [Audit](http://127.0.0.1:8764/digifm/audit.json) records observed F-numbers, presets and attenuation changes.

Use **emu2413 at 44.1 kHz from the beginning**. Each 44.1 kHz Pitch + ROM and Hybrid VGZ was also rendered by MAME and Nuked. Their WAVs have the suffixes `-mame` and `-nuked`. On Hybrid the MAME correlations span −0.757 to +0.042 and the absolute Nuked correlations stay below 0.061. Output can be much louder. Hybrid averages 5,854–15,200 VGM writes/s per file including silence, with bursts of up to three writes on one tick. This test targets VGM playback. It makes no physical bus timing or nine-voice claim for the new methods.
