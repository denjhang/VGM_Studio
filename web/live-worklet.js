import {Chip} from './live-core.js'

// Overlay only the selected instrument's active notes until the newly
// compiled event stream takes over. Never change the cached trace or key bit.
class VoicePreview {
  constructor(chip){
    this.chip=chip
    this.regs=new Uint8Array(64)
    this.programs=new Int8Array(9)
    this.custom=false
    this.seek()
  }
  seek(){
    this.regs.fill(0)
    const {words,index}=this.chip
    for(let i=5;i<index;i+=2)this.regs[words[i]>>8]=words[i]&255
    this.mask=0
    this.custom=false
    this.programs.fill(-1)
    this.until=0
  }
  set(edit){
    this.edit=edit
    this.until=0
    this.sync(this.chip.pos,true)
  }
  // MacroEngine plays step 0 on key-on. Delay extends that step, then
  // Speed controls the remaining steps. Derive phase from the actual note
  // start so an edit, a seek or a loop never restarts a sounding patch.
  waveAt(pos,start,end){
    const {wave:m,framesPerTick:period}=this.edit
    const speed=Math.max(1,m.speed||1),first=m.delay?m.delay+1:speed
    const tick=Math.floor((pos-start+.5)/period)
    const length=m.val.length,rel=m.rel??255,loop=m.loop??255
    const limit=Math.min(length,rel+1)
    let step=tick<first?0:1+Math.floor((tick-first)/speed)
    const nextTick=first+step*speed
    const lastTick=Math.floor((end-start)/period)
    if(rel<length&&tick>=lastTick){
      if(m.activeRelease)step=rel
      else if(step>=limit)step=loop<rel?loop+(step-limit)%(limit-loop):rel
    }else{
      if(rel<length)this.until=Math.min(this.until,start+Math.round(lastTick*period))
      const repeats=loop<length&&loop<rel
      if(step+1<limit||repeats)
        this.until=Math.min(this.until,start+Math.round(nextTick*period))
      if(step>=limit)step=repeats?loop+(step-limit)%(limit-loop):limit-1
    }
    return m.val[step]&15
  }
  sync(pos,force=false){
    if(!force&&pos<this.until)return
    this.until=Infinity
    let mask=0,changed=0
    if(this.edit)for(let ch=0;ch<9;ch++){
      const times=this.edit.spans[ch]||[]
      let lo=0,hi=times.length
      while(lo<hi){
        const mid=(lo+hi)>>1
        if(times[mid]<=pos)lo=mid+1
        else hi=mid
      }
      if(lo&1){
        mask|=1<<ch
        const program=this.edit.wave?this.waveAt(pos,times[lo-1],times[lo]):this.edit.program??-1
        if(program!==this.programs[ch])changed|=1<<ch
        this.programs[ch]=program
      }
      if(lo<times.length)this.until=Math.min(this.until,times[lo])
    }
    // Rounding a fractional step at a tempo boundary must still advance.
    if(this.until<=pos)this.until=pos+1
    const edges=mask^this.mask
    const affected=force?mask|this.mask:changed|edges
    this.mask=mask
    if(!affected)return
    const put=r=>this.chip.core.write(this.map(r,this.regs[r]))
    this.syncPatch(force)
    for(let ch=0;ch<9;ch++)if(affected&(1<<ch)){
      put(0x30+ch)
      if(!force&&!(edges&(1<<ch)))continue
      put(0x10+ch)
      put(0x20+ch)
    }
  }
  syncPatch(force=false){
    // Mirror ScheduleUserPatches on the actual key and program edges. A
    // note starting on ROM (e.g. 06,06,06,00) does not own 00 yet.
    let custom=false
    if(this.edit?.patch&&this.mask)for(let rank=0;rank<9;rank++){
      const ch=this.edit.customPriority?this.edit.customPriority[rank]-1:rank
      if(!(this.regs[0x20+ch]&16))continue
      const edited=!!(this.mask&(1<<ch))
      const program=edited&&this.programs[ch]>=0?this.programs[ch]:this.regs[0x30+ch]>>4
      if(program!==0)continue
      custom=edited
      break
    }
    if(custom===this.custom&&!(force&&custom))return
    this.custom=custom
    for(let r=0;r<8;r++)this.chip.core.write(this.map(r,this.regs[r]))
  }
  map(r,v){
    const e=this.edit
    if(this.mask){
      if(r<8&&this.custom)v=e.patch[r]
      if(r>=0x30&&r<=0x38&&(this.mask&(1<<(r-0x30)))){
        const level=v&15
        const program=this.programs[r-0x30]
        v=((program<0?v>>4:program)<<4)|(level===15?15:Math.max(0,Math.min(15,level+e.attenuation)))
      }
      if(r>=0x20&&r<=0x28&&e.sustain!=null&&(this.mask&(1<<(r-0x20))))
        v=(v&~32)|(e.sustain<<5)
      const ch=r&15
      if(r>=0x10&&r<=0x28&&ch<9&&(this.mask&(1<<ch))&&e.pitchRatio&&e.pitchRatio!==1){
        const high=this.regs[0x20+ch]
        let f=(this.regs[0x10+ch]|((high&1)<<8))*2**((high>>1)&7)*e.pitchRatio
        let block=0
        while(f>=511.5&&block<7){f/=2;block++}
        f=Math.max(1,Math.min(511,Math.round(f)))
        v=r<0x20?f&255:(v&0xf0)|(block<<1)|(f>>8)
      }
    }
    return r<<8|v
  }
  write(word,pos){
    this.sync(pos)
    const r=word>>8,v=word&255
    this.regs[r]=v
    if(this.edit?.patch&&r>=0x20&&r<=0x38)this.syncPatch()
    // A transposition may carry into the other half of the frequency pair.
    const ch=r&15
    if(r>=0x10&&r<=0x28&&ch<9&&(this.mask&(1<<ch))&&this.edit?.pitchRatio&&this.edit.pitchRatio!==1){
      const other=r^0x30
      this.chip.core.write(this.map(other,this.regs[other]))
    }
    return this.map(r,v)
  }
}

