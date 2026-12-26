let ctx,master,preview,short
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
  const ac=audio()
  if(!await ready(ac)){
    short=media(data);volume()
    short.onended=()=>{release(short);short=null}
    return short.play()
  }
  const buf=await ac.decodeAudioData(data)
  preview=ac.createBufferSource()
  preview.buffer=buf
  preview.connect(master)
  preview.start()
}
export function silence(){if(preview)preview.stop();if(short){release(short);short=null}}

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
    if(this.src.loop&&p>=this.b)p=this.a+(p-this.a)%(this.b-this.a)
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
    for(const {src,gain} of bank.nodes){
      src.onended=null;src.stop();src.disconnect();gain.disconnect()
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
        old.nodes[0].src.onended=()=>this.dispose(old)
        for(const {src} of old.nodes)src.stop(now+.04)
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
    const key=this.url('target',0)
    if(this.cache?.key===key)return this.cache.promise
    this.abort?.abort()
    this.abort=new AbortController()
    const promise=this.stems(this.abort.signal)
    this.cache={key,promise}
    promise.catch(()=>{if(this.cache?.promise===promise)this.cache=null})
    return promise
  }
  async stems(signal){
    // Decode both chips before scheduling. No network or decode work in the mixer.
    const decoder=ctx||new OfflineAudioContext(2,1,44100)
    const tracks={source:new Array(8),target:new Array(9)}
    const queue=[]
    for(const [mode,list] of Object.entries(tracks)){
      for(let i=0;i<list.length;i++)queue.push([list,i,this.url(mode,511^(1<<i))])
    }
    const worker=async()=>{
      while(queue.length&&!signal.aborted){
        const [list,i,url]=queue.shift(),r=await fetch(url,{signal})
        if(!r.ok)throw Error((await r.json()).error)
        const data=await r.arrayBuffer()
        if(signal.aborted)return
        list[i]=await decoder.decodeAudioData(data)
      }
    }
    await Promise.all(Array.from({length:4},worker))
    signal.throwIfAborted()
    return tracks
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
    const rate=44100*this.speed
    for(const mode of this.ratio===1?['source','target']:[this.mode]){
      const bus=ctx.createGain(),bank={mode,bus,nodes:[]}
      this.banks.add(bank)
      bus.connect(master)
      bus.gain.value=fade?0:+(mode===this.mode)
      if(fade)bus.gain.setTargetAtTime(1,when,.004)
      for(const [i,buffer] of this.tracks[mode].entries()){
        const src=ctx.createBufferSource(), gain=ctx.createGain()
        src.buffer=buffer
        src.loop=this.loop&&this.b>this.a
        if(src.loop){src.loopStart=this.a/rate;src.loopEnd=Math.min(buffer.duration,this.b/rate)}
        gain.gain.value=this.mask&(1<<i)?0:1
        src.connect(gain);gain.connect(bus)
        bank.nodes.push({src,gain})
        src.start(when,this.offset/rate)
      }
      const leader=bank.nodes[0].src
      if(mode===this.mode){this.active=bank;this.src=leader}
      leader.onended=()=>{
        if(this.banks.has(bank)&&this.mode===mode)this.ended()
      }
    }
  }
  async play(){
    this.pause()
    const ac=audio(), token=this.epoch
    this.busy=true
    this.change()
    try{
      if(!await ready(ac))throw new DOMException('Click Play to enable audio.', 'NotAllowedError')
      if(token!==this.epoch)return
      const tracks=await this.prepare()
      if(token!==this.epoch)return
      this.tracks=tracks
      this.startBanks(ac.currentTime+.025)
    }catch(e){if(token===this.epoch){this.pause();this.fail(e)}}
    finally{if(token===this.epoch){this.busy=false;this.change()}}
  }
}
