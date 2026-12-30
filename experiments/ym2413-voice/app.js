'use strict'
const $ = id => document.getElementById(id)
const player = $('player')
// Decode the serialized VGM for the active take. No parameter inference
// from audio: even the key-on state and F-numbers come from the file.
const romNames = ['自定义','小提琴','吉他','钢琴','长笛','单簧管','双簧管','小号','风琴','圆号','合成器','羽管键琴','颤音琴','合成贝斯','原声贝斯','电吉他']
const pad2 = n => String(n).padStart(2,'0')
const romLabel = n => pad2(n)+' '+romNames[n]
const keys = ['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B']
const noteName = n => keys[n%12]+(Math.floor(n/12)-1)
const accents = ['#ff9768','#56d7ba','#f6cf61']
function decodeTake(buffer, audit) {
  const b = new Uint8Array(buffer), v = new DataView(buffer)
  const clock = v.getUint32(16,true), regs = new Uint8Array(64)
  const frames = [], programs = Array.from({length:audit.lanes},()=>[])
  let offset = 52+v.getUint32(52,true), time=0, held=0
  if (v.getUint32(0,true)!==0x206d6756 || clock!==3579545) throw Error('VGM 头不匹配')
  while (b[offset]!==0x66) {
    const i=frames.length
    while (b[offset]===0x51) {
      const a=b[offset+1], value=b[offset+2]
      if (![1,2,3].includes(a>>4) || (a&15)>=audit.lanes || (a>=48 && value<16))
        throw Error('检测到非旋律通道或用户音色写入')
      regs[a]=value
      offset+=3
    }
    if (b[offset]!==0x61 || time!==Math.floor(i*44100/audit.hz)) throw Error('寄存器时刻异常')
    const frame=programs.map((runs,c)=>{
      const hi=regs[32+c], p=regs[48+c]>>4, on=Boolean(hi&16)
      const fnum=regs[16+c]+((hi&1)<<8), block=(hi>>1)&7, level=15-(regs[48+c]&15)
      const freq=clock*fnum*2**block/(72*524288)
      const note=Math.round(69+12*Math.log2(freq/440))
      const prev=runs.at(-1)
      if (prev && prev.on===on && prev.p===p) prev.n++
      else {
        if (prev?.on && on) held++
        runs.push({p,on,n:1,i})
      }
      return {p,on,level,fnum,block,freq,note}
    })
    frames.push(frame)
    time+=v.getUint16(offset+1,true)
    offset+=3
  }
  if (time!==audit.samples || frames.length!==audit.frames || held!==audit.held_switches)
    throw Error('寄存器回读与统计不一致')
  return {frames,programs}
}

function piano(canvas, note, color, level) {
  const ctx=canvas.getContext('2d')
  const w=canvas.width/63,h=canvas.height
  ctx.clearRect(0,0,canvas.width,h)
  let pos=0
  const black=[]
  for (let i=12;i<=119;i++) {
    const x=pos*w
    if (keys[i%12].length>1) { black.push([x,i]); continue }
    ctx.fillStyle=i===note?color:'#e0e9e6'
    ctx.fillRect(x,0,w-2,h)
    if (i%12===0) {
      ctx.textAlign='center'; ctx.fillStyle='#42575a'; ctx.font='14px Consolas, monospace'
      ctx.fillText(noteName(i),x+w/2-1,h-4)
    }
    pos++
  }
  for (const [x,i] of black) {
    ctx.fillStyle='#102429'
    ctx.fillRect(x-w*.33-2,0,w*.66+2,h*.64)
    if (i===note) { ctx.fillStyle=color; ctx.fillRect(x-w*.33,0,w*.66-2,h*.61) }
  }
  if (note>=12 && note<=119) {
    const index=[.5,1,1.5,2,2.5,3.5,4,4.5,5,5.5,6,6.5][note%12]
    const x=(Math.floor(note/12-1)*7+index)*w-1
    ctx.fillStyle=color
    ctx.beginPath();ctx.arc(x,h-13,11,0,Math.PI*2);ctx.fill()
    ctx.strokeStyle='#102429';ctx.lineWidth=2;ctx.stroke()
    ctx.fillStyle=color
    ctx.fillRect(0,h-3,canvas.width*level/15,3)
  }
}

function describePrograms(programs) {
  return programs.map((runs,c)=>{
    const active=runs.filter(r=>r.on)
    const changes=new Map()
    for (let j=1;j<runs.length;j++) {
      const a=runs[j-1],b=runs[j]
      if (!a.on || !b.on) continue
      const k=pad2(a.p)+'→'+pad2(b.p)
      changes.set(k,(changes.get(k)||0)+1)
    }
    const pairs=[...changes].sort((a,b)=>b[1]-a[1]).map(([k,n])=>k+' × '+n)
    const sequence=active.map((r,j)=> (j && active[j-1].i+active[j-1].n<r.i?'再按键 ':'')+pad2(r.p)+'<small>×'+r.n+'</small>')
    const set=[...new Set(active.map(r=>r.p))].map(romLabel).join('、')
    const clipped=sequence.length>8
    const details=clipped || pairs.length ? '<details><summary>查看每段帧数与所有切换</summary>'+
      '<p>持续按键换音色（次数）　'+(pairs.join('，')||'无')+'</p>'+
      '<p>完整顺序（音色编号 × 持续帧数）</p><div class="allRuns">'+runs.map(r=>
        '<span>'+(r.on?pad2(r.p):'松键')+' × '+r.n+'</span>').join('')+'</div></details>':''
    return '<div class="pathRow"><b>通道 '+(c+1)+'</b><div><div class="seq">'+sequence.slice(0,8).join(' → ')+(clipped?' → …':'')+
      '</div><div class="pathSet">'+set+'</div>'+details+'</div></div>'
  }).join('')
}

