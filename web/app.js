import {openInstrument,voiceEdits,instrumentName,instrumentFilename} from './instrument.js'
import {Transport,listen,volume,silence} from './audio.js'
import {Roll,$,colors,pitch,name,stamp,clamp,slotAt,channelCount,mixMask} from './roll.js'
import {arrangeDocks,composeDocks} from './dock.js'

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
async function request(url,data,raw=false){
 const binary=data instanceof Blob
 const r=await fetch('/api/'+url,data?{method:'POST',headers:{'Content-Type':binary?'application/octet-stream':'application/json'},body:binary?data:JSON.stringify(data)}:{})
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
 onAudition:async (voice,midi=69)=>{t.pause();await listen(await request('audition',{voice,midi},true))}
}
let S={id:'01',ch:0,refBpm:120,selected:new Set(),busy:false},roll,t,composer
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
 const tuning=(n.attack===false?' · Legato':'')+(n.fineCents?' · Fine tune '+signed(n.fineCents):'')
 return `<div class="name mono">${name(pitch(n))} <small>Base pitch ${tuning}</small></div>`+
 effects.map(fx=>{
   const detail=fx.type==='vibrato'
     ?`${(fx.rateHz*ratio).toFixed(2)} Hz ±${+fx.depthCents.toFixed(1)} ¢`
     :fx.type==='slide'?`→ ${name(pitch(n)+Math.round(fx.targetCents/100))} ${signed(fx.deltaCents)}`:signed(fx.deltaCents)
   return `<div class="fxInfo"><div class="row"><b>${effectNames[fx.type]}</b><div class="spacer"></div><span class="mono">${detail}</span></div><small>After onset ${Math.round(fx.start/(44.1*ratio))} ms${fx.end>fx.start?' · Duration '+Math.round((fx.end-fx.start)/(44.1*ratio))+' ms':''} · KC / KF</small></div>`
 }).join('')
}
function findExpression(){
 const n=visible().find(n=>n.effects?.length)
 if(!n)return
 choose(n,false)
 if(n.baseStart<roll.from||n.baseEnd>roll.from+roll.span){
   roll.span=Math.min(t.total,Math.max(roll.span,(n.baseEnd-n.baseStart)*1.25))
   roll.from=clamp(n.baseStart-roll.span*.1,0,t.total-roll.span)
 }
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
 document.body.classList.toggle('busy',S.busy||!!t?.busy)
}
function controls(){
 if(!t)return
 $('#play').innerHTML=icon(t.src?'pause':'play')
 $('#loop').classList.toggle('hot',t.loop)
 $('#clearRange').hidden=!t.range
 $('#modes').querySelectorAll('button').forEach(b=>b.classList.toggle('active',b.dataset.mode===t.mode))
 if(!S.view)return
 const sec=t.mode==='target'?S.tempo:1
 $('#bpm').textContent=+(S.refBpm*sec).toFixed(2)
 $('#duration').textContent='/ '+stamp(t.total/sec)
 const w=S.view.warnings||[]
 const version='v'+S.version+(S.comparison?' · Read-only · Current v'+S.workingVersion:' · Current')
 $('#version').disabled=S.busy
 status(S.busy?'Loading project…':t.src?'Playing · '+(t.mode==='target'?'YM2413 · '+version:'YM2151'):version+' '+(w.length&&!S.archive?String(w[0]).slice(0,64):S.label))
}
t=new Transport(controls,toast)
t.url=mode=>'/api/'+api('stems','&mode='+mode)
function updateCursor(){
 if(S.view&&!$('#studio').hidden){
   const p=t.position
   if(p===S.lastPosition&&t.mode===S.lastMode&&S.lastTempo===S.tempo)return
   S.lastPosition=p;S.lastMode=t.mode;S.lastTempo=S.tempo
   updateTrackNames(p)
   if(t.src)roll.follow()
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
   return `<div class="row ${i===S.ch?'sel':''}" data-ch="${i}" style="--ch:${colors[i]}"><b>FM ${i+1}</b><span class="trackname" title="${esc(text)}">${esc(text)}</span>${['M','S'].map((m,j)=>`<button aria-label="FM${i+1} ${j?'Solo':'Mute'}" title="FM${i+1} ${j?'Solo':'Mute'}" aria-pressed="${!!((j?S.solo:S.mute)&1<<i)}" data-mix="${m}">${m}</button>`).join('')}</div>`
 }).join('')
 S.trackNames=el.querySelectorAll('.trackname')
 el.onclick=e=>{
   const r=e.target.closest('[data-ch]')
   if(!r)return
   const i=+r.dataset.ch
   if(e.target.dataset.mix){
     if(e.target.dataset.mix==='M')S.mute^=1<<i
     else S.solo^=1<<i
     mix()
   }else channel(i)
 }
 el.ondblclick=e=>{if(e.target.tagName!=='BUTTON'&&env())editInstrument()}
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
function channel(i){
 S.ch=i;S.slot=mainSlot(i);S.selected.clear()
 roll.fit();drawTracks();inspect();roll.paint()
 followVoice()
}
function choose(n,append){
 if(!append)S.selected.clear()
 if(n){
   if(S.selected.has(n.index))S.selected.delete(n.index)
   else S.selected.add(n.index)
   S.slot=n.slot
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
function inspect(){
 const el=$('#inspector'), row=env(), v=row?.target, i=S.ch, ns=selected(), n=ns[0],slots=Object.keys(S.view.voices).filter(k=>k.startsWith('ch'+(i+1)+'ins'))
 if(S.slot&&!slots.includes(S.slot))slots.push(S.slot)
 const firstFx=visible().find(n=>n.effects?.length)
 $('#pianoTitle').textContent='FM '+(i+1)+' · '+label(S.slot)
 el.style.setProperty('--ch',colors[i])
 el.innerHTML=`<div class="ipart">
 <div class="row"><b>Instrument</b><div class="spacer"></div><span class="chip" style="color:var(--ch)">FM ${i+1}</span></div>
 ${!v?'<p class="muted">No instrument on this channel.</p>':`<div class="pairedNames">${['source','target'].map(side=>`<div class="${t.mode===side?'active':''}" title="${esc(label(S.slot,side))}"><b>${side==='source'?'A YM2151':'B YM2413'}</b>${esc(label(S.slot,side))}</div>`).join('')}</div>
 <div class="row"><small>${S.archive?'Listen only':origins[row.origin]||'YM2413'}</small><div class="spacer"></div>
 <div class="slots">${slots.map((k,j)=>`<button data-slot="${esc(k)}" title="${esc(label(k))}" class="${k===S.slot?'on':''}">${String(j+1).padStart(2,'0')}</button>`).join('')}</div></div>
 ${S.archive?'<p class="muted archiveInfo">Audio archive only. The roll shows original notes.</p>':`<label>YM2413 preset <span class="mono">${v.macros[3].val.length?'WAVE '+v.macros[3].val.slice(0,8).join(' → '):''}</span></label>
 <select id="preset" title="Switch preset and clear the existing WAVE macro">${presets.map((p,j)=>`<option value="${j}" ${j===v.opllPreset?'selected':''}>${String(j).padStart(2,'0')} &nbsp; ${p}</option>`).join('')}</select>
 ${graph(v)}
 <div class="row"><button class="wide" id="instrument">${icon('sliders')} ${S.comparison?'View instrument':'Edit instrument'}</button><button id="test" title="Audition" style="margin-top:10px">${icon('play')}</button></div>`}`}
 </div>
 <div class="ipart" ${S.archive?'hidden':''}><h3>Channel mix</h3><label>Gain <input type="range" id="gain" min="-15" max="15" value="${S.gain[i]}"><output id="gainOut">${S.gain[i]} steps</output></label></div>
 <div class="ipart"><div class="row"><b>Note</b><div class="spacer"></div><small>${ns.length?ns.length+' selected':visible().length+' notes'}</small></div>
 ${n?`${expressionInfo(n)}
 <label>Start · samples <input id="start" type="number" value="${n.baseStart}"></label>
 <label>Duration · samples <input id="len" type="number" value="${n.baseEnd-n.baseStart}"></label>
 <label>Volume <input id="velocity" type="range" min="0" max="15" value="${n.volume}"><output>${n.volume}</output></label>
 <div class="row"><button id="lower">− semitones</button><button id="raise">+ semitones</button><div class="spacer"></div><button id="del" title="Delete">${icon('trash')}</button></div>
 <p class="info" id="registers"></p>`:`${firstFx?`<button class="wide" id="findFx">View ${name(pitch(firstFx))} · ${effectNames[firstFx.effects[0].type]} ↗</button>`:''}<p class="muted" style="margin:10px 0">Click a note to inspect pitch and registers. Drag to move or transpose. Double-click empty space to add a note.</p>`}</div>
 <div class="ipart"><h3>Chip mapping</h3><div class="row"><span class="chip">YM2151</span> → <span class="chip">YM2413</span></div><p class="muted" style="margin-top:8px">4 → 2 operators · 8 → 9 channels<br>DT2 and D2R have no direct equivalent.</p>
 ${S.candidate&&!S.comparison&&S.version===1?'<button class="wide" id="autoMix">Apply reference mix</button>':''}</div>`
 if(S.comparison)el.querySelectorAll('input,select,#lower,#raise,#del').forEach(el=>el.disabled=true)
 el.querySelectorAll('[data-slot]').forEach(b=>b.onclick=()=>{S.slot=b.dataset.slot;S.selected.clear();inspect();roll.paintPiano()})
 if(v&&!S.archive){
   $('#preset').onchange=e=>commit([{op:'voice',slot:S.slot,target:{opllPreset:+e.target.value,macros:{3:{val:[]}}}}],'Switch preset and disable WAVE macro')
   $('#instrument').onclick=editInstrument
   $('#test').onclick=()=>audition(n?pitch(n):60)
 }
 $('#gain').oninput=e=>$('#gainOut').textContent=e.target.value+' steps'
 if($('#findFx'))$('#findFx').onclick=findExpression
 $('#gain').onchange=e=>commit([{op:'gain',channel:i+1,steps:+e.target.value}],'Edit FM'+(i+1)+' Gain')
 if(n){
   $('#start').onchange=e=>change(n,{start:+e.target.value,end:+e.target.value+n.baseEnd-n.baseStart})
   $('#len').onchange=e=>change(n,{end:n.baseStart+ +e.target.value})
   $('#velocity').oninput=e=>e.target.nextElementSibling.textContent=e.target.value
   $('#velocity').onchange=e=>multi(()=>({volume:+e.target.value}),'Adjust volume')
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
function followVoice(){
 const panel=editor()
 if(!panel||panel.dataset.slot===S.slot||panel.isDirty())return
 panel.close()
 if(env())editInstrument()
}
function switchChip(mode){
 if(!S.view||S.busy)return
 if(S.ch>=channelCount(mode)){
   if(editor()&&!editor().dismiss())return
   const link=env()?.target?.name.match(/-link[:_]ch([1-8])ins(\d+)/)
   S.ch=link?Number(link[1])-1:0
   S.slot=link?`ch${link[1]}ins${link[2]}`:mainSlot(S.ch)
   S.selected.clear()
   roll.fit()
 }
 t.setMask(mixMask(mode,S.mute,S.solo))
 t.setMode(mode)
 drawTracks();inspect();roll.paint()
 editor()?.selectChip(mode)
}
function editInstrument(){
 if(!env()||S.archive)return
 const slot=S.slot,song=S.id,rev=S.revision
 openInstrument({...codec,slot,...env(),initialSide:t.mode,onSide:switchChip,readOnly:S.comparison,tickRate:S.view.tickRate,onApply:async change=>{
   if(S.id!==song||S.revision!==rev)throw Error('The project changed. Reopen the instrument to avoid overwriting edits.')
   const edits=voiceEdits(S.view,slot,change)
   await commit(edits,'Edit '+(instrumentName((change.target||change.source).name)||'instrument'),false,true)
 }})
}
function audition(midi){if(env()?.[t.mode]&&!S.archive)codec.onAudition(env()[t.mode],midi).catch(toast)}
function change(n,set){commit([{op:'note',key:key(n),set}],'Edit note')}
function multi(fn,title){const ops=selected().map(n=>({op:'note',key:key(n),set:fn(n)}));if(ops.length)commit(ops,title)}
function remove(){multi(()=>({deleted:true}),'Delete notes')}
function shift(delta){multi(n=>({transpose:(n.transpose||0)+delta}),'Transpose '+delta+' semitones')}
function add(start,end,midi){
 if(S.ch===8)return toast('FM9 Controlled by a linked instrument')
 const slot=S.slot||Object.keys(S.view.voices)[0]
 commit([{op:'add',channel:S.ch+1,start,end,midi,slot}],'Add note')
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
async function load(id,reset=true,version=null){
 const serial=S.serial=(S.serial||0)+1
 S.busy=true;status('Reading '+id+'…')
 try{
   const data=await request('song?id='+id+(version===null?'':'&version='+version+'&revision='+S.revision))
   if(serial!==S.serial)return
   if(reset){
     t.reset();silence();S.ch=0;S.selected.clear();S.solo=S.mute=0
     roll.from=0;roll.span=44100*6
     $('#snap').value='auto'
   }
   Object.assign(S,data)
   if(version!==null)t.mode='target'
   const time=S.timing.timeBase
   t.total=time.totalSamples
   t.loopPoint=Math.max(0,time.loopSample)
   t.ratio=S.tempo
   t.setMask(mixMask(t.mode,S.mute,S.solo))
   t.prepare()
   readGrid()
   if(reset||!env())S.slot=mainSlot(S.ch)
   if(reset)roll.fit()
   $('#title').textContent=S.name.slice(3)
   $('#songId').textContent=id.startsWith('u')?'＋':id
   $('#album').textContent=id.startsWith('u')?'Local import · OPM':S.album+'  /  X68000'
   const picker=$('#version')
   picker.innerHTML=S.versions.map(v=>`<option value="${v.number}" title="${esc(v.label)}">v${v.number}${v.number===S.workingVersion?' ✓':''}</option>`).join('')
   picker.value=String(S.version)
   picker.classList.toggle('compare',S.comparison)
   picker.title='v'+S.version+' · '+S.label+' ✓ Current version v'+S.workingVersion
   $('#quant').disabled=$('#drawTool').disabled=S.comparison
   if(S.comparison)$('#selectTool').click()
   const ns=S.view.channels.slice(0,8).flatMap(c=>c.notes)
   const vib=ns.filter(n=>n.effects?.some(x=>x.type==='vibrato')).length
   $('#noteCount').textContent=ns.length.toLocaleString('en-US')+' notes'+(vib?' · '+vib+' vibratos':'')
   $('#noteCount').title=S.timing.evidence.noteBlocks+' source blocks · '+S.timing.keyOns+' original attacks · Linked channels excluded'
   $('#stats').textContent='JSON.GZ '+(S.compressedBytes/1024).toFixed(1)+' KB'
   $('#undo').disabled=!S.undo
   $('#redo').disabled=!S.redo
   $('#ai').classList.toggle('hot',!!S.proposal)
   drawTracks();inspect();roll.paint()
 }finally{if(serial===S.serial){S.busy=false;controls()}}
}
$('#version').onchange=async e=>{
 const id=S.id,version=+e.target.value,active=!!(t.src||t.busy)
 if(S.busy||version===S.version)return
 if(editor()&&!editor().dismiss()){e.target.value=S.version;return}
 t.pause();silence()
 try{
   await load(id,false,version)
 }catch(e){
   $('#version').value=String(S.version)
   toast(e)
   if(e.status===409)await load(id,false)
 }
 $('#version').blur()
 if(active&&S.id===id&&!S.busy)t.play()
}
async function commit(ops,label,mode='commit',propagate=false){
 if(!propagate&&editor()&&!editor().dismiss()){roll.paint();return}
 if(S.comparison){
   const error=Error('Read-only comparison. Select v'+S.workingVersion+' to edit')
   if(propagate)throw error
   return toast(error)
 }
 if(S.busy||!S.view){
   if(propagate)throw Error('Project is still loading')
   return toast('Previous operation in progress. Try again shortly.')
 }
 const active=!!t.src,song=S.id
 t.pause()
 S.busy=true;controls()
 try{
   await request(api('action'),{revision:S.revision,version:S.version,ops,label,mode:mode||'commit'})
   if(S.id===song){t.mode='target';await load(song,false)}
   if(active)t.play()
 }catch(e){
   S.busy=false;controls();roll.paint();inspect()
   if(!document.querySelector('dialog[open]')&&e.status===409)await load(song,false)
   if(propagate)throw e
   toast(e)
 }
}
function dialog(title,content){
 $('#dialogContent').innerHTML=`<div class="row"><h2>${esc(title)}</h2><div class="spacer"></div><button aria-label="Close" id="close">${icon('close')}</button></div>${content}`
 $('#close').onclick=close
 if(!$('#popup').open)$('#popup').showModal()
}
function close(){$('#popup').close()}
$('#songs').onclick=async()=>{
 if(editor()&&!editor().dismiss())return
 const songs=await request('songs')
 dialog('Local library · '+songs.length+' songs',`<div class="row"><input style="flex:1" id="filter" placeholder="Search by title or number"><button class="primary" id="openVgm">${icon('folder')} Open VGM / Project</button></div><div class="list" id="choices"></div>`)
 function filter(){
   const q=$('#filter').value.toLowerCase()
   $('#choices').innerHTML=songs.filter(x=>x.name.toLowerCase().includes(q)).map(x=>`<button class="${x.id===S.id?'active':''}" data-id="${x.id}"><span class="mono">${x.id.startsWith('u')?'＋':x.id}</span> ${esc(x.name.slice(3))}<small>${x.reference?'Hand-tuned '+x.reference:x.candidate?'Candidate':x.saved?'Edited':'Local import'}</small></button>`).join('')
 }
 filter();$('#filter').oninput=filter;$('#filter').focus()
 $('#choices').onclick=e=>{
   const b=e.target.closest('[data-id]')
   if(b){close();load(b.dataset.id).catch(toast)}
 }
 $('#openVgm').onclick=()=>{
   const picker=document.createElement('input')
   picker.type='file';picker.accept='.vgm,.vgz,.vgmlog.gz,.zip'
   picker.onchange=async()=>{
     const file=picker.files[0]
     if(!file)return
     t.pause()
     const logs=async()=>{close();try{await (await import('./logview.js')).openLog({file,toast})}catch(e){toast(e)}}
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
 $('#speed').disabled=S.comparison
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
 if(S.ch===8)return toast('Quantize the source notes for FM9 instead')
 const ns=selected().length?selected():visible().filter(n=>!t.range||n.baseStart>=t.range[0]&&n.baseStart<t.range[1])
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
$('#help').onclick=()=>dialog('Editing and shortcuts','<p>Space Play / Pause<br>Home Return to start<br>A / B Source / Target<br>L Toggle loop<br>Ctrl + Z / Y Undo / Redo<br>↑ ↓ Transpose selection by one semitone<br>Delete Delete selected notes</p><p>Drag across the overview to loop. Double-click to add a note. Shift +click to select multiple notes. Drag the right edge to resize. Scroll vertically, Shift + +scroll to pan, Ctrl + +scroll to zoom. Click piano keys to audition.</p>')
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
   $('#hear').onclick=async()=>{t.pause();close();await listen(await request(api('audio','&mode=proposal'),null,true))}
   for(const m of ['accept','reject'])$('#'+m).onclick=()=>{silence();close();commit([],m,m)}
 }
}
function selection(){return {id:S.id,revision:S.revision,version:S.version,workingVersion:S.workingVersion,comparison:S.comparison,side:t.mode,channel:S.ch+1,slot:S.slot,keys:selected().map(key),range:t.range,position:t.position,grid:roll.step,anchor:S.origin,refBpm:S.refBpm,tempo:S.tempo}}
$('#play').onclick=()=>{if(S.view&&!S.busy)t.toggle()}
$('#stop').onclick=()=>{t.pause();silence();t.offset=0;roll.follow()}
$('#home').onclick=()=>{t.set({offset:0});roll.follow()}
$('#loop').onclick=()=>t.set({loop:!t.loop})
$('#clearRange').onclick=()=>{t.set({loop:false,range:null});roll.paint()}
$('#clearMix').onclick=()=>{S.solo=S.mute=0;mix()}
$('#vol').oninput=volume
$('#undo').onclick=()=>commit([],null,'undo')
$('#redo').onclick=()=>commit([],null,'redo')
$('#plus').onclick=()=>roll.zoom(.66)
$('#minus').onclick=()=>roll.zoom(1.5)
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
 try{
  if(!composer)composer=await (await import('./composer.js')).init({request,toast,dialog,close,icon,codec,esc,download,listen,silence,openInstrument})
  showCompose(true);composeDocks();composer.paint()
 }catch(e){toast(e)}
}
$('#arrange').onclick=()=>{composer?.stop();showCompose(false)}
$('#tools').onclick=async()=>{
 t.pause();composer?.stop()
 try{await (await import('./toolbox.js')).openTools({toast})}catch(e){toast(e)}
}
document.addEventListener('keydown',e=>{
 if($('#studio').hidden||document.querySelector('dialog[open]:not(.ie-dialog)')||/INPUT|TEXTAREA|SELECT/.test(e.target.tagName))return
 const k=e.key.toLowerCase(),selector=e.ctrlKey?({z:'#undo',y:'#redo'})[k]:({' ':'#play',home:'#home',l:'#loop',a:'[data-mode=source]',b:'[data-mode=target]',delete:'#del',arrowup:'#raise',arrowdown:'#lower'})[k]
 if(selector){e.preventDefault();$(selector)?.click()}
})
setInterval(async()=>{
 if(!S.view||S.busy||$('#studio').hidden||document.hidden)return
 try{
   const state=await request('status?id='+S.id,selection())
   if(!S.busy&&state.id===S.id&&S.revision!==state.revision&&!document.querySelector('dialog[open]')){
     t.pause();await load(S.id,false);toast(S.proposal?'New AI proposal. Open AI Collaboration to audition':'Project updated')
   }
 }catch{}
},2400)
animate()
load(S.id).catch(e=>{status('Load failed');toast(e)})
