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
  if(!resp.ok)throw Error((await resp.json()).error||'VGM 文件处理失败')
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
  dlg.setAttribute('aria-label','VGM 事件工程')
  document.body.append(dlg)
  dlg.innerHTML=`<div class="lv-title"><strong>VGM 事件工程</strong><span class="lv-grow lv-name"></span>
    <button data-save disabled>保存工程</button><button data-close aria-label="关闭事件工程">×</button></div>
    <div class="lv-msg" role="status">正在导入文件并提取 libvgm 设备写入…</div><div class="lv-body" hidden></div>`
  const $=selector=>dlg.querySelector(selector)
  const body=$('.lv-body')
  const state=(message,err=false)=>{
    $('.lv-msg').textContent=message
    $('.lv-msg').classList.toggle('lv-error',err)
  }
  $('.lv-name').textContent=file.name
  let ctx,buffer,playing,raf,observer,generation=0
  const nodes=[]
  function stop() {
    generation++
    if(raf)cancelAnimationFrame(raf)
    for(const node of nodes.splice(0)){node.onended=null;node.stop();node.disconnect()}
    playing=false
    if($('[data-play]'))$('[data-play]').textContent='▶ 播放'
  }
  dlg.onclose=()=>{stop();ctx?.close();observer?.disconnect();dlg.remove()}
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
  state(`${chips.length} 颗芯片 · ${fmt(events.length)} 条设备事件 · ${clock(total)} · 44.1 kHz · 原始数据完整保留。显示寄存器或总线写入，未拆分音符。 ${data.truncated?'事件索引已截至前 100 万次总线写入。':''}`)
  if(!chips.length) {state('libvgm 无法识别这个文件的设备配置。',true);return dlg}
  body.hidden=false
  body.innerHTML=`
    <div class="lv-tools">
      <button class="lv-cta" data-play>▶ 播放</button><button data-home>回起点</button>
      <button data-region>试听选区</button><label><input type="checkbox" data-loop checked> 循环选区</label>
      <code class="lv-now"></code><span class="lv-grow"></span>
      <button data-origin ${loop<0?'disabled':''}>原循环段</button><button data-zoom>放大选区</button><button data-full>全曲</button>
    </div>
    <div class="lv-view"><div class="lv-chart"><canvas aria-label="设备写入密度与原版波形"></canvas><div class="lv-cursor"></div></div></div>
    <div class="lv-tools">
      <b>选区</b><label>起点<input type="number" min="0" step="1" data-start></label>
      <label>终点<input type="number" min="1" step="1" data-end></label>
      <span class="lv-duration"></span>
      <div class="lv-grow"></div><span>点击定位 · 拖动选区</span><button data-add class="lv-cta">＋ 加入编排</button>
    </div>
    <div class="lv-lower">
      <div class="lv-events"><div class="lv-head"><select aria-label="查看设备" data-device>
       ${chips.map((c,i)=>`<option value="${i}">${esc(chipName(i))} · ${fmt(c.clock)} Hz</option>`).join('')}</select>
       <span class="lv-grow"></span><button data-back>上一页</button><button data-next>下一页</button></div>
       <div class="lv-scroll"><table><thead><tr><th>采样点</th><th>端口</th><th>地址</th><th>数据</th><th>命令偏移</th></tr></thead><tbody></tbody></table></div></div>
      <div class="lv-arr"><div class="lv-head"><b>片段编排</b><code class="lv-sum"></code><span class="lv-grow"></span>
       <button data-undo>撤销</button><button data-listen>▶ 连听</button><button data-wav>导出 WAV</button></div>
       <div class="lv-scroll lv-items"></div>
       <div class="lv-desc">导出编排，列表为空时导出选区。工程保留源文件、事件索引与采样范围。</div>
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
  const sourceReady=request('play',query).then(r=>r.arrayBuffer()).then(async bytes=>{
    if(!dlg.open)return
    const decoder=new OfflineAudioContext(2,1,RATE)
    buffer=await decoder.decodeAudioData(bytes)
    if(dlg.open)draw()
  }).catch(e=>{state('音频加载失败 · '+e.message,true)})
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
    c.fillStyle='#aeb6c3';c.fillText(buffer?'PCM · L + R':'正在渲染…',12,52)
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
      c.fillStyle='#9ba7b6';c.fillText(fmt(row.length)+' 条',12,y+33)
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
      `<tr data-i="${offset+i}" class="${offset+i===entry?'on':''}"><td>${fmt(s)}</td><td>${port<0?'总线':port}</td><td>${hex(reg)}</td><td>${hex(val)}</td><td>${hex(pos)}</td></tr>`).join('')||
      '<tr><td colspan="5">此设备未捕捉到单次寄存器写入。</td></tr>'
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
      await sourceReady
      if(!buffer||!dlg.open||generation!==stamp)return
      const seq=mode==='list'?clips:mode==='region'?[region]:[[cursor>=total?0:cursor,total]]
      const looping=mode==='region' && $('[data-loop]').checked
      const initial=ctx.currentTime+.03
      let length=0
      for(const [a,b] of seq){
        const node=ctx.createBufferSource()
        node.buffer=buffer;node.connect(ctx.destination)
        if(looping){node.loop=true;node.loopStart=a/RATE;node.loopEnd=b/RATE;node.start(initial,a/RATE)}
        else node.start(initial+length/RATE,a/RATE,(b-a)/RATE)
        nodes.push(node);length+=b-a
      }
      playing=true;$('[data-play]').textContent='Ⅱ 暂停'
      function progress() {
        let at=Math.max(0,Math.floor((ctx.currentTime-initial)*RATE))
        if(looping)at%=length
        if(at>=length){setCursor(seq.at(-1)[1]);stop();table();return}
        for(const [a,b] of seq){if(at<b-a){setCursor(a+at);break}at-=b-a}
        raf=requestAnimationFrame(progress)
      }
      progress()
    } catch(e){stop();state(e.message,true)}
  }
  $('[data-play]').onclick=()=>playing?stop():play('main')
  $('[data-region]').onclick=()=>play('region')
  $('[data-listen]').onclick=()=>play('list')
  $('[data-loop]').onchange=()=>{if(playing)play('region')}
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
        <span class="lv-grow"></span><button data-op="replace">替换</button>
        <button data-op="copy">复制</button><button data-op="up" ${i===0?'disabled':''}>↑</button>
        <button data-op="down" ${i===clips.length-1?'disabled':''}>↓</button><button data-op="remove">×</button></div>`).join('')||
      '<div class="lv-empty">拖选波形或事件，点击「加入编排」依次拼接片段。</div>'
  }
  function modify(next) {
    if(next.length>256||sum(next)>RATE*900){state('编排上限为 256 段，合计 15 分钟。',true);return}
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