function makeMonitor(mount, rack, detail, audio) {
  let version=0, track=null, meta, offset=0, rows=[], previous=-1, raf
  function current() {
    const t=(audio.currentTime || 0)*44100 + offset
    // Include sample 367 at the first odd 120 Hz boundary.
    return Math.min(track.frames.length-1,Math.max(0,Math.ceil((Math.floor(t+1e-6)+1)*meta.hz/44100)-1))
  }
  function draw() {
    if (!track) return
    const i=current()
    if (previous===i) return
    previous=i
    rack.querySelector('output').textContent='第 '+(i+1)+' / '+meta.frames+' 帧'
    track.frames[i].forEach((s,c)=>{
      const row=rows[c], color=accents[c]
      row.querySelector('b').textContent='通道 '+(c+1)+'　'+romLabel(s.p)
      row.querySelector('span').textContent=(s.on && isFinite(s.note)?noteName(s.note)+' · '+s.freq.toFixed(1)+' Hz':'已松键')+'　音量 '+s.level
      row.title='F-number '+s.fnum+'，Block '+s.block+'，音量 '+s.level+' / 15'
      const canvas=row.querySelector('canvas')
      piano(canvas,s.on?s.note:-1,color,s.level)
      canvas.style.opacity=s.on?(s.level===0?.61:1):.45
    })
  }
  function loop(){
    cancelAnimationFrame(raf);draw()
    if (!audio.paused && track) raf=requestAnimationFrame(loop)
  }
  for(const event of ['play','seeked','timeupdate','pause','loadedmetadata']) audio.addEventListener(event,loop)
  return async function show(audit, url, source=false, solo=0) {
    const id=++version
    meta=audit
    track=null; previous=-1;offset=source?(audit.prefix||0):0
    rack.replaceChildren();detail.replaceChildren()
    const count=audit.held_switches
    mount.innerHTML='<div><span>旋律通道</span><strong>占用 '+audit.lanes+' / 9 路</strong><small>剩余 '+(9-audit.lanes)+' 路</small></div>'+
      '<div><span>自定义音色 00</span><strong>未使用</strong><small>留给主音吉他</small></div>'+
      '<div><span>组合乐器</span><strong>'+(count?'已使用':'未使用')+'</strong><small>'+(count?'按住切换 '+count+' 次':'固定音色')+'</small></div>'
    if (source || solo) mount.insertAdjacentHTML('afterbegin','<p>'+(source?'正在听原始 WAV，以下是对应的芯片方案。':'正在单听通道 '+solo+'，以下是完整编配。')+'</p>')
    try {
      const res=await fetch(url)
      if (!res.ok) throw Error('无法读取 VGM')
      const bytes=await res.arrayBuffer()
      if(id!==version) return
      track=decodeTake(bytes,audit)
      rack.innerHTML='<div class="rackHead"><strong>各通道键盘</strong><button aria-label="上一帧" data-step="-1">‹</button><output></output><button aria-label="下一帧" data-step="1">›</button></div>'+
        track.programs.map((_,c)=>'<div class="keyLane" style="--lane:'+accents[c]+'"><div><b></b><span></span></div><canvas width="1512" height="118" aria-label="通道 '+(c+1)+' 钢琴键盘"></canvas></div>').join('')
      rows=Array.from(rack.querySelectorAll('.keyLane'))
      for (const btn of rack.querySelectorAll('button')) btn.onclick=()=>{
        audio.pause()
        const tick=Math.max(0,Math.min(track.frames.length-1,current()+Number(btn.dataset.step)))
        const start=Math.floor(tick*44100/audit.hz)-offset
        audio.currentTime=Math.max(0,Math.min(audio.duration,(start+1)/44100))
        draw()
      }
      detail.innerHTML='<div class="pathTitle"><h2>每路用了哪些音色</h2><span>十进制编号 × 持续帧数</span></div>'+
        describePrograms(track.programs)+'<p class="pathFoot">箭头表示持续按键换音色。“再按键”表示中间松过键。键盘显示 F-number 与 Block 对应的基准音高，泛音和倍频请看频谱。音量 0 是最弱档，可能仍有微弱声音。</p>'
      loop()
    } catch(e) {
      if(id===version) rack.textContent='读取失败，请刷新后重试。'
    }
  }
}

