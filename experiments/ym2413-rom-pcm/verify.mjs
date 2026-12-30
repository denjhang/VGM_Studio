// Read-only audit of the exports, apart from the final verification report.
import assert from 'node:assert/strict'
import { createHash } from 'node:crypto'
import { existsSync, readFileSync, writeFileSync } from 'node:fs'
import { gunzipSync } from 'node:zlib'
import { audit, renderLive } from './live.mjs'
import { Chip } from '../../web/live-core.js'

const dir = new URL('../../out/YM2413-ROM-PCM/', import.meta.url)
const drumsOnly = process.argv.includes('--drums-only')
assert.deepEqual(process.argv.slice(2), drumsOnly ? ['--drums-only'] : [], 'Usage: node verify.mjs [--drums-only]')
const read = path => readFileSync(new URL(path, dir))
const json = path => JSON.parse(read(path))
const module = new WebAssembly.Module(readFileSync(new URL('../../web/live_opll.wasm', import.meta.url)))
const rate = 44100, clock = 3579545, gain = 1600/8192
const lo = 26460, hi = 39690, span = hi-lo
const mix = ['fluid-guitar','sgm-guitar','fluid-piano','sgm-piano','sgm-soft',
             'fluid-bass','sgm-bass','fluid-snare','sgm-snare']
const prime = [4000,4031,4060,4090,4120,4150,4181,4212,4240]
const profiles = {
  dense:[1,0], dedup:[1,0], adaptive:[1,[1.25,.035,12]], compact:[1,[2.5,.065,22]],
  p3:[1,3], p6:[1,6], p10:[1,10], p16:[1,16], p25:[1,25],
  hz22050:[2,0], hz14700:[3,0], hz11025:[4,0], hz7350:[6,0]
}
const rates=[16000,11025,8000,6000]
for (const hz of rates) profiles['grid'+hz]=[null,0]
for (const hz of rates) profiles['smooth'+hz]=[null,[3,.1,24]]
const ecoCosts=[[4,.135,30],[6,.21,46],[8,.27,55],[11,.37,65]]
rates.forEach((hz,i)=>{profiles['eco'+hz]=[null,ecoCosts[i]]})
const equal = assert.deepEqual
function close(a,b) {
  assert.ok(Number.isFinite(a) && Math.abs(a-b) <= 1e-7, 'Mismatch ' + a + ' vs ' + b)
}
const sum = xs => xs.reduce((a,b) => a+b, 0)
const zeros = n => Array(n).fill(0)
const roundEven = x => {
  const floor = Math.floor(x)
  return x-floor===.5 ? floor + (floor&1) : Math.round(x)
}
const {notes:baseNotes, ...manifest} = json('source/manifest.json')
equal([manifest.sampleRate, manifest.channels, manifest.bits], [rate,1,16])
const notes = new Map(baseNotes.map(row => [row.id,row]))
equal(notes.size,baseNotes.length)
equal([...notes.keys()].sort(), [...mix,'fluid-soft'].sort())
if (drumsOnly) for (const id of notes.keys()) {
  if (!id.endsWith('-snare')) notes.delete(id)
}
function addNotes(path, bank, assignments) {
  const {notes:extra, ...settings} = json(path)
  equal(settings,manifest)
  const expected = new Map()
  for (const library of ['fluid','sgm']) {
    for (const [id,value] of Object.entries(assignments)) {
      expected.set(library+'-'+id, bank===128 ? [library,bank,0,value] : [library,bank,value])
    }
  }
  for (const r of extra) {
    const preset = [r.library,r.bank,r.program]
    if (bank===128) preset.push(r.key)
    equal(preset,expected.get(r.id),r.id)
    expected.delete(r.id)
    notes.set(r.id,r)
  }
  equal([...expected.keys()],[])
}
if (!drumsOnly && existsSync(new URL('source/extra.json',dir))) {
  addNotes('source/extra.json',0,{epiano:4, vibes:11, organ:16, nylon:24, violin:40,
                                  cello:42, strings:48, trumpet:56, sax:65, flute:73})
}
const drumCases = new Set()
const drumProfiles = {drum:[1,'drum'], drumLite:[1,'drumLite']}
for (const family of ['drum','drumLite']) {
  for (const hz of rates) drumProfiles[family+hz] = [null,family]
}
if (drumsOnly || existsSync(new URL('source/drums.json',dir))) {
  addNotes('source/drums.json',128,{kick:36, stick:37, clap:39, closedhat:42, openhat:46,
                                   lowtom:45, hightom:50, crash:49, ride:51})
  for (const library of ['fluid','sgm']) {
    const snare=notes.get(library+'-snare')
    equal([snare.library,snare.bank,snare.program,snare.key],[library,128,0,38])
  }
  for (const [id,n] of notes) if (n.bank===128) drumCases.add(id)
  equal(drumCases.size,20)
}
const allDrumProfiles = {...profiles,...drumProfiles}
const counts = { cases:0, profiles:Object.keys(profiles).length,
  drumCases:drumCases.size, drumProfiles:drumCases.size ? Object.keys(drumProfiles).length : 0,
  verifiedPairs:0, primaryWavs:0,
  alternateWavs:0, references:0, denseDedupIdentical:0, liveReplays:0, isolationChecks:0,
  maxIsolationError:0, maxMixError:0, railSamples:0, sameTickFiles:0, oneTickFiles:0 }
