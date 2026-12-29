import {openInstrument,voiceEdits,instrumentName,instrumentFilename,songInstruments,movePriority} from './instrument.js'
import {rememberSong,restoreSong,rememberInstrument,preferredInstrument,lastChannel,versionChain} from './session.js'
import {Transport,listen,volume,silence,pressChip} from './audio.js'
import {fixedNoteMidi} from './opll.js'
import {Roll,$,colors,pitch,name,stamp,clamp,slotAt,channelCount,mixMask,selectChannels} from './roll.js'
import {arrangeDocks,composeDocks} from './dock.js'

const logoPicker=$('#logo-picker')
function selectLogo(key){
 const buttons=[...logoPicker.querySelectorAll('[data-logo]')]
 const selected=buttons.find(b=>b.dataset.logo===key)||buttons[0]
 $('#brand-icon').src=selected.querySelector('img').src
 for(const b of buttons)b.setAttribute('aria-pressed',String(b===selected))
}
try{selectLogo(localStorage.getItem('vgm-studio.logo'))}catch{selectLogo('b')}
logoPicker.onclick=e=>{
 const option=e.target.closest('[data-logo]')
 if(!option)return
 selectLogo(option.dataset.logo)
 try{localStorage.setItem('vgm-studio.logo',option.dataset.logo)}catch{}
 logoPicker.hidePopover()
}