const monitor=makeMonitor($('facts'),$('rack'),$('paths'),player)
const state = {tab:'wave', clip:'zh', hz:60, variant:'fit', source:false, version:'level'}
const clips = {
  zh: ['普通话', '你好世界'],
  en: ['英语', '英语问候语「Hello world」'],
  sweep: ['扫频', '三路独立扫频'],
  vocal: ['颤音', '带颤音的合成元音'],
  held: ['持续音', '固定频谱持续音'],
  vowel: ['元音', 'A · I · U · E · O']
}
const methods = {
  wave: {
    fit: ['均衡拟合', '把原声按中断周期分成短片，逐帧挑选最接近原声的 ROM 音色、音高和音量组合。'],
    harmonic: ['组合泛音', '利用内置音色自带的泛音，让一个通道同时贴近原声中的多个谱峰。'],
    sine: ['近正弦对照', '先切换内置音色，让各通道发出接近正弦波的声音。全程保留用户音色 00。'],
    detail: ['增强细节', '细调频率，适当提高较弱起音的音量，突出辅音细节。'],
    flat: ['等权拟合', '直接减小波形误差，快速变化的部分也按相同权重处理。'],
    fixed: ['固定音色 05', '从起音到结束都使用内置音色 05，可与切换音色的方案对照。'],
    prepared: ['预热后用 05', '先用一小段内置音色序列改变包络的起始状态，随后固定使用 05。'],
    one: ['单通道', '只用一个通道跟随原声，每次中断可调整音高、音量和音色。'],
    two: ['双通道', '使用与三通道均衡拟合相同的算法，比较减少一个通道的影响。']
  },
  score: {
    reed: ['簧管声部＋F1、F2', '低声部提供带泛音的基音，另两路跟随前两个共振峰。遇到辅音时切换为短促气声。'],
    lines: ['三路共振峰', '三路窄带音分别跟踪 F1、F2、F3，频率取最接近目标的基音整数倍。']
  },
  vowels: {
    quick: ['持续按键', '先用 10 → 14 → 11 改变包络，再保持按键切到 05。可与重新触发的起音对照。'],
    fast: ['四帧预热', '连续四次中断依次写入 07 → 02 → 14 → 11，再切到 05。'],
    glide: ['连续过渡', '每个通道只触发一次，在五个元音之间连续滑动，最后回到 A。'],
    rekey: ['重新触发', '预热后先松键再重新按下，注意听起音和音色是否发生变化。'],
    warm: ['短序列预热', '三个通道先用 04 和 07 预热，再切换到 05。'],
    fixed: ['固定音色 05', '三个通道从起音开始就使用 05，始终不切换音色。'],
    flute: ['固定音色 04', '三个通道直接使用内置长笛音色 04，省去预热。']
  }
}
let report, item, stem, raf, activeFile
let comparison, pairNext, pairReturn
const versions={original:'原版',level:'只修音量',refine:'联合精修',pace:'60 Hz 节奏'}
function matchLevels() {
  const old=item.baseline || stem
  const stats=item.diagnostics || comparison?.groups[old]?.original
  player.volume=$('matched').checked && !state.source && !state.solo && stats ? stats.play_gain : 1
}
function showComparison(base, source) {
  const group=comparison?.groups[base]
  const enabled=Boolean(group && !source && !state.solo)
  $('comparison').hidden=$('edgeInfo').hidden=!enabled
  matchLevels()
  if(!enabled) return
  const buttons=Object.keys(versions).filter(k=>k==='original'||group.takes[k])
  $('versions').innerHTML=buttons.map(k=>'<button data-version="'+k+'">'+versions[k]+'</button>').join('')
  select('versions','version',item.method||'original')
  const m=item.diagnostics||group.original
  $('edgeStat').textContent='换帧尖峰 '+m.excess_ppm.toFixed(1)+' ppm'
  const extras=state.tab==='wave'?['波形相关','频谱相似度']:[]
  const rows=[]
  const reference=base.replace(/-\d+$/,'')
  for(const hz of [60,120]){
    const key=reference+'-'+hz, info=comparison.groups[key]
    if(!info) continue
    for(const id of Object.keys(versions)){
      const name=id==='original'?key:info.takes[id]
      if(!name) continue
      const r=report.items[name]||comparison.items[name], d=r.diagnostics||info.original
      rows.push('<tr class="'+(name===stem?'current':'')+'"><th>'+hz+' Hz · '+versions[id]+'</th>'+
        '<td>'+d.excess_ppm.toFixed(1)+'</td><td>'+d.rms_db.toFixed(1)+'</td>'+
        (extras.length?'<td>'+r.correlation.toFixed(3)+'</td><td>'+r.spectrum.toFixed(3)+'</td>':'')+'</tr>')
    }
  }
  const intro=state.tab==='wave'
    ?'原算法把每帧分开拟合，有时会在波形振幅很大时突然换音量。只修音量版保持每路的音色、音高和按键不动，每帧最多改两档。联合精修版还会重新选择音高和音色。'
    :'共振峰语音按音素参数发声。原版在两种中断率下的气声变化速度不同。“60 Hz 节奏”在 120 Hz 下保留 60 Hz 的音高和音色轨迹，只在有利时增加中间帧的音量写入。'
  const control=reference==='zh-fit'
    ? '<p>这句原版从 60 Hz 改到 120 Hz 后，三路合计每秒跳变至少三档的音量调整从 27 次升到 106 次。把同一份 60 Hz 方案放到 120 Hz，每两帧保持一次设置，回放逐采样点相同。两档的听感差异与重新选出的寄存器值有关。</p>'
    : ''
  $('edgeInfo').querySelector('div').innerHTML='<p>'+intro+'</p>'+control+'<table>'+
    heading(['版本','换帧尖峰 ppm','原电平 dBFS',...extras])+rows.join('')+'</table>'+
    '<p>尖峰指标统计每次换帧处及其前后各一个采样点的二阶差分能量，减去附近的背景值，再除以整段交流能量。负值表示换帧处比周围更平稳。它不能直接表示听到的咔咔声次数或语音清晰度。电平匹配用的是发声段的均方根值，只影响网页播放。</p>'+
    '<p>已用全新的工作台仿真器从头连续回放 '+comparison.check.pairs+' 组寄存器文件，不读取芯片快照。与 WAV 逐样本比较，差异 '+comparison.check.pcm_mismatches+' 个采样点。</p>'+
    '<div class="reportLinks"><a target="_blank" href="audio/comparison.json">对照数据 ↗</a><a target="_blank" href="audio/isolate.json">单项测试 ↗</a><a target="_blank" href="audio/rate-control.json">中断验证 ↗</a></div>'
}
function endPair(){
  pairNext=null
  $('pair').textContent='A/B 连播'
  $('pair').setAttribute('aria-pressed','false')
  player.loop=$('loop').getAttribute('aria-pressed')==='true'
}
$('matched').onchange=matchLevels
$('versions').onclick=e=>{
  if(e.target.dataset.version){
    endPair(); state.version=e.target.dataset.version; display()
  }
}
$('pair').onclick=()=>{
  if(pairNext){player.pause();endPair();return}
  pairReturn=item.method||'original'
  pairNext=item.method||'level'
  $('pair').textContent='停止连播'
  $('pair').setAttribute('aria-pressed','true')
  player.pause(); player.loop=false
  state.version='original';display(true)
  player.currentTime=0; play()
}
player.addEventListener('ended',()=>{
  if(!pairNext) return
  if(pairNext==='done'){endPair();return}
  state.version=pairNext;pairNext='done'
  display(true);play()
})
const method = key => methods[state.tab]?.[key] || [key, '']
const asNumber = n => n.toLocaleString('zh-CN')
function options(id, pairs, value) {
  $(id).replaceChildren(...pairs.map(([key,label]) => new Option(label,key)))
  $(id).value = value
}
function select(id, data, value) {
  for (const b of $(id).querySelectorAll('button')) {
    b.setAttribute('aria-pressed', String(b.dataset[data] === String(value)))
  }
}
function downloadLinks(el, name, urls) {
  el.innerHTML = '<svg aria-hidden="true"><use href="#i-down"/></svg>'
  for (const [ext,url] of Object.entries(urls)) {
    const a = document.createElement('a')
    a.textContent = ext.toUpperCase()
    a.href = url
    a.download = name + '.' + ext
    a.title = '下载 ' + a.download
    el.append(a)
  }
}
function showNotice(message) {
  $('notice').hidden = !message
  $('notice').textContent = message
}
function display(keepPair=false) {
  if(!keepPair) endPair()
  const {tab, hz} = state
  for (const b of $('tabs').children) {
    if (b.dataset.tab === tab) b.setAttribute('aria-current', 'page')
    else b.removeAttribute('aria-current')
  }
  $('listen').hidden = tab === 'encode'
  $('convert').hidden = tab !== 'encode'
  showNotice('')
  if (tab === 'encode') {
    player.pause()
    history.replaceState(null,'','?take=encode')
    return
  }
  $('encoded').querySelector('audio')?.pause()
  const matches = Object.entries(report.items).filter(([,v]) => v.kind === tab && v.hz === hz)
  const languages = Object.keys(clips).filter(k => matches.some(([,v]) => v.language === k))
  if (!languages.includes(state.clip)) state.clip = languages[0]
  const entries = matches.filter(([,v]) => v.language === state.clip)
  if (!entries.length) return showNotice('该中断频率下暂无结果。请切换频率或重新生成试听文件。')
  const keys = [...new Set([...Object.keys(methods[tab]), ...entries.map(([,v]) => v.variant)])]
    .filter(k => entries.some(([,v]) => v.variant === k))
  if (!keys.includes(state.variant)) state.variant = keys[0]
  const pair = entries.find(([,v]) => v.variant === state.variant)
  stem = comparison?.groups[pair[0]]?.takes[state.version] || pair[0]
  item = comparison?.items[stem] || pair[1]
  history.replaceState(null,'','?take='+encodeURIComponent(stem))
  const {clip, variant} = state
  const source = state.source && tab === 'wave'
  state.solo = !source && item.solos && state.solo <= item.lanes ? state.solo : 0
  $('solo').hidden = source || !item.solos
  if (item.solos) options('solo', [['0','混音'],...item.solos.map((_,i)=>[String(i+1),'通道 '+(i+1)])],String(state.solo))
  options('clip', languages.map(k => [k, clips[k][0]]), clip)
  options('variant', keys.map(k => [k, method(k)[0]]), variant)
  $('clipChoice').hidden = languages.length < 2
  $('listenTo').hidden = tab !== 'wave'
  select('rates', 'hz', hz)
  select('listenTo', 'audio', source ? 'source' : 'chip')
  $('title').textContent = clips[clip][1] + (variant === 'glide' ? ' · A' : '')
  $('summary').textContent = tab === 'vowels' ? '对照持续按键和重新触发的差别，再听元音间的连续过渡。'
    : tab === 'score' ? '根据语音合成器记录的音高、音量和共振峰，驱动三个旋律通道。'
    : clip === 'sweep' ? '三路声音各自改变频率，检验芯片能否同时跟上三条轨迹。'
    : clip === 'vocal' ? '合成元音的基频和共振峰连续变化，适合比较泛音跟踪效果。'
    : clip === 'held' ? '原声由 15 个分音构成。持续段内音高和音色固定，可观察一个通道能保留多少个谱峰。'
    : '切换原声与 YM2413 回放，比较元音、辅音和语调。'
  $('description').textContent = source ? (['en','zh'].includes(clip)
    ? '原声由 eSpeak NG 合成，语速设为每分钟 120 词。下方数据对应芯片回放。'
    : '正在播放合成的测试原声。下方数据对应芯片回放。') : method(variant)[1]
  $('channelInfo').textContent = source ? '原声 · 44.1 kHz' :
    item.lanes + ' 通道 · ' + item.hz + ' Hz  ·  ' + item.frames + ' 帧'
  $('analysis').innerHTML = analysisPanel(item) + auditPanel(item)
  if ($('startQuiz')) $('startQuiz').onclick = startQuiz
  const file = source ? clip + '-source' : state.solo ? item.solos[state.solo-1] : stem
  const base = 'audio/' + file
  showComparison(pair[0],source)
  if (!source && item.method==='level') $('description').textContent='只修音量。保留原版每路音色、音高和按键，逐帧微调音量，减轻咔咔声。'
  if (!source && item.method==='refine') $('description').textContent='联合精修。挑选音高和音色时先检查换帧波形，再优化整句音量。'
  if (!source && item.method==='pace') $('description').textContent='用 120 Hz 中断保留 60 Hz 的节奏，在部分中间帧微调音量。'
  if (state.solo) $('description').textContent = '当前独听 VGZ 回放中的一个通道，增益与混音保持一致。下方评分对应完整混音。'
  downloadLinks($('files'), file, source || state.solo ? {wav:base+'.wav'} : {wav:base+'.wav',vgm:base+'.vgm',vgz:base+'.vgz'})
  monitor(item, 'audio/'+stem+'.vgm', source, state.solo)
  if (activeFile === file) return
  const playing = !player.paused
  activeFile = file
  player.pause()
  $('spec').src = base + '.png'
  $('spec').alt = clips[clip][0] + ' ' + (source ? '原声' : method(variant)[0]) + '声谱图，频率范围为 0 至 6000 Hz'
  $('play').disabled = true
  $('total').textContent = '—'
  player.src = base + '.wav'
  progress()
  if (playing) play()
}

