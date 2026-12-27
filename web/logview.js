// VGM/VGZ workbench. All ranges are half-open intervals on the original sample clock.
const RATE=44100
const fmt=n=>n.toLocaleString('zh-CN')
const clock=s=>(s/RATE).toFixed(3)+' s'
const hex=n=>'0x'+n.toString(16).toUpperCase().padStart(2,'0')
const esc=s=>String(s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'})[c])
const clip=(n,a,b)=>Math.max(a,Math.min(b,n))
const sum=clips=>clips.reduce((total,[a,b])=>total+b-a,0)
const colors=['#91e3c3','#95baff','#c5a0fa','#ffbe77','#fd99ba','#8bcfef']
async function request(action, query, body) {
  const resp=await fetch('/api/log/'+action+'?'+new URLSearchParams(query),body?
    {method:'POST',body,headers:{'Content-Type':'application/octet-stream'}}:{})
  if(!resp.ok)throw Error((await resp.json()).error||'VGM File processing failed')
  return resp
}
function download(blob,name) {
  const a=document.createElement('a')
  a.href=URL.createObjectURL(blob)
  a.download=name
  a.click()
  setTimeout(()=>URL.revokeObjectURL(a.href),30000)
}

export async function openLog({file,toast}) {
  const dlg=document.createElement('dialog')
  dlg.className='lv'
  dlg.setAttribute('aria-label','VGM Event Editor')
  document.body.append(dlg)
  dlg.innerHTML=`<div class="lv-title"><strong>VGM Event Editor</strong><span class="lv-grow lv-name"></span>
    <button data-save disabled>Save project</button><button data-close aria-label="Close Event Editor">×</button></div>
    <div class="lv-msg" role="status">Importing file and extracting libvgm device writes…</div><div class="lv-body" hidden></div>`
  const $=selector=>dlg.querySelector(selector)
  const body=$('.lv-body')
  const state=(message,err=false)=>{
    $('.lv-msg').textContent=message
    $('.lv-msg').classList.toggle('lv-error',err)
  }
  $('.lv-name').textContent=file.name
  let ctx,buffer,playing,raf,observer,worker,generation=0
  let available=0,failed=false,engine='',wake,next
  function notify(){
    wake?.()
    next=new Promise(resolve=>wake=resolve)
  }
  notify()
  const nodes=[]
  function stop() {
    generation++
    notify()
    if(raf)cancelAnimationFrame(raf)
    raf=null
    for(const node of nodes.splice(0)){node.onended=null;node.stop();node.disconnect()}
    playing=false
    if($('[data-play]'))$('[data-play]').textContent='▶ Play'
  }
  dlg.onclose=()=>{stop();worker?.terminate();ctx?.close();observer?.disconnect();dlg.remove()}
  $('[data-close]').onclick=()=>dlg.close()
  dlg.showModal()
  let data
  try {data=await (await request('open',{name:file.name},file)).json()}
  catch(e){state(e.message,true);return dlg}
  if(!dlg.open)return
  const {chips,id,total,events,loop,name}=data
  const query={id}
  let {clips,region}=data
  let cursor=region[0],start=0,end=total,chip=0,offset=0,entry=-1,drag=null
  const history=[]
  const rows=chips.map(()=>[])
  for(const e of events)rows[e[1]].push(e)
  const chipName=i=>chips[i].name+(chips[i].instance?' #'+(chips[i].instance+1):'')
  $('.lv-name').textContent=name
  state(`${chips.length} chips · ${fmt(events.length)} device events · ${clock(total)} · 44.1 kHz · All original data is preserved. Register and bus writes are shown without note detection. ${data.truncated?'Index limited to the first 1,000,000 bus writes.':''}`)
  if(!chips.length) {state('libvgm Unrecognized device configuration.',true);return dlg}
  body.hidden=false
  body.innerHTML=`
    <div class="lv-tools">
      <button class="lv-cta" data-play>▶ Play</button><button data-home>Start</button>
      <button data-region>Play selection</button><label><input type="checkbox" data-loop checked> Loop</label>
      <code class="lv-now"></code><span class="lv-grow"></span>
      <button data-origin ${loop<0?'disabled':''}>Original loop</button><button data-zoom>Zoom to selection</button><button data-full>Full song</button>
    </div>
    <div class="lv-view"><div class="lv-chart"><canvas aria-label="Device write density and original waveform"></canvas><div class="lv-cursor"></div></div></div>
    <div class="lv-tools">
      <b>Selection</b><label>Start<input type="number" min="0" step="1" data-start></label>
      <label>End<input type="number" min="1" step="1" data-end></label>
      <span class="lv-duration"></span>
      <div class="lv-grow"></div><span>Click to seek · Drag to select</span><button data-add class="lv-cta">＋ Add to arrangement</button>
    </div>
    <div class="lv-lower">
      <div class="lv-events"><div class="lv-head"><select aria-label="Inspect device" data-device>
       ${chips.map((c,i)=>`<option value="${i}">${esc(chipName(i))} · ${fmt(c.clock)} Hz</option>`).join('')}</select>
       <span class="lv-grow"></span><button data-back>Previous page</button><button data-next>Next page</button></div>
       <div class="lv-scroll"><table><thead><tr><th>Sample</th><th>Port</th><th>Address</th><th>Data</th><th>Command offset</th></tr></thead><tbody></tbody></table></div></div>
      <div class="lv-arr"><div class="lv-head"><b>Clip arrangement</b><code class="lv-sum"></code><span class="lv-grow"></span>
       <button data-undo>Undo</button><button data-listen>▶ Play all</button><button data-wav>Export WAV</button></div>
       <div class="lv-scroll lv-items"></div>
       <div class="lv-desc">Exports the arrangement or the selection if empty. Projects retain source, event index and sample ranges.</div>
      </div>
    </div>`
  const canvas=$('canvas'), chart=$('.lv-chart'), opts=$('[data-device]'), line=$('.lv-cursor')
  const left=150, h=44
  chart.style.height=(82+h*chips.length)+'px'
  const setCursor=s=>{
    cursor=clip(Math.floor(s),0,total)
    $('.lv-now').textContent=clock(cursor)+' · '+fmt(cursor)
    line.hidden=cursor<start||cursor>end
    line.style.left=(left+(chart.clientWidth-left)*(cursor-start)/(end-start))+'px'
  }
  async function loadAudio(){
    try{
      buffer=new AudioBuffer({numberOfChannels:2,length:total,sampleRate:RATE})
      worker=new Worker('/libvgm-worker.js',{type:'module'})
      await new Promise((resolve,reject)=>{
        worker.onerror=worker.onmessageerror=reject
        worker.onmessage=({data})=>{
          if(!dlg.open)return
          const {at,left,right,error}=data
          if(error||at!==available||at+left.length>total)return reject(Error(error||'Invalid PCM chunk'))
          buffer.copyToChannel(left,0,at)
          buffer.copyToChannel(right,1,at)
          available+=left.length
          engine='WASM'
          notify()
          if(at===0)draw()
          if(available===total)resolve()
        }
        worker.postMessage({id,total})
      })
    }catch{
      worker?.terminate()
      if(!dlg.open)return
      const bytes=await (await request('play',query)).arrayBuffer()
      if(!dlg.open)return
      buffer=await new OfflineAudioContext(2,1,RATE).decodeAudioData(bytes)
      available=total
      engine='Native'
      notify()
    }
    if(dlg.open)draw()
  }
  loadAudio().catch(e=>{failed=true;notify();if(dlg.open)state('Audio load failed · '+e.message,true)})
  function draw() {
    const w=chart.clientWidth, height=chart.clientHeight
    if(w<=left)return
    const pixel=window.devicePixelRatio||1
    canvas.width=w*pixel;canvas.height=height*pixel
    const c=canvas.getContext('2d')
    c.scale(pixel,pixel)
    c.fillStyle='#111419';c.fillRect(0,0,w,height)
    const width=w-left
    const x=s=>left+width*(s-start)/(end-start)
    c.font='12px Consolas, monospace'
    const ticks=Math.max(2,Math.round(width/110))
    for(let j=0;j<=ticks;j++) {
      const p=left+j*width/ticks
      c.fillStyle='#252b32';c.fillRect(p,20,1,height)
      c.fillStyle='#a8b0be';c.fillText(clock(start+(end-start)*j/ticks),Math.min(w-73,p+3),16)
    }
    c.fillStyle='#aeb6c3';c.fillText(engine?engine+' · L + R':'Rendering…',12,52)
    if(buffer) {
      const a=buffer.getChannelData(0),b=buffer.getChannelData(1)
      c.fillStyle='#8292a4'
      for(let p=0;p<width;p++) {
        const at=Math.floor(start+p*(end-start)/width)
        const stopAt=Math.min(a.length,Math.ceil(start+(p+1)*(end-start)/width))
        let peak=0
        for(let k=at;k<stopAt;k+=Math.max(1,Math.floor((stopAt-at)/128)))peak=Math.max(peak,Math.abs(a[k]),Math.abs(b[k]))
        c.fillRect(left+p,49-peak*23,1,Math.max(1,peak*46))
      }
    }
    rows.forEach((row,i)=>{
      const color=colors[i%colors.length],y=82+i*h
      c.fillStyle=chip===i?'#242b31':'#181c22';c.fillRect(0,y,left,h-1)
      c.fillStyle='#2b3038';c.fillRect(left,y-1,width,1)
      c.fillStyle=color;c.fillText(chipName(i),12,y+17,left-18)
      c.fillStyle='#9ba7b6';c.fillText(fmt(row.length)+' events',12,y+33)
      const buckets=new Uint32Array(width)
      let high=1
      for(const e of row)if(e[0]>=start && e[0]<end)high=Math.max(high,++buckets[Math.floor(x(e[0])-left)])
      c.fillStyle=color
      for(let p=0;p<width;p++)if(buckets[p])c.fillRect(left+p,y+h-5,1,-Math.ceil((h-11)*Math.sqrt(buckets[p]/high)))
    })
    c.fillStyle='#c0f66a15'
    const a=clip(x(region[0]),left,w),b=clip(x(region[1]),left,w)
    c.fillRect(a,22,b-a,height)
    c.fillStyle='#c0f66a'
    if(a<w)c.fillRect(a,22,1,height)
    if(b>left)c.fillRect(b-1,22,1,height)
    if(loop>=start && loop<=end){c.fillStyle='#ffb078';c.fillRect(x(loop),20,1,height);c.fillText('↻',x(loop)+3,34)}
    $('[data-start]').value=region[0]
    $('[data-end]').value=region[1]
    $('.lv-duration').textContent=clock(region[1]-region[0])
    setCursor(cursor)
  }
  function table(jump=true) {
    const row=rows[chip]
    opts.value=chip
    if(jump) {
      let min=0,max=row.length
      while(min<max){const m=(min+max)>>1;if(row[m][0]<cursor)min=m+1;else max=m}
      entry=min<row.length?min:row.length-1
      offset=Math.max(0,entry-1)
    }
    $('tbody').innerHTML=row.slice(offset,offset+32).map(([s,,port,reg,val,pos],i)=>
      `<tr data-i="${offset+i}" class="${offset+i===entry?'on':''}"><td>${fmt(s)}</td><td>${port<0?'Bus':port}</td><td>${hex(reg)}</td><td>${hex(val)}</td><td>${hex(pos)}</td></tr>`).join('')||
      '<tr><td colspan="5">No individual register writes captured on this device.</td></tr>'
    $('[data-next]').disabled=offset+32>=row.length
    $('[data-back]').disabled=!offset
    if(jump)$('.lv-events .lv-scroll').scrollTop=0
  }
  $('tbody').onclick=e=>{
    const row=e.target.closest('[data-i]')
    if(row){stop();entry=+row.dataset.i;setCursor(rows[chip][entry][0]);table(false)}
  }
  opts.onchange=()=>{chip=+opts.value;table();draw()}
  for(const [selector,d] of [['back',-32],['next',32]])$('[data-'+selector+']').onclick=()=>{
    offset=Math.max(0,offset+d);table(false);$('.lv-events .lv-scroll').scrollTop=0
  }
  function select(a,b) {
    stop()
    region=[clip(a,0,total-1),clip(b,1,total)]
    if(region[1]<=region[0])region[1]=region[0]+1
    if(region[0]<start||region[1]>end){start=0;end=total}
    setCursor(region[0]);draw();table()
  }
  const sample=e=>Math.round(start+(end-start)*clip((e.clientX-canvas.getBoundingClientRect().left-left)/(chart.clientWidth-left),0,1))
  canvas.onpointerdown=e=>{
    stop()
    const lane=Math.floor((e.clientY-canvas.getBoundingClientRect().top-82)/h)
    if(lane>=0 && lane<chips.length)chip=lane
    if(e.clientX>=canvas.getBoundingClientRect().left+left){
      drag=sample(e);canvas.setPointerCapture(e.pointerId);setCursor(drag)
    }
    draw();table()
  }
  canvas.onpointermove=e=>{
    if(drag===null)return
    const s=sample(e)
    if(s!==drag)select(Math.min(drag,s),Math.max(drag,s))
  }
  canvas.onlostpointercapture=()=>{drag=null}
  $('[data-start]').onchange=e=>select(Math.round(+e.target.value),region[1])
  $('[data-end]').onchange=e=>select(region[0],Math.round(+e.target.value))
  $('[data-origin]').onclick=()=>select(loop,total)
  $('[data-zoom]').onclick=()=>{[start,end]=region;draw()}
  $('[data-full]').onclick=()=>{start=0;end=total;draw()}
  $('[data-home]').onclick=()=>{stop();setCursor(0);table()}
  observer=new ResizeObserver(draw);observer.observe(chart)

  async function play(mode) {
    stop()
    const stamp=generation
    try {
      ctx??=new AudioContext({sampleRate:RATE})
      await ctx.resume()
      const seq=mode==='list'?clips:mode==='region'?[region]:[[cursor>=total?0:cursor,total]]
      if(!seq.length||generation!==stamp)return
      const looping=mode!=='list' && $('[data-loop]').checked
      const repeat=mode==='region'?seq[0][0]:loop>0&&loop<total?loop:0
      let initial,scheduled=0
      const length=sum(seq)
      playing=mode;$('[data-play]').textContent='Ⅱ Pause'
      function progress() {
        let at=Math.max(0,Math.floor((ctx.currentTime-initial)*RATE))
        if(looping&&at>=length){
          setCursor(repeat+(at-length)%(seq[0][1]-repeat))
          raf=requestAnimationFrame(progress)
          return
        }
        at=Math.min(at,scheduled)
        if(at>=length){setCursor(seq.at(-1)[1]);stop();table();return}
        for(const [a,b] of seq){if(at<b-a){setCursor(a+at);break}at-=b-a}
        raf=requestAnimationFrame(progress)
      }
      // Web Audio snapshots buffer contents at start(). Play completed chunks
      // immediately and give the final node the entire loop, including its intro.
      for(const [a,b] of seq){
        let from=a
        while(from<b){
          while(!failed&&generation===stamp&&available<Math.min(b,from+16384))await next
          if(generation!==stamp)return
          if(failed){stop();return}
          // Keep only a short queue of copied chunks for long logs.
          if(initial!=null&&available<total&&initial+scheduled/RATE>ctx.currentTime+2){
            await next
            continue
          }
          const end=Math.min(b,available),final=end===b
          const node=ctx.createBufferSource()
          if(final&&available===total)node.buffer=buffer
          else{
            const begin=final&&looping?repeat:from
            const part=ctx.createBuffer(2,end-begin,RATE)
            for(let i=0;i<2;i++)part.copyToChannel(buffer.getChannelData(i).subarray(begin,end),i)
            node.buffer=part
          }
          node.connect(ctx.destination)
          const when=Math.max(ctx.currentTime+.03,(initial||0)+scheduled/RATE)
          initial=when-scheduled/RATE
          if(final&&looping){
            const base=node.buffer===buffer?0:repeat
            node.loop=true;node.loopStart=(repeat-base)/RATE;node.loopEnd=(b-base)/RATE
            node.start(when,(from-base)/RATE)
          }else node.start(when,node.buffer===buffer?from/RATE:0,(end-from)/RATE)
          nodes.push(node)
          node.onended=()=>{
            node.disconnect()
            const i=nodes.indexOf(node)
            if(i>=0)nodes.splice(i,1)
          }
          scheduled+=end-from
          if(!raf)progress()
          from=end
        }
      }
    } catch(e){stop();state(e.message,true)}
  }
  $('[data-play]').onclick=()=>playing?stop():play('main')
  $('[data-region]').onclick=()=>play('region')
  $('[data-listen]').onclick=()=>play('list')
  $('[data-loop]').onchange=()=>{if(playing)play(playing)}
  dlg.onkeydown=e=>{
    e.stopPropagation()
    if(e.code==='Space' && !['INPUT','BUTTON','SELECT'].includes(e.target.tagName)){e.preventDefault();$('[data-play]').click()}
  }

  function arrangement() {
    $('.lv-sum').textContent=clock(sum(clips))
    $('[data-undo]').disabled=!history.length
    $('[data-listen]').disabled=!clips.length
    $('.lv-items').innerHTML=clips.map(([a,b],i)=>`
      <div data-row="${i}"><button data-op="select">${i+1} · ${clock(a)} — ${clock(b)}</button>
        <span class="lv-grow"></span><button data-op="replace">Replace</button>
        <button data-op="copy">Copy</button><button data-op="up" ${i===0?'disabled':''}>↑</button>
        <button data-op="down" ${i===clips.length-1?'disabled':''}>↓</button><button data-op="remove">×</button></div>`).join('')||
      '<div class="lv-empty">Select a waveform or events, then click “Add to arrangement” to append clips.</div>'
  }
  function modify(next) {
    if(next.length>256||sum(next)>RATE*900){state('Limit 256 clips, total 15 minutes.',true);return}
    stop();history.push(clips);if(history.length>80)history.shift();clips=next;arrangement()
  }
  $('[data-add]').onclick=()=>modify([...clips,region])
  $('[data-undo]').onclick=()=>{stop();clips=history.pop();arrangement()}
  $('.lv-items').onclick=e=>{
    const action=e.target.dataset.op
    if(!action)return
    const i=+e.target.closest('[data-row]').dataset.row,next=clips.slice()
    if(action==='select'){select(...clips[i]);return}
    if(action==='copy')next.splice(i+1,0,clips[i])
    if(action==='replace')next[i]=region
    if(action==='remove')next.splice(i,1)
    if(action==='up'||action==='down')next.splice(i+(action==='up'?-1:1),0,...next.splice(i,1))
    modify(next)
  }
  async function save(kind) {
    try {
      const result=await request(kind,query,JSON.stringify({clips,name,region}))
      download(await result.blob(),name.replace(/\.vg[mz]$/i,'')+(kind==='save'?'.vgmlog.gz':'-mix.wav'))
    } catch(e){state(e.message,true)}
  }
  $('[data-save]').disabled=false
  $('[data-save]').onclick=()=>save('save')
  $('[data-wav]').onclick=()=>save('wav')
  draw();table();arrangement()
  return dlg
}
