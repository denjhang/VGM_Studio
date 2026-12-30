// Strict ROM-only VGM audit and independent lane replay using Studio's live core.
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import { dirname, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { gunzipSync } from 'node:zlib'
import { endianness } from 'node:os'
import { Chip } from '../../web/live-core.js'

const rate = 44100, clock = 3579545, volume = 1024, channels = 9
const makeCounts = () => Array(channels).fill(0)
function check(ok, msg) {
  if (!ok) throw new Error(msg)
}

// Accept only the subset written by this experiment. Header extension fields
// are zero, so no second chip, loop, volume override or extra header is possible.
export function audit(raw) {
  const data = raw[0] === 31 && raw[1] === 139 ? gunzipSync(raw) : raw
  const u32 = p => data.readUInt32LE(p)
  check(data.length > 256 && data.toString('ascii', 0, 4) === 'Vgm ', 'Invalid VGM header')
  check(u32(4) + 4 === data.length, 'Incorrect VGM EOF')
  check(u32(8) === 0x171 && u32(0x34) + 0x34 === 0x100, 'Expected VGM 1.71, data at 0x100')
  check(u32(0x10) === clock, 'Expected one YM2413 at 3579545 Hz')
  const frames = u32(0x18)
  check(frames > 0, 'Empty timeline')
  for (let p = 0x0c; p < 0x100; p += 4) {
    if ([0x10, 0x14, 0x18, 0x24, 0x34].includes(p)) continue
    check(!u32(p), 'Unsupported header field at 0x' + p.toString(16))
  }
  const end = u32(0x14) ? 0x14 + u32(0x14) : data.length
  if (u32(0x14)) {
    check(end + 12 <= data.length && data.toString('ascii', end, end + 4) === 'Gd3 ' &&
      end + 12 + u32(end + 8) === data.length, 'Invalid GD3')
  }
  const words = new Uint32Array(4 + 2 * Math.floor((end - 256) / 3))
  words.set([0x314c504f, frames, clock, volume])
  const writesPerChannel = makeCounts()
  const groupWrites = { frequency: 0, keyBlock: 0, instrumentVolume: 0 }
  const presets = new Set()
  const lastROM = makeCounts()
  let pos = 256, len = 4, time = 0, batch = 0, maxBatch = 0, lastTime = -1, batches = 0
  let done = false
  while (pos < end) {
    const cmd = data[pos++]
    if (cmd === 0x51) {
      check(pos + 2 <= end, 'Truncated YM2413 command')
      const reg = data[pos++], value = data[pos++], c = reg & 15, group = reg >> 4
      check(group >= 1 && group <= 3 && c < channels, 'Forbidden YM2413 register at ' + (pos - 3))
      if (group === 3) {
        check(value >= 16, 'User instrument 00')
        lastROM[c] = value >> 4
        presets.add(lastROM[c])
        groupWrites.instrumentVolume++
      } else if (group === 2) {
        check(!(value & 0xc0), 'Reserved high bits in key/block register')
        check(!(value & 16) || lastROM[c], 'Key on before ROM selection')
        groupWrites.keyBlock++
      } else {
        groupWrites.frequency++
      }
      words[len++] = time
      words[len++] = (reg << 8) | value
      writesPerChannel[c]++
      if (lastTime !== time) {
        batch = 0
        batches++
        lastTime = time
      }
      maxBatch = Math.max(maxBatch, ++batch)
    } else if (cmd === 0x61) {
      check(pos + 2 <= end, 'Truncated wait')
      time += data.readUInt16LE(pos)
      pos += 2
    } else if (cmd >= 0x70 && cmd <= 0x7f) {
      time += (cmd & 15) + 1
    } else if (cmd === 0x66) {
      done = true
      break
    } else {
      throw new Error('Forbidden command 0x' + cmd.toString(16) + ' at ' + (pos - 1))
    }
    check(time <= frames, 'Timeline exceeds header')
  }
  check(done && pos === end && time === frames && len > 4, 'Unexpected end or duration')
  const totalWrites = (len - 4) / 2
  const stats = {
    frames, rate, clock, volume, totalWrites, maxBatch, batches, writesPerChannel, groupWrites,
    presets: [...presets].sort((a,b) => a-b),
    endWrites: lastTime === frames ? batch : 0,
    writesPerSecond: totalWrites * rate / frames
  }
  return { stats, words: words.subarray(0, len) }
}

function isolate(words, c, count) {
  const lane = new Uint32Array(4 + 2 * count)
  lane.set(words.subarray(0, 4))
  let j = 4
  for (let i = 4; i < words.length; i += 2) {
    if (((words[i+1] >> 8) & 15) !== c) continue
    lane[j++] = words[i]
    lane[j++] = words[i+1]
  }
  check(j === lane.length, 'Event count mismatch')
  // Chip requires an event. For an unused lane, defer an inert selection to
  // after the last audible frame so no register is ever written.
  return count ? lane : Uint32Array.of(...lane, lane[1], (0x30+c)*256 + 0x1f)
}

export function renderLive(raw) {
  check(endianness() === 'LE', 'Requires a little-endian host')
  const { words, stats } = audit(raw)
  const module = new WebAssembly.Module(readFileSync(new URL('../../web/live_opll.wasm', import.meta.url)))
  const { frames, writesPerChannel } = stats
  const pcm = new Int16Array(channels * frames)
  const peakPerChannel = makeCounts(), diffPerChannel = makeCounts()
  const full = new Chip(module, words)
  const start = performance.now()
  while (full.pos < full.end) {
    const at = full.pos, n = Math.min(1024, full.end - at)
    full.render(n)
    for (let c = 0; c < channels; c++) {
      let peak = peakPerChannel[c]
      for (let i = 0; i < n; i++) {
        // live_opll.c exports exact multiples of 1/32768, including -1.
        const value = full.out[1024*c+i] * 32768
        pcm[frames*c + at + i] = value
        peak = Math.max(peak, Math.abs(value))
      }
      peakPerChannel[c] = peak
    }
  }
  const renderMs = performance.now() - start
  const soloStart = performance.now()
  for (let c = 0; c < channels; c++) {
    const chip = new Chip(module, isolate(words, c, writesPerChannel[c]))
    let diff = 0
    while (chip.pos < chip.end) {
      const at = chip.pos, n = Math.min(1024, chip.end - at)
      chip.render(n)
      for (let i = 0; i < n; i++) {
        const value = chip.out[1024*c+i] * 32768
        diff = Math.max(diff, Math.abs(value - pcm[frames*c + at + i]))
      }
    }
    diffPerChannel[c] = diff
  }
  const soloMs = performance.now() - soloStart
  return { pcm, stats: { ...stats, renderMs, soloMs, peakPerChannel, diffPerChannel,
    maxDiff: Math.max(...diffPerChannel) } }
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  check(process.argv.length === 4, 'Usage: node live.mjs input.vgz outputPrefix')
  const { pcm, stats } = renderLive(readFileSync(process.argv[2]))
  const path = resolve(process.argv[3] + '.pcm')
  mkdirSync(dirname(path), { recursive: true })
  writeFileSync(path, pcm)
  console.log(JSON.stringify(stats))
  if (stats.maxDiff !== 0) process.exitCode = 1
}
