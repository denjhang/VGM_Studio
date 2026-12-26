// Each operation is independent of the open song. Object URLs expire on close.
const tools = {
 speech: ['Chip speech','TXT → VGM','Synthesize and preview text as chip speech. YM3812 speech is best previewed with the included WAV file.'],
 wav: ['Sample conversion','WAV → VGM','Rebuild short audio using harmonic fitting. Accepts 44.1 or 48 kHz, 16 bit mono or stereo PCM, up to 30 seconds.','.wav'],
 convert: ['Chip conversion','YM2151 → YM2413','Match patches against the instrument library. Convert a single YM2151 to a first-pass YM2413 arrangement.','.vgm,.vgz'],
 render: ['Render audio','VGM → WAV','Use libvgm to render one pass at 44.1 kHz stereo PCM.','.vgm,.vgz'],
 info: ['Chips and commands','VGM INFO','Inspect version, chip clocks, loops and command counts.','.vgm,.vgz'],
 roundtrip: ['Round-trip check','VGM ↔ JSON','Compare the original and rebuilt files byte by byte. VGZ is checked against the decompressed VGM stream.','.vgm,.vgz'],
 fur: ['Extract instruments','FUR → FUI','Group FM, OPM, OPLL and OPL patches by type. Avoid duplicate names within a type.','.fur']
}
function decode(data,type){
 const bytes=Uint8Array.from(atob(data), x=>x.charCodeAt(0))
 return new Blob([bytes],{type})
}
export async function openTools({toast}={}){
 const dialog=document.createElement('dialog')
 dialog.className='vgmTools'
 dialog.setAttribute('aria-labelledby','toolsTitle')
 dialog.innerHTML=`<div class="toolsHead"><h2 id="toolsTitle">Conversion tools</h2><span class="spacer"></span><small>Local processing only</small><button aria-label="Close tools">×</button></div>
 <div class="toolsBody"><div class="toolsMenu"></div>
 <section><h3></h3><p></p><form>
 <textarea aria-label="Speech text" maxlength="120" placeholder="Enter text, up to 120 characters"></textarea>
 <label class="toolsFile">Choose file<input type="file" required></label>
 <div class="toolsOptions">
 <label>Output chip<select name="chip"><option value="opm">YM2151</option><option value="opn">YM2203</option><option value="opl">YM3812</option><option value="opl3">YMF262</option></select></label>
 <label>Language<select name="language"><option value="cmn">Chinese</option><option value="en" selected>English</option><option value="ja">Japanese</option></select></label>
 <label>Speed WPM<input name="speed" type="number" min="80" max="450" value="120" required></label>
 </div>
 <div class="row"><button type="submit" class="accent">Run</button><small role="status"></small></div>
 </form><div class="toolsResult"></div></section></div>`
 document.body.append(dialog)
 const get=s=>dialog.querySelector(s), menu=get('.toolsMenu'), form=get('form')
 const file=get('[type=file]'), text=get('textarea'), submit=get('[type=submit]')
 const {chip,language,speed}=form.elements
 const status=get('[role=status]'), result=get('.toolsResult')
 let active, urls=[], request
 function clear(){
  get('audio')?.pause()
  urls.forEach(url=>URL.revokeObjectURL(url))
  urls=[]
  result.replaceChildren()
  status.textContent=''
  status.className=''
 }
 function choose(action){
  clear()
  active=action
  const [name,label,desc,accept]=tools[action]
  for(const b of menu.children)b.classList.toggle('active',b.dataset.action===action)
  get('h3').textContent=label
  get('p').textContent=desc
  const speech=action==='speech'
  text.hidden=text.disabled=!speech
  text.required=speech
  file.closest('label').hidden=file.disabled=speech
  if(file.accept!==accept)file.value=''
  file.accept=accept||''
  chip.closest('label').hidden=!speech && action!=='wav'
  chip.querySelector('[value=opl]').hidden=!speech
  chip.value=speech?'opm':'opl3'
  for(const el of [language,speed])el.closest('label').hidden=el.disabled=!speech
  submit.textContent=speech?'Synthesize':name
 }
 for(const [id,[name]] of Object.entries(tools)){
  const b=document.createElement('button')
  b.dataset.action=id
  b.textContent=name
  b.onclick=()=>choose(id)
  menu.append(b)
 }
 function output(blob,name){
  const url=URL.createObjectURL(blob)
  urls.push(url)
  if(blob.type==='audio/wav'){
   const audio=document.createElement('audio')
   audio.src=url
   audio.controls=true
   audio.volume=.6
   result.prepend(audio)
  }
  const a=document.createElement('a')
  a.href=url; a.download=name
  a.textContent='Save '+name.split('.').pop().toUpperCase()+' · '+(blob.size/1024).toFixed(1)+' KB'
  result.append(a)
 }
 form.oninput=clear
 form.onsubmit=async event=>{
  event.preventDefault()
  if(submit.disabled)return
  clear()
  const source=file.files[0]
  const speech=active==='speech'
  const base=speech?'speech':source.name.replace(/\.[^.]+$/,'')
  const name=base+'-'+chip.selectedOptions[0].textContent
  const buttons=dialog.querySelectorAll('.toolsBody button,form input,form textarea,form select')
  const locked=Array.from(buttons).filter(x=>!x.disabled)
  request=new AbortController()
  try{
   if(!speech && source.size>8388608)throw Error('File size limit 8 MB')
   locked.forEach(x=>x.disabled=true)
   status.textContent='Processing locally…'
   const res=await fetch('/api/tools/'+active+'?chip='+chip.value,{
    method:'POST',signal:request.signal,
    headers:{'Content-Type':speech?'application/json':'application/octet-stream'},
    body:speech?JSON.stringify({chip:chip.value,language:language.value,text:text.value,speed:+speed.value}):source
   })
   if(!res.ok)throw Error((await res.json()).error||'Processing failed')
   if(res.headers.get('Content-Type').includes('application/json')){
    const data=await res.json()
    if(data.report){
     const pre=document.createElement('pre')
     pre.textContent=data.report;result.append(pre)
    }else{
     output(decode(data.vgm,'application/octet-stream'),name+'.vgm')
     output(decode(data.wav,'audio/wav'),name+'.wav')
    }
   }else{
    const suffix={render:'.wav',convert:'-YM2413.vgm',fur:'-instruments.zip'}
    output(await res.blob(),base+suffix[active])
   }
   status.textContent='Done'
  }catch(err){
   if(err.name!=='AbortError'){
    status.textContent=err.message
    status.className='error'
   }
  }finally{locked.forEach(x=>x.disabled=false)}
 }
 get('.toolsHead button').onclick=()=>dialog.close()
 dialog.addEventListener('keydown',e=>e.stopPropagation())
 dialog.onclose=()=>{request?.abort();clear();dialog.remove()}
 choose('speech')
 dialog.showModal()
 text.focus()
}
