// Independent playback audit. Run "node clean_check.mjs zh-fit-60 zh-fit-120"
// or omit arguments to check every VGM in audio/. For scratch exports,
// "node clean_check.mjs --dir .temp/rates". No encoder imports.
import {readFileSync, readdirSync} from 'node:fs'
import {join} from 'node:path'
import {fileURLToPath} from 'node:url'
import {gunzipSync} from 'node:zlib'
import {createHash} from 'node:crypto'
import assert from 'node:assert/strict'

const read = path => readFileSync(new URL(path, import.meta.url))
const binary = read('../../web/live_opll.wasm')
const sha = createHash('sha256').update(binary).digest('hex')
const pinned = 'bbe8eec031353d6b3a7716e5e2e97b1aa013a79b50745fa97dc4bc85d45d7541'
const clock = 3579545, rate = 44100
const args = process.argv.slice(2)
const audio = args[0]==='--dir' ? args.splice(0,2)[1] : fileURLToPath(new URL('./audio/',import.meta.url))
const names = args.length ? args : readdirSync(audio).filter(n=>n.endsWith('.vgm')).map(n=>n.slice(0,-4))
const stats = {core_sha256:sha, pairs:0, ticks:0, writes:0, samples:0, max_lanes:0,
               max_writes_per_tick:0, files_by_hz:{60:0,120:0}}

function evenRound(x) {
  // Match the PCM exporter's nearest-integer convention at exact half steps.
  const lo = Math.floor(x)
  return x-lo === .5 ? lo+(lo&1) : Math.round(x)
}

function verify(name, module) {
  assert.match(name, /^[a-zA-Z0-9_-]+$/)
  const file = ext => readFileSync(join(audio,name+'.'+ext))
  const data = file('vgm')
  assert(data.equals(gunzipSync(file('vgz'))), 'Compressed and plain streams differ')
  const hz = data.readUInt32LE(0x24), length = data.readUInt32LE(0x18)
  assert(hz>=45 && hz<=400 && length>0, 'Bad interrupt rate or sample count')
  // Accept exactly a minimal single-OPLL header. All unspecified fields
  // including loop, extra chips, metadata and gain must be zero.
  const header = Buffer.alloc(256)
  header.write('Vgm ')
  header.writeUInt32LE(data.length-4, 4)
  header.writeUInt32LE(0x171, 8)
  header.writeUInt32LE(clock, 0x10)
  header.writeUInt32LE(length, 0x18)
  header.writeUInt32LE(hz, 0x24)
  header.writeUInt32LE(256-0x34, 0x34)
  assert(header.equals(data.subarray(0,256)), 'Unexpected VGM header')

  const wav = file('wav')
  assert.equal(wav.length, 44+2*length, 'WAV length mismatch')
  const fmt = Buffer.from('524946460000000057415645666d7420100000000100010044ac000088580100020010006461746100000000','hex')
  fmt.writeUInt32LE(wav.length-8, 4)
  fmt.writeUInt32LE(wav.length-44, 40)
  assert(fmt.equals(wav.subarray(0,44)), 'Expected 44.1 kHz mono PCM16')

  // Create a new chip and render forward once. Only read the documented
  // output buffer. The chip receives no data beyond the serialized writes.
  const {init, write, render, output, memory} = new WebAssembly.Instance(module,{env:Math}).exports
  init(clock,1024)
  const out = new Float32Array(memory.buffer, output(), 9*1024)
  const mix = new Float64Array(length)
  const used = new Set(), keyed = new Set(), programmed = new Set()
  let pos=256, tick=0, at=0, peak=0
  while (data[pos]!==0x66) {
    assert.equal(at, Math.floor(tick*rate/hz), 'Off-grid interrupt')
    const registers = new Set()
    while (data[pos]===0x51) {
      const r=data[pos+1], v=data[pos+2], lane=r&15
      assert([1,2,3].includes(r>>4) && lane<3 && !registers.has(r), 'Forbidden or repeated register')
      used.add(lane)
      registers.add(r)
      if ((r>>4)===3) {
        assert(v>=16, 'Selected user instrument')
        programmed.add(lane)
      } else if ((r>>4)===2) {
        assert(v<32, 'Unexpected control bits')
        if (v&16) {
          assert(programmed.has(lane), 'Key-on without ROM instrument')
          keyed.add(lane)
        }
      }
      write((r<<8)|v)
      pos+=3
    }
    assert.equal(data[pos],0x61,'Illegal command or missing wait')
    const n=data.readUInt16LE(pos+1)
    assert.equal(at+n,Math.floor((tick+1)*rate/hz),'Wrong wait duration')
    assert(at+n<=length, 'Wait past end of file')
    render(0,n)
    for(let j=0;j<n;j++) {
      let y=0
      for(let c=0;c<9;c++) y+=out[c*1024+j]
      mix[at+j]=y
      peak=Math.max(peak,Math.abs(y))
    }
    stats.writes+=registers.size
    stats.max_writes_per_tick=Math.max(stats.max_writes_per_tick,registers.size)
    at+=n
    pos+=3
    tick++
  }
  assert.equal(pos+1,data.length,'Trailing commands')
  assert.equal(at,length,'Total wait mismatch')
  assert(keyed.size>0 && keyed.size===used.size,'Invalid channel allocation')
  assert(Number.isFinite(peak),'Invalid samples')
  const gain=32767*(peak ? .9/peak : 1)
  for(let i=0;i<length;i++) {
    if(evenRound(mix[i]*gain)!==wav.readInt16LE(44+2*i)) throw Error('PCM mismatch at sample '+i)
  }
  stats.pairs++
  stats.files_by_hz[hz]=(stats.files_by_hz[hz]??0)+1
  stats.max_lanes=Math.max(stats.max_lanes,used.size)
  stats.ticks+=tick
  stats.samples+=length
}

let current
try {
  assert.equal(sha,pinned,'Studio core differs from baseline')
  assert.equal(sha,JSON.parse(read('./results.json')).core_sha256,'Manifest core mismatch')
  assert(names.length,'No files')
  const module = new WebAssembly.Module(binary)
  for (current of names) verify(current,module)
  console.log(JSON.stringify({...stats,pcm_mismatches:0,ok:true}))
} catch (error) {
  console.log(JSON.stringify({ok:false, file:current, error:error.message}))
  process.exitCode=1
}