// All nine voices share one clock and one custom patch. The mixer applies
// solo/mute after synthesis so a muted voice continues to evolve.
export class LiveOPLL extends AudioWorkletProcessor {
  constructor({processorOptions:p}){
    super()
    this.chip=new Chip(p.module instanceof ArrayBuffer?new WebAssembly.Module(p.module):p.module,p.words)
    this.chip.restore(p.start)
    this.startFrame=p.startFrame
    this.loop=p.loop
    // Capture the loop state on the way through the intro. Starting a song
    // should never synchronously emulate the entire intro on the UI thread.
    if(!p.loop&&p.loopStart!=null&&p.loopStart>p.start.pos&&p.loopStart<p.end){
      this.capture=p.loopStart
      this.loop=this.chip.snapshot()
    }
    this.end=p.end
    this.port.onmessage=event=>{
      if(!event||event.data==='close'){this.closed=true;return}
      if(event.data?.kind==='solo'){
        this.isolation=event.data.isolation
        return
      }
      const preview=this.chip.preview??=new VoicePreview(this.chip)
      preview.set(event.data)
      if(!event.data)this.chip.preview=null
    }
  }
  process(inputs,outputs){
    if(this.closed)return false
    const chip=this.chip,n=outputs[0][0].length
    // A busy audio thread may construct a replacement one quantum late.
    // Catch up from its snapshot before emitting samples on the shared clock.
    let dest=this.started?0:this.startFrame-currentFrame
    if(dest<n)this.started=true
    while(dest<n){
      if(chip.pos>=this.end){
        if(!this.loop){
          this.port.postMessage('ended')
          return false
        }
        chip.restore(this.loop)
        chip.preview?.seek()
        if(dest<0)dest=-(-dest%(this.end-this.loop.pos))
      }
      if(chip.pos===this.capture){
        this.loop.pos=chip.pos
        this.loop.index=chip.index
        this.loop.bytes.set(chip.state)
        this.capture=undefined
      }
      chip.preview?.sync(chip.pos)
      const count=Math.min(dest<0?-dest:n-dest,(this.capture??this.end)-chip.pos,1024,
        (chip.preview?.until??Infinity)-chip.pos)
      if(dest<0){
        chip.render(count,true)
        dest+=count
        continue
      }
      chip.render(count)
      const solo=this.isolation
      for(let c=0;c<outputs.length;c++){
        if(solo&&c!==solo.channel)continue
        const width=chip.opm?2:1
        let first=0
        if(solo){
          let high=solo.spans.length
          while(first<high){
            const mid=(first+high)>>>1
            if(solo.spans[mid]<=chip.pos-count)first=mid+1
            else high=mid
          }
        }
        for(let side=0;side<width;side++){
          const lane=outputs[c][side],offset=(c*width+side)*1024
          let cursor=first
          for(let i=0;i<count;i++){
            if(solo){
              while(solo.spans[cursor]<=chip.pos-count+i)cursor++
              if(!(cursor&1))continue
            }
            lane[dest+i]=chip.out[offset+i]
          }
        }
      }
      dest+=count
    }
    return true
  }
}
registerProcessor('libvgm-opll',LiveOPLL)