const report = {status:'PASS', counts, rate, clock}
if (drumsOnly) report.drums = [...notes.keys()]
else report.window = {startFrame:lo, endFrameExclusive:hi, frames:span, laneOrder:mix,
  fullWriteClocks:96, dataOnlyClocks:84, profiles:{}}

function wav(name, frames, log, core) {
  const b = read(name)
  equal(b.length, 44 + frames*2)
  equal([b.toString('ascii',0,4), b.readUInt32LE(4), b.toString('ascii',8,16), b.readUInt32LE(16),
    b.readUInt16LE(20), b.readUInt16LE(22), b.readUInt32LE(24), b.readUInt32LE(28), b.readUInt16LE(32),
    b.readUInt16LE(34), b.toString('ascii',36,40), b.readUInt32LE(40)],
    ['RIFF',b.length-8,'WAVEfmt ',16,1,1,rate,2*rate,2,16,'data',2*frames])
  const samples = new Int16Array(frames)
  let peak = 0, rails = 0
  for (let i=0; i<frames; i++) {
    const x = samples[i] = b.readInt16LE(44+2*i)
    peak = Math.max(peak,Math.abs(x))
    rails += +(x === -32768 || x === 32767)
  }
  counts.railSamples += rails
  assert.ok(peak > 0 && !rails, name)
  if (log) {
    equal([log.core,log.frames,log.rate,log.chipRate,log.chipVolume,log.peak,log.railSamples],
          [core,frames,rate,49715,1024,peak,0])
    assert.ok(log.renderMs > 0)
    if (core === 'emu2413') counts.primaryWavs++
    else counts.alternateWavs++
  } else counts.references++
  return samples
}

const sources = new Map()
for (const [id,r] of notes) {
  equal(r.file, id+'.wav')
  equal(createHash('sha256').update(read('source/'+r.file)).digest('hex'),r.sha256)
  const samples = wav('source/'+r.file, r.frames)
  equal([r.noteOnFrame,r.noteOffFrame], [Math.round(rate*r.onset),Math.round(rate*(r.onset+r.duration))])
  assert.ok(r.zones.length && r.noteOffFrame < r.frames && !samples.subarray(r.frames-1000).some(Boolean))
  if (drumCases.has(id)) {
    for (const z of r.zones) {
      assert.ok(z.keys[0]<=r.key && r.key<=z.keys[1],id)
      assert.ok(z.velocities[0]<=r.velocity && r.velocity<=z.velocities[1],id)
    }
  }
  sources.set(id,samples)
}

function reference(id, data) {
  const lanes = id === 'nine' ? mix : [id]
  const timing = lanes.map((key,c) => {
    const note = notes.get(key), offset = roundEven(.061*rate*c)
    return {id:key,offset,on:offset+note.noteOnFrame,off:offset+note.noteOffFrame,
      stop:offset+note.frames-1000,prime:prime[c],end:offset+note.frames}
  })
  equal(data.timing,timing)
  equal(data.frames,Math.max(...timing.map(k=>k.end)))
  equal([data.id,data.phase,data.gain,data.referenceScale], [id,[1000,720],gain,lanes.length===9?.5:1])
  const a = new Int32Array(data.frames)
  for (const k of timing) {
    const s = sources.get(k.id)
    for (let i=0; i<s.length; i++) a[k.offset+i] += s[i]
  }
  if (id === 'nine') {
    const saved = wav('source/nine.wav', data.frames)
    for (let i=0; i<a.length; i++) {
      // The listening reference stores half of the sum with ties rounded to even.
      equal(saved[i],roundEven(a[i]/2))
    }
  }
  return a
}

function checkMetrics(a,b,row) {
  let aa=0, bb=0, ee=0, dc=0
  for (let i=0; i<a.length; i++) {
    aa += a[i]*a[i]
    bb += b[i]*b[i]
    ee += (b[i]/gain-a[i])**2
    dc += b[i]
  }
  close(row.snr,10*Math.log10(aa/ee))
  close(row.rmse,Math.sqrt(ee/a.length)/32768)
  close(row.refDb,10*Math.log10(aa/a.length/32768**2))
  close(row.rmsDb,10*Math.log10(bb/a.length/32768**2))
  close(row.dc,dc/a.length/32768)
}

