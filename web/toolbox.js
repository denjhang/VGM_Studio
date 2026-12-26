// Each operation is independent of the open song. Object URLs expire on close.
const tools = {
 speech: ['芯片语音','TXT → VGM','输入一句话，合成芯片语音并试听。YM3812 语音建议使用随附 WAV 试听。'],
 wav: ['采样转换','WAV → VGM','用谐波拟合重建短音频。支持 44.1 或 48 kHz、16 位单声道或立体声 PCM，最长 30 秒。','.wav'],
 convert: ['跨芯片移植','YM2151 → YM2413','使用现有音色库自动匹配。仅限单颗 YM2151，生成 YM2413 移植初稿。','.vgm,.vgz'],
 render: ['渲染音频','VGM → WAV','用 libvgm 完整播放一遍，输出 44.1 kHz 立体声 PCM。','.vgm,.vgz'],
 info: ['芯片与命令','VGM INFO','查看文件版本、芯片时钟、循环和命令分布。','.vgm,.vgz'],
 roundtrip: ['无损校验','VGM ↔ JSON','对比导入前和重建后的每个字节。VGZ 按解压后的 VGM 校验。','.vgm,.vgz'],
 fur: ['提取乐器','FUR → FUI','将工程中的 FM、OPM、OPLL 和 OPL 音色分目录打包。请避免同类乐器重名。','.fur']
}
function decode(data,type){
 const bytes=Uint8Array.from(atob(data), x=>x.charCodeAt(0))
 return new Blob([bytes],{type})
}
export async function openTools({toast}={}){
 const dialog=document.createElement('dialog')
 dialog.className='vgmTools'
 dialog.setAttribute('aria-labelledby','toolsTitle')
 dialog.innerHTML=`<div class="toolsHead"><h2 id="toolsTitle">转换工具</h2><span class="spacer"></span><small>仅在本机处理</small><button aria-label="关闭转换工具">×</button></div>
 <div class="toolsBody"><div class="toolsMenu"></div>
 <section><h3></h3><p></p><form>
 <textarea aria-label="朗读文本" maxlength="120" placeholder="输入朗读文本，最多 120 字"></textarea>
 <label class="toolsFile">选择文件<input type="file" required></label>
 <div class="toolsOptions">
 <label>输出芯片<select name="chip"><option value="opm">YM2151</option><option value="opn">YM2203</option><option value="opl">YM3812</option><option value="opl3">YMF262</option></select></label>
 <label>朗读语言<select name="language"><option value="cmn">中文</option><option value="en">English</option><option value="ja">日本語</option></select></label>
 <label>语速 WPM<input name="speed" type="number" min="80" max="450" value="120" required></label>
 </div>
 <div class="row"><button type="submit" class="accent">开始处理</button><small role="status"></small></div>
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
  submit.textContent=speech?'合成语音':name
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
  a.textContent='保存 '+name.split('.').pop().toUpperCase()+' · '+(blob.size/1024).toFixed(1)+' KB'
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
   if(!speech && source.size>8388608)throw Error('文件不能大于 8 MB')
   locked.forEach(x=>x.disabled=true)
   status.textContent='正在本机处理…'
   const res=await fetch('/api/tools/'+active+'?chip='+chip.value,{
    method:'POST',signal:request.signal,
    headers:{'Content-Type':speech?'application/json':'application/octet-stream'},
    body:speech?JSON.stringify({chip:chip.value,language:language.value,text:text.value,speed:+speed.value}):source
   })
   if(!res.ok)throw Error((await res.json()).error||'处理失败')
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
   status.textContent='处理完成'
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