const metrics = values => '<div class="metrics">' + values.map(([n,label]) =>
  '<div><b>' + n + '</b><span>' + label + '</span></div>').join('') + '</div>'
const row = (label,...values) => '<tr><th scope="row">'+label+'</th>'+values.map(v => '<td>'+v+'</td>').join('')+'</tr>'
const heading = labels => '<tr>'+labels.map(v => '<th scope="col">'+v+'</th>').join('')+'</tr>'
const matchStats = v => metrics([[v.correlation.toFixed(3), '波形相关系数'], [v.spectrum.toFixed(3), '频谱相似度'], [v.envelope.toFixed(3), '包络相似度']])
function auditPanel(v) {
  const checked = v.timing_ok && v.roundtrip_ok
  const waits = Object.entries(v.waits).map(([n,count]) => n + ' × ' + count).join(' · ')
  return '<section class="panel"><div class="panelhead"><h2>寄存器校验</h2>' +
    (checked ? '<span class="tag">回放已验证</span>' : '校验未通过') + '</div>' +
    '<table class="audit">' + row('旋律通道占用',v.lanes+' / 9') +
    row('等待采样数 × 次数', waits) + row('寄存器写入',asNumber(v.writes)+' 次 · 每帧最多 '+v.max_writes+' 次') +
    row('按住时切换音色次数',v.held_switches) + row('按键触发次数',v.key_ons) +
    row('内置音色编号',v.patches.map(p => String(p).padStart(2,'0')).join(' ')) + '</table>' +
    '<p class="note">已用 VGM Studio 渲染核心按 44.1 kHz 回放并校验 VGM 和 VGZ。寄存器只在中断时刻更新。</p></section>'
}
function analysisPanel(v) {
  let html = '<section class="panel">'
  if (v.kind === 'wave') {
    html += '<h2>与原声的相似度</h2>' + matchStats(v)
    const dense = v.coverage?.dense
    if (dense?.windows) {
      html += '<table>'+heading(['统计范围','平均命中数 / 原声谱峰数','F1 分数'])+
        row(dense.windows+' 个密集窗口', dense.mix_mean.toFixed(1)+' / '+dense.source_mean.toFixed(1),dense.f1.toFixed(3))+'</table>'+
        '<p class="note">每个 50 毫秒的分析窗口跨越 '+(v.hz/20)+' 次中断。只统计原声中至少有 6 个谱峰的窗口。这里的 F1 分数综合考虑查准率和召回率。命中多个谱峰并不代表能独立控制每个分音。</p>'
    }
    if (v.held) {
      html += '<table>'+heading(['通道','音色切换顺序','输入频率（Hz）','衰减值','混音中最多命中数'])+v.held.body.map(([p,f,vol],i)=>{
        const path=[...v.held.prefix_frames.map(frame=>frame[i][0]),p].filter((x,j,a)=>x!==a[j-1])
        return row(i+1,path.map(p=>String(p).padStart(2,'0')).join(' → '),f,vol,dense.lane_survivor_max[i])
      }).join('')+'</table><p class="note">持续段长 1.1 秒，期间没有写入寄存器。不同通道可能命中同一谱峰，不能直接相加。此处只拟合幅度，波形的极性和相位允许不同。</p>'
    }
    if (v.segments) {
      const segment = (label,s) => row(label,s.spectrum.toFixed(3),s.level_error_db.toFixed(1)+' dB')
      html += '<table>'+heading(['语音片段','频谱相似度','电平偏差'])+
        segment('元音',v.segments.vowels)+segment('清擦音',v.segments.fricatives)+'</table>'
    }
    html += '<p class="note">相似度越接近 1，说明该项越吻合。语音能否听懂仍需实际试听。</p>'+
      '<details><summary>测量方法</summary><p>波形相关系数比较逐点采样值，频谱相似度比较 75 Hz 至 6 kHz 的幅度谱，包络相似度比较能量随时间的变化。计算前统一去掉开头 '+Math.round(v.prefix/44.1)+' 毫秒的预热段，再与原声对齐。</p>'
    if (v.segments) html += '<p>语音片段采用 20 毫秒分析窗口，覆盖 100 Hz 至 10 kHz。先对齐整段音频的均方根电平，再计算各片段相对原声的电平偏差。' +
      (v.language === 'en' ? '英语清擦音只测了一个 40 毫秒的 /h/ 片段。' : '普通话清擦音取自“好”和“世”的声母。') + '</p>'
    html += '</details>'
  } else if (v.kind === 'score') {
    const count = k => v.marks.filter(m => m.kind === k).length
    html += '<h2>语音分段</h2>'+metrics([[count('vowel'),'有声段'],[count('breath'),'气声段'],[count('gap'),'停顿']])+
      '<p>这一组仅使用本地语音合成器生成的音高、电平和共振峰轨迹，无需输入录音波形。</p>'+
      '<p class="note">在“簧管声部”和“三路共振峰”之间切换，听元音的变化和音节之间短促的气声。</p>'
  } else {
    const a = v.vowels, measured = a.hits != null
    html += '<div class="panelhead"><h2>共振峰测量</h2>' + (measured ? '<button class="primary" id="startQuiz">元音盲听</button>' : '') + '</div>'
    if (measured) html += metrics([[a.hits+' / '+a.rows.length*3,'检出谱峰数'], [a.mae == null ? '—' : a.mae+' Hz','平均绝对误差'], [(100*a.share).toFixed(2)+'%','目标频带功率占比']])
    html += '<table>'+heading(['元音','F1','F2','F3'])+a.rows.map(r => row(r.label,
      ...r.target.map((t,i) => measured ? t+' / '+(r.peaks[i].hz ?? '—') : t))).join('')+'</table>'
    html += '<p class="note">'+(measured ?
      '各列为目标频率 / 实测频率，单位 Hz。“—”表示未检出独立谱峰。只测每个元音中间的 200 毫秒。谱峰吻合程度不能代替盲听识别率。'
      : '表中为各元音的目标频率，单位 Hz。过渡时频率连续变化，因此不计算稳态谱峰得分。')+'</p>'
  }
  return html+'</section>'
}