// Count physical register commands, state changes and PCM activity separately.
function windowStats(words, pcm, n) {
  const writes = zeros(9), changes = zeros(9), nonzero = zeros(9)
  const codes = writes.map(()=>new Set()), last = zeros(9)
  const written = new Uint8Array(span), changed = new Uint8Array(span), active = new Uint8Array(span)
  let addressChanges=0, prev=-1
  for (let i=4; i<words.length; i+=2) {
    const t=words[i], r=words[i+1]>>8, c=r&15, v=words[i+1]&255
    if (t >= hi) break
    if (t >= lo) {
      assert.ok(r>=48)
      writes[c]++
      written[t-lo]++
      codes[c].add(v)
      addressChanges += +(r!==prev)
      if (last[c]!==v) {
        changes[c]++
        changed[t-lo]++
      }
    }
    prev=r
    if (r>=48) last[c]=v
  }
  for (let c=0; c<9; c++) {
    for (let t=lo; t<hi; t++) if (pcm[c*n+t]) {
      nonzero[c]++
      active[t-lo]++
    }
    assert.ok(codes[c].size>1 && nonzero[c]>0)
  }
  const allNine = arr => arr.filter(x=>x===9).length
  const perSecond = x => +(x*rate/span).toFixed(3)
  const busRatio = clocks => +(clocks*rate/span/clock).toFixed(4)
  return {writes, changes, distinctCodes:codes.map(s=>s.size), nonzero,
    allNineWrittenTicks:allNine(written), allNineChangedTicks:allNine(changed),
    allNineNonzeroTicks:allNine(active), peakWritten:Math.max(...written),
    peakChanged:Math.max(...changed), peakNonzero:Math.max(...active),
    writesSec:perSecond(sum(writes)), changesSec:perSecond(sum(changes)),
    fullBusRatio:busRatio(sum(writes)*96), latchBusRatio:busRatio(sum(writes)*84+addressChanges*12)}
}

function checkTimeline(words,stats,timing,row) {
  const m = timing.length, n=stats.frames
  equal([row.writes,row.maxBatch,row.ticks,stats.endWrites],[stats.totalWrites,stats.maxBatch,stats.batches,0])
  equal(stats.writesPerChannel,zeros(9).map((_,c)=>c<m ? row.laneUpdates[c]+8 : 0))
  equal(stats.groupWrites,{frequency:3*m,keyBlock:5*m,instrumentVolume:sum(row.laneUpdates)})
  close(stats.writesPerSecond,row.writesSec)
  const last = zeros(m), lastTime = zeros(m).fill(-1), updates=zeros(m), changes=zeros(m)
  const control=timing.map(()=>[]), rates=timing.map(()=>zeros(3))
  let prev=-1, address=0, one=0, same=0
  for (let i=4; i<words.length; i+=2) {
    const t=words[i], r=words[i+1]>>8, c=r&15, v=words[i+1]&255
    const gap=(i+2<words.length ? words[i+2] : n)-t
    address += +(prev!==r)
    prev=r
    one += +(gap===1)
    same += +(gap===0)
    if (r<48) { control[c].push([t,r-c,v]); continue }
    if(row.sourceRate && t>=4300 && t<timing[c].stop) {
      // Grid time is rounded from the absolute low-rate position. This
      // also checks the non-integer 16,000, 8,000 and 6,000 Hz intervals.
      const k=Math.round((t-4300)*row.gridHz/rate)
      equal(t,4300+Math.round(k*rate/row.gridHz))
    }
    assert.ok(t>lastTime[c])
    lastTime[c]=t
    updates[c]++
    if (last[c]!==v) {
      changes[c]++
      last[c]=v
      const k=timing[c]
      if (t>=k.on && t<k.stop) rates[c][t<k.on+2866 ? 0 : t<k.off ? 1 : 2]++
    }
  }
  equal([one,same,address,updates,changes],[row.oneTickGaps,row.sameTickGaps,row.addressChanges,row.laneUpdates,row.laneChanges])
  equal(updates,row.id==='dense' ? zeros(m).fill(n) : changes)
  counts.sameTickFiles += +(same>0)
  counts.oneTickFiles += +(one>0)
  for (let c=0; c<m; c++) {
    const k=timing[c], t=k.prime, logged=row.laneRates[c]
    const [x,y]=[640*171%512,220*171%512]
    equal(control[c],[[0,32,16],[t,16,x&255],[t,32,30+(x>>8)],[t+7,16,y&255],
      [t+7,32,30+(y>>8)],[t+14,16,0],[t+14,32,16],[k.stop,32,0]])
    close(logged.activeHz,sum(rates[c])*rate/(k.stop-k.on))
    close(logged.attackHz,rates[c][0]*rate/2866)
    close(logged.sustainHz,rates[c][1]*rate/(k.off-k.on-2866))
    close(logged.releaseHz,rates[c][2]*rate/(k.stop-k.off))
  }
}

