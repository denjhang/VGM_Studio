import {Chip} from './live-core.js'

// All nine voices share one clock and one custom patch. The mixer applies
// solo/mute after synthesis so a muted voice continues to evolve.
export class LiveOPLL extends AudioWorkletProcessor {
  constructor({processorOptions:p}){
    super()
    this.chip=new Chip(p.module,p.words)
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
    this.port.onmessage=()=>{this.closed=true}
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
        if(dest<0)dest=-(-dest%(this.end-this.loop.pos))
      }
      if(chip.pos===this.capture){
        this.loop.pos=chip.pos
        this.loop.index=chip.index
        this.loop.bytes.set(chip.state)
        this.capture=undefined
      }
      const count=Math.min(dest<0?-dest:n-dest,(this.capture??this.end)-chip.pos,1024)
      if(dest<0){
        chip.render(count,true)
        dest+=count
        continue
      }
      chip.render(count)
      for(let c=0;c<9;c++){
        const lane=outputs[c][0]
        for(let i=0;i<count;i++)lane[dest+i]=chip.out[c*1024+i]
      }
      dest+=count
    }
    return true
  }
}
registerProcessor('libvgm-opll',LiveOPLL)
