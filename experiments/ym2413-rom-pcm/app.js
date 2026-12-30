'use strict'
const el = id => document.getElementById(id)
const modes = {
  dense:'Dense · 44,100 Hz', dedup:'Lossless trim', adaptive:'Balanced · adaptive',
  compact:'Compact · adaptive', p3:'Sparse · 3', p6:'Sparse · 6', p10:'Sparse · 10',
  p16:'Sparse · 16', p25:'Sparse · 25',hz22050:'Fixed · 22,050 Hz',hz14700:'Fixed · 14,700 Hz',
  hz11025:'Fixed · 11,025 Hz',hz7350:'Fixed · 7,350 Hz'
}
const families={drumLite:'Drum Lite',drum:'Drum Full',smooth:'Smooth',eco:'Economy',grid:'Fixed grid'}
const rates=[16000,11025,8000,6000]
const drumFamilies=['drumLite','drum']
const rateModes=new Map()
const rateId=(family,hz)=>hz===44100?family:family+hz
for(const [id,title] of Object.entries(families)){
  const available=drumFamilies.includes(id)?[44100,...rates]:rates
  for(const rate of available){
    const key=rateId(id,rate)
    modes[key]=title+' · '+rate/1000+' kHz'
    rateModes.set(key,{family:id,rate,available})
  }
}
const bank = {fluid:'Fluid R3 GM',sgm:'SGM-V2.01',mix:'Concurrency test'}
const fmt = n => Math.round(n).toLocaleString('en-US')
const dur = n => (n/44100).toFixed(3)+' s'
const dB = n => n.toFixed(2)+' dB'
const human = n => (n/1000).toFixed(1)+' KB'
const nameOf = c => c.note.label.replace('Clean electric guitar','Clean guitar').replace('Soft grand piano','Soft piano')
const params = new URLSearchParams(location.search)
let clip = clips.find(c=>c.id===params.get('clip')) || clips[0]
let mode = Object.hasOwn(modes,params.get('mode'))?params.get('mode'):
  (clip.results.some(r=>r.id==='drumLite')?'drumLite':'adaptive')
