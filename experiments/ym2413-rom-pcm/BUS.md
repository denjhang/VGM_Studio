# YM2413 timing and write budgets

## Primary target · VGM playback

The time grid is **44,100 ticks/s**, or 22.676 µs per tick. The file can carry many ordered commands at the same timestamp. For example, nine consecutive `51 aa dd` commands followed by `70` update all nine YM2413 melody voices, then advance one tick. This allows **396,900 register writes/s** with one register per voice per tick. There is no 50/60 Hz interrupt requirement. VGZ applies gzip compression to the same event stream. See [SMS Power's VGM format overview](https://www.smspower.org/Music/VGMFileFormat) and the [VGM 1.71 specification, header and command table](https://github.com/vgmrips/vgmplay-legacy/blob/master/VGMPlay/vgmspec171.txt#L365-L404).

| Voices updated on each tick | Register writes/s | Uncompressed command bytes/s |
|---:|---:|---:|
| 1 | 44,100 | 176,400 |
| 2 | 88,200 | 308,700 |
| 3 | 132,300 | 441,000 |
| 4 | 176,400 | 573,300 |
| 6 | 264,600 | 837,900 |
| 9 | 396,900 | 1,234,800 |

These are dense budgets, calculated as `44,100 × voices` and `44,100 × (3 × voices + 1)` before headers, setup, key-off and end commands. Actual rates depend on skipped duplicates and on how many registers change per voice. For a complete file, divide the number of `51` commands by the sum of waits in seconds. Check the largest batch separately. The `7n` wait advances by `n + 1` ticks and `61 ll hh` by the little-endian count. The header rate field does not change this time unit.

### What the emulator can express

The local [live core](../../web/live-core.js) applies a batch before advancing audio. Its [WASM source](../../web/live_opll.c) calls `EOPLL_writeReg` directly, computes all nine parts and resamples from integer `clock / 72` (49,715 Hz at 3,579,545 Hz) to 44,100 Hz. The [emu2413 implementation](../../refs/libvgm/emu/cores/emu2413.c) changes register state without simulating address and data pin delays. Writing several attenuation values successively to one channel on the same tick gives no separate audible duration to intermediate levels. Writes to different channels can all affect the next output. Stateful transitions such as key changes can still depend on order.

This makes many writes per tick useful for selecting a sum of channel levels. It also makes the result sensitive to the playback core, its ROM data, operator phase, envelope state, scheduling and resampling. An offline render verifies that particular player path. Real-time CPU headroom and compatibility with other players require separate tests.

### Local stress test

The existing WASM consumed all **396,900** volume events plus 27 setup writes across 44,101 output frames in six runs with Node.js 24.14.1. Each run produced nonzero output on all nine channels, with per-channel RMS between 0.010422 and 0.010438 at the test gain. After one warm-up, the median render time was **147 ms** (range 128–252 ms) on this machine. The test includes the RMS calculation. It excludes event construction, VGM parsing, WASM compilation, browser scheduling and audio output. It tests the raw event path independently of the SF2 comparisons.

<details>
<summary>Repeat the 9 × 44,100 write test from the repository root in PowerShell</summary>

```powershell
@'
import {readFileSync} from 'node:fs'
import {performance} from 'node:perf_hooks'
const {Chip} = await import('data:text/javascript;base64,'+readFileSync('web/live-core.js').toString('base64'))
const module = await WebAssembly.compile(readFileSync('web/live_opll.wasm'))
const words = new Uint32Array(4+27*2+44100*9*2)
words.set([0x314c504f,44101,3579545,256])
let i=4
for(let c=0;c<9;c++)for(const v of [0x308f,0x10ac,0x2018]){words[i++]=0;words[i++]=v+(c<<8)}
for(let t=1;t<=44100;t++)for(let c=0;c<9;c++){words[i++]=t;words[i++]=0x3080+(c<<8)+((t+c)&15)}
const run=()=>{
  const chip=new Chip(module,words)
  const rms=Array(9).fill(0)
  const start=performance.now()
  while(chip.pos<44101){
    const count=Math.min(1024,44101-chip.pos)
    chip.render(count)
    for(let c=0;c<9;c++) for(let j=0;j<count;j++) rms[c]+=chip.out[1024*c+j]**2
  }
  return [chip.index===words.length,performance.now()-start,rms.map(x=>(Math.sqrt(x/44101)).toFixed(6))]
}
for(let n=0;n<6;n++) console.log(JSON.stringify(run()))
'@ | node --input-type=module -
```

</details>

## Secondary comparison · physical YM2413

Yamaha specifies a **12 master-clock** wait after an address write and **84 master clocks** after a data write. A host can send data only if the same sub-address stays selected. See the [YM2413 Application Manual, II-4, Table II-2](https://map.grauw.nl/resources/sound/yamaha_ym2413.pdf#page=7) and [III-1, repeated writes](https://map.grauw.nl/resources/sound/yamaha_ym2413.pdf#page=11). For a 3,579,545 Hz OPLL, these waits imply the following optimistic steady-state ceilings.

| Operation | Clock budget | Time | Theoretical ceiling |
|---|---:|---:|---:|
| Address then data, new address for each value | 96 | 26.819 µs | 37,286.93 register writes/s |
| Data only after latching one register | 84 | 23.467 µs | 42,613.63 register writes/s |
| Nine distinct registers, repeated in order | 864 | 241.371 µs | 4,142.99 sets/s |

The bus is shared. A nine-voice update each VGM tick needs about **10.64 times** the full-write bandwidth. Even a single voice updated every tick gets only 81.17 master clocks per value. A VGM `51` command describes a register write and leaves the physical address strobe and any latch reuse to the driver.

For a conservative hardware candidate that preserves each timestamp up to a fixed latency, allow **at least two VGM ticks between every pair of writes**, including setup and key-off. This gives 162.34 clocks per transaction and up to 22,050 writes/s total. Round-robin scheduling would give two voices 11,025 updates/s each, or nine voices 2,450 updates/s each, with channel skew. A hardware driver can use a finer time base to approach the theoretical bus ceilings, but serializing same-tick batches changes the waveform. A low file-wide average alone cannot establish compatibility.

Pin timing also matters. The [YM2413 data sheet, AC characteristics and Fig. A-1](https://map.grauw.nl/resources/sound/yamaha_ym2413_ds.pdf#page=7) specifies minimum A0 setup/hold of 10/10 ns, write-data setup/hold of 10/25 ns, chip-select width of 80 ns and write-pulse width of 110 ns with 30 ns setup. The host must meet these requirements as well as the internal waits, allowing for jitter and bus overhead.

### Serialized single-channel playback

Start with [Fluid piano at 16 kHz](../../out/YM2413-ROM-PCM/bus-check/fluid-piano/grid16000.vgz) · [VGM](../../out/YM2413-ROM-PCM/bus-check/fluid-piano/grid16000.vgm) · [emu2413 replay](../../out/YM2413-ROM-PCM/bus-check/fluid-piano/grid16000.wav) · [SGM kick](../../out/YM2413-ROM-PCM/bus-check/sgm-kick/grid16000.wav) · [SGM snare](../../out/YM2413-ROM-PCM/bus-check/sgm-snare/grid16000.wav).

[bus_check.py](bus_check.py) compares all 420 DigiFM exports with 30 serialized candidates. The candidates use the original one-register Fixed grid profiles at 6, 8, 11.025 and 16 kHz, plus the original 22.05 kHz update profile. Each plays one PCM stream through melodic channel 1. The active note only changes the ROM number and attenuation at address `0x30`. DigiFM Strict grid also permits pitch changes, so a single update there can require several register writes.

Setup halves both F-numbers and doubles the lengths of the two phase-setting pulses in native synthesis cycles. This gives separate timestamps to the writes and preserves the final operator phases in emu2413. The script spaces the stop writes as well. It checks the entire timeline for bus conflicts and compares the original and serialized audio from tick 4300 through the last nonzero reference sample. The quiet setup and shutdown sections can differ.

The [timing table](../../out/YM2413-ROM-PCM/bus-check/timing.csv) uses `fullOutsideSpec` and `fullMinGap` for the complete file. The remaining counts cover the active interval. `addresses` includes the initial address selection. `maxDelayUs` estimates the largest backlog when writes keep their original order and the host can reuse the address latch. It assumes ideal service at the minimum clock intervals. All 30 serialized files have zero full-file spacing violations and at least two ticks between writes. This verifies the schedule and emulator replay. Physical playback still needs a board test.

To reproduce the table and candidate files, complete the [parent build](README.md#rebuild-in-powershell) and [DigiFM matrix](digifm/README.md#reproduction-and-scope), then run the following from the repository root.

```powershell
& 'C:\Python315\python.exe' -B 'experiments/ym2413-rom-pcm/bus_check.py'
```

### Limits of the evidence

The [register map](https://map.grauw.nl/resources/sound/yamaha_ym2413.pdf#page=9) assigns `30–38` to instrument and volume in melody mode. Normal ROM operation uses upper nibbles `1–F`, leaves user instrument `0` and registers `00–07` untouched, and needs no `0F` test mode. The low nibble specifies [nominal attenuation in 3 dB steps up to 45 dB](https://map.grauw.nl/resources/sound/yamaha_ym2413.pdf#page=20). [Chip measurements](https://www.smspower.org/Development/YM2413ReverseEngineeringNotes2015-03-11) show residual output at attenuation 15. A hard mute or exact cancellation cannot be assumed.

No physical YM2413 recording is claimed here. [Measurements of the multiplexed pins](https://www.msx.org/photoshoots/ym2413-reverse-engineering-progress) report a 72-clock channel scan, approximately 49,715.90 scans/s. This describes synthesis cadence. The bus has its own waits. The melody output and its analog circuitry can also respond differently to bias and high-frequency components than a digital emulator sum. A board test would need captured address/data strobes, the actual clock, and a recording through the board's normal melody output path to establish timing, level, offset, noise and repeatability.
