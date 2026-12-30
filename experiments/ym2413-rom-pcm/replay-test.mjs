// Independent smoke test for VGM, gzip, dense scheduling and core selection.
import assert from 'node:assert/strict'
import { execFileSync } from 'node:child_process'
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
import { dirname, join } from 'node:path'
import { fileURLToPath } from 'node:url'
import { gzipSync } from 'node:zlib'
import { audit } from './live.mjs'

const root = fileURLToPath(new URL('../../', import.meta.url))
const tools = join(root, 'out/YM2413-ROM-PCM/tools')
const folder = mkdtempSync(join(tools, 'replay-test-'))
const run = (exe, ...args) => execFileSync(exe, args, { windowsHide: true, stdio: ['ignore', 'pipe', 'pipe'] })
const frames = 44100
const bytes = Buffer.alloc(256 + 3*9*3 + (3*9 + 1)*frames + 1)
bytes.write('Vgm ')
bytes.writeUInt32LE(bytes.length - 4, 4)
bytes.writeUInt32LE(0x171, 8)
bytes.writeUInt32LE(3579545, 16)
bytes.writeUInt32LE(frames, 24)
bytes.writeUInt32LE(256 - 0x34, 0x34)
let pos = 256
function write(reg, v) {
  bytes[pos++] = 0x51
  bytes[pos++] = reg
  bytes[pos++] = v
}
for (let c = 0; c < 9; ++c) {
  write(0x30+c, 0x38)
  write(0x10+c, 0x13+c*3)
  write(0x20+c, 0x19)
}
for (let t = 0; t < frames; ++t) {
  for (let c = 0; c < 9; ++c) write(0x30+c, 0x38 + ((c + t) & 7))
  bytes[pos++] = 0x70
}
bytes[pos++] = 0x66
assert.equal(pos, bytes.length)
try {
  const plain = join(folder, 'dense.vgm'), zipped = join(folder, 'dense.vgz')
  const wav = join(folder, 'dense.wav'), exe = join(tools, 'replay.exe')
  writeFileSync(plain, bytes)
  writeFileSync(zipped, gzipSync(bytes))
  const live = join(root, 'experiments/ym2413-rom-pcm/live.mjs')
  const prefix = join(folder, 'lanes')
  const metrics = JSON.parse(run(process.execPath, live, zipped, prefix))
  console.log(metrics)
  assert.equal(metrics.frames, frames)
  assert.equal(metrics.maxBatch, 36)
  assert.equal(metrics.maxDiff, 0)
  assert.equal(metrics.totalWrites, 9 * (frames + 3))
  assert.ok(metrics.peakPerChannel.every(v => v > 0))
  const lanes = readFileSync(prefix + '.pcm')
  assert.equal(lanes.length, 18 * frames)
  for (const [p, v] of [[0x0c, 1], [0x100, 0x52], [0x101, 0], [0x102, 15], [0x101, 0x39],
                        [0x101, 0x20], [0x108, 0x99], [0x18, 1]]) {
    const bad = Buffer.from(bytes)
    bad[p] = v
    assert.throws(() => audit(bad))
  }
  const outputs = []
  for (const core of ['emu2413', 'mame', 'nuked']) {
    const info = JSON.parse(run(exe, core, plain, wav))
    console.log(info)
    assert.equal(info.frames, frames)
    assert.equal(info.core, core)
    assert.ok(info.peak > 0)
    const pcm = readFileSync(wav)
    assert.equal(pcm.length, 44 + 2*frames)
    assert.equal(pcm.readUInt32LE(24), 44100)
    run(exe, core, zipped, wav)
    assert.deepEqual(readFileSync(wav), pcm)
    assert.ok(outputs.every(v => !v.equals(pcm)))
    outputs.push(pcm)
  }
  const stock = join(root, 'refs/libvgm/build/bin/vgm2wav.exe')
  let maxMixDifference = 0
  for (let i = 0; i < frames; i++) {
    let sum = 0
    for (let c = 0; c < 9; c++) sum += lanes.readInt16LE(2*(frames*c + i))
    maxMixDifference = Math.max(maxMixDifference, Math.abs(sum - outputs[0].readInt16LE(44 + 2*i)))
  }
  console.log({ maxMixDifference })
  assert.ok(maxMixDifference <= 9)
  if (existsSync(stock)) {
    run(stock, '--loops', '1', '--fade', '0', plain, wav)
    const file = readFileSync(wav)
    const stereo = file.subarray(file.indexOf('data') + 8)
    assert.equal(stereo.length, frames*4)
    for (let i = 0; i < frames; i++) {
      assert.equal(stereo.readInt16LE(4*i), outputs[0].readInt16LE(44 + 2*i))
    }
    console.log('emu2413 matches stock vgm2wav.exe sample for sample.')
  }
} finally {
  assert.equal(dirname(folder), tools)
  rmSync(folder, { recursive: true, force: true })
}