function progress() {
  const t = player.currentTime || 0
  $('seek').value = t
  $('current').textContent = t.toFixed(2)
  $('cursor').style.left = (100*t/(player.duration || 1))+'%'
}
function playingState() {
  const paused = player.paused
  const label = paused ? '播放' : '暂停'
  $('play').setAttribute('aria-label',label)
  $('play').title = label
  $('play').querySelector('use').setAttribute('href', paused ? '#i-play' : '#i-pause')
  cancelAnimationFrame(raf)
  function update() {
    progress()
    if (!player.paused) raf = requestAnimationFrame(update)
  }
  update()
}
async function play() {
  try { await player.play();showNotice('') }
  catch (error) {
    if (error.name !== 'AbortError') {
      const paired=!!pairNext
      endPair()
      if(paired && state.version==='original' && error.name==='NotAllowedError'){
        state.version=pairReturn
        display()
      }
      showNotice(error.name==='NotAllowedError' ? '浏览器需要你在页面上点击播放。' : '播放失败，请重试。'+error.name)
    }
  }
}
player.onloadedmetadata = () => {
  $('play').disabled = false
  $('seek').max = player.duration
  $('total').textContent = player.duration.toFixed(2)
  $('ticks').replaceChildren()
  for (let n=0; n<=4; n++) {
    const s = document.createElement('span')
    s.style.left = n*25+'%'
    s.textContent = (player.duration*n/4).toFixed(2)
    $('ticks').append(s)
  }
  progress()
}
player.onerror = () => showNotice('无法载入选中的 WAV 文件。')
player.onplay = player.onpause = player.onended = playingState
player.onseeked = progress
$('seek').oninput = () => { player.currentTime = Number($('seek').value); progress() }
$('play').onclick = () => player.paused ? play() : player.pause()
$('restart').onclick = () => { player.currentTime = 0; play() }
$('loop').onclick = () => { player.loop = !player.loop; $('loop').setAttribute('aria-pressed',String(player.loop)) }
$('tabs').onclick = e => {
  const tab = e.target.dataset.tab
  if (!report || !tab || state.tab === tab) return
  if (tab === 'vowels') state.previous = state.clip
  if (state.clip === 'vowel' && tab !== 'encode') state.clip = state.previous || 'zh'
  state.tab = tab
  state.source = false
  state.variant = ''
  display()
}
$('solo').onchange = e => { state.solo = Number(e.target.value); display() }
$('clip').onchange = e => { state.clip = e.target.value; state.solo=0; display() }
$('variant').onchange = e => { state.variant = e.target.value; state.source = false; display() }
$('rates').onclick = e => {
  if (e.target.dataset.hz) { state.hz = Number(e.target.dataset.hz); state.source = false; display() }
}
$('listenTo').onclick = e => {
  if (e.target.dataset.audio) { state.source = e.target.dataset.audio === 'source'; display() }
}

