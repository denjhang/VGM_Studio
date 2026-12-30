# Replaying the ROM-only files

Run these commands from the repository root in PowerShell with Node.js 24 and a MinGW-w64 toolchain. Replace the two variables with the input VGZ or VGM and an output prefix in a writable directory.

```powershell
$src = 'experiments/ym2413-rom-pcm'
$tools = 'out/YM2413-ROM-PCM/tools'
node "$src/replay.mjs" --build
node "$src/replay-test.mjs"

$inputFile = 'path/to/example.vgz'
$prefix = "$tools/example"
node "$src/live.mjs" $inputFile $prefix
node "$src/replay.mjs" emu2413 $inputFile "$prefix.wav"
& "$tools/replay.exe" mame $inputFile "$prefix-mame.wav"
& "$tools/replay.exe" nuked $inputFile "$prefix-nuked.wav"
```

## Native libvgm

The wrapper [replay.mjs](replay.mjs) defaults to `D:/msys64/mingw64/bin`. Override this with `MINGW_BIN`. It links [replay.cpp](replay.cpp) against existing `refs/libvgm/build/bin/libvgm-{player,emu,utils}.a` archives, zlib and iconv. If the archives are missing, CMake and Ninja build the three YM2413 cores under the experiment's tools directory. To force that separate build, set `$env:REPLAY_LOCAL_BUILD = '1'` and run the build command. The direct executable accepts the same three positional arguments as the Node wrapper and expects the destination directory to exist.

The native path reads the file with libvgm FileLoader, selects the requested core before starting PlayerA and checks that a single YM2413 actually runs with that core. It renders the header duration once with no fade or appended silence. Output is a 44,100 Hz little-endian signed PCM16 WAV. After checking that every left sample equals the corresponding right sample it writes one side. The recording retains the player's default chip gain and resampling, unity master gain, DC offset, startup, release, and any clipping. There is no alignment, gain fitting, filtering, or mixing with the reference in this path.

The executable prints JSON with the core, frame count, output rate, active core rate, libvgm device volume, absolute integer peak, count of samples at either PCM rail and elapsed `renderMs`. Timing covers only the loop of PlayerA Render calls in blocks up to 2,048 frames, including event parsing, synthesis, mixing and packing to 16 bits. It excludes file loading, initialization, buffer allocation, channel comparison, WAV writing and process startup. Wall times depend on machine load.

## Independent lane check

[live.mjs](live.mjs) accepts the writer's restricted VGM 1.71 subset with a 256-byte header and one 3,579,545 Hz YM2413. It checks offsets, durations and the clock, allows only `51` writes, `61` and `7n` waits, and a final `66`. It rejects non-melodic registers, reserved key bits, key-on before selecting a ROM and any selection of instrument 00. The test, rhythm and custom patch registers cannot appear. Optional GD3 after the commands is skipped by length. Use this audit before the native renderer when checking a new export. The general-purpose libvgm parser accepts a wider command set.

The script uses the same [Chip class](../../web/live-core.js) and [WASM module](../../web/live_opll.wasm) as the workbench, with volume 1,024. The `.pcm` file contains nine consecutive planes of signed little-endian 16-bit samples with no header. Channel 1 starts at byte 0, channel 2 at byte `2 * frames`, and so on. The [WASM code](../../web/live_opll.c) exports PCM16 values divided by 32,768. The inverse scale is exact.

One instance receives all writes. Nine fresh instances then replay one voice each, retaining original channel numbers, timestamps and the full duration. A channel without events receives no audible writes. `maxDiff` is the largest absolute PCM16 difference between any original plane and its solo pass. A nonzero result sets a failing exit status. This test checks independence in the live model. It cannot establish hardware channel separation. The native mix remains the reference for file playback because individual planes are quantized separately.

The JSON includes `totalWrites`, `writesPerSecond`, `writesPerChannel`, `groupWrites`, `presets`, `batches` (distinct timestamps with writes), `maxBatch` (largest group including setup), and `endWrites` (events exactly at the end have no following audio). `renderMs` covers rendering and storing all nine planes with peak tracking. `soloMs` covers extraction, instance initialization, nine replays and comparison. Both exclude loading, validation, initial WASM compilation and disk output.

## Dense scheduling check

[replay-test.mjs](replay-test.mjs) creates a temporary one-second input with ROM 03, 27 startup commands, then one volume write on each voice at every tick. Its first batch has 36 writes. It generates VGM and VGZ, exercises malformed inputs and checks output length, channel independence, core selection and equality between the two containers.

In a local run, all 396,927 writes parsed, all nine planes were nonzero and `maxDiff` was zero. The maximum difference between the sum of the already quantized planes and the native emu2413 mix was 8 PCM counts. The emu2413 result matched the repository's stock [vgm2wav](../../refs/libvgm/vgm2wav.cpp) executable sample for sample. Each core's VGM and VGZ replays were byte-identical. Across cores the waveforms differed. One run took 125 ms for the live render and 556 ms for the nine checks. Native render times were 86 ms for emu2413, 30 ms for MAME and 1,695 ms for Nuked. These are single-run measurements on a shared host.

## Why Nuked differs at high write rates

The [VGM parser](../../refs/libvgm/player/vgmplayer.cpp) processes successive commands at the same tick. [SendYMCommand](../../refs/libvgm/player/vgmplayer_cmdhandler.cpp) sends the address and data through two port writes. The [emu2413](../../refs/libvgm/emu/cores/emu2413.c) and [MAME](../../refs/libvgm/emu/cores/ym2413.c) register handlers update state immediately. Same-tick writes have no separately rendered duration.

This checkout's [Nuked wrapper](../../refs/libvgm/emu/cores/nukedopll.c) calls `NOPLL_WriteBuffered`. Its [queue constants](../../refs/libvgm/emu/cores/nukedopll_int.h) specify 2,048 port entries with a minimum interval of 20 internal clocks per port byte. Each native sample spans 18 such clocks. With a nominal native rate of 49,715 Hz the queue can service approximately `49715 * 18 / (20 * 2)`, or **22,372 register writes/s**. Bursts can accumulate latency. When the ring fills, the overflow path clocks forward without returning those samples. Events still waiting at the end cannot affect the recorded interval. A dense replay on this core therefore demonstrates queue overload. The [hardware timing analysis](BUS.md) treats silicon constraints separately.
