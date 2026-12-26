let ctx,master,preview,fallback,short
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
  if(fallback)fallback.volume=level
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
    this.cache=new Map()
    this.reset()
  }
  reset(){
    this.pause()
    this.offset=0
    this.mode='target'
    this.loop=false
    this.range=null
    this.mask=0
    this.cache.clear()
  }
  get position(){
    if(!this.src)return this.offset
    if(this.src===fallback){
      const p=Math.round(fallback.currentTime*44100*this.speed)
      if(this.loop&&this.b>this.a&&p>=this.b){
        fallback.currentTime=this.a/(44100*this.speed)
        return this.a
      }
      return p
    }
    let p=this.offset+(ctx.currentTime-this.when)*44100*this.speed
    if(this.src.loop&&p>=this.b)p=this.a+(p-this.a)%(this.b-this.a)
    return Math.max(0,Math.min(this.total,Math.round(p)))
  }
  pause(){
    this.epoch=(this.epoch||0)+1
    this.offset=this.position||0
    if(this.src){
      this.src.onended=null
      if(this.src===fallback){release(fallback);fallback=null}
      else this.src.stop()
      this.src=null
    }
    this.busy=false
    this.change?.()
  }
  set(props){
    const active=this.src||this.busy
    this.pause()
    Object.assign(this,props)
    if(active)this.play()
    else this.change()
  }
  toggle(){this.src||this.busy?this.pause():this.play()}
  async play(){
    this.pause()
    const ac=audio(), token=this.epoch
    this.busy=true
    this.change()
    try{
      const url=this.url(this.mode,this.mask)
      let entry=this.cache.get(url)
      if(!entry){
        const r=await fetch(url)
        if(!r.ok)throw Error((await r.json()).error)
        entry={data:await r.arrayBuffer()}
        if(this.epoch!==token)return
        this.cache.set(url,entry)
        if(this.cache.size>3)this.cache.delete(this.cache.keys().next().value)
      }
      if(this.epoch!==token)return
      const native=await ready(ac)
      if(native&&!entry.buffer)entry.buffer=await ac.decodeAudioData(entry.data.slice(0))
      if(token!==this.epoch)return
      this.speed=this.mode==='target'?this.ratio:1
      if(!native){
        const el=media(entry.data)
        this.src=fallback=el
        volume()
        ;[this.a,this.b]=this.range||[Math.max(0,this.loopPoint),this.total]
        if(this.loop&&(this.offset>=this.b||(this.range&&this.offset<this.a)))this.offset=this.a
        el.currentTime=this.offset/(44100*this.speed)
        el.onended=()=>{
          if(this.loop){el.currentTime=this.a/(44100*this.speed);el.play().catch(this.fail)}
          else{this.pause();this.offset=0}
        }
        await el.play()
        return
      }
      const buf=entry.buffer
      const src=ac.createBufferSource()
      this.src=src
      const len=Math.min(this.total,Math.round(buf.duration*44100*this.speed))
      ;[this.a,this.b]=this.range||[Math.max(0,this.loopPoint),len]
      this.b=Math.min(len,this.b)
      src.loop=this.loop&&this.b>this.a
      if(src.loop){
        src.loopStart=this.a/(44100*this.speed)
        src.loopEnd=this.b/(44100*this.speed)
        if(this.offset>=this.b||(this.range&&this.offset<this.a))this.offset=this.a
      }
      if(this.offset>=len)this.offset=0
      src.buffer=buf
      src.connect(master)
      src.onended=()=>{if(src===this.src){this.src=null;this.offset=0;this.change()}}
      this.when=ac.currentTime
      src.start(0,this.offset/(44100*this.speed))
    }catch(e){if(token===this.epoch){this.pause();this.fail(e)}}
    finally{if(token===this.epoch){this.busy=false;this.change()}}
  }
}
