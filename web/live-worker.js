import {Chip} from './live-core.js'

// Checkpoints contain oscillator phase, feedback, envelopes and resampler
// history. A version can share checkpoints only before its first changed write.
const recent=[]
self.onmessage=({data:{module,words,id,prime=false}})=>{
  try{
    const chip=new Chip(module,words)
    let frames=[]
    for(const old of recent){
      if(old.words[2]!==words[2]||old.words[3]!==words[3])continue
      let i=4
      while(i<words.length&&i<old.words.length&&words[i]===old.words[i])i++
      i-=i%2
      const until=Math.min(words[i]??chip.end,old.words[i]??chip.end)
      const shared=old.frames.filter(f=>f.pos<=until)
      if(shared.length>frames.length)frames=shared
    }
    if(frames.length)chip.restore(frames.at(-1))
    else frames.push(chip.snapshot())
    recent.unshift({words,frames})
    recent.splice(5)
    if(!prime)postMessage({id,frames})
    // Yield between slices so rapid version changes cancel stale work.
    const interval=chip.end>180*44100?44100:11025
    const job=recent[0]
    function advance(){
      if(recent[0]!==job)return
      try{
        const batch=[],start=performance.now()
        while(chip.pos+interval<chip.end&&performance.now()-start<22){
          chip.render(interval,true)
          const frame=chip.snapshot()
          frames.push(frame)
          batch.push(frame)
        }
        const done=chip.pos+interval>=chip.end
        if(!prime)postMessage({id,frames:batch,done})
        if(done)return
        setTimeout(advance,0)
      }catch(e){if(!prime)postMessage({id,error:e.message})}
    }
    advance()
  }catch(e){if(!prime)postMessage({id,error:e.message})}
}