// A separate audio buffer keeps the full track's position hidden during a guess.
let context, buffer, voice, answer, total, correct
function excerpt() {
  if (!buffer || !$('quiz').open) return
  voice?.stop()
  voice = context.createBufferSource()
  voice.buffer = buffer
  voice.connect(context.destination)
  voice.start(0, answer.start/report.rate, (answer.end-answer.start)/report.rate)
}
function round() {
  const rows = item.vowels.rows
  answer = rows[Math.floor(Math.random()*rows.length)]
  $('next').disabled = true
  $('feedback').textContent = ''
  $('guesses').replaceChildren()
  for (const row of rows) {
    const b = document.createElement('button')
    b.textContent = row.label
    b.onclick = () => {
      for (const option of $('guesses').children) option.disabled = true
      const hit = row.label === answer.label
      correct += Number(hit)
      total++
      $('feedback').textContent = (hit ? '答对了！' : '正确答案是 '+answer.label+'。') + '本轮共 '+total+' 题，答对 '+correct+' 题。'
      $('next').disabled = false
    }
    $('guesses').append(b)
  }
  excerpt()
}
async function startQuiz() {
  player.pause()
  buffer = null
  total = correct = 0
  $('quiz').showModal()
  $('guesses').replaceChildren()
  $('feedback').textContent = '正在载入元音片段…'
  $('next').disabled = true
  try {
    context ||= new AudioContext()
    await context.resume()
    const data = await fetch(player.src)
    buffer = await context.decodeAudioData(await data.arrayBuffer())
    if ($('quiz').open) round()
  } catch { $('feedback').textContent = '无法载入元音片段。' }
}
$('closeQuiz').onclick = () => $('quiz').close()
$('quiz').onclose = () => voice?.stop()
$('next').onclick = round
$('repeat').onclick = excerpt

