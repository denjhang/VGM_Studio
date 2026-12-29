import {startOpll,patch,fixedPitch} from './opll.js'
import {liveChip,previewNode} from './live.js'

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
// Composer renders are full WAVs. Schedule replacements on the same clock
// so rendering and decoding can finish without interrupting the current loop.
export class CompositionPlayer{
  constructor(loop,onEnd){
    this.ac=audio()
    this.loop=loop
    this.onEnd=onEnd
    this.epoch=0
  }
  get currentTime(){
    if(!this.voice)return 0
    const elapsed=Math.max(0,this.ac.currentTime-this.start)
    return this.loop?elapsed%this.voice.buffer.duration:elapsed
  }
  async replace(render,loop=this.loop,stepsPerSecond=1){
    const id=++this.epoch,ac=this.ac
    const data=await render()
    if(id!==this.epoch)return
    const buffer=await ac.decodeAudioData(data)
    if(id!==this.epoch)return
    if(!await ready(ac,2500))throw new DOMException('Click Play to enable audio.', 'NotAllowedError')
    if(id!==this.epoch)return
    const when=ac.currentTime+.025
    let offset=this.voice?(when-this.start)*this.stepsPerSecond/stepsPerSecond:0
    if(this.voice&&this.loop)offset%=this.voice.buffer.duration*this.stepsPerSecond/stepsPerSecond
    if(!loop&&offset>=buffer.duration){this.onEnd();return}
    offset%=buffer.duration
    const src=ac.createBufferSource(),bus=ac.createGain()
    src.buffer=buffer
    src.loop=loop
    src.connect(bus)
    bus.connect(ac.destination)
    bus.gain.value=this.voice?0:.68
    bus.gain.setTargetAtTime(.68,when,.004)
    src.onended=()=>{
      src.disconnect();bus.disconnect()
      if(this.voice===src)this.onEnd()
    }
    src.start(when,offset)
    this.start=when-offset
    this.loop=loop
    this.stepsPerSecond=stepsPerSecond
    if(this.voice){
      this.bus.gain.setTargetAtTime(0,when,.004)
      this.voice.stop(when+.04)
    }
    this.voice=src
    this.bus=bus
  }
  stop(){
    this.epoch++
    this.voice?.stop()
    this.voice=null
  }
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

// Convert uses register writes exclusively, including advanced macro auditions.
export function pressChip(voice,midi,hz,trace,fail){
  silence()
  const ac=audio()
  const key=voice&&startOpll(ac,master,voice,midi,hz)
  if(key){
    held=key
    const release=cancel=>cancel?key.stop():key.release()
    release.update=v=>key.update(v)
    return release
  }
  const controller=new AbortController()
  const {signal}=controller
  let node
  function stop(){
    if(signal.aborted)return
    controller.abort()
    if(node){
      node.port.postMessage('close')
      node.port.close()
      node.disconnect()
    }
  }
  held={stop}
  trace(signal).then(async data=>{
    if(signal.aborted)return
    const next=await previewNode(ac,data)
    if(signal.aborted){next.port.postMessage('close');next.port.close();return}
    node=next
    node.port.onmessage=({data})=>{if(data==='ended')stop()}
    node.onprocessorerror=()=>{stop();fail(Error('Instrument worklet failed'))}
    for(let i=0;i<node.numberOfOutputs;i++)node.connect(master,i)
  }).catch(err=>{if(!signal.aborted){stop();fail(err)}})
  return cancel=>{if(cancel)stop()}
}

// Take audio focus during the gesture. A late native render must never
// interrupt a newer key, a new transport session, or a closed editor.
export function pressVoice(voice,midi,hz,render,fail,local=true){
  silence()
  const ac=audio(),token=serial
  if(local)held=startOpll(ac,master,voice,midi,hz)
  if(held){
    const key=held
    const release=cancel=>cancel?key.stop():key.release()
    release.update=v=>key.update(v)
    return release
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

// Keep the tail of a sound until another instrument takes over the lane.
export function instrumentSpans(notes,slot,mode){
  const source=mode==='source'
  const at=n=>source?n.baseStart:n.start
  const entries=notes.filter(n=>!source||(!n.added&&!n.link)).sort((a,b)=>at(a)-at(b))
  const spans=[]
  for(const n of entries){
    if((n.slot===slot)!==!!(spans.length&1))spans.push(at(n))
  }
  return spans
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
    this.instrumentSolo=null
    this.voiceDraft=null
    this.view=null
    this.audioKey=null
    this.abort?.abort()
    this.source?.controller.abort()
    this.source=null
    this.cache=null
  }
  get position(){return this.positionAt(ctx?.currentTime)}
  positionAt(time){
    if(!this.src)return this.offset
    let p=this.offset+Math.round(Math.max(0,time-this.when)*44100*this.speed)
    if(this.runningLoop&&this.b>this.a&&p>=this.b)p=this.a+(p-this.a)%(this.b-this.a)
    return Math.min(this.total,Math.round(p))
  }
  pause(){
    if(this.switching)this.switching.play=false
    this.seek?.abort()
    this.cache?.wake?.()
    this.epoch=(this.epoch||0)+1
    this.offset=this.switching?.seekTo??(this.position||0)
    for(const bank of this.banks||[])this.dispose(bank)
    this.banks=new Set()
    this.active=null
    this.src=null
    this.busy=false
    this.change?.()
  }
  dispose(bank){
    if(!this.banks.delete(bank))return
    bank.live.port.onmessage=bank.live.onprocessorerror=null
    bank.live.port.postMessage('close')
    bank.live.disconnect()
    bank.live.port.close()
    for(const {gain} of bank.nodes)gain.disconnect()
    bank.bus.disconnect()
  }
  setMask(mask){
    const changed=this.mask^mask
    this.mask=mask
    if(this.instrumentSolo)return
    const now=ctx?.currentTime
    for(const bank of this.banks)bank.nodes.forEach(({gain},i)=>{
      if(changed&(1<<i))gain.gain.setTargetAtTime(mask&(1<<i)?0:1,now,.004)
    })
  }
  soloInstrument(view,channel,slot){
    this.instrumentSolo=slot?{channel,slot,view}:null
    for(const bank of this.banks){
      if(bank.fading)continue
      this.sendSolo(bank)
      bank.nodes.forEach(({gain},i)=>{
        gain.gain.setTargetAtTime(!slot&&(this.mask&(1<<i))?0:1,ctx.currentTime,.004)
      })
    }
  }
  sendSolo(bank){
    const solo=this.instrumentSolo
    const isolation=solo?{channel:solo.channel,
      spans:instrumentSpans(solo.view.channels[solo.channel].notes,solo.slot,bank.mode)}:null
    bank.live.port.postMessage({kind:'solo',isolation})
  }
  setMode(mode){
    if(this.mode===mode)return
    this.mode=mode
    if(this.src){
      if(this.switching&&this.switching.ratio!==this.ratio)return this.set({})
      const now=ctx.currentTime
      if(this.ratio===1){
        // Both banks share a clock. Switching changes only their gain.
        for(const bank of this.banks)if(!bank.fading){
          bank.bus.gain.cancelScheduledValues?.(now)
          bank.bus.gain.setTargetAtTime(+(bank.mode===mode),now,.004)
        }
      }else{
        return this.set({})
      }
    }
    this.change()
  }
  set(props){
    if(this.src){
      // Keep the sounding loop and clock intact until the latest seek is ready.
      const waiting=this.switching
      const pending=waiting||this.beginSwitch()
      const {offset,...settings}=props
      if(offset!=null)pending.seekTo=offset
      pending.rebuild=true
      pending.generation=(pending.generation||0)+1
      Object.assign(this,settings)
      this.cache?.wake?.()
      this.change()
      if(!waiting)return this.finishSwitch(pending,true)
      return
    }
    const starting=this.busy
    if(starting)this.pause()
    Object.assign(this,props)
    if(starting)this.play()
    else this.change()
  }
  get requested(){return !!(this.src||this.busy||this.switching?.play)}
  unlock(){audio()}
  beginSwitch(){
    const play=this.requested
    // Keep the current chip playing until its replacement is ready.
    if(!this.src)this.pause()
    this.switching={ratio:this.ratio,...this.switching,play}
    this.cache?.wake?.()
    this.change()
    return this.switching
  }
  retire(bank,when){
    bank.fading=true
    bank.bus.gain.setTargetAtTime(0,when,.004)
    setTimeout(()=>this.dispose(bank),100)
  }
  switchPosition(pending,when){
    const at=pending.seekTo??this.positionAt(when)
    if(this.loop&&this.range&&(at<this.range[0]||at>=this.range[1]))return this.range[0]
    return at
  }
  replaceBanks(when,at,rebuild){
    const outgoing=[...this.banks].filter(b=>!b.fading)
    const old=outgoing.find(b=>b.mode==='target')
    if(rebuild||(!old&&this.mode==='target')){
      const {offset,speed,when:start,a,b,runningLoop,src,active}=this
      this.offset=at
      try{this.startBanks(when,true)}
      catch(error){
        for(const bank of this.banks)if(!bank.fading&&!outgoing.includes(bank))this.dispose(bank)
        Object.assign(this,{offset,speed,when:start,a,b,runningLoop,src,active})
        throw error
      }
      for(const bank of outgoing)this.retire(bank,when)
      return
    }
    if(!old)return
    const next=this.liveBank('target',when,at,true)
    this.retire(old,when)
    const source=outgoing.find(b=>b.mode==='source')
    if(source&&this.mode==='target')source.bus.gain.setTargetAtTime(0,when,.004)
    this.active=this.mode==='source'?source:next
    this.src=this.active.live
  }
  async finishSwitch(pending,loaded){
    if(this.switching!==pending)return
    pending.loaded||=loaded
    if((pending.loaded||pending.rebuild)&&pending.play&&this.src){
      try{
        const cache=this.prepare()
        while(pending.play&&this.src){
          const generation=pending.generation
          const superseded=()=>this.switching!==pending||generation!==pending.generation
          const rebuild=pending.rebuild||pending.ratio!==this.ratio
          const dest=this.switchPosition(pending,ctx.currentTime+.05)
          await cache.wait(Math.min(this.total-1,dest),this.seek.signal,superseded,!rebuild)
          if(this.switching!==pending)return
          if(!pending.play||!this.src)break
          if(superseded())continue
          // Recompute after waiting. The clock may have crossed a loop boundary.
          const when=ctx.currentTime+.05,at=this.switchPosition(pending,when)
          if(at>=this.total)break
          if(!cache.ready(at,!rebuild))continue
          this.replaceBanks(when,at,rebuild)
          break
        }
      }catch(e){
        if(this.switching!==pending)return
        if(e.name!=='AbortError'){
          this.cache?.fail(e)
          this.fail(e)
        }
      }
    }
    this.switching=null
    if(pending.play&&!this.src)return this.play()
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
  targetFrame(position){
    return Math.min(Math.round(this.total/this.ratio)-1,Math.round(position/this.ratio))
  }
  openChip(...args){return liveChip(...args)}
  prepare(){
    const url=this.url('target')
    const key=this.audioKey??url
    if(this.cache?.key===key&&!this.cache.error)return this.cache
    this.abort?.abort()
    this.abort=new AbortController()
    const {signal}=this.abort
    const cache=this.cache={key,ratio:this.ratio}
    const wake=cache.wake=()=>{
      cache.notify?.()
      cache.next=new Promise(resolve=>cache.notify=resolve)
    }
    wake()
    signal.addEventListener('abort',wake,{once:true})
    const fail=error=>{
      if(signal.aborted||cache.error)return
      cache.error=error
      this.onPreview?.(false,error)
      wake()
    }
    cache.fail=fail
    this.onPreview?.(false)
    // A stays indexed across target edits. Keep separate workers so rapid
    // patch changes on B never cancel an in-progress source seek.
    const sourceKey=this.sourceKey??this.url('source')
    if(this.source?.key!==sourceKey){
      this.source?.controller.abort()
      const source=this.source={key:sourceKey,controller:new AbortController()}
      const sourceFail=error=>{
        if(this.source!==source)return
        this.source=null
        this.cache?.fail(error)
      }
      this.openChip('source',this.url('source'),source.controller.signal,this.total,
        ()=>this.cache?.wake(),sourceFail).then(chip=>{
          if(this.source!==source)return
          source.chip=chip
          this.cache?.check()
        }).catch(sourceFail)
    }
    const source=this.source
    cache.check=()=>{
      if(signal.aborted||cache.error)return
      if(cache.live&&source.chip){
        cache.opm=source.chip
        this.onPreview?.(true)
      }
      wake()
    }
    this.openChip('target',url,signal,Math.round(this.total/cache.ratio),wake,fail,
      this.neighborUrl?.()).then(chip=>{cache.live=chip;cache.check()}).catch(fail)
    cache.ready=(position,targetOnly)=>cache.live&&cache.opm&&
      cache.live.ready(this.targetFrame(position))&&(targetOnly||cache.opm.ready(position))
    cache.wait=async(position,seek,superseded,targetOnly=false)=>{
      while(true){
        if(cache.error)throw cache.error
        signal.throwIfAborted()
        seek?.throwIfAborted()
        if(superseded?.())return
        if(cache.ready(position,targetOnly)){
          if(ctx)await cache.live.install(ctx)
          if(cache.error)throw cache.error
          signal.throwIfAborted()
          seek?.throwIfAborted()
          return
        }
        await cache.next
      }
    }
    return cache
  }
  bounds(){
    this.runningLoop=this.loop
    this.speed=this.mode==='target'?this.ratio:1
    const start=this.loopPoint>0&&this.loopPoint<this.total?this.loopPoint:0
    ;[this.a,this.b]=this.range||[start,this.total]
    if(this.loop&&this.b>this.a&&(this.offset>=this.b||(this.range&&this.offset<this.a)))this.offset=this.a
    if(this.offset>=this.total)this.offset=0
  }
  ended(){
    this.pause();this.offset=0;this.change()
  }
  previewVoice(view,slot,voice){
    // The next commit may finish while the user is already dragging again.
    // Keep the latest gesture independent of the revision currently playing.
    this.voiceDraft=voice?{slot,voice:structuredClone(voice)}:null
    for(const bank of this.banks){
      if(bank.mode!=='target'||bank.fading||bank.voiceQueued)continue
      // Coalesce synchronous input/change notifications before crossing
      // the worklet port. Never wait for animation frames or persistence.
      bank.voiceQueued=true
      queueMicrotask(()=>{
        bank.voiceQueued=false
        if(!bank.fading&&this.banks.has(bank))this.sendVoice(bank,bank.view||view)
      })
    }
  }
  confirmVoice(slot,target){
    if(this.voiceDraft?.slot===slot&&JSON.stringify(this.voiceDraft.voice)===JSON.stringify(target))
      this.voiceDraft=null
  }
  sendVoice(bank,view){
    const {slot,voice}=this.voiceDraft||{}
    const before=view?.voices[slot]?.target
    if(!voice||!before)return bank.live.port.postMessage(null)
    // Spans already use output frames. Scale the macro clock only once.
    const id=view.voices[slot].instrumentId
    const spans=view.channels.map(c=>c.notes.filter(n=>n.end>n.start&&
      (n.slot===slot||id&&view.voices[n.slot]?.instrumentId===id))
      .flatMap(n=>[n.triggerStart??n.start,n.triggerEnd??n.end]))
    const arp=v=>{
      const m=v.macros[1]
      if(m.type||m.mode||m.delay||m.val.length>1||Math.abs(m.val[0])>120)return null
      return m.val[0]||0
    }
    const a=arp(before),b=arp(voice)
    const midi=view.voices[slot].fixedMidi
    let pitchRatio=a==null||b==null?1:2**((b-a)/12)
    if(Number.isInteger(midi)&&a!=null&&b!=null&&a!==b&&!voice.macros[4]?.val?.length){
      // A clipped +12 and +24 produce the same register value. Undo the
      // actual sounding interval, not the requested octave difference.
      const from=fixedPitch(midi+a).steps,to=fixedPitch(midi+b).steps
      if(from&&to)pitchRatio=to/from
    }
    const wave=voice.macros[3]
    const sequence=wave.val.length&&!wave.type&&JSON.stringify(wave)!==JSON.stringify(before.macros[3])
    bank.live.port.postMessage({
      pitchRatio,
      spans,customPriority:view.customPriority,
      patch:voice.opllPreset===0||sequence&&wave.val.includes(0)?patch(voice):null,
      program:wave.val.length?null:voice.opllPreset,
      wave:sequence?wave:null,framesPerTick:44100/((view.tickRate||60)*bank.speed),
      attenuation:voice.op[1].tl-before.op[1].tl,
      sustain:voice.alg===before.alg?null:voice.alg&1
    })
  }
  liveBank(mode,when,from,fade){
    const opm=mode==='source',speed=opm?1:this.ratio
    const frame=sample=>Math.round(sample/speed)
    const loop=this.loop&&frame(this.b)>frame(this.a)
    const end=frame(loop?this.b:this.total)
    const engine=opm?this.cache.opm:this.cache.live
    const live=engine.node(ctx,when,Math.min(end-1,frame(from)),loop?frame(this.a):null,end)
    const bus=ctx.createGain(),bank={mode,bus,nodes:[],live,speed,view:this.view}
    bus.connect(master)
    bus.gain.value=fade?0:+(this.mode===mode)
    if(fade&&this.mode===mode)bus.gain.setTargetAtTime(1,when,.004)
    for(let i=0;i<(opm?8:9);i++){
      const gain=ctx.createGain()
      gain.gain.value=!this.instrumentSolo&&(this.mask&(1<<i))?0:1
      live.connect(gain,i)
      gain.connect(bus)
      bank.nodes.push({gain})
    }
    this.banks.add(bank)
    if(!opm&&this.voiceDraft)this.sendVoice(bank,bank.view)
    if(this.instrumentSolo)this.sendSolo(bank)
    live.port.onmessage=({data})=>{
      if(data==='ended'&&this.banks.has(bank)&&!bank.fading&&this.mode===mode)this.ended()
    }
    live.onprocessorerror=e=>{
      if(!this.banks.has(bank)||bank.fading)return
      const error=Error((opm?'YM2151':'YM2413')+' worklet failed: '+(e.message||'processor stopped'))
      this.cache?.fail(error)
      this.pause()
      this.fail(error)
    }
    return bank
  }
  startBanks(when,fade=false){
    this.bounds()
    this.when=when
    for(const mode of this.ratio===1?['source','target']:[this.mode]){
      const bank=this.liveBank(mode,when,this.offset,fade)
      if(mode===this.mode){this.active=bank;this.src=bank.live}
    }
  }
  async play(){
    this.pause()
    const ac=audio(), token=this.epoch
    this.busy=true
    this.change()
    try{
      this.bounds()
      this.seek=new AbortController()
      const [enabled]=await Promise.all([ready(ac,2500),this.prepare().wait(this.offset,this.seek.signal)])
      if(token!==this.epoch)return
      if(!enabled&&ac.state!=='running')throw new DOMException('Click Play to enable audio.', 'NotAllowedError')
      this.startBanks(ac.currentTime+.05)
    }catch(e){
      if(token===this.epoch){
        if(e.name!=='NotAllowedError')this.cache?.fail(e)
        this.pause()
        this.fail(e)
      }
    }
    finally{if(token===this.epoch){this.busy=false;this.change()}}
  }
}
