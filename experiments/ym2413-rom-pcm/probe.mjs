// Single-ROM control. No rhythm, test bits, patch changes, custom voices or host audio.
import assert from 'node:assert/strict'
import fs from 'node:fs'
import { Chip } from '../../web/live-core.js'

const out = new URL('../../out/YM2413-ROM-PCM/', import.meta.url)
const module = new WebAssembly.Module(fs.readFileSync(new URL('../../web/live_opll.wasm', import.meta.url)))
const rate = 44100, clock = 3579545, volume = 1024
const size = 72, burst = 8, freeze = 40, hold = 2 * rate
const fnums = Array.from({length: size}, (_,i) => Math.round(255*i/(size-1)))
const instance = new Chip(module, new Uint32Array([0x314c504f, hold, clock, volume, 0, 0x308f]))
const core = instance.core
const write = (reg, value) => {
  assert(reg >= 0x10 && reg <= 0x38 && (reg & 15) < 9 && value >= 0 && value <= 255)
  if (reg >= 0x30) assert(value >= 0x10)
  core.write((reg << 8) | value)
}

// Independent lanes, as in ym2413-noise/render.mjs. Keep only the channel under test.
function render(dest, start, count) {
  for (let pos = start; pos < start + count;) {
    const n = Math.min(1024, start + count - pos)
    core.render(0, n)
    for (let ch = 0; ch < dest.length; ch++) {
      const x = dest[ch]
      for (let i=0; i<n; i++) x[pos+i] = instance.out[ch*1024+i] * 32768
    }
    pos += n
  }
}

function start(rom, phases, att, dest) {
  core.init(clock, volume)
  for (let ch=0; ch<phases.length; ch++) {
    write(0x30+ch, 16*rom+att)
    write(0x10+ch, 0)
    write(0x20+ch, 0x1e) // Key held, block 7, no sustain bit, FNUM high bit zero.
  }
  render(dest, 0, burst)
  phases.forEach((f,ch) => write(0x10+ch, f))
  render(dest, burst, freeze-burst)
  phases.forEach((_,ch) => write(0x10+ch, 0))
}

const range = xs => [Math.min(...xs),Math.max(...xs)]
const db = (signal, error) => 20*Math.log10(signal/error)
function stats(x, a=0, b=x.length) {
  let lo=Infinity, hi=-Infinity, s=0, q=0
  for (let t=a; t<b; t++) {
    const v=x[t]
    lo=Math.min(lo,v)
    hi=Math.max(hi,v)
    s += v
    q += v*v
  }
  const mean=s/(b-a), power=q/(b-a)
  return {lo,hi,mean,span:hi-lo,peak:Math.max(-lo,hi),rms:Math.sqrt(power),
          acRms:Math.sqrt(Math.max(0,power-mean*mean))}
}

function phaseStats(fnum,x) {
  const early=stats(x,freeze,rate/10), middle=stats(x,rate/2), late=stats(x,x.length-rate/10)
  const after=stats(x,rate/10)
  const threshold=Math.max(4, Math.abs(late.mean)*0.01)
  let last=freeze-1
  for (let t=x.length-1; t>=freeze; --t) {
    if (Math.abs(x[t]-late.mean)>threshold) {last=t;break}
  }
  return {fnum,early,after,middle,late,
          firstNonzero:x.findIndex(v=>v!==0),
          firstHalfPeak:x.findIndex((v,i)=>i>=freeze && Math.abs(v)>=early.peak*0.5 && v!==0),
          firstPeak:x.findIndex((v,i)=>i>=freeze && Math.abs(v)===early.peak && v!==0),
          settledByFrame:last+1}
}

function levels(rom,fnum) {
  const step = 256
  const x=new Int16Array(2*rate+16*step)
  start(rom,[fnum],15,[x])
  render([x],freeze,2*rate-freeze)
  const result=[]
  for (let att=0; att<16; att++) {
    const pos=2*rate+att*step
    write(0x30,16*rom+att)
    render([x],pos,step)
    result.push(stats(x,pos+16,pos+step))
  }
  return result
}

const stable = window => window.span<=4 && Math.abs(window.mean)>=512
const strongest = (ps,metric) => ps.reduce((a,b) => metric(a)>metric(b)?a:b)
function sweep(rom) {
  const ps=[]
  const batch=Array.from({length:9},()=>new Int16Array(freeze+hold))
  for(let begin=0;begin<size;begin+=9) {
    const fs=fnums.slice(begin,begin+9)
    start(rom,fs,0,batch)
    render(batch,freeze,hold)
    batch.forEach((x,i)=>ps.push(phaseStats(fs[i],x)))
  }
  const ok=ps.filter(p=>stable(p.after))
  const slow=ps.filter(p=>stable(p.middle))
  const best=ok.length ? strongest(ok,p=>Math.abs(p.after.mean))
                       : strongest(ps,p=>p.early.peak)
  const report={rom,stablePhases:ok.length,stableRange:ok.length?range(ok.map(p=>p.after.mean)):null,
                stableFnums:ok.map(p=>p.fnum),stableAfter500ms:slow.length,zeroPitch:ps[0],
                lateRange:range(ps.map(p=>p.late.mean)),earlyPeak:Math.max(...ps.map(p=>p.early.peak)),
                best, levels:ok.length?levels(rom,best.fnum):null}
  console.log(rom,ok.length,slow.length,best.fnum,best.firstNonzero,best.firstHalfPeak,best.settledByFrame,
              report.earlyPeak,report.lateRange.map(Math.round),best.after.span,best.middle.span,ps[0].after.mean)
  return report
}

