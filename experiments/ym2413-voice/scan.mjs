// Enumerate two-tick legato prefixes and test short candidates in context.
// node scan.mjs writes scan-results.json. All patch numbers are decimal.
import fs from 'node:fs'
import assert from 'node:assert/strict'

const binary = fs.readFileSync(new URL('../../web/live_opll.wasm', import.meta.url))
const chip = new WebAssembly.Instance(new WebAssembly.Module(binary), {env:Math}).exports
const clock=3579545, rate=44100, unit=clock/(72*524288)
const mem = new DataView(chip.memory.buffer, chip.statePtr(), chip.stateSize())
const pcm = new Float32Array(chip.memory.buffer,chip.output(),9*1024)
const notes = [19,40,80,160,320,514,1000,2000,4200]
function word(f) {
  let n=f/unit, b=0
  while(n>=511.5){b++; n/=2}
  return b*512+Math.round(n)
}
assert.deepEqual(notes.map(f=>word(f)>>8),[0,1,3,5,7,9,11,13,15])
const programs = Array.from({length:15},(_,i)=>i+1)
const round = x=>+x.toFixed(6)
const body = [5,514]
let hz,t
function reset(){ chip.init(clock,1024); t=0 }
function write(ch,[p,f],att=15,key=1){
  const w=word(f)
  chip.write((0x30+ch)*256+p*16+att)
  chip.write((0x10+ch)*256+(w&255))
  chip.write((0x20+ch)*256+(w>>8)+16*key)
}
function tick(){
  const n=Math.floor((t+1)*rate/hz)-Math.floor(t*rate/hz)
  chip.render(0,n); t++
  return n
}
// wasm32 EOPLL_SLOT ABI in refs/libvgm/emu/cores/emu2413_private.h.
// Read only. Check the number, type, and selected note on every lane.
reset()
const base=172, stride=60
for(let i=0;i<18;i++) assert.equal(mem.getUint16(base+i*stride,true),i+256*(i%2))
function eg(ch,f){
  const p=base+2*ch*stride
  assert.equal(mem.getUint16(p+30,true),word(f))
  return [mem.getUint8(p+35),mem.getUint32(p+52,true),
          mem.getUint8(p+95),mem.getUint32(p+112,true)]
}
const strong = x=>x[2]===2 && x[3]<=8
const ready = x=>x[1]===127 && strong(x)
function search(){
  const singles=[], pairs=[], triples=[]
  const next=[]
  // Each chip reset tests all nine pitches of the last step at once.
  function batch(prefix,patch,rows){
    reset()
    for(const step of prefix){
      notes.forEach((_,ch)=>write(ch,step))
      tick()
    }
    notes.forEach((f,ch)=>write(ch,[patch,f]))
    tick()
    const prep=notes.map((f,ch)=>eg(ch,f))
    notes.forEach((_,ch)=>write(ch,body,0))
    tick()
    notes.forEach((f,ch)=>{
      const x=prep[ch], y=eg(ch,body[1]), steps=[...prefix,[patch,f]]
      rows.push({steps,prep:x,body:y})
      // ROM 11 can miss the SL=1 test when decay has already passed 15.
      if(steps.length===2 && x[0]===1 && x[1]>=16 && x[1]<127)next.push(steps)
    })
  }
  for(const p of programs) batch([],p,singles)
  for(const first of singles) for(const p of programs) batch(first.steps,p,pairs)
  for(const prefix of next) batch(prefix,11,triples)
  function stats(rows){
    const successful=rows.filter(r=>ready(r.prep)&&ready(r.body))
    const robust=rows.filter(r=>strong(r.body))
    const byProgram={}
    for(const r of successful){
      const name=r.steps.map(([p])=>p).join('-')
      byProgram[name]=(byProgram[name]||0)+1
    }
    return {tested:rows.length,mod127:rows.filter(r=>r.prep[1]===127).length,
      ready:successful.length,readyByProgram:byProgram,
      strongestSuppression:robust.sort((a,b)=>b.body[1]-a.body[1]||a.body[3]-b.body[3])[0]}
  }
  return {single:stats(singles),pair:stats(pairs),thirdStep11:stats(triples)}
}

