// Phase-sensitive matching pursuit on the actual Studio chip. No synthetic
// carrier or hidden PCM is ever added to the export. One whole tick per trial.
import fs from 'node:fs'
import {choose} from './pursuit.mjs'

const data = fs.readFileSync(0)
const size = data.readUInt32LE(0)
const {hz, channels, prefix, proposals, mode, roots, tuning={}} = JSON.parse(data.subarray(4, 4+size))
const pitchStep=tuning.step ?? hz
const desired = new Float32Array(data.buffer.slice(data.byteOffset+4+size, data.byteOffset+data.length))
const binary = fs.readFileSync(new URL('../../web/live_opll.wasm',import.meta.url))
const chip = new WebAssembly.Instance(new WebAssembly.Module(binary), {env:Math}).exports
chip.init(3579545, 1024)
const state = new Uint8Array(chip.memory.buffer,chip.statePtr(),chip.stateSize())
const out = new Float32Array(chip.memory.buffer,chip.output(),9*1024)
const unit = 3579545 / (72 * 524288)
const at = i => Math.floor(i*44100/hz)
const lanes = Array.from({length:channels},(_,i)=>i)
const frames = []
const samples = new Float32Array(at(prefix.length+proposals.length))
let trials = 0
function word(f) {
  let raw = Math.min(f/unit,511*128), b = 0
  while(raw>=511.5){b++; raw*=0.5}
  return (b<<9) | Math.round(raw)
}
function write(c, [p, f, a, on]) {
  const w = word(f)
  chip.write((0x30+c)*256 + p*16+a)
  chip.write((0x10+c)*256 + (w&255))
  chip.write((0x20+c)*256 + (w>>8) + (on?16:0))
}
function commit(frame) {
  const i=frames.length, n=at(i+1)-at(i)
  for(const c of lanes) write(c,frame[c])
  chip.render(0,n)
  for(let j=0;j<n;j++){
    let sum=0
    for(const c of lanes) sum+=out[c*1024+j]
    samples[at(i)+j]=sum
  }
  frames.push(frame)
}
for(const frame of prefix) commit(frame)

// Minimize squared residual plus a first-difference term. This reduces the
// tendency to spend all three channels on the first few low harmonics.
const slope = mode==='flat' ? 0 : mode==='detail' ? 8 : 5
function feature(x,n) {
  const y=new Float32Array(2*n)
  for(let j=0;j<n;j++){
    y[j]=x[j]
    y[n+j]=j ? slope*(x[j]-x[j-1]) : 0
  }
  return y
}
function dot(x,y){
  let d=0
  for(let j=0;j<x.length;j++) d+=x[j]*y[j]
  return d
}

