// Read-only audit. Check [hz<rate>/]<case>/<mode>.vgm in digifm by default.
import assert from 'node:assert/strict'
import { readFileSync, readdirSync } from 'node:fs'
import { basename, dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { gunzipSync } from 'node:zlib'
import { audit } from '../live.mjs'
import { Chip } from '../../../web/live-core.js'

const root = fileURLToPath(new URL('../../../out/YM2413-ROM-PCM/', import.meta.url))
const output = join(root,'digifm')
const wasm = new WebAssembly.Module(readFileSync(new URL('../../../web/live_opll.wasm', import.meta.url)))
const rate = 44100, start = 4410
const gridRate = name => Number(/^hz(16000|11025|8000|6000)$/.exec(name)?.[1] ?? 0)

function wav(path, frames) {
  const b = readFileSync(path)
  assert.equal(b.length, 44+2*frames, path)
  assert.deepEqual([
    b.toString('ascii',0,4), b.readUInt32LE(4), b.toString('ascii',8,16), b.readUInt32LE(16),
    b.readUInt16LE(20), b.readUInt16LE(22), b.readUInt32LE(24), b.readUInt32LE(28),
    b.readUInt16LE(32), b.readUInt16LE(34), b.toString('ascii',36,40), b.readUInt32LE(40)
  ], ['RIFF',b.length-8,'WAVEfmt ',16,1,1,rate,rate*2,2,16,'data',frames*2], path)
  return b.subarray(44)
}

const counts = () => ({'0x10':0,'0x20':0,'0x30':0})
const sorted = values => [...values].sort((a,b)=>a-b)

function timeline(words, frames, last, hz) {
  const registerCounts = counts()
  const active = {start,last,writes:0,registerCounts:counts(),registerChanges:counts(),
    activeSeconds:(last-start+1)/rate,updateTicks:0,
    fnumLowChanges:0,fnumHighChanges:0,blockChanges:0,fnumChanges:0,instrumentChanges:0,attenuationChanges:0}
  if (hz) active.offGridWrites=0
  const instruments = new Set(), attenuations = new Set(), blocks = new Set(), fnums = new Set()
  const registers = new Uint8Array(0x31)
  const names = {16:'0x10',32:'0x20',48:'0x30'}
  let i=4, previousFnum, previousBlock, previousByte
  for (let t=0; t<frames; t++) {
    const inRange = t>=start && t<=last
    const low=registers[0x10], high=registers[0x20], patch=registers[0x30]
    // Count actual commands, including repeated bytes and intermediate values.
    while (i<words.length && words[i]===t) {
      const reg=words[i+1]>>8, value=words[i+1]&255, name=names[reg]
      assert.ok(name, 'Only melodic channel 1 is allowed')
      registerCounts[name]++
      if (inRange) {
        active.writes++
        if (hz) {
          const j=Math.round((t-start)*hz/rate)
          if (t!==start+Math.floor((j*rate+hz/2)/hz)) active.offGridWrites++
        }
        active.registerCounts[name]++
        active.registerChanges[name] += +(registers[reg]!==value)
        if (reg===0x20) assert.ok(value&16, 'Key off inside the active range at '+t)
      }
      registers[reg]=value
      i+=2
    }
    if (!inRange) continue
    // The state after the entire batch is the one used by this sample.
    // Compare onset with setup too. Repeated writes or reversals in one tick do not count.
    if (low!==registers[0x10] || high!==registers[0x20] || patch!==registers[0x30]) active.updateTicks++
    assert.ok(registers[0x20]&16, 'Key is off at '+t)
    const fnum=registers[0x10]+((registers[0x20]&1)<<8)
    const block=registers[0x20]>>1&7, byte=registers[0x30]
    fnums.add(fnum)
    blocks.add(block)
    instruments.add(byte>>4)
    attenuations.add(byte&15)
    if (t>start) {
      active.fnumLowChanges += +!!((previousFnum^fnum)&255)
      active.fnumHighChanges += +!!((previousFnum^fnum)&256)
      active.fnumChanges += +(previousFnum!==fnum)
      active.blockChanges += +(previousBlock!==block)
      active.instrumentChanges += +!!((previousByte^byte)&240)
      active.attenuationChanges += +!!((previousByte^byte)&15)
    }
    previousFnum=fnum
    previousBlock=block
    previousByte=byte
  }
  assert.equal(i,words.length,'Unexpected writes after final frame')
  active.updateHz=active.updateTicks/active.activeSeconds
  active.writeHz=active.writes/active.activeSeconds
  Object.assign(active,{instruments:sorted(instruments),attenuations:sorted(attenuations),
    blocks:sorted(blocks),fnums:fnums.size,registers:Object.keys(active.registerCounts).filter(k=>active.registerCounts[k])})
  return {registerCounts,active}
}

function verify(file) {
  assert.ok(file.endsWith('.vgm'), 'Expected a .vgm path')
  const stem=file.slice(0,-4), id=basename(dirname(file)), mode=basename(stem)
  const raw=readFileSync(file)
  assert.equal(raw.toString('ascii',0,4),'Vgm ')
  assert.ok(gunzipSync(readFileSync(stem+'.vgz')).equals(raw),'VGZ payload differs from VGM')
  const {words,stats}=audit(raw)
  const {frames,totalWrites:writes}=stats
  const reference=wav(join(root,'source',id+'.wav'),frames)
  let last=frames-1
  while (last>=start && !reference.readInt16LE(last*2)) last--
  assert.ok(last>=start,'No active reference samples')
  const hz=gridRate(basename(dirname(dirname(file))))
  const {registerCounts,active}=timeline(words,frames,last,hz)
  if (hz && mode==='grid') assert.equal(active.offGridWrites,0,'Active writes outside the '+hz+' Hz grid')
  assert.equal(Object.values(registerCounts).reduce((a,b)=>a+b,0),writes)
  const replay=wav(stem+'.wav',frames)
  const chip=new Chip(wasm,words)
  let maxDiff=0, peak=0, railSamples=0
  while (chip.pos<frames) {
    const at=chip.pos, n=Math.min(1024,frames-at)
    chip.render(n)
    for (let i=0;i<n;i++) {
      const sample=replay.readInt16LE((at+i)*2)
      peak=Math.max(peak,Math.abs(sample))
      railSamples += +(sample===32767 || sample===-32768)
      maxDiff=Math.max(maxDiff,Math.abs(chip.out[i]*32768-sample))
      for (let c=1;c<9;c++) assert.ok(chip.out[c*1024+i]===0,'Unexpected output on another channel')
    }
  }
  assert.equal(maxDiff,0,'WASM vs libvgm PCM difference in LSB')
  assert.equal(railSamples,0,'Clipped replay')
  return {id,mode,frames,maxDiff,peak,railSamples,writes,registerCounts,active}
}

function scan(dir) {
  return readdirSync(dir,{withFileTypes:true}).filter(d=>d.isDirectory()).flatMap(d=>{
    const path=join(dir,d.name)
    if (dir===output && gridRate(d.name)) return scan(path)
    return readdirSync(path).filter(f=>f.endsWith('.vgm')).map(f=>join(path,f))
  }).sort()
}
const args=process.argv.slice(2)
const files=args.length ? args.map(f=>resolve(f)) : scan(output)
assert.ok(files.length,'No VGM files to verify')
console.log(JSON.stringify(files.map(file=>{
  try {return verify(file)}
  catch (error) {console.error('Verification failed for',file);throw error}
})))
