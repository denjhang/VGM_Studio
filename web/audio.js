import {startOpll} from './opll.js'
import {liveTarget,supported} from './live.js'

let ctx,master,preview,short,held,serial=0
function audio(){
  if(!ctx){
    ctx=new AudioContext({sampleRate:44100})
    master=ctx.createGain()
    master.connect(ctx.destination)
    volume()
  }
  if(ctx.state==='suspended')ctx.resume()
  return ctx
}
export function volume(){
  const level=+document.querySelector('#vol').value/100
  if(master)master.gain.setTargetAtTime(level,ctx.currentTime,0.012)
  if(short)short.volume=level
}
async function ready(ac,timeout=350){
  if(ac.state==='running')return true
  let timer
  try{
    await Promise.race([ac.resume().catch(()=>{}),new Promise(r=>{timer=setTimeout(r,timeout)})])
  }finally{clearTimeout(timer)}
  return ac.state==='running'
}
function media(data){
  return new Audio(URL.createObjectURL(new Blob([data],{type:'audio/wav'})))
}
function release(el){
  el.onended=null;el.pause();URL.revokeObjectURL(el.src)
}
export async function listen(data){
  silence()
  const token=serial
  const ac=audio()
  if(!await ready(ac)){
    if(token!==serial)return
    short=media(data);volume()
    short.onended=()=>{release(short);short=null}
    return short.play()
  }
  const buf=await ac.decodeAudioData(data)
  if(token!==serial)return
  preview=ac.createBufferSource()
  preview.buffer=buf
  preview.connect(master)
  preview.start()
}
export function silence(){
  serial++
  held?.stop()
  held=null
  if(preview){preview.stop();preview=null}
  if(short){release(short);short=null}
}

// Take audio focus during the gesture. A late native render must never
// interrupt a newer key, a new transport session, or a closed editor.
export function pressVoice(voice,midi,hz,render,fail,local=true){
  silence()
  const ac=audio(),token=serial
  if(local)held=startOpll(ac,master,voice,midi,hz)
  if(held){
    const key=held
    return cancel=>cancel?key.stop():key.release()
  }
  const controller=new AbortController()
  render(controller.signal).then(data=>{
    if(token!==serial||controller.signal.aborted)return
    return listen(data)
  }).catch(err=>{if(!controller.signal.aborted)fail(err)})
  return cancel=>{
    if(cancel)controller.abort()
  }
}

function decodeLane(lane,pos,data){
  const left=lane.getChannelData(0),right=lane.getChannelData(1)
  for(let i=0;i<data.length/2;i++){
    left[pos+i]=data[2*i]/32768
    right[pos+i]=data[2*i+1]/32768
  }
}

// A fetch chunk may end in the middle of a frame, or span several lanes.
async function readBank(url,signal,decoder,count,progress){
  const response=await fetch(url,{signal})
  if(!response.ok)throw Error((await response.json()).error)
  const reader=response.body.getReader()
  let pending=new Uint8Array()
  async function read(size){
    const bytes=new Uint8Array(size)
    for(let pos=0;pos<size;){
      if(!pending.length){
        const {value,done}=await reader.read()
        if(done)throw Error('Audio stream ended early')
        pending=value
      }
      const n=Math.min(size-pos,pending.length)
      bytes.set(pending.subarray(0,n),pos)
      pending=pending.subarray(n);pos+=n
    }
    return bytes.buffer
  }
  const word=async()=>new DataView(await read(4)).getUint32(0,true)
  const total=await word()
  if(!total)throw Error('Empty audio stream')
  const lanes=Array.from({length:count},()=>decoder.createBuffer(2,total,44100))
  progress(lanes,0)
  for(let pos=0;pos<total;){
    const size=await word()
    if(!size||pos+size>total)throw Error('Invalid audio packet')
    for(const lane of lanes){
      decodeLane(lane,pos,new Int16Array(await read(size*4)))
    }
    signal.throwIfAborted()
    pos+=size
    progress(lanes,pos)
  }
  reader.releaseLock()
}

// The normal stream continues in the background. A cached seek window can
// start playback before the sequential transfer reaches a later phrase.
async function readWindow(url,signal,lanes,at){
  const response=await fetch(url+'&at='+at,{signal})
  if(response.status!==200)return
  const body=await response.arrayBuffer()
  const [total,size]=new Uint32Array(body,0,2)
  if(total!==lanes[0].length||!size||at+size>total||body.byteLength!==8+size*4*lanes.length)return
  signal.throwIfAborted()
  lanes.forEach((lane,i)=>decodeLane(lane,at,new Int16Array(body,8+i*size*4,size*2)))
  return {at,end:at+size}
}