// Keep the instrument fixed. Find the best silence code and gain over a finite grid.
// Switching cost is zero. Quantize all samples and permit clipping at either extreme.
function fit(x, codes) {
  const sorted=codes.map((value,att)=>({value,att})).sort((a,b)=>a.value-b.value)
    .filter((z,i,x)=>!i || z.value!==x[i-1].value)
  const mid=sorted.slice(1).map(({value},i)=>(sorted[i].value+value)/2)
  const nearest = target => {
    let i=0
    while(i<mid.length && target>mid[i]) i++
    return sorted[i]
  }
  const {lo,hi} = stats(x)
  let best={mse:Infinity}
  for (const zero of sorted.slice(1,-1)) {
    const base=Math.min((sorted[0].value-zero.value)/lo,(sorted.at(-1).value-zero.value)/hi)
    for (let step=0;step<49;step++) {
      const gain=base*2**(step/12-1)
      let mse=0
      for(let i=0;i<x.length;i++) {
        const v=x[i]*gain+zero.value
        mse+=(nearest(v).value-v)**2
      }
      mse/=x.length*gain*gain
      if (mse<best.mse) best={gain,bias:zero.value,zeroAtt:zero.att,mse}
    }
  }
  return {params:best, stream:Uint8Array.from(x,v=>nearest(v*best.gain+best.bias).att)}
}

function piano(rom,best,levels) {
  const id='fluid-piano'
  const meta=JSON.parse(fs.readFileSync(new URL('source/manifest.json',out))).notes.find(n=>n.id===id)
  const wav=fs.readFileSync(new URL('source/'+meta.file,out))
  assert.equal(wav.readUInt32LE(24),rate)
  assert.equal(wav.length,44+2*meta.frames)
  const x=Float64Array.from({length:meta.frames},(_,i)=>wav.readInt16LE(44+2*i))
  const codes = levels.map(s=>s.mean)
  const {params,stream}=fit(x,codes)
  const {bias,gain}=params
  const y=new Int16Array(x.length)
  start(rom,[best.fnum],15,[y])
  const events=[0x314c504f,x.length,clock,volume,0,0x3000+16*rom+15,0,0x1000,
                0,0x201e,burst,0x1000+best.fnum,freeze,0x1000]
  let att=15, writes=0, pos=freeze
  // One requested code per sample. Omit repeats and hold through silent gaps.
  for(let t=meta.noteOnFrame;t<x.length;t++) {
    if(stream[t]===att) continue
    render([y],pos,t-pos)
    write(0x30,16*rom+stream[t])
    events.push(t,0x3000+16*rom+stream[t])
    att=stream[t]
    writes++
    pos=t
  }
  render([y],pos,x.length-pos)
  // The project player splits an event stream into 1024-sample blocks. Verify
  // this yields the same output as the direct register-by-register render.
  const replay=new Chip(module,Uint32Array.from(events))
  for(let pos=0;pos<y.length;pos+=1024) {
    const n=Math.min(1024,y.length-pos)
    replay.render(n)
    for(let i=0;i<n;i++) assert.equal(replay.out[i]*32768,y[pos+i])
  }
  assert.equal((events.length-4)/2,writes+5)
  const a=meta.noteOnFrame, b=x.length
  const target=Float64Array.from(x,v=>v*gain)
  const quantErr=Float64Array.from(target,(v,i)=>codes[stream[i]]-bias-v)
  const rawErr=Float64Array.from(target,(v,i)=>y[i]-v)
  const noBiasErr=Float64Array.from(rawErr,v=>v-bias)
  const signal=stats(target,a,b), raw=stats(rawErr,a,b), noBias=stats(noBiasErr,a,b)
  const predicted=stats(quantErr,a,b)
  const off=new Int16Array(rate)
  write(0x20,0x0e)
  render([off],0,rate)
  const {lo,hi}=stats(codes)
  const outside=target.reduce((n,x)=>n+(x+bias>hi || x+bias<lo),0)
  return {id,rom,fnum:best.fnum,...params,frames:b,startFrame:a,updatesPerSecond:rate,
          writes:writes+5,actualWritesPerSecond:(writes+5)*rate/b,actualAudioWritesPerSecond:writes*rate/(b-a),
          extraKeyOffTest:{frames:off.length,extraWrites:1,firstFrame:off[0],lastNonzeroFrame:off.findLastIndex(v=>v!==0)},
          outside,signal,output:stats(y,a,b),att15Preroll:stats(y,0,a),
          att15BeforeNote:y[a-1],firstFrame:y[a],silentAfterNote:stats(y,meta.lastNonzeroFrame+1),
          raw,predicted,noBias,quantSnrDb:db(signal.rms,predicted.rms),rawSnrDb:db(signal.rms,raw.rms),
          knownBiasSnrDb:db(signal.rms,noBias.rms),acSnrDb:db(signal.acRms,raw.acRms)}
}

const roms=Array.from({length:15},(_,i)=>sweep(i+1))
const candidates=roms.filter(r=>r.levels && r.levels.every(l=>l.span<=4))
assert(candidates.length)
const chosen=strongest(candidates,r=>stats(r.levels.map(l=>l.mean)).span)
const control=piano(chosen.rom,chosen.best,chosen.levels)
console.log(control)
fs.writeFileSync(new URL('probe.json',out),JSON.stringify({
  clock,rate,volume,fnums,burst,freeze,hold,block:7,roms,control
},null,2)+'\n')