// The encoder always returns canonical 44.1 kHz mono PCM16. Analyze the
// decoded replay locally for the preview, without sending another request.
function showSpectrum(canvas, pcm, audio) {
  const n=2048, width=canvas.width, height=canvas.height
  const ctx=canvas.getContext('2d'), image=ctx.createImageData(width,height)
  const reverse=new Int32Array(n), re=new Float64Array(n), im=new Float64Array(n)
  const cosine=re.map((_,j)=>Math.cos(-j*2*Math.PI/n))
  const sine=re.map((_,j)=>Math.sin(-j*2*Math.PI/n))
  const hann=Float64Array.from({length:1764},(_,j)=>.5-.5*Math.cos(2*Math.PI*j/1763))
  for(let j=1;j<n;j++) reverse[j]=(reverse[j>>1]>>1)+((j&1)<<10)
  const data=new Float32Array(width*height)
  let peak=1
  for(let x=0;x<width;x++){
    re.fill(0);im.fill(0)
    const at=Math.round(x*pcm.length/width)-882
    for(let j=0;j<hann.length;j++) re[reverse[j]]=(pcm[at+j]||0)*hann[j]
    for(let h=1;h<n;h*=2) for(let start=0;start<n;start+=2*h){
      for(let k=0;k<h;k++){
        const a=start+k,b=a+h,t=k*n/(2*h)
        const u=re[b]*cosine[t]-im[b]*sine[t],v=re[b]*sine[t]+im[b]*cosine[t]
        re[b]=re[a]-u; im[b]=im[a]-v;re[a]+=u;im[a]+=v
      }
    }
    for(let j=0;j<height;j++) {
      const power=re[j]**2+im[j]**2
      data[(height-j-1)*width+x]=power
      peak=Math.max(peak,power)
    }
  }
  const colors=[[12,24,30],[24,58,68],[39,127,127],[99,214,179],[248,229,150],[255,251,225]]
  for(let j=0;j<data.length;j++){
    const u=Math.max(0,Math.min(4.999,5+10*Math.log10(data[j]/peak)/12))
    const q=Math.floor(u)
    for(let k=0;k<3;k++) image.data[4*j+k]=colors[q][k]*(1+q-u)+colors[q+1][k]*(u-q)
    image.data[4*j+3]=255
  }
  let request
  function redraw(){
    cancelAnimationFrame(request)
    ctx.putImageData(image,0,0)
    ctx.fillStyle='#ff986b'
    ctx.fillRect(width*audio.currentTime/(audio.duration||1),0,3,height)
    if(!audio.paused) request=requestAnimationFrame(redraw)
  }
  for(const e of ['play','seeked','pause']) audio.addEventListener(e,redraw)
  canvas.onclick=e=>{
    if(isFinite(audio.duration)) audio.currentTime=audio.duration*e.offsetX/canvas.clientWidth
  }
  redraw()
}

