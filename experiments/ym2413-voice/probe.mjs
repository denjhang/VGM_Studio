// Run with node probe.mjs. ROM numbers in this file are decimal.
// Only the three melodic registers are written, always at tick boundaries.
import fs from 'node:fs'
import assert from 'node:assert/strict'

const wasm = fs.readFileSync(new URL('../../web/live_opll.wasm', import.meta.url))
const chip = new WebAssembly.Instance(new WebAssembly.Module(wasm), {env: Math}).exports
const pcm = new Float32Array(chip.memory.buffer, chip.output(), 1024)
const clock = 3579545, rate = 44100, unit = clock / (72 * 2 ** 19)
const round = x => +x.toFixed(6)
const word = f => {
  let n = f / unit, block = 0
  while (n >= 511.5) { block++; n /= 2 }
  assert(block <= 7)
  return (block << 9) | Math.round(n)
}
const actual = f => (word(f) & 511) * 2 ** (word(f) >> 9) * unit

// Read-only observation of emu2413_private.h, EOPLL_SLOT in wasm32.
// Locate and check the 18-slot array instead of assuming a chip base offset.
chip.init(clock, 1024)
const state = new DataView(chip.memory.buffer, chip.statePtr(), chip.stateSize())
let base = -1
for (let b = 0; b + 18 * 60 <= state.byteLength; b += 4) {
  if (Array.from({length:18}, (_, i) => state.getUint16(b + 60*i, true))
      .every((x, i) => x === i + (i % 2) * 256)) { base = b; break }
}
assert(base >= 0, 'Inspect EOPLL_SLOT layout before probing a different build')
const slots = () => [base, base+60].map(p => [
  ['attack','decay','sustain','release','damp'][state.getUint8(p+35)],
  state.getUint32(p+52, true), state.getUint32(p+20, true)
])
let tick, hz
function reset(rateHz) {
  hz = rateHz; tick = 0; chip.init(clock, 1024)
}
function play(rom, ticks, freq, att=15, on=true, checkPhase=false) {
  const w = word(freq)
  const before = slots()
  chip.write(0x3000 | rom*16 | att)
  chip.write(0x1000 | (w & 255))
  chip.write(0x2000 | (w >> 8) | (on ? 16 : 0))
  assert.equal(state.getUint16(base + 30, true), w)
  // A held switch must keep both phases, EG stages and EG attenuation.
  if (checkPhase) assert.deepEqual(slots(), before)
  const samples = new Float32Array(Math.floor((tick+ticks)*rate/hz) - Math.floor(tick*rate/hz))
  let pos = 0
  for (let i=0; i<ticks; i++) {
    const n = Math.floor((tick+1)*rate/hz) - Math.floor(tick*rate/hz)
    chip.render(0, n)
    samples.set(pcm.subarray(0,n), pos)
    tick++; pos += n
  }
  return samples
}

// Orthogonal DFT bins of a 100 ms Hann window; Parseval denominator.
// The tested bands include resolved vibrato near each partial.
function spectrum(x, freq, partials=1) {
  const N = x.length, tau = 2*Math.PI/N
  const mean = x.reduce((a,b)=>a+b,0)/N
  const y = Float64Array.from(x, (v,i)=>(v-mean)*(.5-.5*Math.cos(tau*i)))
  const norm = N * y.reduce((a,b)=>a+b*b,0)
  const share = []
  for (let p=1; p<=partials; p++) {
    let energy=0
    for (let k=Math.ceil((freq*p-50)*N/rate); k<=(freq*p+50)*N/rate; k++) {
      let re=0, im=0
      for (let j=0; j<N; j++) {
        re += y[j]*Math.cos(tau*k*j)
        im -= y[j]*Math.sin(tau*k*j)
      }
      energy += 2*(re*re+im*im)
    }
    share.push(round(100*energy/norm))
  }
  return [round(Math.sqrt(x.reduce((a,b)=>a+(b-mean)**2,0)/N)), ...share]
}

