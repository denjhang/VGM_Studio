// Replay libvgm's parsed writes with the production AudioWorklet chip core.
import {Chip} from '../../web/live-core.js'
import fs from 'node:fs'

const bytes=fs.readFileSync(new URL('../../web/live_opll.wasm',import.meta.url))
const input=fs.readFileSync(process.argv[2])
const words=new Uint32Array(input.buffer,input.byteOffset,input.length/4)
const chip=new Chip(new WebAssembly.Module(bytes),words)
const out=new Float32Array(chip.end)
const offset=1024*Number(process.argv[3]||0)
while(chip.pos<chip.end){
  const start=chip.pos,size=Math.min(1024,chip.end-start)
  chip.render(size)
  out.set(chip.out.subarray(offset,offset+size),start)
}
fs.writeFileSync(1,out)
