import {Chip} from './live-core.js'

const engines=new Map(),installations=new WeakMap()
let sequence=0
export function supported(){
  return typeof AudioWorkletNode==='function'&&typeof Worker==='function'&&typeof WebAssembly==='object'
}
function coreFor(mode){
  if(!supported())throw Error('Real-time audio requires WebAssembly, Web Workers and AudioWorklet.')
  const opm=mode==='source',name=opm?'YM2151':'YM2413'
  if(!engines.has(mode))engines.set(mode,{})
  const engine=engines.get(mode)
  engine.compiled??=fetch(opm?'/live_opm.wasm':'/live_opll.wasm').then(async r=>{
    if(!r.ok)throw Error(name+' WASM unavailable (HTTP '+r.status+')')
    const bytes=await r.arrayBuffer()
    return {bytes,module:await WebAssembly.compile(bytes)}
  }).catch(e=>{engine.compiled=null;throw e})
  return engine.compiled
}

export async function liveChip(mode,url,signal,total,wake,onFailure,neighbor){
  const opm=mode==='source',name=opm?'YM2151':'YM2413'
  const [{module,bytes},response]=await Promise.all([coreFor(mode),fetch(url,{signal})])
  const engine=engines.get(mode)
  if(response.status!==200){
    const detail=await response.json().catch(()=>null)
    throw Error(name+' register stream unavailable: '+(detail?.error||'HTTP '+response.status))
  }
  const words=new Uint32Array(await response.arrayBuffer())
  signal.throwIfAborted()
  if(words[0]!== (opm?0x314d504f:0x314c504f))throw Error(name+' register stream mismatch')
  const chip=new Chip(module,words)
  if(chip.end!==total)throw Error(name+' timeline mismatch: '+chip.end+' / '+total)
  const frames=[],id=++sequence
  const worker=engine.worker??=new Worker('/live-worker.js',{type:'module'})
  engine.id=id
  worker.onmessage=({data})=>{
    if(data.id!==id||signal.aborted)return
    if(data.error)return onFailure(Error(data.error))
    for(const frame of data.frames)frames.push(frame)
    wake()
    if(data.done&&neighbor){
      // Pre-index the nearest comparison only when the current seek index is ready.
      fetch(neighbor,{signal}).then(r=>r.status===200?r.arrayBuffer():null).then(bytes=>{
        if(bytes&&!signal.aborted&&engine.id===id)
          worker.postMessage({module,words:new Uint32Array(bytes),id,prime:true})
      }).catch(()=>{})
    }
  }
  worker.onerror=e=>{
    worker.terminate();engine.worker=null
    if(!signal.aborted)onFailure(Error(name+' index failed: '+e.message))
  }
  worker.postMessage({id,module,words})
  const interval=chip.end>180*44100?44100:11025
  function at(pos){
    let i=frames.length-1
    while(i>0&&frames[i].pos>pos)i--
    chip.restore(frames[i])
    while(chip.pos<pos)chip.render(Math.min(44100,pos-chip.pos),true)
    return chip.snapshot()
  }
  return {
    ready(pos){return frames.length&&frames.at(-1).pos+interval>pos},
    install,
    node(ac,when,from,loopStart,end){
      const options={
        numberOfInputs:0,numberOfOutputs:opm?8:9,outputChannelCount:Array(opm?8:9).fill(opm?2:1),
        processorOptions:{module,words,start:at(from),end,
          loop:loopStart!=null&&loopStart<=from?at(loopStart):null,
          loopStart,startFrame:Math.round(when*44100)}
      }
      return createNode(ac,options,bytes)
    }
  }
}

async function install(ac){
  if(!ac?.audioWorklet||ac.sampleRate!==44100)throw Error('AudioWorklet at 44.1 kHz required')
  if(!installations.has(ac))installations.set(ac,ac.audioWorklet.addModule('/live-worklet.js')
    .catch(e=>{installations.delete(ac);throw Error('AudioWorklet load failed: '+e.message)}))
  await installations.get(ac)
}

function createNode(ac,options,bytes){
  try{return new AudioWorkletNode(ac,'libvgm-opll',options)}
  catch(e){
    if(e.name!=='DataCloneError')throw e
    // Some WebViews can transfer bytes but cannot clone WebAssembly.Module.
    options.processorOptions.module=bytes
    return new AudioWorkletNode(ac,'libvgm-opll',options)
  }
}

// One-shot keyboard and proposal previews need no seek index. They must
// never interrupt a song's worker or consume a pre-rendered waveform.
export async function previewNode(ac,data){
  const words=new Uint32Array(data)
  const opm=words[0]===0x314d504f
  const [{module,bytes}]=await Promise.all([coreFor(opm?'source':'target'),install(ac)])
  const chip=new Chip(module,words)
  return createNode(ac,{
    numberOfInputs:0,numberOfOutputs:opm?8:9,outputChannelCount:Array(opm?8:9).fill(opm?2:1),
    processorOptions:{module,words,start:chip.snapshot(),end:chip.end,startFrame:Math.ceil(ac.currentTime*44100)}
  },bytes)
}
