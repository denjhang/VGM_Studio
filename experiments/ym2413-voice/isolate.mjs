// Run with node isolate.mjs. Measure local causes of IRQ-synchronous transients.
// Every trial starts from the same real chip and resampler state. The baseline
// plays continuously and receives no edits, including during preparation.
import {readFileSync, writeFileSync} from 'node:fs'
import {gunzipSync} from 'node:zlib'
import assert from 'node:assert/strict'
import {Chip} from '../../web/live-core.js'

const load = file => readFileSync(new URL(file,import.meta.url))
const core = new WebAssembly.Module(load('../../web/live_opll.wasm'))
const takes = JSON.parse(load('results.json')).items
const sourceLength = load('audio/zh-source.wav').readUInt32LE(40)/2
const labels = ['none','volume','pitch','volume_pitch','patch','volume_patch','pitch_patch','actual']
const round = v => Number(v.toFixed(3))

function stream(name, audit) {
  const vgm = load('audio/'+name+'.vgm')
  assert.deepEqual(gunzipSync(load('audio/'+name+'.vgz')), vgm)
  const words = [0x314c504f,vgm.readUInt32LE(24),vgm.readUInt32LE(16),1024]
  const frames=[]
  let pos=52+vgm.readUInt32LE(52), sample=0
  while(vgm[pos]!==0x66) {
    assert.equal(sample,Math.floor(frames.length*44100/audit.hz))
    while(vgm[pos]===0x51) {
      const reg=vgm[pos+1], val=vgm[pos+2]
      assert([1,2,3].includes(reg>>4) && (reg&15)<audit.lanes)
      if ((reg>>4)===3) assert(val>=16)
      words.push(sample,(reg<<8)|val)
      pos+=3
    }
    assert.equal(vgm[pos],0x61)
    const size=vgm.readUInt16LE(pos+1)
    frames.push(size)
    sample+=size
    pos+=3
  }
  assert.equal(sample,audit.samples)
  assert.equal(frames.length,audit.frames)
  return {frames,chip:new Chip(core,Uint32Array.from(words))}
}

function isolate(name) {
  const audit=takes[name], {frames,chip}=stream(name,audit)
  const committed=new Float64Array(audit.samples)
  const regs=new Uint8Array(64)
  const events=[]
  function mix(j) {
    let sum=0
    for(let c=0;c<audit.lanes;c++) sum+=chip.out[c*1024+j]
    return sum
  }
  for(const n of frames) {
    const t=chip.pos, sample=t-audit.prefix
    const changes=[]
    for(let i=chip.index;chip.words[i]===t;i+=2) {
      changes.push([chip.words[i+1]>>8,chip.words[i+1]&255])
    }
    // Use the same set of interior IRQs as continuity.py.
    if(sample>0 && sample+45<sourceLength) {
      const checkpoint=chip.snapshot(), energy=[]
      for(let c=0;c<audit.lanes;c++) assert(regs[32+c]&16)
      for(let mask=0;mask<8;mask++) {
        chip.restore(checkpoint)
        for(const [a,v] of changes) {
          let value=regs[a]
          if(a>=48) {
            if(mask&1) value=(value&240)|(v&15)
            if(mask&4) value=(value&15)|(v&240)
          } else {
            if(a>=32) assert.equal(v&240,regs[a]&240) // no gate or sustain changes
            if(mask&2) value=v
          }
          if(value!==regs[a]) chip.core.write((a<<8)|value)
        }
        // Keep the same render length as the actual tick, including the
        // resampler's lookahead and phase at this frame boundary.
        chip.core.render(0,n)
        const a=committed[t-2], b=committed[t-1], c=mix(0), d=mix(1), e=mix(2)
        energy.push((a-2*b+c)**2+(b-2*c+d)**2+(c-2*d+e)**2)
      }
      events.push({sample,energy})
      chip.restore(checkpoint)
    }
    chip.render(n)
    for(let j=0;j<n;j++) committed[t+j]=mix(j)
    for(const [a,v] of changes) regs[a]=v
  }
  // Compare the complete actual-history trace with the saved PCM16 replay.
  const saved=load('audio/'+name+'.wav')
  assert.equal(saved.readUInt32LE(40),committed.length*2)
  for(let j=0;j<committed.length;j++)
    assert(Math.abs(committed[j]*audit.gain*32767-saved.readInt16LE(44+2*j))<=.500001)
  const body=committed.subarray(audit.prefix,audit.prefix+sourceLength)
  const mean=body.reduce((s,x)=>s+x,0)/body.length
  const scale=1e6/body.reduce((s,x)=>s+(x-mean)**2,0)
  const values=labels.map((_,i)=>scale*events.reduce((s,e)=>s+e.energy[i],0))
  // Average each marginal contribution over all six factor orderings.
  const contributions={}
  for(const flag of [1,2,4]) {
    let phi=0
    for(let mask=0;mask<8;mask++) if(!(mask&flag)) {
      const weight=(mask===0 || (mask|flag)===7)?1/3:1/6
      phi+=weight*(values[mask|flag]-values[mask])
    }
    contributions[labels[flag]]=round(phi)
  }
  assert(Math.abs(Object.values(contributions).reduce((s,v)=>s+v,0)+values[0]-values[7])<.002)
  const table=values=>Object.fromEntries(labels.map((k,i)=>[k,round(values[i])]))
  const strongest=events.sort((a,b)=>b.energy[7]-a.energy[7]).slice(0,3)
  return {boundaries:events.length,ppm:table(values),shapley_ppm:contributions,
          strongest:strongest.map(e=>({source_sample:e.sample,ppm:table(e.energy.map(v=>v*scale))}))}
}

const report={
  method:'All lanes together. The named controls change to current values and the others keep prior values for this tick only. Restore the actual preceding Studio WASM state for all eight trials at every interior interrupt.',
  controls:'volume = attenuation nibble, pitch = F-number and block, patch = ROM ID. Gate continuously high. VGZ and VGM identical after decompression. Full replay verified against each saved WAV within PCM16 rounding.',
  ppm:'Sum of squared second differences at centers t-1, t, t+1 divided by the actual raw replay AC energy over the aligned utterance, times 1e6. No gain fitting per trial. Excludes preparation and release. None includes normal waveform curvature.',
  shapley_ppm:'Signed average marginal effects over the six possible orders. They sum to actual minus none. Effects can interact or cancel. These are local diagnostics for this emulator and material, not auditory scores or results for a fully re-encoded utterance.',
  items:{}
}
for(const hz of [60,120]) for(const mode of ['one','two','fit']) {
  const name='zh-'+mode+'-'+hz
  report.items[name]=isolate(name)
  console.log(name,JSON.stringify(report.items[name]))
}
writeFileSync(new URL('audio/isolate.json',import.meta.url),JSON.stringify(report,null,2)+'\n')
