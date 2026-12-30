// Fit a sequence of registered YM2413 outputs to a multi-frame spectral plan.
// Every branch starts at its own continuous chip history. Only ordinary
// melodic registers from the winning path ever go into the exported VGM.
import fs from 'node:fs'

const raw=fs.readFileSync(0), size=raw.readUInt32LE(0)
const {hz,channels,prefix,plan,options}=JSON.parse(raw.subarray(4,4+size))
const target=new Float32Array(raw.buffer.slice(raw.byteOffset+4+size,raw.byteOffset+raw.length))
const binary=fs.readFileSync(new URL('../../web/live_opll.wasm',import.meta.url))
const chip=new WebAssembly.Instance(new WebAssembly.Module(binary),{env:Math}).exports
chip.init(3579545,1024)
const state=new Uint8Array(chip.memory.buffer,chip.statePtr(),chip.stateSize())
const pcm=new Float32Array(chip.memory.buffer,chip.output(),9*1024)
const at=i=>Math.floor(i*44100/hz), start=at(prefix.length)
const lanes=Array.from({length:channels},(_,i)=>i)
const gain=v=>10**(-3*v/20), clamp=x=>Math.max(0,Math.min(15,x))
function word(f){
  let raw=Math.min(f*72*524288/3579545,511*128),b=0
  while(raw>=511.5){b++;raw*=.5}
  return (b<<9)|Math.round(raw)
}
function write(c,[p,f,v,key]){
  const w=word(f)
  chip.write((48+c)*256+p*16+v)
  chip.write((16+c)*256+(w&255))
  chip.write((32+c)*256+(w>>8)+(key?16:0))
}
let trials=0
function play(row,n) {
  for(const c of lanes) write(c,row[c])
  chip.render(0,n)
  trials++
}
function mix(n) {
  const x=new Float32Array(n)
  for(const c of lanes) for(let j=0;j<n;j++) x[j]+=pcm[c*1024+j]
  return x
}
let root=null
for(let k=0;k<prefix.length;k++){
  const n=at(k+1)-at(k)
  play(prefix[k],n)
  root={parent:root,row:prefix[k],x:mix(n),score:0}
}
root.memory=state.slice()
let history=[root]
const width=options.width??3
const slope=options.slope??4.4
const phase=options.phase??.31
const detune=options.detune??.09
const change=options.change??.035
const edge=options.edge??135
const scale=options.scale??.48
const maxStep=Math.min(110,hz)
const dot=(x,y)=>{
  let sum=0
  for(let j=0;j<x.length;j++) sum+=x[j]*y[j]
  return sum
}
function feature(x) {
  const n=x.length,y=new Float32Array(2*n)
  y.set(x)
  for(let j=1;j<n;j++) y[n+j]=slope*(x[j]-x[j-1])
  return y
}
function costEdge(parent,y,off) {
  let a=parent.x.at(-2)-(target[off-2]||0),b=parent.x.at(-1)-(target[off-1]||0),e=0
  for(let j=0;j<3;j++){
    const r=y[j]-target[off+j]
    e+=(r-2*b+a)**2
    a=b;b=r
  }
  return e
}
function branches(parent,k,n,off,goal,power) {
  const row=plan[k]
  const bank=lanes.map(()=>[])
  const quiet=row.quiet
  const previous=parent.row
  const mutable=lanes.filter(c=>!quiet&&!(row.gesture&&c===channels-1))
  const fixed=lanes.map(()=>[5,0,15,true])
  if(row.gesture) fixed[channels-1]=row.gesture
  if(quiet){
    // A stationary carrier can leave DC. Compare the actual quiet states
    // of several ROM patches on each lane, including half-wave carriers.
    const best=lanes.map(()=>Infinity)
    for(const patch of [5,8,1,6,9,7,4]){
      state.set(parent.memory)
      play(lanes.map(()=>[patch,0,15,true]),n)
      for(const c of lanes){
        const x=pcm.subarray(c*1024,c*1024+n),v=dot(x,x)
        if(v<best[c]) {best[c]=v;fixed[c]=[patch,0,15,true]}
      }
    }
  }
  const lists=mutable.map(c=>{
    const f=row.track[c],seen=new Set(),list=[]
    function add(p,carrier){
      const base=carrier/(p===6?2:1)
      if(base<24||base>6202) return
      const id=p*4096+word(base)
      if(seen.has(id))return
      seen.add(id)
      list.push([p,base,carrier])
    }
    for(const t of [0,-.065,.065,-.15,.15,-.27,.27,-.42,.42,-.6,.6]){
      add(5,f+t*maxStep)
      add(6,f+t*maxStep)
    }
    for(const t of [0,-.16,.16,-.35,.35]) for(const p of [7,8,9]) add(p,f+t*maxStep)
    for(const p of (options.wide?[1,2,3,4,10,11,12,13,14,15]:[1,4])) add(p,f)
    const last=previous[c]
    if(last[1]) add(last[0],last[1]*(last[0]===6?2:1))
    if(options.escape || row.noise) for(const g of row.peaks.slice(0,4)) {
      for(const t of [0,-.19,.19]) add(5,g+t*maxStep)
      add(6,g)
    }
    return list
  })
  const count=Math.max(0,...lists.map(x=>x.length))
  const weights=lanes.map(c=>{
    const f=row.track[c], a=row.amplitudes[row.peaks.indexOf(f)]
    return a*Math.hypot(1,2*slope*Math.sin(Math.PI*f/44100))
  })
  const total=dot(weights,weights)+1e-14
  const expected=weights.map(w=>Math.sqrt(Math.max(1e-10,power))*
    Math.min(.94*w/Math.sqrt(total),(row.noise?1.32:.9)*w*scale*Math.sqrt(n/2/power)))
  for(let j=0;j<count;j++){
    state.set(parent.memory)
    for(let u=0;u<mutable.length;u++){
      const c=mutable[u], [p,f]=lists[u][j]||lists[u][0]
      write(c,[p,f,0,true])
    }
    chip.render(0,n)
    trials++
    for(let u=0;u<mutable.length;u++){
      const c=mutable[u],entry=lists[u][j]
      if(!entry)continue
      const [p,f,g]=entry
      const x=feature(pcm.subarray(c*1024,c*1024+n))
      const norm=Math.sqrt(dot(x,x)+1e-15)
      const d=(g-row.track[c])/maxStep
      const penalty=detune*Math.min(4,4*d*d)+(previous[c][0]!==p?change:0)
      bank[c].push({x,norm,p,f,penalty})
    }
  }
  function scoreLane(c,residual,keep) {
    const scores=[]
    for(const t of bank[c]){
      const proj=dot(residual,t.x)/t.norm
      const balance=row.noise ? .65 : phase
      const amp=(1-balance)*proj+balance*expected[c]
      const v=clamp(Math.round(-20/3*Math.log10(Math.max(1e-10,amp/t.norm))))
      const g=gain(v),a=t.norm*g
      const cost=a*a-2*a*amp+t.penalty*(.5*a*a+.5*expected[c]**2)
      scores.push({t,v,g,cost})
    }
    scores.sort((a,b)=>a.cost-b.cost)
    return scores.slice(0,keep)
  }
  const residual=goal.slice(), choices=lanes.map(()=>null)
  function add(a,sign) {
    for(let j=0;j<residual.length;j++) residual[j]+=a.g*a.t.x[j]*sign
  }
  const order=mutable.slice().sort((a,b)=>weights[b]-weights[a])
  for(let pass=0;pass<2;pass++) for(const c of order){
    if(choices[c]) add(choices[c],1)
    choices[c]=scoreLane(c,residual,1)[0]
    add(choices[c],-1)
  }
  const candidates=[]
  const best=choices.map((a,c)=>a?[a.t.p,a.t.f,a.v,true]:fixed[c])
  candidates.push(best)
  for(const c of order){
    add(choices[c],1)
    for(const a of scoreLane(c,residual,7)){
      const next=best.slice()
      next[c]=[a.t.p,a.t.f,a.v,true]
      candidates.push(next)
    }
    add(choices[c],-1)
  }
  const branches=[],seen=new Set()
  for(const candidate of candidates){
    const key=candidate.map(([p,f,a])=>p*65536+word(f)*16+a).join(',')
    if(seen.has(key))continue
    seen.add(key)
    state.set(parent.memory)
    play(candidate,n)
    const y=mix(n), diff=feature(y)
    for(let j=0;j<diff.length;j++) diff[j]-=goal[j]
    let loss=(1-phase)*dot(diff,diff)+edge*costEdge(parent,y,off)
    for(const c of mutable){
      const [p,f]=candidate[c], norm=feature(pcm.subarray(c*1024,c*1024+n))
      const a=Math.sqrt(dot(norm,norm))
      const d=(f*(p===6?2:1)-row.track[c])/maxStep
      loss+=phase*(a-expected[c])**2
      loss+=(detune*Math.min(4,4*d*d)+(previous[c][0]!==p?change:0))*(.5*a*a+.5*expected[c]**2)
    }
    const score=parent.score+loss/Math.max(.00025*n,power)
    branches.push({parent,row:candidate,x:y,score,memory:state.slice(),key})
  }
  return branches
}

for(let k=0;k<plan.length;k++){
  const i=prefix.length+k,n=at(i+1)-at(i),off=at(i)-start
  const goal=feature(target.subarray(off,off+n)),power=dot(goal,goal)+1e-12
  const all=history.flatMap(p=>branches(p,k,n,off,goal,power))
  all.sort((a,b)=>a.score-b.score)
  for(const p of history) delete p.memory
  const distinct=new Set()
  history=[]
  for(const p of all){
    if(distinct.has(p.key)) continue
    distinct.add(p.key)
    history.push(p)
    if(history.length===width)break
  }
}
const frames=[],samples=new Float32Array(at(prefix.length+plan.length))
let stop=samples.length
for(let node=history[0];node;node=node.parent){
  frames.push(node.row)
  stop-=node.x.length
  samples.set(node.x,stop)
}
frames.reverse()
const meta=Buffer.from(JSON.stringify({frames,trials})),h=Buffer.alloc(4)
h.writeUInt32LE(meta.length)
fs.writeFileSync(1,Buffer.concat([h,meta,Buffer.from(samples.buffer)]))
