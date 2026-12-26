import {startOpll} from './opll.js'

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
async function ready(ac){
  if(ac.state==='running')return true
  await Promise.race([ac.resume().catch(()=>{}),new Promise(r=>setTimeout(r,350))])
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
  for(let pos=0;pos<total;){
    const size=await word()
    if(!size||pos+size>total)throw Error('Invalid audio packet')
    for(const lane of lanes){
      const data=new Int16Array(await read(size*4))
      const left=lane.getChannelData(0),right=lane.getChannelData(1)
      for(let i=0;i<size;i++){
        left[pos+i]=data[2*i]/32768
        right[pos+i]=data[2*i+1]/32768
      }
    }
    signal.throwIfAborted()
    pos+=size
    progress(lanes,pos)
  }
  reader.releaseLock()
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
    this.offset=0
    this.mode='target'
    this.loop=false
    this.range=null
    this.mask=0
    this.abort?.abort()
    this.cache=null
  }
  get position(){
    if(!this.src)return this.offset
    let p=this.offset+Math.max(0,ctx.currentTime-this.when)*44100*this.speed
    if(this.loop&&this.b>this.a&&p>=this.b)p=this.a+(p-this.a)%(this.b-this.a)
    return Math.min(this.total,Math.round(p))
  }
  pause(){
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
    const active=this.src||this.busy
    this.pause()
    Object.assign(this,props)
    if(active)this.play()
    else this.change()
  }
  toggle(){this.src||this.busy?this.pause():this.play()}
  prepare(){
    const key=this.url('target')
    if(this.cache?.key===key)return this.cache
    this.abort?.abort()
    this.abort=new AbortController()
    const signal=this.abort.signal
    const decoder=ctx||new OfflineAudioContext(2,1,44100)
    const cache=this.cache={key,tracks:{},until:{},ratio:this.ratio}
    const wake=()=>{
      cache.notify?.()
      cache.next=new Promise(resolve=>cache.notify=resolve)
    }
    wake()
    signal.addEventListener('abort',wake,{once:true})
    cache.wait=async position=>{
      while(true){
        if(cache.error)throw cache.error
        signal.throwIfAborted()
        if(['source','target'].every(mode=>{
          const end=cache.until[mode],length=cache.tracks[mode]?.[0].length
          return end>0&&(end===length||end>=position/(mode==='target'?cache.ratio:1)+22050)
        }))return cache.tracks
        await cache.next
      }
    }
    for(const mode of ['source','target']){
      readBank(this.url(mode),signal,decoder,mode==='source'?8:9,(lanes,until)=>{
        cache.tracks[mode]=lanes;cache.until[mode]=until
        wake()
        for(const bank of this.banks)if(bank.mode===mode&&!bank.fading)this.schedule(bank)
      }).catch(error=>{
        if(signal.aborted)return
        cache.error=error
        this.abort.abort()
        if(this.cache===cache){
          this.cache=null
          if(this.src){this.pause();this.fail(error)}
        }
      })
    }
    return cache
  }
  bounds(){
    this.speed=this.mode==='target'?this.ratio:1
    ;[this.a,this.b]=this.range||[Math.max(0,this.loopPoint),this.total]
    if(this.loop&&this.b>this.a&&(this.offset>=this.b||(this.range&&this.offset<this.a)))this.offset=this.a
    if(this.offset>=this.total)this.offset=0
  }
  ended(){
    this.pause();this.offset=0;this.change()
  }
  startBanks(when,fade=false){
    this.bounds()
    this.when=when
    for(const mode of this.ratio===1?['source','target']:[this.mode]){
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
    const {mode,from,when,speed}=bank, end=this.cache.until[mode]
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
      if(!await ready(ac))throw new DOMException('Click Play to enable audio.', 'NotAllowedError')
      if(token!==this.epoch)return
      this.bounds()
      const tracks=await this.prepare().wait(this.offset)
      if(token!==this.epoch)return
      this.tracks=tracks
      this.startBanks(ac.currentTime+.025)
    }catch(e){if(token===this.epoch){this.pause();this.fail(e)}}
    finally{if(token===this.epoch){this.busy=false;this.change()}}
  }
}