for (let k=0;k<proposals.length;k++) {
  const i=frames.length, n=at(i+1)-at(i)
  const off=at(i)-at(prefix.length)
  const target=feature(desired.subarray(off,off+n),n)
  const snapshot=state.slice()
  const bank=lanes.map(()=>[])
  const seen=new Set()
  function trial(p,f) {
    if(f<42 || f>6202) return
    const tag=p*4096+word(f)
    if(seen.has(tag)) return
    seen.add(tag)
    state.set(snapshot)
    for(const c of lanes) write(c,[p,f,0,true])
    chip.render(0,n)
    trials++
    for(const c of lanes){
      const x=feature(out.subarray(c*1024,c*1024+n),n)
      bank[c].push({p,f,x,power:dot(x,x)+1e-12})
    }
  }
  const peaks=proposals[k]
  if(peaks.length===0){
    commit(lanes.map(c=>[5,514+c*47,15,true]))
    continue
  }
  if(roots){
    const rich=mode==='harmonic'
    for(const f of peaks){
      for(let t=-3;t<=3;t++) trial(5,f+t*hz*.2)
      if(rich) for(const p of [4,7,8,9]) trial(p,f)
    }
    for(const f of roots[k]){
      // Test a fundamental, its octave, and ROMs producing whole families
      // of partials. Every trial runs all lanes from their distinct histories.
      for(const p of rich ? [1,4,5,6,7,8,9,10] : [5]){
        for(const t of [0,-.1,.1]) trial(p,f+t*hz)
      }
    }
    for(const [p,f] of frames.at(-1)) trial(p,f)
    const winner=choose(target,bank,n,frames.at(-1))
    state.set(snapshot)
    commit(winner)
    continue
  }
  // Integer and fractional offsets move the end phase without a key reset.
  // The ROM 06 carrier runs at twice the input frequency.
  for(let j=0;j<peaks.length;j++){
    const f=peaks[j]
    for(let t=-4;t<=4;t++) trial(5,f+t*pitchStep*.18)
    if(j<4 && mode!=='single'){
      for(const t of [-.38,0,.38]){
        trial(6,(f+t*pitchStep)/2)
        trial(9,f+t*pitchStep)
      }
      for(const p of [1,7,8,10]) trial(p,f)
    }
  }
  for(const [p,f] of frames.at(-1)) trial(p,f)
  // Greedy selection over unused lanes followed by coordinate refinement.
  // Estimate the best discrete attenuation, then re-render exact registers.
  const residual=target.slice(), chosen=lanes.map(()=>null)
  function add(a,sign) {
    for(let j=0;j<residual.length;j++) residual[j]+=sign*a.g*a.x[j]
  }
  function best(cs) {
    let best=null, cost=Infinity
    for(const c of cs) for(const row of bank[c]){
      const d=dot(residual,row.x)
      const v=Math.max(0,Math.min(15,Math.round(-20/3*Math.log10(Math.max(1e-9,d/row.power)))))
      const g=10**(-3*v/20)
      const e=g*g*row.power-2*g*d
      if(e<cost){cost=e;best={...row,c,g,v}}
    }
    chosen[best.c]=best
    add(best,-1)
  }
  for(const _ of lanes) best(lanes.filter(c=>!chosen[c]))
  for(let pass=0;pass<2;pass++) for(const c of lanes){
    add(chosen[c],1)
    best([c])
  }
  if(mode==='detail'){
    // Refine around promising pitches in quantized F-number space. Keep
    // harmonic alternatives, even when the first pass preferred a sine.
    for(const a of chosen) {
      const step = hz/(a.p===6 ? 2 : 1)
      for(const t of [-.12,-.06,.06,.12]) trial(a.p,a.f+t*step)
    }
    for(const c of lanes){
      add(chosen[c],1)
      best([c])
    }
    // A least-squares fit underplays noisy onset frames. Recover part of
    // their level through actual attenuation writes, never a WAV envelope.
    let power=0, original=0
    for(let j=0;j<n;j++){
      power+=(target[j]-residual[j])**2
      original+=target[j]**2
    }
    const lift=Math.min(3,Math.round(2.8*Math.log10(original/Math.max(1e-12,power))))
    for(const a of chosen) a.v=Math.min(15,Math.max(0,a.v-lift))
  }
  if (tuning.edge !== undefined) {
    // The original per-tick residual has no term spanning two ticks. Keep
    // the previous two committed samples, including interpolation history.
    // Short renders below are discarded branch evaluations. The chosen
    // registers are written once and held for the complete IRQ interval.
    const before2=samples[at(i)-2]-(desired[off-2]||0)
    const before1=samples[at(i)-1]-(desired[off-1]||0)
    const edgeStrength=tuning.edge
    const shortlist=tuning.keep ?? 14
    function seam(frame) {
      state.set(snapshot)
      for (const c of lanes) write(c,frame[c])
      chip.render(0,3)
      let a=before2,b=before1,e=0
      for(let j=0;j<3;j++){
        let y=-target[j]
        for(const c of lanes) y+=out[c*1024+j]
        e+=(y-2*b+a)**2
        a=b;b=y
      }
      return e
    }
    if (tuning.fine) for(const a of chosen) {
      for(const t of [-.11,-.055,.055,.11]) trial(a.p,a.f+t*hz/(a.p===6?2:1))
    }
    const frame=chosen.map(a=>[a.p,a.f,a.v,true])
    for(let pass=0;pass<(channels===1?1:2);pass++) for(const c of lanes) {
      add(chosen[c],1)
      const candidates=[]
      for(const row of bank[c]){
        const proj=dot(residual,row.x)
        const center=Math.max(0,Math.min(15,Math.round(-20/3*Math.log10(Math.max(1e-9,proj/row.power)))))
        for(let v=Math.max(0,center-1);v<=Math.min(15,center+1);v++){
          const g=10**(-3*v/20)
          candidates.push({row,v,g,loss:g*g*row.power-2*g*proj})
        }
      }
      // Include the old choice even when its level is no longer close to
      // the unconstrained optimum after updating another lane.
      const old=chosen[c]
      candidates.sort((a,b)=>a.loss-b.loss)
      candidates.length=Math.min(candidates.length,shortlist)
      candidates.push({row:old,v:old.v,g:old.g,
        loss:old.g**2*old.power-2*old.g*dot(residual,old.x)})
      let bestCost=Infinity
      for(const {row,v,g,loss} of candidates) {
        if (loss>=bestCost) continue
        frame[c]=[row.p,row.f,v,true]
        const score=loss+edgeStrength*seam(frame)
        if(score<bestCost) {bestCost=score;chosen[c]={...row,v,g,c}}
      }
      const win=chosen[c]
      frame[c]=[win.p,win.f,win.v,true]
      add(win,-1)
    }
  }
  state.set(snapshot)
  commit(chosen.map(a=>[a.p,a.f,a.v,true]))
}
const json=Buffer.from(JSON.stringify({frames,trials}))
const header=Buffer.alloc(4)
header.writeUInt32LE(json.length)
fs.writeFileSync(1,Buffer.concat([header,json,Buffer.from(samples.buffer)]))