// Clock and seek position are in the common unscaled project timeline (samples).
export class Transport{
  constructor(change,fail){
    this.change=change
    this.fail=fail
    this.reset()
  }
  reset(){
    this.pause()
    this.switching=null
    this.offset=0
    this.mode='target'
    this.loop=true
    this.range=null
    this.mask=0
    this.abort?.abort()
    this.source?.controller.abort()
    this.source=null
    this.cache=null
  }
  get position(){
    if(!this.src)return this.offset
    let p=this.offset+Math.max(0,ctx.currentTime-this.when)*44100*this.speed
    if(this.loop&&this.b>this.a&&p>=this.b)p=this.a+(p-this.a)%(this.b-this.a)
    return Math.min(this.total,Math.round(p))
  }
  pause(){
    if(this.switching)this.switching.play=false
    this.seek?.abort()
    this.epoch=(this.epoch||0)+1
    this.offset=this.position||0
    for(const bank of this.banks||[])this.dispose(bank)
    this.banks=new Set()
    this.tracks=this.active=null
    this.src=null
    this.busy=false
    this.change?.()
  }
  dispose(bank){
    if(!this.banks.delete(bank))return
    if(bank.live){
      bank.live.port.onmessage=bank.live.onprocessorerror=null
      bank.live.port.postMessage('close')
      bank.live.disconnect()
      bank.live.port.close()
    }
    for(const {sources,gain} of bank.nodes){
      for(const src of sources){src.onended=null;src.stop();src.disconnect()}
      gain.disconnect()
    }
    bank.bus.disconnect()
  }
  setMask(mask){
    const changed=this.mask^mask
    this.mask=mask
    const now=ctx?.currentTime
    for(const bank of this.banks)bank.nodes.forEach(({gain},i)=>{
      if(changed&(1<<i))gain.gain.setTargetAtTime(mask&(1<<i)?0:1,now,.004)
    })
  }
  setMode(mode){
    if(this.mode===mode)return
    this.mode=mode
    if(this.src){
      const now=ctx.currentTime
      if(this.ratio===1){
        // Both banks share a clock. Switching changes only their gain.
        for(const bank of this.banks)bank.bus.gain.setTargetAtTime(+(bank.mode===mode),now,.004)
      }else{
        // At different tempos, align the incoming bank at the current project sample.
        const old=this.active
        this.offset=this.position
        old.bus.gain.setTargetAtTime(0,now,.004)
        old.fading=true
        for(const {sources} of old.nodes)for(const src of sources)src.stop(now+.04)
        setTimeout(()=>this.dispose(old),80)
        this.startBanks(now,true)
      }
    }
    this.change()
  }
  set(props){
    if(this.switching){
      if(this.src){
        const play=this.switching.play
        this.pause()
        this.switching.play=play
      }
      Object.assign(this,props)
      this.change()
      return
    }
    const active=this.src||this.busy
    this.pause()
    Object.assign(this,props)
    if(active)this.play()
    else this.change()
  }
  get requested(){return !!(this.src||this.busy||this.switching?.play)}
  unlock(){audio()}
  beginSwitch(){
    const play=this.requested
    // An independent worklet can finish the old version while the next
    // snapshot loads. Keep the source and its clock for the handoff.
    if(!this.src||!this.cache?.live||!this.banks.size)this.pause()
    this.switching={play}
    this.change()
    return this.switching
  }
  async finishSwitch(pending,loaded){
    if(this.switching!==pending)return
    if(loaded&&pending.play&&this.src&&this.ratio===1){
      const cache=this.prepare()
      try{
        // The playhead keeps moving on a cold seek. Wait for the index to
        // catch up before committing the handoff, including the fade lead-in.
        do{
          await cache.wait(Math.min(this.total-1,this.position+2205),this.seek.signal)
          if(this.switching!==pending)return
        }while(pending.play&&this.src&&cache.live&&!cache.live.ready(Math.min(this.total-1,this.position+2205)))
        if(pending.play&&this.src&&cache.live&&cache.live.ready(this.position)){
          const old=Array.from(this.banks).find(b=>b.mode==='target'&&!b.fading)
          const when=ctx.currentTime+.05
          const at=Math.round(this.position+(when-ctx.currentTime)*44100)
          if(old&&at<(this.loop?this.b:this.total)){
            const next=this.liveBank(when,at,true)
            old.fading=true
            for(const bank of this.banks)if(bank!==next)bank.bus.gain.setTargetAtTime(0,when,.004)
            setTimeout(()=>this.dispose(old),80)
            this.src=next.live;this.active=next
            this.switching=null
            this.change()
            return
          }
        }
      }catch(e){
        if(this.switching!==pending)return
        if(e.name!=='AbortError')this.fail(e)
      }
    }
    this.switching=null
    if(loaded&&pending.play)return this.play()
    this.change()
  }
  toggle(){
    if(this.switching){
      if(this.src)return this.pause()
      this.switching.play=!this.switching.play
      if(this.switching.play)audio()
      this.change()
    }else if(this.requested)this.pause()
    else return this.play()
  }
  prepare(){
    const key=this.url('target')
    if(this.cache?.key===key)return this.cache
    this.abort?.abort()
    this.abort=new AbortController()
    const signal=this.abort.signal
    const decoder=ctx||new OfflineAudioContext(2,1,44100)
    const cache=this.cache={key,tracks:{},until:{},windows:{},ratio:this.ratio}
    const urls={source:this.url('source'),target:key}
    const wake=()=>{
      cache.notify?.()
      cache.next=new Promise(resolve=>cache.notify=resolve)
    }
    wake()
    signal.addEventListener('abort',wake,{once:true})
    cache.available=(mode,pos)=>{
      const w=cache.windows[mode],end=cache.until[mode]||0
      if(!w||pos<w.at||pos>=w.end)return end
      if(this.loop&&w.end>=this.b/(mode==='target'?cache.ratio:1))return end
      return Math.max(end,w.end)
    }
    cache.wait=async (position,seek)=>{
      const attempted=new Set()
      waitAgain: while(true){
        if(cache.error)throw cache.error
        signal.throwIfAborted()
        seek?.throwIfAborted()
        let ready=true
        for(const mode of ['source','target']){
          if(mode==='target'&&cache.live){
            if(!cache.installed){
              try{await cache.live.install(ctx);cache.installed=true}
              catch{cache.native()}
              continue waitAgain
            }
            if(!cache.live.ready(position))ready=false
            continue
          }
          const pos=Math.round(position/(mode==='target'?cache.ratio:1))
          const lanes=cache.tracks[mode],end=cache.available(mode,pos)
          if(end>0&&(end===lanes[0].length||end>=pos+22050))continue
          ready=false
          if(seek&&lanes&&pos>=(cache.until[mode]||0)+3*44100&&!attempted.has(mode)){
            attempted.add(mode)
            readWindow(urls[mode],seek,lanes,pos).then(w=>{
              if(!w||seek.aborted||signal.aborted)return
              // Native looping needs the complete prefix up to loopEnd.
              cache.windows[mode]=w
              wake()
            }).catch(()=>{}) // Cache miss or older server: use the sequential stream.
          }
        }
        if(ready)return cache.tracks
        await cache.next
      }
    }
    cache.update=(mode,lanes,until)=>{
      if(signal.aborted)return
      cache.tracks[mode]=lanes;cache.until[mode]=until
      wake()
      for(const bank of this.banks)if(bank.mode===mode&&!bank.fading)this.schedule(bank)
    }
    cache.fail=error=>{
      if(signal.aborted)return
      cache.error=error
      this.abort.abort()
      if(this.cache===cache){
        this.cache=null
        if(this.src){this.pause();this.fail(error)}
      }
    }
    // Source audio belongs to the song, including while a render is in flight.
    // A new comparison must only replace the target bank.
    const sourceKey=this.sourceKey??urls.source
    if(this.source?.key!==sourceKey){
      this.source?.controller.abort()
      const source=this.source={key:sourceKey,controller:new AbortController()}
      readBank(urls.source,source.controller.signal,decoder,8,(lanes,until)=>{
        if(this.source!==source)return
        source.lanes=lanes;source.until=until
        this.cache?.update('source',lanes,until)
      }).catch(error=>{
        if(this.source!==source)return
        this.source=null
        this.cache?.fail(error)
      })
    }else if(this.source.lanes)cache.update('source',this.source.lanes,this.source.until)
    cache.native=()=>{
      if(signal.aborted||cache.nativeStarted)return
      cache.nativeStarted=true
      cache.live=null
      this.onPreview?.(false)
      readBank(key,signal,decoder,9,(lanes,until)=>cache.update('target',lanes,until)).catch(cache.fail)
      wake()
    }
    const url=this.ratio===1&&supported()&&this.liveUrl?.()
    if(url){
      liveTarget(url,signal,this.total,wake,cache.native,this.neighborUrl?.()).then(live=>{
        if(signal.aborted||cache.nativeStarted)return
        cache.live=live
        this.onPreview?.(true)
        wake()
      }).catch(cache.native)
    }else cache.native()
    return cache
  }
  bounds(){
    this.speed=this.mode==='target'?this.ratio:1
    const start=this.loopPoint>0&&this.loopPoint<this.total?this.loopPoint:0
    ;[this.a,this.b]=this.range||[start,this.total]
    if(this.loop&&this.b>this.a&&(this.offset>=this.b||(this.range&&this.offset<this.a)))this.offset=this.a
    if(this.offset>=this.total)this.offset=0
  }
  ended(){
    this.pause();this.offset=0;this.change()
  }
  liveBank(when,from,fade){
    const loop=this.loop&&this.b>this.a
    let live
    try{
      live=this.cache.live.node(ctx,when,from,loop?this.a:null,loop?this.b:this.total)
    }catch(error){
      // Some WebViews expose AudioWorklet but reject WASM module transfer.
      this.cache.native()
      throw error
    }
    const bus=ctx.createGain(),bank={mode:'target',bus,nodes:[],live,complete:true}
    bus.connect(master)
    bus.gain.value=fade?0:+(this.mode==='target')
    if(fade)bus.gain.setTargetAtTime(1,when,.004)
    for(let i=0;i<9;i++){
      const gain=ctx.createGain()
      gain.gain.value=this.mask&(1<<i)?0:1
      live.connect(gain,i)
      gain.connect(bus)
      bank.nodes.push({gain,sources:new Set()})
    }
    this.banks.add(bank)
    live.port.onmessage=()=>{
      if(this.banks.has(bank)&&!bank.fading&&this.mode==='target')this.ended()
    }
    live.onprocessorerror=()=>{
      if(!this.banks.has(bank)||bank.fading)return
      this.cache.native()
      this.play()
    }
    return bank
  }
  startBanks(when,fade=false){
    this.bounds()
    this.when=when
    for(const mode of this.ratio===1?['source','target']:[this.mode]){
      if(mode==='target'&&this.cache.live){
        const bank=this.liveBank(when,this.offset,fade)
        if(this.mode===mode){this.active=bank;this.src=bank.live}
        continue
      }
      const bus=ctx.createGain(),bank={mode,bus,nodes:[],when,from:Math.round(this.offset/this.speed),speed:this.speed}
      this.banks.add(bank)
      bus.connect(master)
      bus.gain.value=fade?0:+(mode===this.mode)
      if(fade)bus.gain.setTargetAtTime(1,when,.004)
      for(const i of this.tracks[mode].keys()){
        const gain=ctx.createGain()
        gain.gain.value=this.mask&(1<<i)?0:1
        gain.connect(bus)
        bank.nodes.push({gain,sources:new Set()})
      }
      this.schedule(bank)
      if(mode===this.mode){this.active=bank;this.src=bank.nodes[0].src}
    }
  }
  schedule(bank){
    if(bank.complete)return
    const {mode,from,when,speed}=bank, end=this.cache.available(mode,from)
    if(end<=from)return
    const looping=this.loop&&this.b>this.a
    const final=end===this.tracks[mode][0].length||looping&&end>=this.b/speed
    for(const [i,buffer] of this.tracks[mode].entries()){
      const node=bank.nodes[i],src=ctx.createBufferSource()
      // Web Audio snapshots data at start(). While rendering, schedule only
      // finished slices. The last node uses the full buffer for native loops.
      if(final&&end===buffer.length)src.buffer=buffer
      else{
        const begin=final?0:from
        const chunk=ctx.createBuffer(2,end-begin,44100)
        for(let ch=0;ch<2;ch++)chunk.copyToChannel(buffer.getChannelData(ch).subarray(begin,end),ch)
        src.buffer=chunk
      }
      src.loop=final&&looping
      if(src.loop){src.loopStart=this.a/(44100*speed);src.loopEnd=Math.min(src.buffer.duration,this.b/(44100*speed))}
      node.sources.add(src)
      node.src=src
      src.connect(node.gain)
      src.onended=()=>{
        node.sources.delete(src);src.disconnect()
        if(!i&&bank.fading&&!node.sources.size)this.dispose(bank)
        if(final&&!i&&!bank.fading&&this.banks.has(bank)&&this.mode===mode)this.ended()
      }
      src.start(when,final?from/44100:0)
    }
    bank.complete=final
    bank.when=when+(end-from)/44100
    bank.from=end
  }
  async play(){
    this.pause()
    const ac=audio(), token=this.epoch
    this.busy=true
    this.change()
    try{
      this.bounds()
      this.seek=new AbortController()
      const [enabled,tracks]=await Promise.all([ready(ac,2500),this.prepare().wait(this.offset,this.seek.signal)])
      if(token!==this.epoch)return
      if(!enabled&&ac.state!=='running')throw new DOMException('Click Play to enable audio.', 'NotAllowedError')
      this.tracks=tracks
      const live=this.cache.live
      try{
        this.startBanks(ac.currentTime+(live ? .05 : .025))
      }catch(error){
        if(!live||!this.cache.nativeStarted)throw error
        return this.play()
      }
    }catch(e){if(token===this.epoch){this.pause();this.fail(e)}}
    finally{if(token===this.epoch){this.busy=false;this.change()}}
  }
}
