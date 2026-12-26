import {openInstrument} from './instrument.js'
import {Transport,listen,volume,silence} from './audio.js'
import {Roll,$,colors,pitch,name,stamp,clamp} from './roll.js'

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
const origins={fur:'手工标注',rom:'ROM 匹配',link:'联动层',exact:'音色库',nearest:'相近音色',override:'已调整',fui:'Furnace'}
let toastId
function toast(e){
 const el=$('#toast')
 el.textContent=e?.name==='NotAllowedError'?'浏览器拦截了声音，请在页面中直接点击播放或试听。':e.message||e;el.hidden=false
 clearTimeout(toastId);toastId=setTimeout(()=>el.hidden=true,4200)
}
async function request(url,data,raw=false){
 const binary=data instanceof Blob
 const r=await fetch('/api/'+url,data?{method:'POST',headers:{'Content-Type':binary?'application/octet-stream':'application/json'},body:binary?data:JSON.stringify(data)}:{})
 if(!r.ok)throw Error((await r.json()).error||r.statusText)
 return raw?r.arrayBuffer():r.json()
}
function download(data,filename){
 const a=document.createElement('a')
 a.href=URL.createObjectURL(new Blob([data]));a.download=filename;a.click()
 setTimeout(()=>URL.revokeObjectURL(a.href),2000)
}
const codec={
 onDecode:file=>request('decode',file),
 onEncode:async voice=>download(await request('encode',{voice},true),(voice.name||'Instrument').replace(/[\\/:*?"<>|]/g,'_')+'.fui'),
 onAudition:async (voice,midi=69)=>{t.pause();await listen(await request('audition',{voice,midi},true))}
}
let S={id:'01',ch:0,refBpm:120,selected:new Set(),busy:false},roll,t,composer
const api=(kind,extra='')=>kind+'?id='+S.id+'&revision='+S.revision+extra
const notes=()=>S.view.channels[S.ch].notes
const visible=()=>notes().filter(n=>n.baseEnd>n.baseStart)
const selected=()=>notes().filter(n=>S.selected.has(n.index))
const key=n=>(S.ch+1)+':'+n.index
const env=()=>S.view.voices[S.slot]
const signed=x=>(x>0?'+':'')+ +x.toFixed(1)+' ¢'
const effectNames={vibrato:'颤音',bend:'弯音',slide:'滑音',pitch:'音高变化'}
function expressionInfo(n){
 const effects=n.effects||[], ratio=t.mode==='target'?S.tempo:1
 const tuning=(n.attack===false?' · 连奏换音':'')+(n.fineCents?' · 微调 '+signed(n.fineCents):'')
 return `<div class="name mono">${name(pitch(n))} <small>基准音高${tuning}</small></div>`+
 effects.map(fx=>{
   const detail=fx.type==='vibrato'
     ?`${(fx.rateHz*ratio).toFixed(2)} Hz　±${+fx.depthCents.toFixed(1)} ¢`
     :fx.type==='slide'?`→ ${name(pitch(n)+Math.round(fx.targetCents/100))}　${signed(fx.deltaCents)}`:signed(fx.deltaCents)
   return `<div class="fxInfo"><div class="row"><b>${effectNames[fx.type]}</b><div class="spacer"></div><span class="mono">${detail}</span></div><small>起音后 ${Math.round(fx.start/(44.1*ratio))} ms${fx.end>fx.start?' · 持续 '+Math.round((fx.end-fx.start)/(44.1*ratio))+' ms':''} · KC / KF</small></div>`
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
function label(slot){
 const v=S.view.voices[slot]?.target
 return v?.name.replace(/^ch\d+ins\d+-?/,'').split(/-(?:link|noteoff|note|vol)[:_]/)[0]||presets[v?.opllPreset]||'空声部'
}
function status(text){
 $('#status').textContent=text||'就绪'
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
 status(S.busy?'正在编译工作版本…':t.busy?'libvgm 正在渲染音频…':t.src?'正在播放 · '+(t.mode==='target'?'YM2413':'YM2151'):w.length?String(w[0]).slice(0,64):S.label+'  ·  '+(S.reference||'YM2413')+'  ·  r'+S.revision)
}
t=new Transport(controls,toast)
t.url=(mode,mask)=>'/api/'+api('audio','&mode='+mode+'&mask='+mask)
function updateCursor(){
 if(S.view&&!$('#studio').hidden){
   const p=t.position
   if(p===S.lastPosition&&t.mode===S.lastMode&&S.lastTempo===S.tempo)return
   S.lastPosition=p;S.lastMode=t.mode;S.lastTempo=S.tempo
   if(t.src)roll.follow()
   roll.cursor()
   $('#clock').textContent=stamp(p/(t.mode==='target'?S.tempo:1))
   $('#sample').textContent=p.toLocaleString('en-US')+' smp · 44.1 kHz'
 }
}
function animate(){updateCursor();requestAnimationFrame(animate)}
// Background WebViews may throttle animation frames. The playback clock remains Web Audio.
setInterval(()=>{if(t.src)updateCursor()},180)
function mainSlot(i){
 const count={}
 for(const n of S.view.channels[i].notes)count[n.slot]=(count[n.slot]||0)+n.baseEnd-n.baseStart
 return Object.keys(count).sort((a,b)=>count[b]-count[a])[0]
}
function drawTracks(){
 const el=$('#tracks')
 el.innerHTML='<div class="row">通道 &nbsp; / &nbsp; 乐器<div class="spacer"></div>混音</div>'+S.view.channels.map((c,i)=>{
   const text=label(mainSlot(i))
   return `<div class="row ${i===S.ch?'sel':''}" data-ch="${i}" style="--ch:${colors[i]}"><b>FM ${i+1}</b><span class="trackname" title="${esc(text)}">${esc(text)}</span>${['M','S'].map((m,j)=>`<button title="FM${i+1} ${j?'独奏':'静音'}" data-mix="${m}" class="${(j?S.solo:S.mute)&1<<i?'on'+m:''}">${m}</button>`).join('')}</div>`
 }).join('')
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
 t.set({mask:S.solo?((~S.solo|S.mute)&511):S.mute})
 drawTracks();roll.paint()
}
function channel(i){
 S.ch=i;S.slot=mainSlot(i);S.selected.clear()
 roll.fit();drawTracks();inspect();roll.paint()
}
function choose(n,append){
 if(!append)S.selected.clear()
 if(n){
   if(S.selected.has(n.index))S.selected.delete(n.index)
   else S.selected.add(n.index)
   S.slot=n.slot
 }
 inspect();roll.paintPiano()
}
function graph(v){
 const seq=v.macros[0].val
 const a=seq.length?seq:v.macros[3].val
 if(!a.length)return ''
 const width=240/a.length
 return `<div class="macro"><div class="row">${seq.length?'音量宏 · VOL':'预设宏 · WAVE'}<span class="mono">${a.length} STEPS</span></div><svg viewBox="0 0 240 48" preserveAspectRatio="none">${[0,12,24,36,47].map(y=>`<path d="M0 ${y}h240" stroke="#ffffff11"/>`).join('')}${a.map((n,i)=>{let h=clamp(n*3,1,46);return `<rect x="${i*width}" y="${48-h}" width="${Math.max(1,width-2)}" height="${h}" fill="var(--ch)" opacity=".67" rx="1"/>`}).join('')}</svg></div>`
}
function inspect(){
 const el=$('#inspector'), row=env(), v=row?.target, i=S.ch, ns=selected(), n=ns[0],slots=Object.keys(S.view.voices).filter(k=>k.startsWith('ch'+(i+1)+'ins'))
 if(S.slot&&!slots.includes(S.slot))slots.push(S.slot)
 const firstFx=visible().find(n=>n.effects?.length)
 $('#pianoTitle').textContent='FM '+(i+1)+' · '+label(S.slot)
 el.style.setProperty('--ch',colors[i])
 el.innerHTML=`<div class="ipart">
 <div class="row"><b>乐器</b><div class="spacer"></div><span class="chip" style="color:var(--ch)">FM ${i+1}</span></div>
 ${!v?'<p class="muted">当前通道没有音色。</p>':`<div class="name" style="color:var(--ch)">${esc(label(S.slot))}</div>
 <div class="row"><small>${esc(S.slot)} · ${origins[row.origin]||'YM2413'}</small><div class="spacer"></div>
 <div class="slots">${slots.map((k,j)=>`<button data-slot="${esc(k)}" title="${esc(label(k))}" class="${k===S.slot?'on':''}">${String(j+1).padStart(2,'0')}</button>`).join('')}</div></div>
 <label>YM2413 预设 <span class="mono">${v.macros[3].val.length?'WAVE 宏控制':''}</span></label>
 <select id="preset" title="切换预设并清除原有 WAVE 宏">${presets.map((p,j)=>`<option value="${j}" ${j===v.opllPreset?'selected':''}>${String(j).padStart(2,'0')} &nbsp; ${p}</option>`).join('')}</select>
 ${graph(v)}
 <div class="row"><button class="wide" id="instrument">${icon('sliders')} 编辑乐器</button><button id="test" title="单音试听" style="margin-top:10px">${icon('play')}</button></div>`}
 </div>
 <div class="ipart"><h3>通道混音</h3><label>增益 <input type="range" id="gain" min="-15" max="15" value="${S.gain[i]}"><output id="gainOut">${S.gain[i]} 档</output></label></div>
 <div class="ipart"><div class="row"><b>音符</b><div class="spacer"></div><small>${ns.length?ns.length+' 个已选':visible().length+' 个音符'}</small></div>
 ${n?`${expressionInfo(n)}
 <label>起点 · 采样 <input id="start" type="number" value="${n.baseStart}"></label>
 <label>时长 · 采样 <input id="len" type="number" value="${n.baseEnd-n.baseStart}"></label>
 <label>音量 <input id="velocity" type="range" min="0" max="15" value="${n.volume}"><output>${n.volume}</output></label>
 <div class="row"><button id="lower">− 半音</button><button id="raise">+ 半音</button><div class="spacer"></div><button id="del" title="删除">${icon('trash')}</button></div>
 <p class="info" id="registers"></p>`:`${firstFx?`<button class="wide" id="findFx">查看 ${name(pitch(firstFx))} · ${effectNames[firstFx.effects[0].type]} ↗</button>`:''}<p class="muted" style="margin:10px 0">点击音符查看音高与寄存器。拖动改变位置和音高，双击空白处添加音符。</p>`}</div>
 <div class="ipart"><h3>芯片映射</h3><div class="row"><span class="chip">YM2151</span> → <span class="chip">YM2413</span></div><p class="muted" style="margin-top:8px">4 算子 → 2 算子 · 8 → 9 通道<br>DT2、D2R 等参数无法直接保留。</p>
 ${S.candidate?'<button class="wide" id="autoMix">应用参考调音候选</button>':''}</div>`
 el.querySelectorAll('[data-slot]').forEach(b=>b.onclick=()=>{S.slot=b.dataset.slot;S.selected.clear();inspect();roll.paintPiano()})
 if(v){
   $('#preset').onchange=e=>commit([{op:'voice',slot:S.slot,target:{opllPreset:+e.target.value,macros:{3:{val:[]}}}}],'切换预设并停用 WAVE 宏')
   $('#instrument').onclick=editInstrument
   $('#test').onclick=()=>audition(n?pitch(n):60)
 }
 $('#gain').oninput=e=>$('#gainOut').textContent=e.target.value+' 档'
 if($('#findFx'))$('#findFx').onclick=findExpression
 $('#gain').onchange=e=>commit([{op:'gain',channel:i+1,steps:+e.target.value}],'调整 FM'+(i+1)+' 增益')
 if(n){
   $('#start').onchange=e=>change(n,{start:+e.target.value,end:+e.target.value+n.baseEnd-n.baseStart})
   $('#len').onchange=e=>change(n,{end:n.baseStart+ +e.target.value})
   $('#velocity').oninput=e=>e.target.nextElementSibling.textContent=e.target.value
   $('#velocity').onchange=e=>multi(()=>({volume:+e.target.value}),'调整音量')
   $('#del').onclick=remove;$('#lower').onclick=()=>shift(-1);$('#raise').onclick=()=>shift(1)
   const raw=$('#registers')
   if(i<8&&Number.isInteger(n.index)){
     raw.textContent='KC '+n.kc+' · KF '+n.kf+' · TL '+n.tl+(n.parts?' · '+n.parts.length+' 分块':'')
     request(api('raw','&ch='+(i+1)+'&i='+n.index)).then(r=>{
       let hex=x=>x.toString(16).toUpperCase().padStart(2,'0')
       raw.textContent+='\n'+r.segments.flatMap(g=>g.regs).slice(0,8).map(w=>hex(w.reg)+'='+hex(w.val)).join(' ')
     }).catch(toast)
   }
 }
 if($('#autoMix'))$('#autoMix').onclick=()=>commit([{op:'candidate'}],'应用参考调音候选')
}
function editInstrument(){
 if(!env())return
 const slot=S.slot
 openInstrument({...codec,slot,...env(),tickRate:S.view.tickRate,onApply:async change=>{
   await commit([{op:'voice',slot,...change}],'调整 '+slot,false,true)
 }})
}
function audition(midi){if(env())codec.onAudition(env().target,midi).catch(toast)}
function change(n,set){commit([{op:'note',key:key(n),set}],'调整音符')}
function multi(fn,title){const ops=selected().map(n=>({op:'note',key:key(n),set:fn(n)}));if(ops.length)commit(ops,title)}
function remove(){multi(()=>({deleted:true}),'删除音符')}
function shift(delta){multi(n=>({transpose:(n.transpose||0)+delta}),'移调 '+delta+' 半音')}
function add(start,end,midi){
 if(S.ch===8)return toast('FM9 由联动音色控制')
 const slot=S.slot||Object.keys(S.view.voices)[0]
 commit([{op:'add',channel:S.ch+1,start,end,midi,slot}],'添加音符')
}
roll=new Roll(S,t,{channel,select:choose,change,add,remove,audition})
function readGrid(){
 const timing=S.timing
 const manual=+localStorage.getItem('grid-'+S.id)
 const savedOrigin=+localStorage.getItem('phase-'+S.id)
 const custom=manual>=20&&manual<=480
 S.refBpm=custom?manual:timing.bpm
 S.origin=custom?clamp(Math.round(savedOrigin)||0,0,t.total):timing.origin
 S.beatSamples=custom?44100*60/S.refBpm:timing.beatSamples
 S.subdivision=timing.fineSubdivision
 $('#snap').options[0].textContent='自动 · '+S.subdivision+' 格/拍'
 $('#tempoMode').textContent=custom?'手动':!timing.estimated?'默认':timing.confidence<.5?'待确认':'自动'
 $('#tempo').title=`参考 ${+S.refBpm.toFixed(2)} BPM · 起拍偏移 ${S.origin} 采样 · 点击校准网格与播放速度`
}
async function load(id,reset=true){
 const serial=S.serial=(S.serial||0)+1
 S.busy=true;status('正在读取 '+id+'…')
 try{
   const data=await request('song?id='+id)
   if(serial!==S.serial)return
   if(reset){
     t.reset();silence();S.ch=0;S.selected.clear();S.solo=S.mute=0
     roll.from=0;roll.span=44100*6
     $('#snap').value='auto'
   }
   Object.assign(S,data)
   const time=S.timing.timeBase
   t.total=time.totalSamples
   t.loopPoint=Math.max(0,time.loopSample)
   t.ratio=S.tempo
   readGrid()
   if(reset||!env())S.slot=mainSlot(S.ch)
   if(reset)roll.fit()
   $('#title').textContent=S.name.slice(3)
   $('#songId').textContent=id.startsWith('u')?'＋':id
   $('#album').textContent=id.startsWith('u')?'本地导入 · OPM':S.album+'  /  X68000'
   $('#baseline').hidden=!S.undo
   const ns=S.view.channels.slice(0,8).flatMap(c=>c.notes)
   const vib=ns.filter(n=>n.effects?.some(x=>x.type==='vibrato')).length
   $('#noteCount').textContent=ns.length.toLocaleString('en-US')+' 音符'+(vib?' · '+vib+' 处颤音':'')
   $('#noteCount').title=S.timing.evidence.noteBlocks+' 个原始分块 · '+S.timing.keyOns+' 次原始起音 · 音符统计不含联动声部'
   $('#stats').textContent='JSON.GZ '+(S.compressedBytes/1024).toFixed(1)+' KB'
   $('#undo').disabled=!S.undo
   $('#redo').disabled=!S.redo
   $('#ai').classList.toggle('hot',!!S.proposal)
   drawTracks();inspect();roll.paint()
 }finally{if(serial===S.serial){S.busy=false;controls()}}
}
async function commit(ops,label,mode='commit',propagate=false){
 if(S.busy||!S.view){
   if(propagate)throw Error('当前工程尚未就绪')
   return toast('正在处理上一次操作，请稍后重试')
 }
 const active=!!t.src,song=S.id
 t.pause()
 S.busy=true;controls()
 try{
   await request(api('action'),{revision:S.revision,ops,label,mode:mode||'commit'})
   t.mode='target'
   if(S.id===song)await load(song,false)
   if(active)t.play()
 }catch(e){
   S.busy=false;controls();roll.paint();inspect()
   if(!document.querySelector('dialog[open]')&&e.message.includes('版本已更新'))await load(song,false)
   if(propagate)throw e
   toast(e)
 }
}
function dialog(title,content){
 $('#dialogContent').innerHTML=`<div class="row"><h2>${esc(title)}</h2><div class="spacer"></div><button aria-label="关闭" id="close">${icon('close')}</button></div>${content}`
 $('#close').onclick=close
 if(!$('#popup').open)$('#popup').showModal()
}
function close(){$('#popup').close()}
$('#songs').onclick=async()=>{
 const songs=await request('songs')
 dialog('本地曲库 · '+songs.length+' 首',`<div class="row"><input style="flex:1" id="filter" placeholder="搜索曲名或编号"><button class="primary" id="openVgm">${icon('folder')} 打开 VGM / 工程</button></div><div class="list" id="choices"></div>`)
 function filter(){
   const q=$('#filter').value.toLowerCase()
   $('#choices').innerHTML=songs.filter(x=>x.name.toLowerCase().includes(q)).map(x=>`<button class="${x.id===S.id?'active':''}" data-id="${x.id}"><span class="mono">${x.id.startsWith('u')?'＋':x.id}</span> ${esc(x.name.slice(3))}<small>${x.reference?'手调 '+x.reference:x.candidate?'调音候选':x.saved?'已编辑':'本地导入'}</small></button>`).join('')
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
     dialog(file.name,`<p id="message">${archive?'恢复移植快照会创建一次可撤销的编辑。':'单颗 YM2151 可逐音符移植到 YM2413。其他芯片可用事件工程浏览寄存器、循环和编排音频片段。'}</p><div class="row"><button id="importOPM" class="primary">${archive?'恢复工程':'逐音符移植'}</button><button id="importLog" ${archive?'hidden':''}>打开事件工程</button></div>`)
     $('#importOPM').onclick=open;$('#importLog').onclick=logs
   }
   picker.click()
 }
}
$('#tempo').onclick=()=>{
 if(!S.view)return
 const a=S.timing,e=a.evidence
 dialog('速度与网格',`<div class="timingInfo">
 <div class="row"><b>${a.estimated?'自动估计　'+ +a.bpm.toFixed(2)+' BPM':'起音不足，暂用 120 BPM'}</b><div class="spacer"></div><button id="detect" class="chip">恢复自动</button></div>
 <p>${e.noteBlocks} 个原始分块 · ${a.keyOns} 次起音${a.estimated?' · 置信度 '+Math.round(a.confidence*100)+'%<br>每拍 '+a.subdivision+' 等分，吸附细分为 '+a.fineSubdivision+' 格/拍<br>起拍偏移 '+a.origin+' 采样 · 对齐误差中位数 '+(e.medianErrorSamples/44.1).toFixed(2)+' ms':''}</p>
 ${a.alternatives.length?`<div class="row"><small>其他候选</small>${a.alternatives.map((v,i)=>`<button data-choice="${i}">${+v.bpm.toFixed(2)}</button>`).join('')}</div>`:''}</div>
 <label class="setting">参考 BPM<input type="number" id="ref" min="20" max="480" step="any" value="${S.refBpm}"></label>
 <label class="setting">起拍偏移 · 采样<input type="number" id="origin" min="0" max="${t.total}" value="${S.origin}"></label>
 <label class="setting">工作 BPM<input id="speed" type="number" step="any" value="${+(S.refBpm*S.tempo).toFixed(5)}"></label>
 <p>参考速度和偏移只调整网格。单独修改工作 BPM 会改变工作版的播放速度。量化可在钢琴卷帘中另行应用。</p>
 <button id="setTempo" class="primary wide">应用</button>`)
 let speedChanged=false
 $('#speed').oninput=()=>speedChanged=true
 $('#ref').oninput=()=>{speedChanged=false;$('#speed').value=+(+$('#ref').value*S.tempo).toFixed(5)}
 const setFields=v=>{$('#ref').value=v.bpm;$('#origin').value=v.origin;$('#ref').oninput()}
 $('#detect').onclick=()=>setFields(a)
 document.querySelectorAll('[data-choice]').forEach(b=>b.onclick=()=>setFields(a.alternatives[+b.dataset.choice]))
 $('#setTempo').onclick=()=>{
   const r=+$('#ref').value, origin=+$('#origin').value, ratio=speedChanged?+$('#speed').value/r:S.tempo
   if(r<20||r>480||ratio<.25||ratio>4)return toast('参考值应在 20 ~ 480，速度应在 0.25 ~ 4 倍')
   if(!Number.isInteger(origin)||origin<0||origin>t.total)return toast('起拍偏移超出曲目长度')
   if(r===a.bpm&&origin===a.origin){
     localStorage.removeItem('grid-'+S.id);localStorage.removeItem('phase-'+S.id)
   }else{
     localStorage.setItem('grid-'+S.id,r);localStorage.setItem('phase-'+S.id,origin)
   }
   close();readGrid();controls();roll.paint()
   if(Math.abs(ratio-S.tempo)>1e-7)commit([{op:'tempo',ratio}],'调整播放速度')
 }
}
$('#quant').onclick=()=>{
 if($('#snap').value==='0')return toast('请先选择吸附精度')
 if(S.ch===8)return toast('请量化 FM9 对应的源音符')
 const ns=selected().length?selected():visible().filter(n=>!t.range||n.baseStart>=t.range[0]&&n.baseStart<t.range[1])
 if(!ns.length)return toast('选区内没有可量化的起音')
 dialog('量化起点',`<p>FM ${S.ch+1} · ${ns.length} 个音符 · 每格 ${+roll.step.toFixed(2)} 采样 · 偏移 ${S.origin} 采样。颤音和滑音随音符移动。重叠时单音通道会裁切前音，原曲保持不变。</p>
 <label class="setting">强度 % <input id="strength" type="number" min="1" max="100" value="100"></label>
 <button id="applyQ" class="primary wide">应用到${selected().length?'选中音符':t.range?'选区':'本通道'}</button>`)
 $('#applyQ').onclick=()=>{const strength=+$('#strength').value/100;close();commit([{op:'quantize',keys:ns.map(key),step:roll.step,anchor:S.origin,strength}],'量化音符起点')}
}
$('#export').onclick=()=>{
 if(!$('#creation').hidden)return composer?.exportMusic()
 dialog('导出 · '+S.name,`<div class="list"><button data-file="vgm">${icon('download')} YM2413 · 工作版 VGM<small>试听输出</small></button><button data-file="project">${icon('folder')} 工程快照 · ZIP<small>原曲、映射、编辑、成品</small></button><button data-file="json">${icon('grid')} 结构化原曲 · JSON.GZ<small>无 raw 副本</small></button></div><p>${esc((S.view.warnings||[]).slice(0,4).join(' · '))}</p>`)
 document.querySelectorAll('[data-file]').forEach(b=>b.onclick=()=>{
   const a=document.createElement('a');a.href='/api/'+api('export','&kind='+b.dataset.file);a.download='';a.click();close()
 })
}
$('#stats').onclick=()=>dialog('工程存储',`<p>原版 VGM · ${S.sourceBytes.toLocaleString()} 字节<br>结构化缓存 · ${S.compressedBytes.toLocaleString()} 字节<br>编辑历史 · ${S.editBytes.toLocaleString()} 字节</p><p>原始寄存器保留在源文件中。侧边文件只保存你的编辑和历史，缓存可从原曲重建。</p><p>${esc(S.view.warnings.slice(0,10).join('\n'))}</p>`)
$('#help').onclick=()=>dialog('编辑与快捷键','<p>空格　播放 / 暂停<br>Home　回到起点<br>A / B　原曲 / 工作版<br>L　切换循环<br>Ctrl + Z / Y　撤销 / 重做<br>↑ ↓　选中音符升降半音<br>Delete　删除选中音符</p><p>在总览上拖出选区以循环。钢琴卷帘中双击新增，Shift 点击多选，拖动音符右缘调整音长。滚轮上下移调视图，Shift + 滚轮横移，Ctrl + 滚轮缩放。点击琴键试听。</p>')
$('#ai').onclick=()=>{
 const editing=!$('#studio').hidden
 dialog('AI 协作',editing?`<p>当前曲目 ${esc(S.name)} · 修订 ${S.revision}<br>FM ${S.ch+1} · ${esc(S.slot||'')} · ${selected().length} 个音符</p>
 <p>可以直接在 Codex 对话里说出改动。AI 通过本机接口提交方案，试听后可以采纳或撤回。音乐不会自动上传。</p>
 ${S.proposal?`<h3>${esc(S.proposal)}</h3><div class="row"><button id="hear">试听方案</button><button id="accept" class="primary">采纳</button><button id="reject">放弃</button></div>`:'<p>当前没有待审方案。</p>'}
 <button class="wide" id="copyState">复制当前选区信息</button>`:'<p>原创工程由乐器、音符与步进参数组成。可通过本地编曲接口读取和编辑，再用 Furnace 原生引擎渲染。</p>')
 if(!editing)return
 $('#copyState').onclick=async()=>{
   await navigator.clipboard.writeText(JSON.stringify(selection()))
   close();toast('已复制')
 }
 if(S.proposal){
   $('#hear').onclick=async()=>{t.pause();close();await listen(await request(api('audio','&mode=proposal'),null,true))}
   for(const m of ['accept','reject'])$('#'+m).onclick=()=>{silence();close();commit([],m,m)}
 }
}
function selection(){return {id:S.id,revision:S.revision,channel:S.ch+1,slot:S.slot,keys:selected().map(key),range:t.range,position:t.position,grid:roll.step,anchor:S.origin,refBpm:S.refBpm,tempo:S.tempo}}
$('#play').onclick=()=>t.toggle()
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
for(const b of document.querySelectorAll('[data-mode]'))b.onclick=()=>{t.set({mode:b.dataset.mode});inspect();roll.paintPiano()}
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
  showCompose(true);composer.paint()
 }catch(e){toast(e)}
}
$('#arrange').onclick=()=>{composer?.stop();showCompose(false)}
$('#tools').onclick=async()=>{
 t.pause();composer?.stop()
 try{await (await import('./toolbox.js')).openTools({toast})}catch(e){toast(e)}
}
document.addEventListener('keydown',e=>{
 if($('#studio').hidden||document.querySelector('dialog[open]')||/INPUT|TEXTAREA|SELECT/.test(e.target.tagName))return
 const k=e.key.toLowerCase(),selector=e.ctrlKey?({z:'#undo',y:'#redo'})[k]:({' ':'#play',home:'#home',l:'#loop',a:'[data-mode=source]',b:'[data-mode=target]',delete:'#del',arrowup:'#raise',arrowdown:'#lower'})[k]
 if(selector){e.preventDefault();$(selector)?.click()}
})
setInterval(async()=>{
 if(!S.view||S.busy||$('#studio').hidden||document.hidden)return
 try{
   const state=await request('status?id='+S.id,selection())
   if(!S.busy&&state.id===S.id&&S.revision!==state.revision&&!document.querySelector('dialog[open]')){
     t.pause();await load(S.id,false);toast(S.proposal?'有新的 AI 方案，点击 AI 协作试听':'工程已更新')
   }
 }catch{}
},2400)
animate()
load(S.id).catch(e=>{status('加载失败');toast(e)})