const report = {
  core: 'live_opll.wasm, 3579545 Hz, volume 1024. Diagnostic reads only. No memory edits.',
  method: 'Decimal ROM IDs. Each prelude step is [ROM, ticks, input Hz, gate] at attenuation 15. Body uses attenuation 0, gate high. All times floor(tick*44100/rate).',
  spectra: 'AC RMS, then percent of mean-removed Hann power within +/-50 Hz of harmonics of the realized input (not carrier multiplier). Windows start at body onset and 400 ms after onset.',
  slotTrace: 'After each prelude step, [modulator, carrier]. Each slot is [stage, attenuation in 0.375 dB units, phase in 1/524288 turn]. Held writes asserted to preserve these before chip advancement.',
  rates: {}
}
for (const rateHz of [60,120]) {
  const q = rateHz/60
  const warm = [[4,1,514,1],[7,2*q,514,1]]
  const deep = [[10,7*q,4200,1],[11,1,4200,1]]
  const quick = [[10,4*q,4200,1],[14,1,4200,1],[11,1,4200,1]]
  const modes = {cold:[], flute:[[4,1,514,1]], warm, deep, quick,
                 retrigger:[...quick,[11,1,4200,0]]}
  const trials = [], traces = {}, phase = {}
  for (const [name, steps] of Object.entries(modes)) {
    const bodies = {cold:[5,7], flute:[5,7], warm:[1,4,5,6,7,8,9], deep:[5], quick:[5,6,8], retrigger:[5]}[name]
    for (const body of bodies) {
      reset(rateHz)
      traces[name] = steps.map(([p,n,f,on],i)=>{
        play(p,n,f,15,on,!!(i && on)); return slots()
      })
      const x = play(body,hz/2,514,0,true,!!steps.at(-1)?.[3])
      if (body === 5 && name === 'quick') {
        // ROM 05 has multipliers 2 and 1, without vibrato. Both phases
        // must continue from ROM 11 even after 500 ms of chip advancement.
        const start = traces.quick.at(-1).map(s=>s[2])
        const end = slots().map(s=>s[2])
        const w = word(514), inc = (w & 511) << (w >> 9)
        const expected = Math.floor(clock/72) / 2
        const clocks = [Math.floor(expected), Math.ceil(expected)].find(n=>
          start.every((v,i)=>(v + inc*n*(2-i)) % 524288 === end[i]))
        assert(clocks, 'ROM 05 phase did not continue from ROM 11')
        Object.assign(phase, {description:'quick to 05 over 500 ms, modulator then carrier',
                              start,end,clocks,phaseSteps:[2*inc,inc]})
      }
      trials.push([name,body,...spectrum(x.slice(0,4410),actual(514)),
                   ...spectrum(x.slice(-4410),actual(514),5)])
    }
  }
  const sweep = []
  for (const name of ['warm','quick']) {
    for (const freq of [155,280,500,1000,2000,3000,4200]) {
      reset(rateHz)
      for (const [p,n,f] of modes[name]) play(p,n,f)
      const x=play(5,hz/2,freq,0,true,true)
      sweep.push([name,round(actual(freq)),...spectrum(x.slice(-4410),actual(freq))])
    }
  }
  // Vary history in a continuous run. One true gate-low tick separates phrases.
  const repeated = []
  for (const [name,steps] of Object.entries({short:[[10,6*q,4200,1],[11,1,4200,1]],deep,quick})) {
    reset(rateHz)
    let passed=0, lo=127, hi=0
    for (let i=0;i<128;i++) {
      for (const [p,n,f] of steps) {
        play(p,n,f)
        if (p===10) {
          const eg = slots()[0][1]
          lo=Math.min(lo,eg); hi=Math.max(hi,eg)
        }
      }
      play(5,1+i%5,514,0,true,true)
      passed += slots()[0][1]===127
      play(5,1,514,15,false)
    }
    repeated.push({name,steps,after10:[lo,hi],modulatorAt127:passed,attempts:128})
  }
  reset(rateHz)
  play(15,4*hz,4200)
  const slowControl = {rom:15,inputHz:4200,seconds:4,slots:slots()}
  report.rates[rateHz] = {modes,traces,phase,slowControl,bodyHz:round(actual(514)),
    columns:'mode, ROM, early RMS, early H1%, late RMS, late H1%..H5%', trials,
    sweepColumns:'mode, realized Hz, late RMS, late H1% (ROM 05)', sweep, repeated}
  console.table(trials)
  console.table(sweep)
  console.table(repeated)
}
fs.writeFileSync(new URL('probe-results.json',import.meta.url), JSON.stringify(report,null,2)
  .replace(/\[\s*([^\[\]{}]+?)\s*\]/g, (_,s) => '['+s.replace(/,\s+/g,', ')+']')+'\n')