// Same 100 ms Hann, +/-50 Hz and Parseval convention as probe.mjs.
function tone(x){
  const N=x.length, mean=x.reduce((a,b)=>a+b,0)/N
  const w=word(body[1]), f=(w&511)*2**(w>>9)*unit
  const y=Float64Array.from(x,(v,i)=>(v-mean)*(.5-.5*Math.cos(2*Math.PI*i/N)))
  let power=0
  for(let k=Math.ceil((f-50)*N/rate);k<=(f+50)*N/rate;k++){
    let re=0,im=0
    for(let i=0;i<N;i++){
      const theta=2*Math.PI*k*i/N
      re+=y[i]*Math.cos(theta)
      im-=y[i]*Math.sin(theta)
    }
    power+=2*(re*re+im*im)
  }
  return {rms:round(Math.sqrt(x.reduce((a,b)=>a+(b-mean)**2,0)/N)),
    h1Percent:round(100*power/(N*y.reduce((a,b)=>a+b*b,0)))}
}
function one(step,att=15,key=1){
  write(0,step,att,key)
  return pcm.subarray(0,tick())
}
function validate(steps){
  reset()
  let sum=0, size=0
  const trace=steps.map(step=>{
    const x=one(step)
    sum+=x.reduce((a,b)=>a+b*b,0); size+=x.length
    return eg(0,step[1])
  })
  const x=new Float32Array(rate/2)
  for(let i=0,j=0;i<hz/2;i++){
    const block=one(body,0)
    x.set(block,j); j+=block.length
  }
  // One uninterrupted chip instance. Alternate a variable-length held 05
  // with a separate cold ROM note before every second preparation.
  reset()
  const runs=[]
  for(let i=0;i<128;i++){
    if(i%2){
      const note=[1+i%15,notes[i%9]]
      for(let j=0;j<1+i%7;j++)one(note,0)
      one(note,15,0)
    }
    for(const step of steps)one(step)
    const prep=eg(0,steps.at(-1)[1])
    for(let j=0;j<1+i%5;j++)one(body,0)
    const finish=eg(0,body[1])
    runs.push({prep,finish})
    one(body,15,0)
  }
  const carr=runs.map(r=>r.finish[3])
  return {steps,trace,prepRms:round(Math.sqrt(sum/size)),early:tone(x.slice(0,4410)),
    late:tone(x.slice(-4410)),histories:runs.length,
    mod127:runs.filter(r=>r.prep[1]===127).length,
    ready:runs.filter(r=>ready(r.prep)&&ready(r.finish)).length,
    finalCarrierEg:[Math.min(...carr),Math.max(...carr)]}
}
const result={
  method:'live_opll.wasm, 3579545 Hz. Each [decimal ROM, input Hz] lasts one tick at attenuation 15, gate high. Held ROM 05 at 514 Hz, attenuation 0. Writes only at floor(tick*44100/Hz).',
  grid:'All 15 singletons and all 225 ordered pairs including identical ROMs. Independent pitches per step, one representative per normalized block and F-number bit 8 combination. Additional ROM 11 only after two steps ending with modulator in decay at EG 16..126. No global optimality claim.',
  notes, eg:'[modulator stage, modulator attenuation, carrier stage, carrier attenuation], stage 0 attack, 1 decay, 2 sustain, 3 release, 4 damp. EG units 0.375 dB.',
  ready:'EG=127 on modulator, carrier in sustain with EG<=8 at both end of preparation and end of tested body. Scan uses one tick of body. Continuous histories use 1..5 ticks.',
  measurements:'Cold start. Body AC RMS and Hann power within +/-50 Hz at 0..100 and 400..500 ms. Prep RMS includes leakage and DC. Continuous stress rotates through all 15 prior ROMs on alternate trials. A full gate-low tick follows each phrase and each intervening note.',
  rates:{}
}
for(hz of [60,120]){
  const f=hz===60?19:80
  const scan=search()
  const checks=[validate([[2,f],[14,f],[11,514]])]
  for(const first of [7,9]){
    checks.push(validate([[first,4200],[2,f],[14,80],[11,514]]))
  }
  checks.push(validate([...Array(hz/15).fill([10,4200]),[14,4200],[11,4200]]))
  if(hz===120) checks.push(validate([[4,80],[11,4200]]))
  result.rates[hz]={scan,checks}
  console.log(hz,JSON.stringify({scan,checks}))
}
fs.writeFileSync(new URL('scan-results.json',import.meta.url),JSON.stringify(result,null,2)
  .replace(/\[\s*([^\[\]{}]+?)\s*\]/g,(_,s)=>'['+s.replace(/,\s+/g,', ')+']')+'\n')