let profile, waveMax, sound, context, gain, source, token=0
let lastLowRate=8000
const currentRates=()=>rateModes.get(mode)
const sections={kit:{suffix:'kick',mode:'drumLite'},pitched:{suffix:'piano',mode:'adaptive'}}
const native=[el('rawA'),el('rawB'),el('rawRates')]
const hasKit=c=>c.results.some(r=>r.id==='drum')
const kitPlayer=el('kitAudio')
const beforeMode=()=>hasKit(clip)?'eco6000':'p25'
function paths(){
  const family=currentRates()?.family
  return ['source/'+clip.id+'.wav',clip.id+'/'+mode+'.wav',clip.id+'/'+beforeMode()+'.wav',family?clip.id+'/'+family+'-rates.wav':null]
}
const rateButtons=document.querySelectorAll('[data-rate]')
for(const btn of rateButtons)btn.onclick=()=>{
  const current=currentRates(),rate=Number(btn.dataset.rate)
  if(current?.available.includes(rate))choose(clip,rateId(current.family,rate))
}
function switchFamily(id){
  const rate=currentRates()?.rate
  const fallback=drumFamilies.includes(id)?44100:lastLowRate
  choose(clip,rateId(id,rate && (rate!==44100 || drumFamilies.includes(id))?rate:fallback))
}
el('family').onchange=e=>switchFamily(e.target.value)
el('baseline').onclick=()=>choose(clip,'p25')
const bankButtons=document.querySelectorAll('[data-bank]')
let currentBank='fluid'
const findInstrument=id=>clips.find(c=>c.id===currentBank+'-'+id)
el('sections').hidden=!clips.some(hasKit)
function openSection({suffix,mode}){
  choose(suffix==='nine'?clips.find(c=>c.id==='nine'):findInstrument(suffix),mode)
}
el('percussion').onclick=()=>{if(!hasKit(clip))openSection(sections.kit)}
el('pitched').onclick=()=>{if(hasKit(clip))openSection(sections.pitched)}
const drumButtons=document.querySelectorAll('[data-drum]')
for(const btn of drumButtons)btn.onclick=()=>{
  const key=btn.dataset.drum
  if(drumFamilies.includes(key))switchFamily(key)
  else choose(clip,key)
}
function kitSource(){
  const path='kits/'+currentBank+'-'+el('kitMode').value+'.wav'
  if(kitPlayer.getAttribute('src')!==path)kitPlayer.src=path
  el('kitFile').href=path
  el('kitTitle').textContent='Hear all 10 hits'
}
el('kitMode').onchange=e=>{
  if(e.target.value==='reference'){stop();kitSource()}
  else choose(clip,e.target.value)
}
kitPlayer.onplay=()=>stop(kitPlayer)
kitPlayer.ontimeupdate=()=>{
  if(kitPlayer.paused)return
  let t=kitPlayer.currentTime
  for(const c of clips.filter(c=>hasKit(c)&&c.note.library===currentBank)){
    t-=c.frames/44100+.25
    if(t<0){el('kitTitle').textContent=nameOf(c);return}
  }
}
kitPlayer.onended=()=>{el('kitTitle').textContent='Hear all 10 hits'}
for(const btn of bankButtons)btn.onclick=()=>{
  const instrument=clip.id==='nine'?'piano':clip.id.split('-')[1]
  choose(clips.find(c=>c.id===btn.dataset.bank+'-'+instrument),mode)
}
for (const c of clips) {
  const n=c.note
  const btn=document.createElement('button')
  btn.innerHTML=nameOf(c)+'<small>'+(n.key?'v'+n.velocity:'9 CH')+'</small>'
  btn.dataset.id=c.id
  btn.dataset.library=n.library
  btn.dataset.section=hasKit(c)?'kit':'pitched'
  btn.onclick=()=>choose(c,mode)
  el('signals').append(btn)
  el('mobile').add(new Option(bank[n.library]+' · '+nameOf(c),c.id))
}
el('mobile').onchange=e=>choose(clips.find(c=>c.id===e.target.value),mode)
el('profile').onchange=e=>choose(clip,e.target.value)
function plot(id,peaks,color) {
  const cv=el(id), ctx=cv.getContext('2d')
  const w=cv.width=cv.clientWidth*devicePixelRatio,h=cv.height=cv.clientHeight*devicePixelRatio
  ctx.fillStyle='#ffffff10'
  for(let i=0;i<=20;i++) ctx.fillRect(w*i/20,0,1,h)
  for(let i=1;i<4;i++) ctx.fillRect(0,h*i/4,w,1)
  ctx.fillStyle=color
  const dx=w/peaks.length
  peaks.forEach((a,i)=>{
    const full=Math.max(1,h*a/waveMax*.98)
    ctx.fillRect(dx*i,(h-full)/2,Math.max(1,dx*.9),full)
  })
}
function charts(){
  waveMax=Math.max(...clip.peaks,...profile.peaks)
  plot('waveA',clip.peaks,'#83dbbf')
  plot('waveB',profile.peaks,'#ffa26e')
}
window.addEventListener('resize',charts)
function details() {
  const rows=clip.timing.map((k,i)=>{
    const n=clips.find(c=>c.id===k.id).note
    const m=profile.live?.laneMetrics[i] || profile
    const f=profile.laneRates[i]
    return '<tr><td>'+ (i+1)+' · '+bank[n.library]+' '+n.label+'</td><td>'+dur(k.on)+'</td><td>'+dur(k.off)+'</td><td>'+fmt(f.attackHz)+'</td><td>'+fmt(f.sustainHz)+'</td><td>'+fmt(f.releaseHz)+'</td><td>'+dB(m.snr)+'</td></tr>'
  })
  el('details').innerHTML='<h2>Channel activity</h2><p>Changed ROM / attenuation bytes per second. Attack covers the first 65 ms. Release runs from SF2 note-off to chip key-off.</p><div class="scroll"><table><thead><tr><th>Voice</th><th>Start</th><th>Note off</th><th>Attack</th><th>Hold</th><th>Release</th><th>SNR</th></tr></thead><tbody>'+rows.join('')+'</tbody></table></div>'+
    (clip.id==='nine'?'<p>All nine isolated renders match their concurrent lanes exactly. Peak '+dB(profile.peakDb)+'FS · '+profile.render.railSamples+' clipped samples. The WAV is the native chip mix.</p>':'<p>Active samples · '+clip.note.zones.map(z=>z.sampleName+' ('+z.loopMode+', '+z.heldWraps+' held wraps)').join(' / ')+'</p>')+
    '<p>Raw RMS '+dB(profile.rmsDb)+'FS · Correlation '+profile.corr.toFixed(5)+' · Envelope SNR '+dB(profile.envelope)+' · Error above 10 kHz '+dB(profile.hfErrorDb)+'FS at reference gain. <a href="'+clip.id+'/results.json" download>Full measurements ↓</a></p>'
}
function choose(c,k,following=false){
  clip=c
  if(!following)stop()
  const kit=hasKit(c)
  const section=kit?'kit':'pitched'
  if(!c.results.some(r=>r.id===k))k=sections[section].mode
  mode=k
  sections[section]={suffix:c.id==='nine'?'nine':c.id.split('-')[1],mode:k}
  profile=c.results.find(r=>r.id===mode)
  const current=currentRates()
  const family=current?.family
  if(current && current.rate!==44100)lastLowRate=current.rate
  const n=c.note
  const dense=c.results[0]
  const saving=(1-profile.vgz/dense.vgz)*100
  el('mobile').value=c.id
  el('profile').replaceChildren()
  if(kit)el('kitMode').replaceChildren(new Option('SF2 reference','reference'))
  for(const [id,label] of Object.entries(modes)){
    if(!c.results.some(r=>r.id===id))continue
    el('profile').add(new Option(label,id))
    if(kit)el('kitMode').add(new Option(label,id))
  }
  el('profile').value=mode
  for(const id of ['kitPanel','drumInfo','drumOptions'])el(id).hidden=!kit
  el('pitched').setAttribute('aria-pressed',!kit)
  el('percussion').setAttribute('aria-pressed',kit)
  for(const btn of drumButtons)btn.setAttribute('aria-pressed',family===btn.dataset.drum||k===btn.dataset.drum)
  el('drumCheck').href=c.id+'/drum-check.wav'
  const base=c.results.find(r=>r.id==='p25')
  const picker=el('family')
  picker.replaceChildren()
  if(!current){
    const prompt=new Option('Choose rate family','')
    prompt.disabled=true
    picker.add(prompt)
  }
  for(const [id,label] of Object.entries(families)){
    if(kit||!drumFamilies.includes(id))picker.add(new Option(label,id))
  }
  picker.value=family||''
  for(const btn of rateButtons){
    const rate=Number(btn.dataset.rate)
    btn.hidden=rate===44100&&!current?.available.includes(rate)
    btn.disabled=!current?.available.includes(rate)
    btn.setAttribute('aria-pressed',rate===current?.rate)
  }
  el('sweep').disabled=!current
  el('ratePlayer').hidden=el('sequence').hidden=!current
  if(current){
    const order=current.available.map(hz=>hz/1000).join(' → ')
    el('sweep').textContent=current.available.length===5?'▶ All five':'▶ All four'
    el('sweep').title='Play '+families[family]+' · '+order+' kHz'
    el('sequence').href=paths()[3]
    el('sequence').textContent=families[family]+' · '+order+' kHz WAV ↗'
  }else{
    el('sweep').textContent='▶ All rates'
    el('sweep').title='Choose a rate family first'
    el('sequence').removeAttribute('href')
  }
  el('baseline').setAttribute('aria-pressed',k==='p25')
  el('before').disabled=k===beforeMode()
  el('before').textContent=kit?'6 kHz → B':'P25 → B'
  el('trio').href=c.id+'/p25-eco-smooth.wav'
  const writes=fmt(profile.writesSec)+' writes/s'+(c.id==='nine'?' total':'')
  el('strategy').textContent=profile.fullBand?
    '44,100 Hz PCM · Full-band transients · '+(k==='drumLite'?'Economical decay':'Detailed decay')+' · '+writes:
    profile.sourceRate?
    fmt(profile.sourceRate)+' Hz PCM · '+fmt(profile.cutoffHz)+' Hz FIR cutoff · '+(family==='grid'?'fixed timing':'adaptive timing')+' · '+writes:
    'Fixed profile · Choose a rate family to compare input rates · '+writes
  const diff=profile.trebleDb-base.trebleDb
  el('treble').textContent='4–16 kHz'+(profile.trebleRegion==='sustain'?' in sustain':'')+' · '+profile.trebleDb.toFixed(1)+' dBr'+
    (k==='p25'?'':(' · '+Math.abs(diff).toFixed(1)+' dB '+(diff<=0?'below':'above')+' P25'))
  if(n.library!=='mix')currentBank=n.library
  if(kit){
    const delta=Number(profile.trebleDelta.toFixed(2))
    el('treble').textContent='4–16 kHz · '+(delta>0?'+':'')+dB(delta)+' vs SF2 · High-band SNR '+dB(profile.trebleSnr)
    el('kitMode').value=k
    kitSource()
  }
  for(const b of bankButtons)b.setAttribute('aria-pressed',b.dataset.bank===currentBank)
  for(const b of el('signals').querySelectorAll('button')) {
    b.hidden=(b.dataset.section==='kit')!==kit || (b.dataset.library!=='mix' && b.dataset.library!==currentBank)
    b.classList.toggle('active',b.dataset.id===c.id)
    b.setAttribute('aria-pressed',b.dataset.id===c.id)
  }
  el('title').textContent=n.label
  document.title=n.label+' · YM2413 ROM PCM'
  el('meta').textContent=clip.id==='nine'?'One YM2413 · Two banks · Nine staggered starts, 61 ms apart':bank[n.library]+' · Bank '+n.bank+' / Program '+n.program+' · Key '+n.key+' · Velocity '+n.velocity+' · Held '+n.duration.toFixed(2)+' s'
  el('quality').textContent='emu2413 · '+modes[mode]
  el('clock').textContent=dur(c.frames)
  charts()
  el('metrics').innerHTML=[['Replay SNR',dB(profile.snr)],['VGZ size',human(profile.vgz)],['VGZ / min',profile.vgzMBmin.toFixed(2)+' MB'],[saving<0?'Larger than dense':'Saved vs dense',Math.abs(saving).toFixed(1)+'%']].map(([x,y])=>'<div><small>'+x+'</small><b>'+y+'</b></div>').join('')
  const [a,b,,reel]=paths()
  el('pair').href=c.id+'/balanced-ab.wav'
  el('pair').target='_blank'
  native.forEach((player,i)=>{
    const url=[a,b,reel][i]
    if(!url)player.removeAttribute('src')
    else if(player.getAttribute('src')!==url)player.src=url
  })
  el('downloads').innerHTML=[['A WAV',a],['B WAV',b],['VGM',b.replace('.wav','.vgm')],['VGZ',b.replace('.wav','.vgz')]].map(([title,href])=>'<a download="'+c.id+'-'+(href===a?'sf2.wav':href.split('/')[1])+'" href="'+href+'">'+title+' ↓</a>').join('')
  el('versions').replaceChildren()
  const max=Math.max(...c.results.map(r=>r.vgz))
  const priority=r=>r.fullBand?3:kit&&r.id==='eco6000'?2:r.sourceRate?1:0
  const ordered=[...c.results].sort((a,b)=>priority(b)-priority(a))
  for(const r of ordered){
    const tr=document.createElement('tr')
    tr.classList.toggle('active',r.id===k)
    tr.innerHTML='<td><button>'+modes[r.id]+'</button></td><td>'+r.vgzMBmin.toFixed(2)+' MB<i style="width:'+r.vgz/max*87+'%"></i></td><td>'+r.vgmMBmin.toFixed(2)+' MB</td><td>'+fmt(r.writesSec)+'</td><td>'+r.trebleDb.toFixed(1)+' dBr</td>'+[r.lowSnr,r.snr,r.attack,r.release,r.spectrum].map(x=>'<td>'+dB(x)+'</td>').join('')
    tr.onclick=()=>{choose(c,r.id);document.querySelector('.workspace').scrollIntoView({block:'nearest'})}
    el('versions').append(tr)
  }
  details()
  if(location.protocol!=='file:') history.replaceState(null,'','?clip='+clip.id+'&mode='+mode)
}
function monitor(side,maximum) {
  if(!el('match').checked)return 1
  if(!gain) return side===0?clip.gain/clip.referenceScale:1
  // Constant gain for each file, using the same reference scale on both.
  return .77/(maximum/10000)/(side===0?clip.referenceScale:clip.gain)
}
function stop(keep=null){
  token++
  if(sound) {sound.onended=null;sound.pause()}
  for(const player of native) if(player!==keep)player.pause()
  if(kitPlayer!==keep)kitPlayer.pause()
  for(const id of ['a','b','ab','before','sweep'])el(id).classList.remove('active')
  el('state').textContent='Ready · '+dur(clip.frames)
  el('cursor').style.display='none'
  if(clip)el('clock').textContent=dur(clip.frames)
}
function followRates(t){
  const selection=currentRates()
  if(!selection)return t
  // Each section is the complete replay followed by a 250 ms gap.
  const step=clip.frames/44100+.25
  const i=Math.min(selection.available.length-1,Math.floor(t/step))
  const current=rateId(selection.family,selection.available[i])
  if(mode!==current)choose(clip,current,true)
  el('state').textContent=(i+1)+' / '+selection.available.length+' · '+modes[current]
  return Math.min(clip.frames/44100,t-i*step)
}
function play(which) {
  stop()
  const ticket=token
  const sequence=[[0],[1],[0,1],[2,1],[3]][which]
  const selection=currentRates()
  if(which===4 && !selection)return
  const series=selection?.available.map(rate=>rateId(selection.family,rate))
  const compare=which===4?series:which===3?[beforeMode(),mode]:[mode]
  const peak=Math.max(...clip.peaks,...compare.flatMap(id=>clip.results.find(r=>r.id===id).peaks))
  if(!sound){
    sound=new Audio()
    if(location.protocol!=='file:' && window.AudioContext){
      context=new AudioContext()
      gain=context.createGain()
      source=context.createMediaElementSource(sound)
      source.connect(gain).connect(context.destination)
    }
  }
  if(context)context.resume()
  function run(index){
    if(ticket!==token)return
    const side=sequence[index]
    const label=['A','B',hasKit(clip)?'6 kHz':'P25','all rates'][side]
    el('a').classList.toggle('active',!side)
    el('b').classList.toggle('active',side===1)
    el('ab').classList.toggle('active',which===2)
    el('before').classList.toggle('active',which===3)
    el('sweep').classList.toggle('active',which===4)
    const boost=monitor(side,peak)
    if(gain)gain.gain.value=boost
    else sound.volume=boost
    el('state').textContent='Playing '+label+' · '+(el('match').checked?'matched':'raw')
    sound.src=paths()[side]
    sound.onended=()=>{
      if(index+1<sequence.length)run(index+1)
      else if(el('repeat').checked)run(0)
      else stop()
    }
    sound.play().catch(err=>{
      if(ticket===token){
        stop()
        el('native').open=true
        el('state').textContent=err.name==='NotAllowedError'?
          (which===4?'Press play on All rates below.':'Click a native player below to start audio.'):err.message
      }
    })
  }
  function tick(){
    if(ticket!==token)return
    let t=sound.currentTime
    if(which===4 && !sound.paused)t=followRates(t)
    const cv=el('waveA'), cur=el('cursor')
    cur.style.display='block'
    cur.style.left=(cv.offsetLeft+cv.clientWidth*Math.min(1,t*44100/clip.frames))+'px'
    el('clock').textContent=t.toFixed(2)+' / '+dur(clip.frames)
    requestAnimationFrame(tick)
  }
  run(0)
  tick()
}
el('match').onchange=()=>{if(sound&&!sound.paused){stop()}}
el('a').onclick=()=>play(0)
el('b').onclick=()=>play(1)
el('ab').onclick=()=>play(2)
el('before').onclick=()=>play(3)
el('sweep').onclick=()=>play(4)
el('stop').onclick=()=>stop()
for(const player of native)player.onplay=()=>stop(player)
el('rawRates').ontimeupdate=e=>{
  if(!e.target.paused)followRates(e.target.currentTime)
}
el('rawRates').onended=()=>stop()
document.addEventListener('keydown',e=>{
  if(e.repeat||e.altKey||e.ctrlKey||e.metaKey||['INPUT','SELECT','AUDIO'].includes(e.target.tagName))return
  if(e.code==='Space'){e.preventDefault();play(2)}
  if(e.code==='KeyA')play(0)
  if(e.code==='KeyB')play(1)
  if(e.code==='Escape')stop()
})
choose(clip,mode)