function compareLive(raw,words,stats,row,samples) {
  counts.liveReplays++
  if (row.live) {
    const result=renderLive(raw)
    for (const [key,v] of Object.entries(result.stats)) {
      if (!key.endsWith('Ms')) equal(v,row.live[key])
    }
    equal(result.stats.maxDiff,0)
    counts.isolationChecks++
    counts.maxIsolationError=Math.max(counts.maxIsolationError,result.stats.maxDiff)
    let max=0, ss=0
    for (let i=0; i<samples.length; i++) {
      let diff=-samples[i]
      for (let c=0; c<9; c++) diff+=result.pcm[c*samples.length+i]
      max=Math.max(max,Math.abs(diff))
      ss+=diff*diff
    }
    equal(max,row.live.mixMaxLsb)
    close(Math.sqrt(ss/samples.length),row.live.mixRmsLsb)
    assert.ok(max<=9)
    counts.maxMixError=Math.max(counts.maxMixError,max)
    return result.pcm
  }
  const chip=new Chip(module, words)
  while (chip.pos<stats.frames) {
    const at=chip.pos, size=Math.min(1024,stats.frames-at)
    chip.render(size)
    for (let i=0; i<size; i++) equal(chip.out[i]*32768,samples[at+i])
  }
}

const cases = [...notes.keys()]
if (!drumsOnly) cases.push('nine')
for (const id of cases.reverse()) {
  const data=json(id+'/results.json')
  const a=reference(id,data)
  const expectedProfiles = drumCases.has(id) ? allDrumProfiles : profiles
  equal(data.results.map(r=>r.id), Object.keys(expectedProfiles))
  for (const row of data.results) {
    const key=row.id, prefix=id+'/'+key
    try {
      equal([row.step,row.penalty],expectedProfiles[key])
      if (Object.hasOwn(drumProfiles,key)) {
        if (row.step===null) equal(row.fullBand,undefined)
        else equal(row.sourceRate,undefined)
      }
      if(row.step===null) {
        const hz=Number(key.match(/\d+$/)[0])
        equal(row.sourceRate,hz)
        equal(row.gridHz,key.startsWith('grid') ? hz : rate)
        close(row.cutoffHz,.41*hz)
        assert.ok(Number.isFinite(row.targetSnr))
      }
      const compressed=read(prefix+'.vgz'), raw=read(prefix+'.vgm')
      equal([raw.length,compressed.length,row.vgzIdentical],[row.vgm,row.vgz,true])
      assert.ok(raw.equals(gunzipSync(compressed)))
      close(row.vgmMBmin,raw.length*60*rate/data.frames/1e6)
      close(row.vgzMBmin,compressed.length*60*rate/data.frames/1e6)
      const {words,stats}=audit(raw)
      equal(stats.frames,data.frames)
      checkTimeline(words,stats,data.timing,row)
      const b=wav(prefix+'.wav',data.frames,row.render,'emu2413')
      checkMetrics(a,b,row)
      const hasLive=id==='nine' || (id==='fluid-piano' && ['dense','dedup','adaptive','p10','p6'].includes(key))
      equal(!!row.live,hasLive)
      const pcm=compareLive(raw,words,stats,row,b)
      if (id==='nine') report.window.profiles[key]=windowStats(words,pcm,data.frames)
      const alt=['nine','fluid-piano'].includes(id) && ['dense','adaptive','p10','hz11025'].includes(key)
      equal(Object.keys(row.alternate||{}).sort(),alt ? ['mame','nuked'] : [])
      for (const [core,log] of Object.entries(row.alternate||{})) {
        checkMetrics(a,wav(prefix+'-'+core+'.wav',data.frames,log,core),log)
      }
      counts.verifiedPairs++
    } catch (e) { console.error('Failed',prefix); throw e }
  }
  assert.ok(read(id+'/dense.wav').equals(read(id+'/dedup.wav')))
  counts.denseDedupIdentical++
  counts.cases++
  console.log('Verified',id)
}
equal(counts.cases,notes.size+(drumsOnly ? 0 : 1))
equal(counts.verifiedPairs,counts.cases*counts.profiles+counts.drumCases*counts.drumProfiles)
if (!drumsOnly) {
  equal(report.window.profiles.dense.allNineWrittenTicks,span)
  equal(report.window.profiles.dense.changes,report.window.profiles.dedup.changes)
}
const output = drumsOnly ? 'verification-drums.json' : 'verification.json'
writeFileSync(new URL(output,dir),JSON.stringify(report)+'\n')
console.log(counts,drumsOnly ? report.drums : report.window.profiles.dense)