let localURLs = {}
function encodeError(message) {
  const errors = {
    'Use a nonempty WAV at 4 to 384 kHz.': '请选择有内容的 WAV 文件，采样率为 4 至 384 kHz。',
    'Choose a recording of 12 seconds or less.': '录音过长，请选择不超过 12 秒的片段。',
    'The WAV file is incomplete.': 'WAV 文件不完整，请重新导出后再试。',
    'Use an uncompressed WAV file, preferably 16-bit PCM.': '请选择未压缩的 WAV 文件，建议使用 16 位 PCM。',
    'Use this local server directly.': '请直接从本地服务打开试听页。',
    'Use only hz, lanes and mode once each.': '转换参数重复或无效，请刷新页面后重试。',
    'Use 60 or 120 Hz, 1 to 3 lanes and a listed mode.': '请选择 60 或 120 Hz、1 至 3 个通道和列表内的合成方案。',
    'Choose a WAV file no larger than 10 MiB.': '请选择不超过 10 MiB 的 WAV 文件。',
    'An encoding job is running. Try again when it finishes.': '已有转换任务正在运行，请稍后再试。',
    'The WAV body is empty or incomplete.': 'WAV 文件为空或不完整。',
    'WAV upload timed out.': '读取 WAV 文件超时，请重试。',
    'Expected a nonempty WAV at 4–384 kHz': '请选择有内容的 WAV 文件，采样率为 4 至 384 kHz。',
    'Non-finite samples': '录音中含有无效采样值。',
    'Source is silent': '录音没有可用的声音，请更换文件。'
  }
  return errors[message] || '转换失败，请检查录音格式和本地服务日志。'
}
$('encoder').onsubmit = async event => {
  event.preventDefault()
  const example = event.submitter?.id === 'example'
  let input = $('wav').files[0]
  const form = event.currentTarget
  const params = new URLSearchParams(new FormData(form))
  if (!example && (!input || input.size > 10*1024*1024)) {
    $('progress').textContent = '请选择不超过 10 MiB 的 PCM 格式 WAV 文件。'
    return
  }
  form.querySelector('fieldset').disabled = true
  $('progress').textContent = '正在本机转换，较长的录音可能需要几分钟…'
  try {
    if (example) {
      const sample = await fetch('audio/zh-source.wav')
      if (!sample.ok) throw Error('未能载入内置示例。')
      input = new File([await sample.blob()],'zh-source.wav',{type:'audio/wav'})
    }
    const r = await fetch('/encode?'+params, {method:'POST',body:input})
    const result = await r.json()
    if (!r.ok) throw Error(encodeError(result.error))
    $('encoded').querySelector('audio')?.pause()
    Object.values(localURLs).forEach(url => URL.revokeObjectURL(url))
    localURLs = {}
    for (const ext of ['wav','vgm','vgz']) {
      const bytes = Uint8Array.from(atob(result[ext]), ch => ch.charCodeAt(0))
      localURLs[ext] = URL.createObjectURL(new Blob([bytes], {type:ext==='wav' ? 'audio/wav' : 'application/octet-stream'}))
    }
    const v = result.audit
    $('encoded').innerHTML = '<h2>芯片回放</h2><audio controls aria-label="试听转换结果"></audio><div class="downloads"></div>' +
      matchStats(v) + '<p class="note">'+v.lanes+' 通道 · '+v.hz+' Hz · '+asNumber(v.writes)+' 次写入 · 每帧最多 '+v.max_writes+' 次</p>'
    $('encoded').querySelector('audio').src = localURLs.wav
    $('encoded').classList.add('finished')
    $('encoded').insertAdjacentHTML('beforeend','<div class="facts"></div><div class="monitors"><div><p>芯片回放频谱 · 0–6 kHz · 点击跳转</p><canvas width="900" height="280" aria-label="转换结果频谱"></canvas></div><div class="rack"></div></div><div class="paths"></div>')
    const part = selector => $('encoded').querySelector(selector)
    const raw=Uint8Array.from(atob(result.wav),ch=>ch.charCodeAt(0))
    showSpectrum(part('canvas'),new Int16Array(raw.buffer,44),part('audio'))
    makeMonitor(part('.facts'),part('.rack'),part('.paths'),part('audio'))(v, localURLs.vgm)
    downloadLinks($('encoded').querySelector('.downloads'), input.name.replace(/\.wav$/i,'')+'-ym2413-'+v.hz, localURLs)
    $('progress').textContent = '转换完成。请在转换下一段录音前下载这些文件。'
  } catch (error) { $('progress').textContent = /[\u4e00-\u9fff]/.test(error.message) ? error.message : '转换失败。请检查本地服务是否正常运行。' }
  finally { form.querySelector('fieldset').disabled = false }
}
Promise.all([fetch('results.json').then(r=>r.json()),
  fetch('audio/comparison.json').then(r=>r.ok?r.json():null).catch(()=>null)]).then(([data,extra]) => {
  report = data
  comparison = extra
  const take = new URLSearchParams(location.search).get('take')
  if (take==='encode') state.tab='encode'
  if (Object.hasOwn(report.items,take)||Object.hasOwn(comparison?.items||{},take)) {
    const {kind,language,hz,variant,method}=report.items[take]||comparison.items[take]
    Object.assign(state,{tab:kind,clip:language,hz,variant,version:method||'original'})
  }
  display()
}).catch(error => showNotice('无法载入试听数据，请确认本地服务已启动，并已生成试听文件。'))
