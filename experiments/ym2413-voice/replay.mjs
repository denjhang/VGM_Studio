// Consume the same OPL1 event stream as the worklet, retaining every lane
// until Python mixes the clip. No chip reset at block or syllable boundaries.
import {readFileSync, writeFileSync} from 'node:fs'
import {Chip} from '../../web/live-core.js'

const lanes = Number(process.argv[2])
const input = readFileSync(0)
const words = new Uint32Array(input.buffer, input.byteOffset, input.length / 4)
if (!(lanes >= 1 && lanes <= 9) || words[0] !== 0x314c504f) throw Error('Expected OPLL events')
const module = new WebAssembly.Module(readFileSync(new URL('../../web/live_opll.wasm', import.meta.url)))
const chip = new Chip(module, words)
const result = new Float32Array(lanes * chip.end)
while (chip.pos < chip.end) {
  const start = chip.pos
  const size = Math.min(1024, chip.end - start)
  chip.render(size)
  for (let ch = 0; ch < lanes; ch++) {
    result.set(chip.out.subarray(ch * 1024, ch * 1024 + size), ch * chip.end + start)
  }
}
writeFileSync(1, result)