const paths={
 tracks:'M3 5h7v3H3z M13 5h8M3 12h4m3-1h11v3H10z M3 17h12v3H3z M18 18h3',
 grid:'M3 3h7v7H3z M14 3h7v7h-7z M3 14h7v7H3z M14 14h7v7h-7z',
 spark:'m10 3 2.3 6.7L19 12l-6.7 2.3L10 21l-2.3-6.7L1 12l6.7-2.3z M19 2v6m-3-3h6',
 undo:'M9 5 4 10l5 5M4 10h11a6 6 0 0 1 0 12',redo:'m15 5 5 5-5 5m5-5H9a6 6 0 0 0 0 12',
 download:'M12 3v12m-5-5 5 5 5-5 M4 16v5h16v-5',down:'m6 9 6 6 6-6',
 play:'M6 4v16l13-8z',stop:'M5 5h14v14H5z',pause:'M6 5h4v14H6z M14 5h4v14h-4z',
 prev:'M5 4v16m14-1L8 12l11-7z',loop:'m16 2 4 4-4 4m4-4H7a4 4 0 0 0-4 4v2m5 10-4-4 4-4m-4 4h13a4 4 0 0 0 4-4v-2',
 speaker:'M3 9h4l5-5v16l-5-5H3zM16 8q4 4 0 8m3-11q6 7 0 14',
 keys:'M2 4h20v16H2zM7 4v10m1-10v10m8-10v10m1-10v10M12 4v16',
 mouse:'m4 3 16 9-7 2-3 7z',pen:'m4 16 13-13 4 4-13 13-5 1z M14 6l4 4',
 quant:'M5 3v18m14-18v18M9 8l4 4-4 4m4-4H7',
 plus:'M4 12h16M12 4v16',minus:'M4 12h16',expand:'M3 9V3h6m6 0h6v6M3 15v6h6m6 0h6v-6',
 keyboard:'M2 5h20v14H2zM6 9h1m3 0h1m3 0h1m3 0h1M7 15h10',
 close:'M5 5l14 14M19 5 5 19',sliders:'M3 6h4m4 0h10M3 12h9m4 0h5M3 18h3m4 0h11M7 4h4v4H7zM12 10h4v4h-4zM6 16h4v4H6z',
 folder:'M3 5h7l2 3h9v12H3z',trash:'M4 6h16M6 6l1 14h10l1-14M9 6V3h6v3'
}
function icon(k){
 return `<svg width="16" height="16" viewBox="0 0 24 24" fill="${['play','pause','stop','prev'].includes(k)?'currentColor':'none'}" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="${paths[k]}"/></svg>`
}
document.querySelectorAll('[data-icon]').forEach(el=>el.insertAdjacentHTML('afterbegin',icon(el.dataset.icon)))
const esc=x=>String(x).replaceAll('&','&amp;').replaceAll('<','&lt;').replaceAll('>','&gt;').replaceAll('"','&quot;')
const presets=['User','Violin','Guitar','Piano','Flute','Clarinet','Oboe','Trumpet','Organ','Horn','Synthesizer','Harpsichord','Vibraphone','Synth Bass','Acoustic Bass','Electric Guitar']
const origins={fur:'Manual',rom:'ROM Match',link:'Linked layer',exact:'Library',nearest:'Similar patch',override:'Edited',fui:'Furnace'}
let toastId
function toast(e){
 const el=$('#toast')
 el.textContent=e?.name==='NotAllowedError'?'Audio was blocked. Click Play or Audition directly in the browser.':e.message||e;el.hidden=false
 clearTimeout(toastId);toastId=setTimeout(()=>el.hidden=true,4200)
}
async function request(url,data,raw=false,signal){
 const binary=data instanceof Blob
 const r=await fetch('/api/'+url,data?{method:'POST',signal,headers:{'Content-Type':binary?'application/octet-stream':'application/json'},body:binary?data:JSON.stringify(data)}:{signal})
 if(!r.ok)throw Object.assign(Error((await r.json()).error||r.statusText),{status:r.status})
 return raw?r.arrayBuffer():r.json()
}
function download(data,filename){
 const a=document.createElement('a')
 a.href=URL.createObjectURL(new Blob([data]));a.download=filename;a.click()
 setTimeout(()=>URL.revokeObjectURL(a.href),2000)
}
const codec={
 onLibrary:file=>request('instruments'+(file?'?file='+encodeURIComponent(file):'')),
 onDecode:file=>request('decode',file),
 onEncode:async voice=>download(await request('encode',{voice},true),instrumentFilename(voice)),
 onAudition:(voice,midi=69,hz=60)=>{
   return pressChip(voice,midi,hz,signal=>request('audition-trace',{voice,midi:fixedNoteMidi(voice)??midi,hz},true,signal),toast)
 }
}
let S={id:'01',ch:0,channels:[0],refBpm:120,selected:new Set(),busy:false},roll,t,composer
const api=(kind,extra='')=>kind+'?id='+S.id+'&revision='+S.revision+'&version='+S.version+extra
const notes=()=>S.view.channels[S.ch].notes
const visible=()=>notes().filter(n=>n.baseEnd>n.baseStart)
const selected=()=>notes().filter(n=>S.selected.has(n.index))
const key=n=>(S.ch+1)+':'+n.index
const env=()=>S.view.voices[S.slot]
const signed=x=>(x>0?'+':'')+ +x.toFixed(1)+' ¢'
const effectNames={vibrato:'Vibrato',bend:'Bend',slide:'Slide',pitch:'Pitch change'}
function expressionInfo(n){
 const effects=n.effects||[], ratio=t.mode==='target'?S.tempo:1
 const tuning=(n.attack===false?' · Legato':'')+(n.fineCents?' · Fine tune '+signed(n.fineCents):'')+
   (n.registerOffset?' · Chip key '+name(n.midi+n.registerOffset):'')
 return `<div class="name mono">${name(pitch(n))} <small>Base pitch ${tuning}</small></div>`+
 effects.map(fx=>{
   const detail=fx.type==='vibrato'
     ?`${(fx.rateHz*ratio).toFixed(2)} Hz ±${+fx.depthCents.toFixed(1)} ¢`
     :fx.type==='slide'?`→ ${name(pitch(n)+Math.round(fx.targetCents/100))} ${signed(fx.deltaCents)}`:signed(fx.deltaCents)
   return `<div class="fxInfo"><div class="row"><b>${effectNames[fx.type]}</b><div class="spacer"></div><span class="mono">${detail}</span></div><small>After onset ${Math.round(fx.start/(44.1*ratio))} ms${fx.end>fx.start?' · Duration '+Math.round((fx.end-fx.start)/(44.1*ratio))+' ms':''} · KC / KF</small></div>`
 }).join('')
}
function noteEnvelope(n){
 const levels=n.volumeCurve
 if(!levels?.length)return ''
 const width=n.baseEnd-n.baseStart
 const path=levels.map(([at,v],i)=>(i?'H'+100*at/width+'V':'M0 ')+(16-v)).join(' ')+'H100'
 const label=levels.map(([,v])=>v).join(' → ')
 return `<div class="noteEnvelope"><div class="row"><small>Volume envelope</small><div class="spacer"></div><small>${label}</small></div>
 <svg viewBox="0 0 100 17" preserveAspectRatio="none" role="img" aria-label="Volume envelope ${label}">
 <path d="${path}V17H0Z" fill="var(--ch)" opacity=".12"/>
 <path d="${path}" fill="none" stroke="var(--ch)" stroke-width="1.5" vector-effect="non-scaling-stroke"/></svg>
 <div class="row">${levels.map(([at,v],j)=>`<label>+${(at/44100/S.tempo).toFixed(2)}s<input aria-label="Envelope level ${j+1}" type="number" min="0" max="15" value="${v}"></label>`).join('')}</div></div>`
}
function findExpression(n){
 if(!n)return
 choose(n,false)
 if(n.volumeCurve?.length){
   roll.span=Math.min(t.total,Math.max(44100,Math.round((n.baseEnd-n.baseStart)*1.25)))
   roll.from=clamp(n.baseStart-roll.span*.1,0,t.total-roll.span)
 }else if(n.baseStart<roll.from||n.baseEnd>roll.from+roll.span){
   roll.span=Math.min(t.total,Math.max(roll.span,(n.baseEnd-n.baseStart)*1.25))
   roll.from=clamp(n.baseStart-roll.span*.1,0,t.total-roll.span)
 }
 roll.hold(false)
 roll.fit()
 if(pitch(n)>roll.high||pitch(n)<=roll.high-roll.rows)roll.high=clamp(pitch(n)+Math.floor(roll.rows/2),roll.rows-1,127)
 roll.paint()
}
function label(slot,side=t.mode){
 const row=S.view.voices[slot],v=row?.[side]
 if(!row)return 'Empty'
 if(S.archive&&side==='target')return 'Archived audio'
 if(!v)return 'No matching channel'
 return instrumentName(v.name)||(side==='source'?'Untagged':presets[v.opllPreset]||'Untagged')
}
function status(text){
 $('#status').textContent=text||'Ready'
 document.body.classList.toggle('busy',(S.busy&&!t?.switching)||!!t?.busy)
}
function controls(){
 if(!t)return
 $('#play').innerHTML=icon(t.requested?'pause':'play')
 $('#play').setAttribute('aria-pressed',String(t.requested))
 $('#play').setAttribute('aria-busy',String(t.requested&&!t.src))
 $('#loop').classList.toggle('hot',t.loop)
 $('#loop').setAttribute('aria-pressed',String(t.loop))
 $('#clearRange').hidden=!t.range
 $('#modes').querySelectorAll('button').forEach(b=>b.classList.toggle('active',b.dataset.mode===t.mode))
 if(!S.view)return
 const sec=t.mode==='target'?S.tempo:1
 $('#loop').title=(t.range?'Loop selection':t.loopPoint>0&&t.loopPoint<t.total?'Loop from '+stamp(t.loopPoint/sec):'Loop full song')+' (L)'
 $('#bpm').textContent=+(S.refBpm*sec).toFixed(2)
 $('#duration').textContent='/ '+stamp(t.total/sec)
 const w=(S.view.warnings||[]).filter(message=>!message.startsWith('YM2413 preset 00 is shared during overlaps.'))
 const version=versionEdge(S)+(S.archive?' · Audio archive':S.comparison?' · Edit to branch · Current v'+S.workingVersion:' · Current')
 $('#version').disabled=S.busy
 status(t.requested&&!t.src?'Starting playback · '+stamp(t.offset/sec):S.busy&&!t.switching?'Loading project…':t.src?'Playing · '+(t.mode==='target'?'YM2413 · '+version:'YM2151'):version+' '+(w.length&&!S.archive?String(w[0]).slice(0,64):S.label))
}
t=new Transport(controls,toast)
t.url=mode=>mode==='source'?'/api/live?id='+S.id+'&mode=source':'/api/'+api('live','&mode=target')
t.onPreview=(live,error)=>{
 const el=$('#previewEngine')
 el.classList.toggle('live',!!live)
 el.textContent=error?'WASM error':live?'A+B \u00b7 WASM':'WASM \u2026'
 el.title=error?.message||'YM2151 + YM2413 \u00b7 Real-time libvgm synthesis in AudioWorklet'
 if(error)console.error('Real-time playback',error)
}
t.neighborUrl=()=>{
 const v=S.comparison?S.workingVersion:S.baseVersion
 return v?'/api/live?id='+S.id+'&version='+v+'&revision='+S.revision:null
}
function updateCursor(){
 if(S.view&&!$('#studio').hidden){
   const p=t.position
   const moved=p!==S.lastPosition||(!S.lastPlaying&&!!t.src)
   S.lastPlaying=!!t.src
   if(!t.src)playingChoice=null
   if(!moved&&t.mode===S.lastMode&&S.lastTempo===S.tempo&&!deferredFollow)return
   S.lastPosition=p;S.lastMode=t.mode;S.lastTempo=S.tempo
   updateTrackNames(p)
   if(moved||deferredFollow)followInspector(S.trackSlots[S.ch])
   if(t.src)roll.follow(true,p)
   roll.cursor()
   $('#clock').textContent=stamp(p/(t.mode==='target'?S.tempo:1))
   $('#sample').textContent=p.toLocaleString('en-US')+' smp · 44.1 kHz'
 }
}
function animate(){updateCursor();requestAnimationFrame(animate)}
// Background WebViews may throttle animation frames. The playback clock remains Web Audio.
setInterval(()=>{if(t.src)updateCursor()},180)
function mainSlot(i,p=t.position){
 return slotAt(S.view.channels[i].notes,p)
}
// A manual choice stays usable until the next patch change during playback.
// While stopped, only a new seek or playback start resumes following.
let playingChoice=null,deferredFollow=false
const activeInstrumentControl='#inspector :is(#preset,#instrumentSlot,#instrumentGain,#instrument,#test,[data-slot]):is(:active,:open)'
function followInspector(slot){
 deferredFollow=false
 if(!slot||slot===playingChoice)return
 playingChoice=null
 if(slot===S.slot||editor())return
 if(S.busy||document.querySelector(activeInstrumentControl)){
   deferredFollow=true
   return
 }
 S.slot=slot
 refreshInstrument()
}
function updateTrackNames(position){
 // Keep the mixer controls and any open instrument draft intact during playback.
 S.trackNames?.forEach((el,i)=>{
   const slot=mainSlot(i,position)
   if(slot===S.trackSlots[i])return
   S.trackSlots[i]=slot
   el.textContent=el.title=label(slot)
 })
}
function drawTracks(){
 const el=$('#tracks')
 const position=t.position
 const lanes=S.view.channels.slice(0,channelCount(t.mode))
 el.style.setProperty('--lanes',lanes.length)
 S.trackSlots=lanes.map((_,i)=>mainSlot(i,position))
 el.innerHTML='<div class="row">Track / Patch<div class="spacer"></div>Mix</div>'+lanes.map((c,i)=>{
   const text=label(S.trackSlots[i])
   return `<div class="row ${S.channels.includes(i)?'sel':''} ${i===S.ch?'current':''}" data-ch="${i}" style="--ch:${colors[i]}"><b title="Ctrl + click to include or remove this channel">FM ${i+1}</b><span class="trackname" title="${esc(text)}">${esc(text)}</span>${['M','S'].map((m,j)=>`<button aria-label="FM${i+1} ${j?'Solo':'Mute'}" title="FM${i+1} ${j?'Solo':'Mute'}" aria-pressed="${!!((j?S.solo:S.mute)&1<<i)}" data-mix="${m}">${m}</button>`).join('')}</div>`
 }).join('')
 S.trackNames=el.querySelectorAll('.trackname')
 el.onclick=e=>{
   const r=e.target.closest('[data-ch]')
   if(!r)return
   const i=+r.dataset.ch
   if(e.target.dataset.mix){
     clearInstrumentSolo()
     if(e.target.dataset.mix==='M')S.mute^=1<<i
     else S.solo^=1<<i
     mix()
   }else channel(i,e.ctrlKey||e.metaKey)
 }
 el.ondblclick=e=>{if(!e.ctrlKey&&!e.metaKey&&e.target.tagName!=='BUTTON'&&env())editInstrument()}
}
function mix(){
 t.setMask(mixMask(t.mode,S.mute,S.solo))
 for(const b of document.querySelectorAll('[data-mix]')){
   const i=+b.parentElement.dataset.ch,m=b.dataset.mix
   const on=!!((m==='S'?S.solo:S.mute)&1<<i)
   b.setAttribute('aria-pressed',on)
 }
 roll.paint()
}
function channel(i,toggle=false,keep=false,at=t.position){
 if(keep&&!toggle&&editor()){
   roll.fit();roll.paint()
   return
 }
 if(keep&&!toggle&&S.channels.includes(i))S.ch=i
 else Object.assign(S,selectChannels(S.channels,S.ch,i,toggle))
 playingChoice=null
 const current=mainSlot(S.ch,at)
 S.slot=editor()?preferredInstrument(S,current):current
 S.selected.clear()
 roll.fit();drawTracks();inspect();roll.paint()
 followVoice()
}
function choose(n,append,ch=S.ch){
 if(ch!==S.ch){
   S.ch=ch;S.selected.clear();drawTracks()
 }
 if(!append)S.selected.clear()
 if(n){
   if(S.selected.has(n.index))S.selected.delete(n.index)
   else S.selected.add(n.index)
   if(!editor()){
     S.slot=n.slot
     playingChoice=t.src?mainSlot(S.ch):null
   }
   else if(+editor().dataset.channel!==S.ch)S.slot=preferredInstrument(S,n.slot)
 }
 inspect();roll.paintPiano()
 followVoice()
}
function graph(v){
 const seq=v.macros[0].val
 const a=seq.length?seq:v.macros[3].val
 if(!a.length)return ''
 const width=240/a.length
 return `<div class="macro"><div class="row">${seq.length?'Volume macro · VOL':'Preset macro · WAVE'}<span class="mono">${a.length} STEPS</span></div><svg viewBox="0 0 240 48" preserveAspectRatio="none">${[0,12,24,36,47].map(y=>`<path d="M0 ${y}h240" stroke="#ffffff11"/>`).join('')}${a.map((n,i)=>{let h=clamp(n*3,1,46);return `<rect x="${i*width}" y="${48-h}" width="${Math.max(1,width-2)}" height="${h}" fill="var(--ch)" opacity=".67" rx="1"/>`}).join('')}</svg></div>`
}
const gainText=steps=>(steps>0?'+':'')+steps
function mixFader(id,label,steps){
 return `<label>${label}<input aria-label="${label}" type="range" id="${id}" min="-15" max="15" value="${steps}"><output for="${id}">${gainText(steps)}</output></label>`
}
let assigning=false
function currentBank(){
 return !S.archive&&t.mode==='target'?songInstruments(S.view,S.slot):null
}
async function assignInstrument(id){
 const bank=currentBank(),slot=S.slot
 if(!bank||assigning||id===bank.id||S.busy)return
 const item=bank.rows.find(row=>row.id===id)
 if(!item&&id!=='copy')return
 const action=item?'Assign '+item.name:'Make '+bank.current.name+' unique'
 assigning=true
 try{
   await commit([{op:'assignInstrument',slot,instrumentId:id}],action+' · FM'+(S.ch+1))
 }finally{assigning=false}
}
function channelSettings(box){
 const ch=S.ch+1,order=S.view.customPriority||[1,2,3,4,5,6,7,8,9]
 const rank=order.indexOf(ch)+1
 const slots=Object.keys(S.view.voices).filter(k=>k.startsWith('ch'+ch+'ins'))
 const held=slots.filter(k=>S.view.followSlots?.includes(k)).length
 const mode=!held?'RESUME':held===slots.length?'FOLLOW':'MIXED'
 const conflict=S.view.warnings?.find(w=>typeof w==='string'&&w.includes('preset 00'))
 const result=conflict?.match(/sample (\d+), FM(\d+) over FM(\d+)/)
 const warning=result?'Overlap at '+stamp(Number(result[1]))+' · FM'+result[2]+' takes priority over FM'+result[3]:conflict
 const above=order.slice(0,rank-1).map(i=>'FM'+i).join(', ')
 const hint=!above?'First priority while using preset 00.':
   mode==='FOLLOW'?'Follow the winning patch until key-off.':
   mode==='RESUME'?'Restore this patch when higher priorities release.':'Individual slots have different overlap rules.'
 box.innerHTML=`<div class="row"><b>Channel settings</b><code>P00 · FM${ch} · #${rank} · ${mode}</code></div>
   <div class="priorityControls">
    <label title="1 has first choice of custom preset 00">Priority<select aria-label="FM${ch} Custom priority">${order.map((_,i)=>`<option value="${i}" ${i+1===rank?'selected':''}>${i+1}</option>`).join('')}</select></label>
    <label>Overlap<select aria-label="FM${ch} overlap behavior">${mode==='MIXED'?'<option selected disabled>Mixed</option>':''}<option value="RESUME" ${mode==='RESUME'?'selected':''}>Resume</option><option value="FOLLOW" ${mode==='FOLLOW'?'selected':''}>Follow</option></select></label>
   </div>
   <small title="${order.map(i=>'FM'+i).join(' → ')}">${above?'Below '+above+'. ':''}${hint}</small>
   ${warning?`<div class="priorityWarning">${esc(warning)}</div>`:''}`
 const [priority,overlap]=box.querySelectorAll('select')
 priority.onchange=()=>{
   const channels=movePriority(order,ch,+priority.value)
   commit([{op:'customPriority',channels}],'P00 · '+channels.map(n=>'FM'+n).join(' > '))
 }
 overlap.onchange=()=>commit([{op:'channelFollow',channel:ch,enabled:overlap.value==='FOLLOW'}],
   'P00 · FM'+ch+' · '+overlap.value)
}
function pickInstrument(slot){
 if(!S.view.voices[slot]||editor())return
 playingChoice=t.src?mainSlot(S.ch):null
 S.slot=slot
 rememberInstrument(S)
 if(S.selected.size){
   S.selected.clear()
   inspect();roll.paintPiano()
 }else refreshInstrument()
}
// Update the existing controls without rebuilding the note editor or refetching registers.
function refreshInstrument(){
 const row=env(),v=row?.target,select=$('#instrumentSlot')
 if(S.channels.length===1)$('#pianoTitle').textContent='FM '+(S.ch+1)+' · '+label(S.slot)
 if(!select||!v)return
 const pool=currentBank()
 select.value=pool?pool.id:S.slot
 select.title=pool?pool.current.label:label(S.slot)
 if(pool){
   $('#poolUsage').textContent=(pool.shared?'Shared · ':'Used by ')+pool.current.usage
   $('#poolUsage').classList.toggle('shared',pool.shared)
 }
 $('#instrumentOrigin').textContent=S.archive?'Listen only':origins[row.origin]||'YM2413'
 for(const b of document.querySelectorAll('#inspector [data-slot]')){
   const active=b.dataset.slot===S.slot
   b.classList.toggle('on',active)
   b.setAttribute('aria-pressed',String(active))
 }
 if(S.archive)return
 const wave=v.macros[3].val
 $('#presetWave').textContent=wave.length?'WAVE '+wave.slice(0,8).join(' → '):''
 $('#preset').value=String(presetsPending.get(S.slot)??v.opllPreset)
 $('#instrumentGraph').innerHTML=graph(v)
 const gain=$('#instrumentGain')
 gain.value=S.instrumentGain?.[S.slot]??0
 gain.nextElementSibling.textContent=gainText(+gain.value)
}
function inspect(){
 const pool=currentBank()
 const el=$('#inspector'), row=env(), v=row?.target, i=S.ch, ns=selected(), n=ns[0],slots=Object.keys(S.view.voices).filter(k=>k.startsWith('ch'+(i+1)+'ins'))
 for(const note of notes())if((note.added||note.sourceChannel)&&!slots.includes(note.slot))slots.push(note.slot)
 if(S.slot&&!slots.includes(S.slot))slots.push(S.slot)
 const firstFx=visible().find(n=>n.effects?.length)
 const volumeFx=t.mode==='target'&&visible().find(n=>n.volumeCurve?.length)
 const title=$('#pianoTitle')
 title.classList.toggle('multi',S.channels.length>1)
 if(S.channels.length>1){
   title.innerHTML=S.channels.map(ch=>`<button style="--ch:${colors[ch]}" title="Edit FM ${ch+1}" aria-pressed="${ch===i}">${ch+1}</button>`).join('')
   title.querySelectorAll('button').forEach((b,j)=>b.onclick=e=>channel(S.channels[j],e.ctrlKey||e.metaKey,true))
 }
 el.style.setProperty('--ch',colors[i])
 el.innerHTML=`<div class="ipart">
 <div class="row"><b>Instrument</b><div class="spacer"></div><span class="chip" style="color:var(--ch)">FM ${i+1}</span></div>
 ${!v?'<p class="muted">No instrument on this channel.</p>':`
 <div class="row slotRow"><small id="instrumentOrigin"></small><div class="spacer"></div>
 <div class="slots">${slots.map((k,j)=>`<button data-slot="${esc(k)}" title="${esc(label(k))}">${String(j+1).padStart(2,'0')}</button>`).join('')}</div></div>
 ${pool?`<select id="instrumentSlot" aria-label="Song instrument">${pool.rows.map(r=>`<option value="${r.id}">${esc(r.label)}</option>`).join('')}</select>
 <div class="row bankUsage"><small id="poolUsage"></small><button id="copyInstrument" title="Create an independent instrument for this slot">Make unique</button></div>`:
 `<select id="instrumentSlot" aria-label="FM${i+1} instrument">${slots.map(k=>`<option value="${esc(k)}">${esc(label(k))}</option>`).join('')}</select>`}
 ${S.archive?'<p class="muted archiveInfo">Audio archive only. The roll shows original notes.</p>':`<label for="preset">YM2413 preset <span class="mono" id="presetWave"></span></label>
 <select id="preset" title="Switch preset and clear the existing WAVE macro">${presets.map((p,j)=>`<option value="${j}">${String(j).padStart(2,'0')} &nbsp; ${p}</option>`).join('')}</select>
 <div id="instrumentGraph"></div>
 <div class="row"><button class="wide" id="instrument">${icon('sliders')} ${S.archive?'View instrument':'Edit instrument'}</button><button id="test" title="Audition" style="margin-top:10px">${icon('play')}</button></div>`}`}
 </div>
 <div class="ipart mixLevels" ${S.archive?'hidden':''}>
 <div class="row"><b>YM2413 mix</b><div class="spacer"></div><small>Steps · FM ${i+1}</small></div>
 ${v?mixFader('instrumentGain','Instrument gain',S.instrumentGain?.[S.slot]??0):''}
 ${mixFader('gain','Track gain',S.gain[i])}</div>
 ${pool?'<div class="ipart priorityPanel"></div>':''}
 <div class="ipart"><div class="row"><b>Note</b><div class="spacer"></div><small>${ns.length?ns.length+' selected':visible().length+' notes'}</small></div>
 ${volumeFx&&!n?.volumeCurve?.length?`<button class="wide" id="findVolumeFx">Volume FX · ${stamp(volumeFx.baseStart/S.tempo)} ↗</button>`:''}
 ${n?`${expressionInfo(n)}
 <label>Start · samples <input id="start" type="number" value="${n.baseStart}"></label>
 <label>Duration · samples <input id="len" type="number" value="${n.baseEnd-n.baseStart}"></label>
 <label>Volume <input id="velocity" type="range" min="0" max="15" value="${n.volume}"><output>${n.volume}</output></label>
 ${t.mode==='target'?noteEnvelope(n):''}
 <div class="row"><button id="lower">− semitones</button><button id="raise">+ semitones</button><div class="spacer"></div><button id="del" title="Delete">${icon('trash')}</button></div>
 <p class="info" id="registers"></p>`:`${firstFx?`<button class="wide" id="findFx">View ${name(pitch(firstFx))} · ${effectNames[firstFx.effects[0].type]} ↗</button>`:''}<p class="muted" style="margin:10px 0">Click a note to inspect pitch and registers. Drag to move or transpose. Double-click empty space to add a note.</p>`}</div>
 <div class="ipart"><h3>Chip mapping</h3><div class="row"><span class="chip">YM2151</span> → <span class="chip">YM2413</span></div><p class="muted" style="margin-top:8px">4 → 2 operators · 8 → 9 channels<br>DT2 and D2R have no direct equivalent.</p>
 ${S.candidate&&!S.archive&&S.version===1?'<button class="wide" id="autoMix">Apply reference mix</button>':''}</div>`
 if(S.archive)el.querySelectorAll('input,select:not(#instrumentSlot),#lower,#raise,#del').forEach(el=>el.disabled=true)
 refreshInstrument()
 el.querySelectorAll('[data-slot]').forEach(b=>b.onclick=()=>pickInstrument(b.dataset.slot))
 if(pool){
   $('#instrumentSlot').onchange=e=>assignInstrument(e.target.value)
   $('#copyInstrument').onclick=()=>assignInstrument('copy')
   channelSettings(el.querySelector('.priorityPanel'))
 }else if(v)$('#instrumentSlot').onchange=e=>pickInstrument(e.target.value)
 if(v&&!S.archive){
   $('#preset').onchange=e=>choosePreset(S.slot,+e.target.value)
   $('#instrument').onclick=editInstrument
   $('#test').onclick=()=>audition(n?pitch(n):60)
 }
 function bindGain(id,apply){
   const input=$('#'+id)
   input.oninput=()=>input.nextElementSibling.textContent=gainText(+input.value)
   input.onchange=()=>apply(+input.value)
 }
 if(v)bindGain('instrumentGain',steps=>commit([{op:'instrumentGain',slot:S.slot,steps}],'Adjust instrument gain · '+label(S.slot,'target')))
 bindGain('gain',steps=>commit([{op:'gain',channel:i+1,steps}],'Adjust FM'+(i+1)+' track gain'))
 if($('#findFx'))$('#findFx').onclick=()=>findExpression(firstFx)
 if($('#findVolumeFx'))$('#findVolumeFx').onclick=()=>findExpression(volumeFx)
 if(n){
   $('#start').onchange=e=>change(n,{start:+e.target.value,end:+e.target.value+n.baseEnd-n.baseStart})
   $('#len').onchange=e=>change(n,{end:n.baseStart+ +e.target.value})
   $('#velocity').oninput=e=>e.target.nextElementSibling.textContent=e.target.value
   $('#velocity').onchange=e=>multi(()=>({volume:+e.target.value}),'Adjust volume')
   el.querySelectorAll('.noteEnvelope input').forEach((input,i)=>input.onchange=()=>{
     if(!input.value||!input.checkValidity()){input.value=n.volumeCurve[i][1];return}
     const volumeCurve=n.volumeCurve.map(([at,v],j)=>[at,i===j?+input.value:v])
     change(n,{volumeCurve})
   })
   $('#del').onclick=remove;$('#lower').onclick=()=>shift(-1);$('#raise').onclick=()=>shift(1)
   const raw=$('#registers')
   if(i<8&&Number.isInteger(n.index)){
     raw.textContent='KC '+n.kc+' · KF '+n.kf+' · TL '+n.tl+(n.parts?' · '+n.parts.length+' blocks':'')
     request(api('raw','&ch='+(i+1)+'&i='+n.index)).then(r=>{
       let hex=x=>x.toString(16).toUpperCase().padStart(2,'0')
       raw.textContent+='\n'+r.segments.flatMap(g=>g.regs).slice(0,8).map(w=>hex(w.reg)+'='+hex(w.val)).join(' ')
     }).catch(toast)
   }
 }
 if($('#autoMix'))$('#autoMix').onclick=()=>commit([{op:'candidate'}],'Apply reference mix')
}
const editor=()=>$('.workspace .ie-dialog[open]')
// Repeated changes to one selector need only the last pending value.
const presetsPending=new Map()
let applyingPresets=false
async function choosePreset(slot,opllPreset){
 if(S.archive)return
 presetsPending.set(slot,opllPreset)
 if(applyingPresets)return
 const song=S.id
 applyingPresets=true
 try{
   while(presetsPending.size&&S.id===song&&!S.archive){
     const edits=Array.from(presetsPending,([slot,opllPreset])=>({
       op:'voice',slot,customPriority:opllPreset===0?'channel':undefined,target:{opllPreset,macros:{3:{val:[]}}}
     }))
     presetsPending.clear()
     await commit(edits,'Switch preset and disable WAVE macro')
   }
 }finally{
   applyingPresets=false
   presetsPending.clear()
 }
}
async function followVoice(){
 const panel=editor()
 if(!panel||panel.dataset.slot===S.slot&&+panel.dataset.channel===S.ch)return
 const settings=panel.settings()
 if(!await panel.finish())return
 if(env())editInstrument(settings)
}
function clearInstrumentSolo(){
 if(!t.instrumentSolo)return
 t.soloInstrument(null)
 editor()?.querySelector('[data-do=solo]')?.setAttribute('aria-pressed','false')
}
function switchChip(mode){
 if(!S.view||S.busy)return
 const dropFM9=S.ch>=channelCount(mode)
 if(dropFM9){
   if(editor()&&!editor().dismiss())return
   const hit=selected()[0]||notes().findLast(n=>n.baseStart<=t.position)
   const parent=hit?.link?.split(':')
   S.ch=parent?Number(parent[0])-1:S.channels.find(ch=>ch<channelCount(mode))??0
   S.slot=(parent&&notes().find(n=>n.index===+parent[1])?.slot)||mainSlot(S.ch)
   S.selected.clear()
 }
 S.channels=S.channels.filter(ch=>ch<channelCount(mode))
 if(!S.channels.includes(S.ch))S.channels.push(S.ch)
 if(dropFM9)roll.fit()
 t.setMask(mixMask(mode,S.mute,S.solo))
 t.setMode(mode)
 drawTracks();inspect();roll.paint()
 editor()?.selectChip(mode)
}
async function editInstrument(settings={}){
 if(!env()||S.archive)return
 const previous=editor()
 if(previous&&previous.dataset.slot===S.slot&&+previous.dataset.channel===S.ch)return
 if(previous&&!await previous.finish())return
 const slot=S.slot,song=S.id,ch=S.ch
 rememberInstrument(S)
 let rev=S.revision
 if(t.instrumentSolo)t.soloInstrument(S.view,ch,slot)
 openInstrument({...codec,slot,...env(),initialSide:t.mode,onSide:switchChip,readOnly:S.archive,tickRate:S.view.tickRate,
 settings,channel:ch,customPriority:S.view.customPriority??[1,2,3,4,5,6,7,8,9],
 getFixedMidi:()=>S.view.voices[slot]?.fixedMidi,
 getBank:()=>songInstruments(S.view,slot),onAssign:assignInstrument,channelSettings,
 choices:side=>[...new Set([...Object.keys(S.view.voices).filter(k=>k.startsWith('ch'+(ch+1)+'ins')),...S.view.channels[ch].notes.map(n=>n.slot),slot])]
   .filter(k=>S.view.voices[k]?.[side]).map(k=>({slot:k,label:label(k,side)})),
 onSelect:async(next,settings)=>{
   const panel=editor()
   if(!panel||!await panel.finish())return
   if(song!==S.id||ch!==S.ch||slot!==S.slot||!S.view.voices[next])return
   S.slot=next;S.selected.clear()
   inspect();roll.paintPiano()
   await editInstrument(settings)
 },
 isSolo:()=>!!t.instrumentSolo,
 onSolo:()=>t.soloInstrument(S.view,ch,t.instrumentSolo?null:slot),
 onClose:()=>{
   if(editor()||assigning)return
   clearInstrumentSolo()
   playingChoice=null
   if(!S.busy&&song===S.id)followInspector(mainSlot(S.ch))
 },
 onPreview:voice=>{
   if(S.id===song&&!S.archive)t.previewVoice(S.view,slot,voice)
 },onApply:async change=>{
   if(S.id!==song||S.revision!==rev||S.slot!==slot||S.ch!==ch)throw Error('The project changed. Reopen the instrument to avoid overwriting edits.')
   const edits=voiceEdits(S.view,slot,change)
   const name=instrumentName((change.target||change.source)?.name||'')||'instrument'
   if(edits.every(e=>e.op==='rename'))await renameInstruments(edits,name)
   else await commit(edits,change.customPriority?'Preset 00 priority · '+change.customPriority.map(n=>'FM'+n).join(' > '):'Edit '+name,'commit',true)
   t.confirmVoice(slot,change.target)
   rev=S.revision
 }})
}
function audition(midi){
 if(env()?.[t.mode]&&!S.archive){
   const release=codec.onAudition(env()[t.mode],midi,S.view.tickRate)
   setTimeout(()=>release(false),650)
 }
}
function change(n,set){commit([{op:'note',key:key(n),set}],'Edit note')}
function multi(fn,title){const ops=selected().map(n=>({op:'note',key:key(n),set:fn(n)}));if(ops.length)commit(ops,title)}
function remove(){multi(()=>({deleted:true}),'Delete notes')}
function shift(delta){multi(n=>({transpose:(n.transpose||0)+delta}),'Transpose '+delta+' semitones')}
function add(start,end,midi){
 const slot=S.slot||Object.keys(S.view.voices)[0]
 if(slot.startsWith('ch9'))return toast('Select a melodic instrument to add an independent note on FM9.')
 const registerOffset=notes().find(n=>n.slot===slot&&n.added)?.registerOffset||0
 commit([{op:'add',channel:S.ch+1,start,end,midi,slot,registerOffset}],'Add note')
}
roll=new Roll(S,t,{channel,select:choose,change,add,remove,audition,label})
arrangeDocks(roll)
function readGrid(){
 const timing=S.timing
 const manual=+localStorage.getItem('grid-'+S.id)
 const savedOrigin=+localStorage.getItem('phase-'+S.id)
 const custom=manual>=20&&manual<=480
 S.refBpm=custom?manual:timing.bpm
 S.origin=custom?clamp(Math.round(savedOrigin)||0,0,t.total):timing.origin
 S.beatSamples=custom?44100*60/S.refBpm:timing.beatSamples
 S.subdivision=timing.fineSubdivision
 $('#snap').options[0].textContent='Auto · '+S.subdivision+'/beat'
 $('#tempoMode').textContent=custom?'Manual':!timing.estimated?'Default':timing.confidence<.5?'Unconfirmed':'Auto'
 $('#tempo').title=`Reference ${+S.refBpm.toFixed(2)} BPM · Grid offset ${S.origin} samples · Adjust grid and playback tempo`
}
function versionEdge(row){
 return (row.baseVersion?'v'+row.baseVersion+' → ':'')+'v'+(row.number??row.version)
}
function updateVersionHint(){
 const versionHint=$('#versionHint')
 const chain=versionChain(S.versions,S.version)
 const row=chain.at(-1)
 if(!row)return
 const path=chain.map(v=>'<span>v'+v.number+'</span>').join(' <i>→</i> ')
 const kind=S.archive?'Audio archive':S.comparison?'Editing creates a branch':'Current version'
 versionHint.innerHTML=`<small>${kind}</small><b>${versionEdge(row)}</b>
   <div class="hintChange">${esc(row.label)}</div><div class="hintPath">${path}</div>`
}
function showHistory(){
 const chain=versionChain(S.versions,S.version)
 const paths=chain.map(v=>`<button data-version="${v.number}" class="${v.number===S.version?'active':''}" title="${versionEdge(v)} · ${esc(v.label)}">v${v.number}</button>`).join(' → ')
 const list=S.versions.map(v=>`<button data-version="${v.number}" class="${v.number===S.version?'active':''}">
   <b>${versionEdge(v)}${v.inferred?' *':''}</b><span>${esc(v.label)}</span>${v.number===S.workingVersion?'<small>Current</small>':''}</button>`).join('')
 dialog('Version history',`<strong>Path to v${S.version}</strong>
   <div class="versionPath">${paths}</div>
   <strong>All versions</strong>
   <div class="list versions">${list}</div>
   <p>Editing a project version creates a new version from it. All branches stay available.${S.versions.some(v=>v.inferred)?' * Parent inferred from legacy save order.':''}</p>`)
 const path=$('.versionPath')
 path.scrollTop=path.scrollHeight
 const active=$('.versions .active')
 if(active)active.parentElement.scrollTop=active.offsetTop-active.parentElement.offsetTop
 for(const b of document.querySelectorAll('#dialogContent [data-version]'))b.onclick=()=>{
   close()
   switchVersion(+b.dataset.version)
 }
}
$('#lineage').onclick=showHistory
function updateVersions(){
 updateVersionHint()
 const picker=$('#version')
 picker.innerHTML=S.versions.map(v=>`<option value="${v.number}" title="${versionEdge(v)} · ${esc(v.label)}">v${v.number}${v.number===S.workingVersion?' ✓':''}</option>`).join('')
 picker.value=String(S.version)
 picker.classList.toggle('compare',S.comparison)
 $('#lineage').disabled=false
 $('#lineage').textContent=S.baseVersion?versionEdge(S):'History'
 $('#undo').disabled=!S.undo
 $('#redo').disabled=!S.redo
 $('#ai').classList.toggle('hot',!!S.proposal)
}
async function renameInstruments(ops,name){
 // A rename has no register writes. Keep the running chips, seek index,
 // selection and preview exactly where they are.
 const id=S.id
 const data=await request(api('action'),{revision:S.revision,version:S.version,ops,label:'Rename '+name})
 if(id!==S.id)return
 Object.assign(S,data)
 rememberSong(S)
 for(const {slot,side,name} of ops){
   const row=S.view.voices[slot],id=row.instrumentId
   const item=side==='target'&&S.view.instrumentBank?.[id]
   if(!item){row[side]={...row[side],name};continue}
   item.name=data.bankNames?.[id]??name
   for(const key of item.slots){
     const dest=S.view.voices[key]
     const link=dest.target.name.match(/(?:-|\s)link[:_]ch[1-8]ins\d+/)?.[0]||''
     dest.target={...dest.target,name:item.name.replace(/(?:-|\s)link[:_]ch[1-8]ins\d+/g,'')+link}
   }
 }
 updateVersions()
 drawTracks();inspect();controls()
}
async function load(id,reset=true,version=null){
 const serial=S.serial=(S.serial||0)+1
 S.busy=true
 if(reset)status('Reading '+id+'…')
 else controls()
 try{
   const data=await request('song?id='+encodeURIComponent(id)+(version===null?'':'&version='+version+(reset?'':'&revision='+S.revision)))
   if(serial!==S.serial)return
   if(reset){
     t.reset();silence();S.ch=0;S.channels=[0];S.selected.clear();S.solo=S.mute=0
     roll.from=0;roll.span=44100*6;roll.resetMap()
     $('#snap').value='auto'
   }
   Object.assign(S,data)
   t.view=S.view
   if(version!==null)t.voiceDraft=null
   if(version!==null)t.mode='target'
   const time=S.timing.timeBase
   t.total=time.totalSamples
   t.loopPoint=Math.max(0,time.loopSample)
   t.ratio=S.tempo
   t.sourceKey=id
   t.audioKey=S.archive?null:S.uid
   t.setMask(mixMask(t.mode,S.mute,S.solo))
   t.prepare()
   readGrid()
   if(reset){
     S.ch=lastChannel(S.id,channelCount(t.mode));S.channels=[S.ch]
   }
   if(reset||!env()){
     playingChoice=null
     S.slot=mainSlot(S.ch)
   }
   if(t.instrumentSolo)t.soloInstrument(S.view,S.ch,S.slot)
   if(reset)roll.fit()
   $('#title').textContent=S.name.slice(3)
   $('#songId').textContent=id.startsWith('u')?'＋':id
   $('#album').textContent=id.startsWith('u')?'Local import · OPM':S.album+'  /  X68000'
   updateVersions()
   $('#quant').disabled=$('#drawTool').disabled=S.archive
   if(S.archive)$('#selectTool').click()
   const ns=S.view.channels.slice(0,8).flatMap(c=>c.notes)
   const vib=ns.filter(n=>n.effects?.some(x=>x.type==='vibrato')).length
   $('#noteCount').textContent=ns.length.toLocaleString('en-US')+' notes'+(vib?' · '+vib+' vibratos':'')
   $('#noteCount').title=S.timing.evidence.noteBlocks+' source blocks · '+S.timing.keyOns+' original attacks · Linked channels excluded'
   $('#stats').textContent='JSON.GZ '+(S.compressedBytes/1024).toFixed(1)+' KB'
   drawTracks();inspect();roll.paint()
   rememberSong(S)
 }finally{if(serial===S.serial){S.busy=false;controls()}}
}
$('#version').onchange=e=>switchVersion(+e.target.value)
async function switchVersion(version){
 const id=S.id
 if(S.busy||version===S.version)return
 const panel=editor(),settings=panel?.settings()
 if(panel&&!await panel.finish()){$('#version').value=S.version;return}
 const pending=t.beginSwitch()
 silence()
 let loaded=false
 try{
   await load(id,false,version)
   loaded=S.id===id&&S.version===version&&!S.busy
 }catch(e){
   $('#version').value=String(S.version)
   toast(e)
   if(e.status===409){
     await load(id,false)
     loaded=S.id===id&&!S.busy
   }
 }finally{
   $('#version').blur()
   t.finishSwitch(pending,loaded)
   if(settings&&!editor()&&S.id===id)await editInstrument(settings)
 }
}
async function commit(ops,label,mode='commit',propagate=false){
 const panel=!propagate&&editor(),settings=panel?panel.settings():null
 if(panel&&!await panel.finish()){roll.paint();return}
 if(S.archive){
   const error=Error('This archive contains audio only.')
   if(propagate)throw error
   return toast(error)
 }
 if(S.busy||!S.view){
   if(propagate)throw Error('Project is still loading')
   return toast('Previous operation in progress. Try again shortly.')
 }
 const song=S.id,uid=S.uid,pending=t.beginSwitch()
 let loaded=false
 S.busy=true;controls()
 try{
   await request(api('action'),{revision:S.revision,version:S.version,ops,label,mode:mode||'commit'})
   if(S.id===song){
     await load(song,false)
     loaded=S.id===song&&!S.busy
   }
 }catch(e){
   S.busy=false;controls();roll.paint();inspect()
   if(!document.querySelector('dialog[open]')&&e.status===409){
     await load(song,false)
     loaded=S.id===song&&!S.busy
   }
   if(propagate)throw e
   toast(e)
 }finally{
   t.finishSwitch(pending,loaded&&S.uid!==uid)
   if(settings&&!editor()&&S.id===song)await editInstrument(settings)
 }
}
function dialog(title,content){
 $('#dialogContent').innerHTML=`<div class="row"><h2>${esc(title)}</h2><div class="spacer"></div><button aria-label="Close" id="close">${icon('close')}</button></div>${content}`
 $('#close').onclick=close
 if(!$('#popup').open)$('#popup').showModal()
}
function close(){$('#popup').close()}
const songPicker=$('#songPicker'),search=$('#filter'),choices=$('#choices')
let songList=[],libraryRequest=0
function positionLibrary(){
 const rect=$('#songs').getBoundingClientRect()
 songPicker.style.left=rect.left+'px'
 songPicker.style.top=rect.bottom+4+'px'
}
function filterSongs(){
 const q=search.value.trim().toLowerCase()
 choices.innerHTML=songList.filter(x=>x.name.toLowerCase().includes(q)).map(x=>{
   const current=x.id===S.id
   const detail=current?'✓':x.reference?'Hand-tuned '+x.reference:x.saved?'Edited':x.candidate?'Candidate':''
   return `<button class="${current?'active':''}" aria-current="${current}" data-id="${esc(x.id)}"><span class="mono">${x.id.startsWith('u')?'＋':esc(x.id)}</span><span class="song-name">${esc(x.name.slice(3))}</span><small>${esc(detail)}</small></button>`
 }).join('')||'<p class="muted">No matching songs</p>'
 choices.scrollTop=0
 if(!q)choices.querySelector('.active')?.scrollIntoView({block:'nearest'})
}
songPicker.onbeforetoggle=e=>{
 if(e.newState==='open')positionLibrary()
}
window.addEventListener('resize',()=>{if(songPicker.matches(':popover-open'))positionLibrary()})
songPicker.ontoggle=async e=>{
 const serial=++libraryRequest
 if(e.newState!=='open')return
 search.value=''
 search.focus()
 if(songList.length)filterSongs()
 try{
   const songs=await request('songs')
   if(serial!==libraryRequest)return
   songList=songs
   filterSongs()
 }catch(error){toast(error)}
}
search.oninput=filterSongs
songPicker.onkeydown=e=>{
 e.stopPropagation()
 if(e.key==='Escape'){e.preventDefault();songPicker.hidePopover();$('#songs').focus();return}
 const row=e.target.closest('[data-id]')
 if(e.key==='Enter'&&e.target===search){e.preventDefault();choices.querySelector('button')?.click()}
 if(!['ArrowUp','ArrowDown'].includes(e.key))return
 e.preventDefault()
 if(row)(e.key==='ArrowDown'?row.nextElementSibling:row.previousElementSibling)?.focus()
 else (e.key==='ArrowDown'?choices.querySelector('button'):choices.querySelector('button:last-child'))?.focus()
}
choices.onclick=async e=>{
 const b=e.target.closest('[data-id]')
 if(!b)return
 if(b.dataset.id!==S.id&&editor()&&!await editor().finish())return
 songPicker.hidePopover()
 if(b.dataset.id!==S.id)load(b.dataset.id).catch(toast)
}
$('#openVgm').onclick=async()=>{
   if(editor()&&!await editor().finish())return
   songPicker.hidePopover()
   const picker=document.createElement('input')
   picker.type='file';picker.accept='.vgm,.vgz,.vgmlog.gz,.zip'
   picker.onchange=async()=>{
     const file=picker.files[0]
     if(!file)return
     const logs=async()=>{t.pause();close();try{await (await import('./logview.js')).openLog({file,toast})}catch(e){toast(e)}}
     const archive=file.name.toLowerCase().endsWith('.zip')
     const open=async()=>{
       try{
         const m=await request('import?kind='+(archive?'zip':'vgm')+'&name='+encodeURIComponent(file.name),file)
         close();await load(m.id)
       }catch(e){$('#message').textContent=e.message}
     }
     if(file.name.toLowerCase().endsWith('.vgmlog.gz'))return logs()
     dialog(file.name,`<p id="message">${archive?'Restoring a snapshot creates an undoable edit.':'Single YM2151 supports note conversion to YM2413. Use the Event Editor for other chips to inspect registers, loop and arrange clips.'}</p><div class="row"><button id="importOPM" class="primary">${archive?'Restore snapshot':'Convert notes'}</button><button id="importLog" ${archive?'hidden':''}>Open Event Editor</button></div>`)
     $('#importOPM').onclick=open;$('#importLog').onclick=logs
   }
   picker.click()
}
$('#tempo').onclick=()=>{
 if(!S.view)return
 const a=S.timing,e=a.evidence
 dialog('Tempo and grid',`<div class="timingInfo">
 <div class="row"><b>${a.estimated?'Estimated '+ +a.bpm.toFixed(2)+' BPM':'Too few attacks. Using 120 BPM'}</b><div class="spacer"></div><button id="detect" class="chip">Reset to auto</button></div>
 <p>${e.noteBlocks} source blocks · ${a.keyOns} attacks ${a.estimated?' · confidence '+Math.round(a.confidence*100)+'%<br>per beat '+a.subdivision+' subdivisions, snap to '+a.fineSubdivision+' grid/beat<br>Grid offset '+a.origin+' samples · Median alignment error '+(e.medianErrorSamples/44.1).toFixed(2)+' ms':''}</p>
 ${a.alternatives.length?`<div class="row"><small>Other candidates</small>${a.alternatives.map((v,i)=>`<button data-choice="${i}">${+v.bpm.toFixed(2)}</button>`).join('')}</div>`:''}</div>
 <label class="setting">Reference BPM<input type="number" id="ref" min="20" max="480" step="any" value="${S.refBpm}"></label>
 <label class="setting">Grid offset · samples<input type="number" id="origin" min="0" max="${t.total}" value="${S.origin}"></label>
 <label class="setting">Target BPM<input id="speed" type="number" step="any" value="${+(S.refBpm*S.tempo).toFixed(5)}"></label>
 <p>Reference tempo and offset affect only the grid. Changing target BPM changes playback speed. Quantize notes separately in the piano roll.</p>
 <button id="setTempo" class="primary wide">Apply</button>`)
 let speedChanged=false
 $('#speed').disabled=S.archive
 $('#speed').oninput=()=>speedChanged=true
 $('#ref').oninput=()=>{speedChanged=false;$('#speed').value=+(+$('#ref').value*S.tempo).toFixed(5)}
 const setFields=v=>{$('#ref').value=v.bpm;$('#origin').value=v.origin;$('#ref').oninput()}
 $('#detect').onclick=()=>setFields(a)
 document.querySelectorAll('[data-choice]').forEach(b=>b.onclick=()=>setFields(a.alternatives[+b.dataset.choice]))
 $('#setTempo').onclick=()=>{
   const r=+$('#ref').value, origin=+$('#origin').value, ratio=speedChanged?+$('#speed').value/r:S.tempo
   if(r<20||r>480||ratio<.25||ratio>4)return toast('Reference range 20 ~ 480, speed range 0.25 ~ 4 ×')
   if(!Number.isInteger(origin)||origin<0||origin>t.total)return toast('Grid offset exceeds song length')
   if(r===a.bpm&&origin===a.origin){
     localStorage.removeItem('grid-'+S.id);localStorage.removeItem('phase-'+S.id)
   }else{
     localStorage.setItem('grid-'+S.id,r);localStorage.setItem('phase-'+S.id,origin)
   }
   close();readGrid();controls();roll.paint()
   if(Math.abs(ratio-S.tempo)>1e-7)commit([{op:'tempo',ratio}],'Adjust playback speed')
 }
}
$('#quant').onclick=()=>{
 if($('#snap').value==='0')return toast('Choose a snap resolution first')
 const ns=selected().length?selected():visible().filter(n=>!t.range||n.baseStart>=t.range[0]&&n.baseStart<t.range[1])
 if(ns.some(n=>n.link))return toast('Select independent notes only. Quantize linked notes on their source channel.')
 if(!ns.length)return toast('No attacks to quantize in this range')
 dialog('Quantize starts',`<p>FM ${S.ch+1} · ${ns.length} notes · Grid spacing ${+roll.step.toFixed(2)} samples · offset ${S.origin} samples. Vibrato and slides move with notes. Overlaps truncate earlier notes on monophonic channels. The source stays unchanged.</p>
 <label class="setting">Strength % <input id="strength" type="number" min="1" max="100" value="100"></label>
 <button id="applyQ" class="primary wide">Apply to ${selected().length?'Selected notes':t.range?'Selection':'This channel'}</button>`)
 $('#applyQ').onclick=()=>{const strength=+$('#strength').value/100;close();commit([{op:'quantize',keys:ns.map(key),step:roll.step,anchor:S.origin,strength}],'Quantize note starts')}
}
$('#export').onclick=()=>{
 if(!$('#creation').hidden)return composer?.exportMusic()
 dialog('Export · '+S.name+' · v'+S.version,`<div class="list"><button data-file="vgm">${icon('download')} YM2413 · v${S.version} VGM<small>Preview mix</small></button><button data-file="project" ${S.archive?'hidden':''}>${icon('folder')} Project snapshot · ZIP<small>Source, mapping, edits and output</small></button><button data-file="json">${icon('grid')} Structured source · JSON.GZ<small>No raw copy</small></button></div><p>${esc((S.view.warnings||[]).slice(0,4).join(' · '))}</p>`)
 document.querySelectorAll('[data-file]').forEach(b=>b.onclick=()=>{
   const a=document.createElement('a');a.href='/api/'+api('export','&kind='+b.dataset.file);a.download='';a.click();close()
 })
}
$('#stats').onclick=()=>dialog('Project storage',`<p>Original VGM · ${S.sourceBytes.toLocaleString()} bytes<br>Structured cache · ${S.compressedBytes.toLocaleString()} bytes<br>Edit history · ${S.editBytes.toLocaleString()} bytes</p><p>Original registers stay in the source file. The sidecar stores edits and history. The cache can be rebuilt from the original.</p><p>${esc(S.view.warnings.slice(0,10).join('\n'))}</p>`)
$('#help').onclick=()=>dialog('Editing and shortcuts','<p>Space Play / Pause<br>Home Return to start<br>A / B Source / Target<br>L Toggle loop<br>Ctrl + Z / Y Undo / Redo<br>↑ ↓ Transpose selection by one semitone<br>Delete Delete selected notes</p><p>Wheel to pan in time. Ctrl + wheel zooms time at the pointer. Alt + wheel changes track or pitch height. Drag the right scrollbar to move vertically.</p><p>Ctrl + click tracks to show several channels together. Select a colored channel number or note to edit that channel. Click a single track to leave the group.</p><p>Drag across the arrangement to loop. Double-click to add a note. Shift + click to select multiple notes. Drag the right edge to resize. Click piano keys to audition.</p>')
$('#ai').onclick=()=>{
 const editing=!$('#studio').hidden
 dialog('AI Collaboration',editing?`<p>Song ${esc(S.name)} · Revision ${S.revision}<br>FM ${S.ch+1} · ${esc(S.slot||'')} · ${selected().length} notes</p>
 <p>Describe your changes in the Codex chat. AI submits proposals locally. Audition, accept or discard them. Music stays on your computer.</p>
 ${S.proposal?`<h3>${esc(S.proposal)}</h3><div class="row"><button id="hear">Audition proposal</button><button id="accept" class="primary">Accept</button><button id="reject">Discard</button></div>`:'<p>No pending proposal.</p>'}
 <button class="wide" id="copyState">Copy selection info</button>`:'<p>Compositions contain instruments, notes and step settings. Edit through the local API and render with the native Furnace engine.</p>')
 if(!editing)return
 $('#copyState').onclick=async()=>{
   await navigator.clipboard.writeText(JSON.stringify(selection()))
   close();toast('Copied')
 }
 if(S.proposal){
   $('#hear').onclick=()=>{
     t.pause();close()
     pressChip(null,0,60,signal=>request(api('live','&mode=proposal'),null,true,signal),toast)
   }
   for(const m of ['accept','reject'])$('#'+m).onclick=()=>{silence();close();commit([],m,m)}
 }
}
function selection(){return {id:S.id,revision:S.revision,version:S.version,workingVersion:S.workingVersion,comparison:S.comparison,side:t.mode,channel:S.ch+1,channels:S.channels.map(ch=>ch+1),slot:S.slot,keys:selected().map(key),range:t.range,position:t.position,grid:roll.step,anchor:S.origin,refBpm:S.refBpm,tempo:S.tempo}}
// Resume within the user gesture, before a version request or seek can yield.
for(const id of ['#play','#version','#map','#keys']){
 $(id).addEventListener('pointerdown',()=>t.unlock(),{passive:true})
}
$('#play').onclick=()=>{
 if(!S.view||(S.busy&&!t.switching))return
 if(!t.requested)roll.resumeFollow()
 t.toggle()
}
$('#stop').onclick=()=>{t.pause();silence();t.offset=0;roll.follow()}
$('#home').onclick=()=>{t.set({offset:0});roll.follow()}
$('#loop').onclick=()=>t.set({loop:!t.loop})
$('#clearRange').onclick=()=>{t.set({loop:true,range:null});roll.paint()}
$('#clearMix').onclick=()=>{clearInstrumentSolo();S.solo=S.mute=0;mix()}
$('#vol').oninput=volume
$('#undo').onclick=()=>commit([],null,'undo')
$('#redo').onclick=()=>commit([],null,'redo')
for(const map of [true,false]){
 const tools=$(map?'#mapZoom':'#rollZoom')
 const field=map?'mapMode':'rollMode',pref='follow-'+field
 const follow=document.createElement('select')
 follow.className='followMode'
 follow.setAttribute('aria-label',(map?'Arrangement':'Piano roll')+' playback follow')
 follow.title='Follow playback · Smooth scroll or turn a page at 75% · Manual scrolling pauses follow for 2.5 s'
 for(const mode of ['Smooth','Page','Off'])follow.add(new Option(mode,mode.toLowerCase()))
 const saved=localStorage.getItem(pref)
 if(['smooth','page','off'].includes(saved))roll[field]=saved
 follow.value=roll[field]
 follow.onchange=()=>{
   roll[field]=follow.value
   roll[map?'mapHold':'rollHold']=0
   localStorage.setItem(pref,follow.value)
   if(S.view&&follow.value!=='off')roll.follow(true,t.position,map)
 }
 tools.append(follow)
 for(const vertical of [false,true]){
   const axis=vertical?(map?'Track height':'Pitch height'):'Time'
   const hint=vertical?'Alt + wheel':'Ctrl + wheel'
   const group=document.createElement('div')
   group.className='seg mini'
   group.innerHTML='<span aria-hidden="true">'+(vertical?'↕':'↔')+'</span>'
   for(const increase of [false,true]){
     const button=document.createElement('button')
     button.title=(map?'Arrangement':'Piano roll')+' · '+axis+' · Zoom '+(increase?'in':'out')+' ('+hint+')'
     button.setAttribute('aria-label',button.title)
     button.innerHTML=icon(increase?'plus':'minus')
     button.onclick=()=>{
       if(!S.view)return
       const factor=increase ? .75 : 1/.75
       if(vertical)roll.zoomRows(map,factor)
       else if(map)roll.zoomMap(factor)
       else roll.zoom(factor)
     }
     group.append(button)
   }
   tools.append(group)
 }
}
$('#expand').onclick=()=>$('.workspace').classList.toggle('large')
for(const b of document.querySelectorAll('[data-mode]'))b.onclick=()=>switchChip(b.dataset.mode)
for(const draw of [false,true])$(draw?'#drawTool':'#selectTool').onclick=()=>{
 roll.drawMode=draw;$('#drawTool').classList.toggle('active',draw);$('#selectTool').classList.toggle('active',!draw)
}
function showCompose(on){
 t.pause();silence()
 $('#studio').hidden=on;$('#creation').hidden=!on;$('#revisions').hidden=on
 $('#compose').classList.toggle('active',on);$('#arrange').classList.toggle('active',!on)
}
$('#compose').onclick=async()=>{
 if($('#studio').hidden)return
 try{
  if(!composer)composer=await (await import('./composer.js')).init({request,toast,dialog,close,icon,codec,esc,download,listen,silence,openInstrument})
  showCompose(true);composeDocks();composer.paint()
 }catch(e){toast(e)}
}
$('#arrange').onclick=()=>{if($('#studio').hidden){composer?.stop();showCompose(false)}}
$('#tools').onclick=async()=>{
 t.pause();composer?.stop()
 try{await (await import('./toolbox.js')).openTools({toast})}catch(e){toast(e)}
}
document.addEventListener('keydown',e=>{
 if(logoPicker.matches(':popover-open')||e.target.closest('.brand,#songs')&&e.key===' ')return
 if($('#studio').hidden||document.querySelector('dialog[open]:not(.ie-dialog)')||/INPUT|TEXTAREA|SELECT/.test(e.target.tagName))return
 const k=e.key.toLowerCase(),selector=e.ctrlKey?({z:'#undo',y:'#redo'})[k]:({' ':'#play',home:'#home',l:'#loop',a:'[data-mode=source]',b:'[data-mode=target]',delete:'#del',arrowup:'#raise',arrowdown:'#lower'})[k]
 if(selector){e.preventDefault();$(selector)?.click()}
})
setInterval(async()=>{
 if(!S.view||S.busy||$('#studio').hidden||document.hidden)return
 try{
   const serial=S.serial,revision=S.revision
   const state=await request('status?id='+S.id,selection())
   if(!S.busy&&serial===S.serial&&state.id===S.id&&revision!==state.revision&&!document.querySelector('dialog[open]')){
     const pending=t.beginSwitch()
     try{await load(state.id,false)}
     finally{t.finishSwitch(pending,S.id===state.id&&S.revision!==revision)}
     if(S.proposal)toast('New AI proposal. Open AI Collaboration to audition')
   }
 }catch{}
},2400)
animate()
restoreSong(load,async()=>{
 const [first]=await request('songs')
 if(!first)throw Error('No songs found. Open a VGM or project from the song menu.')
 return first.id
}).catch(e=>{status('Load failed');toast(e)})
