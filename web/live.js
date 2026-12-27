import {Chip} from './live-core.js'

let worker,compiled,worklet,sequence=0
export function supported(){
  return typeof AudioWorkletNode==='function'&&typeof Worker==='function'&&typeof WebAssembly==='object'
}
export async function liveTarget(url,signal,total,wake,onFailure,neighbor){
  compiled??=WebAssembly.compileStreaming(fetch('/live_opll.wasm')).catch(e=>{compiled=null;throw e})
  const [module,response]=await Promise.all([compiled,fetch(url,{signal})])
  if(response.status!==200)throw Error('Native preview required')
  const words=new Uint32Array(await response.arrayBuffer())
  signal.throwIfAborted()
  const chip=new Chip(module,words)
  if(chip.end!==total)throw Error('Preview timeline mismatch')
  const frames=[],id=++sequence
  worker??=new Worker('/live-worker.js',{type:'module'})
  worker.onmessage=({data})=>{
    if(data.id!==id||signal.aborted)return
    if(data.error)return onFailure(Error(data.error))
    for(const frame of data.frames)frames.push(frame)
    wake()
    if(data.done&&neighbor){
      // Pre-index the nearest comparison only when the current seek index is ready.
      fetch(neighbor,{signal}).then(r=>r.status===200?r.arrayBuffer():null).then(bytes=>{
        if(bytes&&!signal.aborted&&sequence===id)
          worker?.postMessage({module,words:new Uint32Array(bytes),id,prime:true})
      }).catch(()=>{})
    }
  }
  worker.onerror=()=>{
    worker.terminate();worker=null
    if(!signal.aborted)onFailure(Error('Cannot index chip state'))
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
    async install(ac){
      if(!ac?.audioWorklet||ac.sampleRate!==44100)throw Error('Native audio required')
      worklet??=ac.audioWorklet.addModule('/live-worklet.js').catch(e=>{worklet=null;throw e})
      await worklet
    },
    node(ac,when,from,loopStart,end){
      return new AudioWorkletNode(ac,'libvgm-opll',{
        numberOfInputs:0,numberOfOutputs:9,outputChannelCount:Array(9).fill(1),
        processorOptions:{module,words,start:at(from),end,
          loop:loopStart!=null&&loopStart<=from?at(loopStart):null,
          loopStart,startFrame:Math.round(when*44100)}
      })
    }
  }
}
