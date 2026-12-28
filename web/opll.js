// YM2413 keyboard preview. Furnace still renders the other chip families and
// advanced macros. Keep the chip instance private to the currently held key.
const rate=49716
// Resolve the live draft, including tags imported before a save completes.
// A percussion key triggers its own base note regardless of the piano key.
export function fixedNoteMidi(v){
  if(v?.type!==13)return
  const match=/(?:^|[-\s])note[:_]([a-gA-G])([#+b_-]?)(\d+)(?=$|[-\s])/.exec(v.name||'')
  if(!match)return
  const [,letter,acc,oct]=match
  const key='C D EF G A B'.indexOf(letter.toUpperCase())+(Number(oct)+1)*12+
    (acc==='b'?-1:acc==='#'||acc==='+'?1:0)
  if(key>=0&&key<=127)return key
}
// Match FreqToOpllFnum, including its downward rounding. A drum's fixed
// note can already be near the upper limit before its ARP is applied.
export function fixedPitch(midi){
  const unit=3579545/(72*524288)
  const raw=440*2**((midi-69)/12)/unit
  let steps=Math.min(511*128,Math.floor(raw)),scale=1
  while(steps>511){steps>>=1;scale*=2}
  return {steps:steps*scale,hz:steps*scale*unit,limited:raw>511*128,fnum:steps,block:Math.log2(scale)}
}
let module
if(typeof window!=='undefined'){
  WebAssembly.compileStreaming(fetch(new URL('./opll.wasm',import.meta.url)))
    .then(m=>module=m).catch(()=>{}) // Native preview remains available.
}

export function supported(v){
  const simple=(m,i)=>!m.val.length||([0,1,3].includes(i)&&!m.type&&!m.mode&&m.rel===255&&
    (i!==1||m.val.every(n=>Math.abs(n)<=120)))
  return v.type===13&&v.opllPreset>=0&&v.opllPreset<=15&&v.macros.every(simple)&&
    !v.opMacros.some(row=>row.some(m=>m.val.length))
}

export function patch(v){
  const [m,c]=v.op
  const flags=o=>o.am<<7|o.vib<<6|(o.ssgEnv&8)<<2|o.ksr<<4|o.mult&15
  const attack=o=>o.ar<<4|o.dr&15, release=o=>o.sl<<4|o.rr&15
  return [flags(m),flags(c),m.ksl<<6|m.tl&63,c.ksl<<6|v.fms<<4|v.ams<<3|v.fb&7,
          attack(m),attack(c),release(m),release(c)]
}

function step(m,tick,fallback){
  if(!m.val.length||tick<m.delay)return fallback
  let i=Math.floor((tick-m.delay)/Math.max(1,m.speed))
  if(i>=m.val.length){
    const end=m.val.length
    i=m.loop>=0&&m.loop<end?m.loop+(i-m.loop)%(end-m.loop):end-1
  }
  return m.val[i]
}

export function chipVoice(core,v,midi,hz=60){
  if(!Number.isFinite(hz)||hz<1||hz>rate)hz=60
  const {reset,write,render,memory}=new WebAssembly.Instance(core).exports
  reset()
  patch(v).forEach((value,r)=>write(r,value))
  let tick=0,frame=0,until=0,high=0,held=true,base=fixedNoteMidi(v)
  function update(){
    const volume=Math.max(0,step(v.macros[0],tick,15)-(v.op[1].tl||0))
    const key=(base??midi)+step(v.macros[1],tick,0)
    const program=step(v.macros[3],tick,v.opllPreset)
    let f,block
    if(base!=null){
      const pitch=fixedPitch(key)
      f=pitch.fnum
      block=pitch.block
    }else{
      f=440*2**((key-69)/12)*524288*72/3579545
      block=0
      while(f>511.49&&block<7){block++;f/=2}
      f=Math.min(511,Math.round(f))
    }
    high=(v.alg&1)<<5|block<<1|f>>8
    write(0x30,program<<4|15-volume)
    write(0x10,f&255)
    write(0x20,high|16)
    until=Math.round(++tick*rate/hz)
  }
  return {
    update(next){
      if(!held||!supported(next))return
      v=structuredClone(next)
      base=fixedNoteMidi(v)
      patch(v).forEach((value,r)=>write(r,value))
      // Re-evaluate the current tick without retriggering the envelope.
      if(tick){tick--;update()}
    },
    release(){held=false;write(0x20,high)},
    fill(out){
      let pos=0
      while(pos<out.length){
        if(held&&frame>=until)update()
        const n=Math.min(4096,out.length-pos,held?until-frame:Infinity)
        out.set(new Float32Array(memory.buffer,render(n),n),pos)
        frame+=n
        pos+=n
      }
    }
  }
}

export function startOpll(ac,output,v,midi,hz,core=module){
  if(!core||!supported(v))return null
  const chip=chipVoice(core,structuredClone(v),midi,hz)
  const bus=ac.createGain()
  bus.connect(output)
  let next=ac.currentTime,timer,released=false,stopped=false
  function enqueue(frames){
    const buf=ac.createBuffer(1,frames,rate)
    chip.fill(buf.getChannelData(0))
    const src=ac.createBufferSource()
    src.buffer=buf
    src.connect(bus)
    next=Math.max(next,ac.currentTime)
    src.start(next)
    next+=frames/rate
    return src
  }
  // Start on the input event. Only queue a short distance ahead of the key.
  enqueue(2048)
  timer=setInterval(()=>{
    if(next<ac.currentTime+.04)enqueue(1536)
  },15)
  return {
    update(next){if(!released&&!stopped)chip.update(next)},
    release(){
      if(stopped||released)return
      released=true
      clearInterval(timer)
      chip.release()
      const tail=enqueue(24000)
      bus.gain.setTargetAtTime(0,next-.045,.007)
      tail.onended=()=>bus.disconnect()
    },
    stop(){
      if(stopped)return
      stopped=true
      clearInterval(timer)
      bus.gain.cancelScheduledValues(ac.currentTime)
      bus.gain.setTargetAtTime(0,ac.currentTime,.002)
      setTimeout(()=>bus.disconnect(),30)
    }
  }
}
