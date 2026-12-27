import {$,colors,name,clamp} from './roll.js'
import {catalog} from './catalog.js'
import {instrumentName} from './instrument.js'
import {CompositionPlayer,pressVoice} from './audio.js'

export async function init({request,toast,dialog,close,icon,codec,esc,download,listen,silence,openInstrument}){
 const call=(key,data,binary)=>request('compose/'+key,data,binary)
 const [meta,draft]=await Promise.all([call('systems'),call('draft')])
 const {systems,version}=meta
 const byId=i=>systems.find(s=>s.id===i)
 const blank=()=>({name:'Untitled',systems:[137],bpm:120,stepsPerBeat:4,length:32,loop:true,notes:[],voices:{},mute:[],waves:[]})
 let p=draft.project||blank(),rev=draft.revision,stack=[],future=[],chosen=0,page=0,top=71,focus=null,player,saving=Promise.resolve(),dirty=false
 let paintId, pending=0,token=0
 const channels=()=>p.systems.flatMap((id,sys)=>byId(id).channels.map((c,j)=>({...c,id,sys,j})))
 const ctx=()=>channels()[chosen]
 const pitchClass=['FM','Pulse','Noise','Wavetable','PCM','operators','Timer']
 const root=$('#creation')
 root.innerHTML=`<section class="panel ctop">
 <input id="cname" aria-label="Title" maxlength="100"><button id="cplay" class="primary">${icon('play')} Play</button><button id="cloop" title="Loop">${icon('loop')}</button>
 <label>BPM<input type="number" id="cbpm" min="10" max="999"></label>
 <label>Per beat<select id="cspb">${[1,2,3,4,6,8,12,16,24,32].map(i=>'<option value="'+i+'">'+i+' steps</option>').join('')}</select></label>
 <label>Total steps<input id="clen" type="number" min="1" max="256"></label>
 <div class="spacer"></div>
 <button title="Undo" id="cundo">${icon('undo')}</button><button title="Redo" id="credo">${icon('redo')}</button>
 <button id="copen">${icon('folder')} Open</button><button id="cnew">${icon('plus')} New</button>
 </section>
 <section class="panel" id="carr"><div class="laneTitle">${icon('tracks')} Arrangement <small id="cinfo"></small><div class="spacer"></div><button id="ccopy">Duplicate current 16 steps at the end</button></div><div id="crack"></div></section>
 <section class="panel" id="cnotes"><div class="laneTitle">${icon('keys')} Step editor <small id="cvoice"></small><div class="spacer"></div><small>Click to enter · Drag to extend · Right-click to delete</small><button id="cprev">‹</button><span id="cpage"></span><button id="cnext">›</button></div>
 <div id="cgrid"><canvas></canvas><div class="head" hidden></div></div></section>
 <aside class="panel" id="cside"></aside>
 <footer><span class="light"></span><span id="cwarning">Furnace ${esc(version)} · ${systems.length} configurations</span><div class="spacer"></div><span id="csaved">Local draft · r${rev}</span></footer>`
 const grid=$('#cgrid canvas')
 function save(){
     const project=structuredClone(p)
   dirty=true;pending++
   saving=saving.then(async()=>{
     try{
       const d=await call('draft',{project,revision:rev})
       rev=d.revision;dirty=false
       $('#csaved').textContent='Saved locally · r'+rev
     }catch(e){$('#csaved').textContent='Unsaved. Export a copy of your project.';toast(e)}
     finally{pending--}
   })
 }
 setInterval(async()=>{
   if(root.hidden||pending||dirty||document.querySelector('dialog[open]'))return
   try{
     const before=rev,s=await call('draft?revision=1')
     if(before===rev&&s.revision!==rev){
       const d=await call('draft')
       if(before===rev&&!pending&&!dirty&&d.project&&!document.querySelector('dialog[open]')){
         rev=d.revision;reset(d.project,false)
       }
     }
   }catch{}
 },3500)
 function modify(fn){
   stack.push(structuredClone(p));if(stack.length>50)stack.shift()
   future=[];fn();save();paint()
   if(player)renderPlayback()
 }
 function reset(obj,write=true){
   chosen=page=0;focus=null
   if(write){stop();modify(()=>p=obj)}
   else{stack=[];future=[];p=obj;paint();if(player)renderPlayback()}
 }
 function history(src,dest){
   if(!src.length)return
   dest.push(p);p=src.pop();focus=null;save();paint()
   if(player)renderPlayback()
 }
 function updateLength(length){
   if(length<1||length>256||!Number.isInteger(length)||p.notes.some(n=>n.step+n.duration>length)){
     $('#clen').value=p.length;return toast('Range 1 ~ 256 steps. Existing notes cannot be truncated.')
   }
   modify(()=>p.length=length)
 }
 function rack(){
   const ch=channels()
   $('#cinfo').textContent=ch.length+' channels · '+p.notes.length+' notes'
   const bars=$('#crack')
   bars.innerHTML=ch.map((c,i)=>{
     const color=colors[i%9],muted=p.mute.includes(i)
     return `<div class="r ${i===chosen?'on':''}" data-i="${i}" style="--chip:${color};--step:${100/p.length}%;opacity:${muted?.45:1}">
     <span class="chan"><small>${String(i+1).padStart(2,'0')}</small>${esc(c.short||c.name)}</span><span class="voice">${esc(instrumentName(p.voices[i]?.name)||pitchClass[c.type]||c.name)}</span>
     <button data-mute> M </button>
     <div class="steps"><div class="slice" style="left:${page/p.length*100}%;width:${Math.min(16,p.length-page)/p.length*100}%"></div>
     ${p.notes.filter(n=>n.channel===i).map(n=>`<div style="left:${n.step/p.length*100}%;width:calc(${n.duration/p.length*100}% - 1px)">${n.duration*690/p.length>24?name(n.midi):''}</div>`).join('')}</div></div>`
   }).join('')
   bars.onclick=e=>{
     const row=e.target.closest('[data-i]')
     if(!row)return
     const i=+row.dataset.i
     if(e.target.hasAttribute('data-mute'))return modify(()=>p.mute=p.mute.includes(i)?p.mute.filter(v=>v!==i):[...p.mute,i])
     chosen=i;focus=null
     const area=e.target.closest('.steps')
     if(area)page=16*Math.floor((e.clientX-area.getBoundingClientRect().left)/area.clientWidth*p.length/16)
     const n=p.notes.find(n=>n.channel===chosen&&n.step>=page&&n.step<page+16)
     if(n)top=clamp(n.midi+7,15,127)
     paint()
   }
 }
 function switchSystem(index){
   catalog(meta,p.systems[index],id=>replaceSystem(index,id),{dialog,close,esc})
 }
 function replaceSystem(index,id){
   const old=channels(),ids=[...p.systems]
   if(id)ids[index]=id
   else ids.splice(index,1)
   if(ids.length>16||ids.reduce((a,v)=>a+byId(v).channels.length,0)>128)return toast('Chip or channel limit exceeded')
   const map=old.map(c=>{
     if(c.sys===index&&(!id||c.j>=byId(id).channels.length))return -1
     const k=c.sys-(!id&&c.sys>index?1:0)
     return ids.slice(0,k).reduce((a,v)=>a+byId(v).channels.length,0)+c.j
   })
   if(p.notes.some(n=>map[n.channel]===-1))return toast('Clear notes on removed channels first')
   modify(()=>{
     p.systems=ids
     if(!ids.some(x=>byId(x).sampleFormats?.includes(p.sampleFormat)))p.sampleFormat=-1
     p.notes.forEach(n=>n.channel=map[n.channel])
     p.mute=p.mute.map(i=>map[i]).filter(i=>i>=0)
     p.voices=Object.fromEntries(Object.entries(p.voices).filter(([i])=>old[i].sys!==index).map(([i,v])=>[map[i],v]))
     chosen=id?ids.slice(0,index).reduce((a,v)=>a+byId(v).channels.length,0):0;focus=null
   })
 }
 function side(){
   const c=ctx(),sys=byId(c.id),v=p.voices[chosen],w=Math.min(256,sys.waveWidth||32)
   $('#cside').innerHTML=`<div class="ipart"><div class="row"><b>Chip rack</b><div class="spacer"></div><button id="cadd">${icon('plus')} Add</button></div>
   <div id="systems">${p.systems.map((id,i)=>`<div class="row"><button class="wide" style="margin:0" data-sys="${i}">${esc(byId(id).name)} ${icon('down')}</button>${p.systems.length>1?`<button data-rm="${i}">${icon('close')}</button>`:''}</div>`).join('')}</div>
   <small>Changing chips resets the patches. This can be undone.</small></div>
   <div class="ipart"><small>${esc(c.name)} · ${pitchClass[c.type]||'Other'}</small>
   <div class="name" style="color:${colors[chosen%9]}">${esc(instrumentName(v?.name)||'Default instrument')}</div>
   <button class="wide" id="cins">${icon('sliders')} Edit instrument</button>
   ${sys.waveHeight?`<label>Wavetable 00 <small>${w} points × ${sys.waveHeight} levels</small></label><canvas id="cwave"></canvas>`:''}
   ${sys.sampleFormats?.length?`<button id="csample" class="wide">${icon('folder')} ${esc(p.sampleName||'Load PCM · WAV')}</button><label>Sample format</label><select id="pcmFormat"><option value="-1">Converted automatically by the engine</option>${[...new Set(p.systems.flatMap(id=>byId(id).sampleFormats))].map(i=>`<option value="${i}" ${p.sampleFormat===i?'selected':''}>${esc(meta.sampleFormats.find(f=>f.id===i)?.name)}</option>`).join('')}</select>`:''}
   <p class="muted">${esc(sys.vgmCompatibility||'')}</p><p class="muted" style="color:#ffd18b">${esc(sys.sampleCompatibility?.[p.sampleFormat]||'')}</p></div>
   <div class="ipart"><h3>${focus?'Note · '+name(focus.midi):'Note entry'}</h3>
   ${focus?`<label>Pitch<input type="number" id="cpitch" min="0" max="127" value="${focus.midi}"></label><label>Length · steps<input type="number" id="cdur" value="${focus.duration}"></label>
   <label>Volume<input type="range" id="clevel" min="0" max="100" value="${Math.round(focus.volume*100)}"></label>
   <button class="wide" id="cdel">${icon('trash')} Delete note</button>`:'<p class="muted">Click the step grid to enter notes. Scroll to change octave. Click a key to audition the instrument.</p>'}</div>`
   $('#cadd').onclick=()=>switchSystem(p.systems.length)
   document.querySelectorAll('[data-sys]').forEach(b=>b.onclick=()=>switchSystem(+b.dataset.sys))
   document.querySelectorAll('[data-rm]').forEach(b=>b.onclick=()=>replaceSystem(+b.dataset.rm,0))
   $('#cins').onclick=async()=>{
     try{
       const target=v||await call('default',{system:c.id,channel:c.j})
       const index=chosen,project=p
       let previous=p.voices[index]
       openInstrument({...codec,slot:c.short,standalone:true,target,onAudition:(voice,midi,hz)=>{
         return pressVoice(voice,midi,hz,signal=>request('compose/audition',
           {voice,midi,system:c.id,channel:c.j},true,signal),toast,/YM2413|OPLL/i.test(byId(c.id).name))
       },onApply:async ({target})=>{
         if(p!==project||p.voices[index]!==previous||channels()[index]?.id!==c.id)
           throw Error('Composition changed. Reopen the instrument.')
         if(target)modify(()=>{previous=p.voices[index]=structuredClone(target)})
       }})
     }catch(e){toast(e)}
   }
   if($('#csample'))$('#csample').onclick=()=>pick('.wav',async file=>{
     if(file.size>8388608)throw Error('Maximum sample length 8 MB')
     const reader=new FileReader()
     reader.onload=()=>modify(()=>{p.sample=reader.result.split(',')[1];p.sampleName=file.name})
     reader.readAsDataURL(file)
   })
   if($('#pcmFormat'))$('#pcmFormat').onchange=e=>modify(()=>p.sampleFormat=+e.target.value)
   if($('#cwave'))wave(w,Math.min(255,(sys.waveHeight||32)-1))
   if(focus){
     $('#cpitch').onchange=e=>modify(()=>focus.midi=clamp(Math.round(+e.target.value),0,127))
     $('#cdur').onchange=e=>put({...focus,duration:Math.max(1,Math.round(+e.target.value))})
     $('#clevel').onchange=e=>modify(()=>focus.volume=+e.target.value/100)
     $('#cdel').onclick=()=>del(focus)
   }
 }
 async function audition(voice,midi){
   const c=ctx()
   await listen(await call('audition',{voice,midi,system:c.id,channel:c.j},true))
 }
 function wave(w,max){
   const el=$('#cwave'),g=el.getContext('2d')
   const points=Array.from({length:w},(_,i)=>p.waves[0]?.[i]??Math.round((.5+.48*Math.sin(i*Math.PI*2/w))*max))
   const paintWave=()=>{
     el.width=el.clientWidth*2;el.height=el.clientHeight*2;g.fillStyle=colors[chosen%9]
     points.forEach((v,i)=>g.fillRect(i*el.width/w,el.height,Math.max(1,el.width/w-1),-v/max*el.height-1))
   }
   paintWave()
   function set(e){points[clamp(Math.floor(e.offsetX*w/el.clientWidth),0,w-1)]=clamp(Math.round((1-e.offsetY/el.clientHeight)*max),0,max);paintWave()}
   el.onpointerdown=e=>{el.setPointerCapture(e.pointerId);set(e)}
   el.onpointermove=e=>{if(el.hasPointerCapture(e.pointerId))set(e)}
   el.onpointerup=()=>modify(()=>{p.waves[0]=points;p.waveHeight=max+1})
 }
 function paint(){
   chosen=clamp(chosen,0,channels().length-1);page=clamp(page,0,16*Math.floor((p.length-1)/16))
   $('#cname').value=p.name==='未命名作品'&&!p.notes.length?'Untitled':p.name
   $('#cbpm').value=p.bpm;$('#cspb').value=p.stepsPerBeat;$('#clen').value=p.length
   $('#cloop').classList.toggle('hot',p.loop)
   $('#cundo').disabled=!stack.length;$('#credo').disabled=!future.length
   $('#cprev').disabled=page===0;$('#cnext').disabled=page+16>=p.length
   $('#cpage').textContent=(page+1)+'–'+Math.min(p.length,page+16)
   $('#cvoice').textContent=ctx().name
   rack();side();paintGrid()
 }
 function put(n){
   const next=p.notes.filter(v=>v.channel===chosen&&v.step>n.step).sort((a,b)=>a.step-b.step)[0]
   n.duration=clamp(n.duration,1,(next?.step??p.length)-n.step)
   modify(()=>{
     const older=p.notes.find(v=>v.channel===chosen&&v.step<n.step&&v.step+v.duration>n.step)
     if(older)older.duration=n.step-older.step
     p.notes=p.notes.filter(v=>v.channel!==chosen||v.step!==n.step);p.notes.push(n);focus=n
   })
 }
 function del(n){modify(()=>{p.notes=p.notes.filter(x=>x!==n);focus=null})}
 let ghost
 function paintGrid(){
   const w=grid.clientWidth,h=grid.clientHeight,g=grid.getContext('2d')
   if(!w)return
   grid.width=w*2;grid.height=h*2;g.scale(2,2);g.font='11px Consolas';g.textBaseline='middle'
   const cw=(w-56)/16,rh=(h-22)/16,fill=(x,y,w,h,c)=>{g.fillStyle=c;g.fillRect(x,y,w,h)}
   for(let j=0;j<16;j++){
     const m=top-j,y=22+rh*j,black=name(m).includes('♯')
     fill(0,y,55,rh-1,black?'#333943':'#b8c1cf');g.fillStyle=black?'#eee':'#17191c';g.fillText(name(m),14,y+rh/2)
     for(let i=0;i<16;i++){
       const x=56+cw*i
       if(!j){g.fillStyle=(i+page)%p.stepsPerBeat?'#8a939e':'#eef1f3';g.fillText(String(page+i+1),x+6,11)}
       fill(x,y,cw-1,rh-1,page+i>=p.length?'#101114':(i+page)%p.stepsPerBeat===0?(black?'#232830':'#282f36'):(black?'#14181d':'#1c2026'))
     }
   }
   g.beginPath();g.rect(56,22,w-56,h-22);g.clip()
   for(const n of ghost?[...p.notes,ghost]:p.notes){
     if(n.channel!==chosen)continue
     const x=56+cw*(n.step-page),y=22+(top-n.midi)*rh
     fill(x+1,y+1,cw*n.duration-2,rh-2,n===focus||n===ghost?'#eeffcc':colors[chosen%9]);g.fillStyle='#162124';g.fillText(name(n.midi),x+5,y+rh/2)
   }
 }
 const col=e=>page+Math.floor((e.offsetX-56)*16/(grid.clientWidth-56))
 const tone=e=>top-Math.floor((e.offsetY-22)*16/(grid.clientHeight-22))
 const event=e=>p.notes.find(n=>n.channel===chosen&&n.step<=col(e)&&n.step+n.duration>col(e)&&n.midi===tone(e))
 grid.oncontextmenu=e=>{e.preventDefault();const n=event(e);if(n)del(n)}
 grid.onwheel=e=>{e.preventDefault();top=clamp(top-Math.sign(e.deltaY)*3,15,127);paintGrid()}
 grid.onpointerdown=async e=>{
   if(e.button!==0||e.offsetY<22||col(e)>=p.length)return
   if(e.offsetX<56){
     const c=ctx()
     try{await audition(p.voices[chosen]||await call('default',{system:c.id,channel:c.j}),tone(e))}catch(e){toast(e)}
     return
   }
   const n=event(e)
   if(n){focus=n;paint();return}
   ghost={channel:chosen,step:col(e),midi:tone(e),volume:.85,duration:1}
   grid.setPointerCapture(e.pointerId);paintGrid()
 }
 grid.onpointermove=e=>{if(ghost){ghost.duration=clamp(1+col(e)-ghost.step,1,p.length-ghost.step);paintGrid()}}
 grid.onpointercancel=()=>{ghost=null;paintGrid()}
 grid.onpointerup=()=>{if(ghost){const n=ghost;ghost=null;put(n)}}
 new ResizeObserver(paintGrid).observe(grid.parentElement)
 function pick(accept,fn){
   const input=document.createElement('input');input.type='file';input.accept=accept
   input.onchange=()=>{if(input.files[0])fn(input.files[0]).catch(toast)}
   input.click()
 }
 $('#copen').onclick=()=>pick('.vgmc,.json',async f=>{
   const d=JSON.parse(await f.text())
   if(d.format!=='vgm-studio/steps-1'||!d.project.systems.length||!d.project.systems.every(byId)||!Array.isArray(d.project.notes))throw Error('Unrecognized step project')
   const v=d.project,count=v.systems.reduce((a,id)=>a+byId(id).channels.length,0)
   if(count>128||!Number.isInteger(v.length)||v.length<1||v.length>256||!Number.isFinite(v.bpm)||v.bpm<10||v.bpm>999||
      !Number.isInteger(v.stepsPerBeat)||v.stepsPerBeat<1||v.stepsPerBeat>32||typeof v.name!=='string'||
      !v.voices||!Array.isArray(v.mute)||!Array.isArray(v.waves)||v.notes.some(n=>
       ![n.midi,n.step,n.channel,n.duration].every(Number.isInteger)||n.channel<0||n.channel>=count||n.midi<0||n.midi>127||
       n.step<0||n.duration<=0||n.step+n.duration>v.length||!Number.isFinite(n.volume)||n.volume<0||n.volume>1))
     throw Error('Invalid channel, note or tempo. Your current project is unchanged.')
   reset(d.project)
 })
 $('#cnew').onclick=()=>reset(blank())
 $('#cname').onchange=e=>modify(()=>p.name=e.target.value.slice(0,100)||'Untitled')
 $('#cbpm').onchange=e=>modify(()=>p.bpm=clamp(+e.target.value,10,999))
 $('#cspb').onchange=e=>modify(()=>p.stepsPerBeat=+e.target.value)
 $('#clen').onchange=e=>updateLength(+e.target.value)
 $('#cprev').onclick=()=>{page-=16;paint()};$('#cnext').onclick=()=>{page+=16;paint()}
 $('#cundo').onclick=()=>history(stack,future);$('#credo').onclick=()=>history(future,stack)
 $('#cloop').onclick=()=>modify(()=>p.loop=!p.loop)
 $('#ccopy').onclick=()=>{
   if(p.length>240)return toast('This pattern supports up to 256 steps')
   modify(()=>{
     const start=p.length
     p.notes.push(...p.notes.filter(n=>n.step>=page&&n.step<page+16).map(n=>({...n,step:start+n.step-page,duration:Math.min(n.duration,16+page-n.step)})))
     p.length+=16;page=Math.floor(start/16)*16
   })
 }
 async function build(){
   const result=await call('build',p)
   $('#cwarning').textContent=result.warnings||'Furnace '+version+' · '+result.tickRate.toFixed(2)+' Hz · '+result.ticksPerStep+' ticks / step'
   $('#cwarning').title=result.warnings
   return result
 }
 function stop(){
   token++
   player?.stop();player=null
   silence();cancelAnimationFrame(paintId);$('#cgrid .head').hidden=true
   $('#cplay').innerHTML=icon('play')+' Play'
 }
 function advance(){
   if(!player?.voice)return
   const step=player.currentTime*player.stepsPerSecond
   const i=16*Math.floor(step/16)
   if(i!==page&&i<p.length){page=i;paint()}
   const head=$('#cgrid .head');head.hidden=false;head.style.left=56+(grid.clientWidth-56)*(step-page)/16+'px'
   paintId=requestAnimationFrame(advance)
 }
 async function renderPlayback(){
   const id=++token
   try{
     const starting=!player.voice
     await player.replace(async()=>{
       const info=await build()
       if(id===token)return call('out?ext=wav&key='+info.key,null,true)
     },p.loop,p.bpm*p.stepsPerBeat/60)
     if(id===token&&starting)advance()
   }catch(e){
     if(id!==token)return
     if(!player.voice)stop()
     toast(e)
   }
 }
 $('#cplay').onclick=()=>{
   if(player)return stop()
   player=new CompositionPlayer(p.loop,stop)
   $('#cplay').innerHTML=icon('stop')+' Stop'
   renderPlayback()
 }
 function exportMusic(){
   dialog('Export composition','<div class="list">'+[['vgmc','Reopenable step project'],['fur','Furnace Project'],['vgm','VGM Log'],['wav','WAV Audio']].map(([ext,text])=>`<button data-ext="${ext}">${text}<small>.${ext}</small></button>`).join('')+'</div><p>Muted channels are excluded from renders. The step project retains the original edits.</p>')
   document.querySelectorAll('[data-ext]').forEach(b=>b.onclick=async()=>{
     const ext=b.dataset.ext
     try{
       const data=ext==='vgmc'?JSON.stringify({format:'vgm-studio/steps-1',project:p}):await call('out?ext='+ext+'&key='+(await build()).key,null,true)
       download(data,p.name.replace(/[\\/:*?"<>|]/g,'_')+'.'+ext);close()
     }catch(e){toast(e)}
   })
 }
 return {paint,stop,exportMusic}
}
