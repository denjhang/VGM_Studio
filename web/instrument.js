// Furnace FM inspector. Keep imported data in Furnace order (OP1, OP3, OP2, OP4).
const colors = ['#78ded0', '#91b5ff', '#d89afa', '#ffb078']
const programs = ['自定义', 'Violin', 'Guitar', 'Piano', 'Flute', 'Clarinet', 'Oboe', 'Trumpet',
  'Organ', 'Horn', 'Synth', 'Harpsichord', 'Vibraphone', 'Synth Bass', 'Acoustic Bass', 'Electric Guitar']
// YM2413 patch bank from FmVoice.cpp. Only used to inspect the ROM or copy it into slot zero.
const rom = [null, '71611e17d0780017','13411a0dd8f72313','13019900f2d42123','11610e078d647027',
  '32211e06e1760128','31221605e0710018','21611d0782811107','33212d13b0700007','61611b0664651017',
  '41610b1885f08107','33018311eaef1004','17c12407f8f82212','61500c05d2f54042','01015503e4900302','41418903f1e4c013']

function readRom(voice) {
  const v = structuredClone(voice)
  const b = rom[v.opllPreset].match(/../g).map(n => parseInt(n, 16))
  v.fb = b[3] & 7
  v.fms = (b[3] >> 4) & 1
  v.ams = (b[3] >> 3) & 1
  for (let i = 0; i < 2; i++) {
    Object.assign(v.op[i], {am:b[i]>>7, vib:(b[i]>>6)&1, ssgEnv:(b[i]>>2)&8,
      ksr:(b[i]>>4)&1, mult:b[i]&15, ksl:b[i+2]>>6, ar:b[i+4]>>4, dr:b[i+4]&15,
      sl:b[i+6]>>4, rr:b[i+6]&15})
  }
  v.op[0].tl = b[2]&63
  return v
}

const clamp = (n, lo, hi) => Math.min(hi, Math.max(lo, n))
const h = text => String(text ?? '').replace(/[&<>"']/g, c => ({'&':'&amp;', '<':'&lt;', '>':'&gt;', '"':'&quot;', "'":'&#39;'})[c])
const options = (labels, value) => labels.map((label, i) =>
  `<option value="${i}"${+value===i ? ' selected' : ''}>${h(label)}</option>`).join('')
const checked = on => on ? ' checked' : ''
const locked = on => on ? ' disabled' : ''
const flag = (label, val, attr, disabled) => `<label class="ie-check"><input type="checkbox" ${attr}${checked(val)}${locked(disabled)}> ${label}</label>`
const number = (val, min, max, attr, disabled) => `<input type="number" step="1" min="${min}" max="${max}" value="${val}" ${attr}${locked(disabled)}>`
const nVal = el => clamp(Math.round(+el.value || 0), +el.min, +el.max)
const pad = n => String(n).padStart(2,'0')
const order = v => v.type===13 || (v.type===14 && v.ops!==4) ? [0,1] : [0,2,1,3]
const fmTypes = [1,13,14,33]
const fmLabels = {1:'OPN',13:'YM2413',14:'OPL / OPL3',33:'YM2151'}
const chipNames = ('SN76489 OPN GB C64 Amiga PCE AY-3-8910 AY8930 TIA SAA1099 VIC PET VRC6 OPLL OPL FDS '+
  'Virtual-Boy N163 SCC OPZ POKEY Beeper WonderSwan Mikey VERA X1-010 VRC6-Saw ES5506 MultiPCM SNES Sound-Unit '+
  'Namco OPL-Drums OPM NES MSM6258 MSM6295 ADPCM-A ADPCM-B SegaPCM QSound YMZ280B RF5C68 MSM5232 T6W28 K007232 '+
  'GA20 Pokémon-Mini SM8521 PV1000 K053260 YMF292 TED C140 C219 ESFM PowerNoise PowerNoise-Slope Dave NDS '+
  'GBA-DMA GBA-MinMod Bifurcator SID2 Supervision UPD1771C SID3 Klatt').split(' ')
const chip = v => fmLabels[v.type] || chipNames[v.type] || ('Furnace #'+v.type)
export const supportsInstrument = type => Number.isInteger(type) && type>=0 && type<chipNames.length && type!==51
const algEdges = [
  [[0,1],[1,2],[2,3]], [[0,2],[1,2],[2,3]], [[0,3],[1,2],[2,3]], [[0,1],[1,3],[2,3]],
  [[0,1],[2,3]], [[0,1],[0,2],[0,3]], [[0,1]], []
]

function algorithm(v, opm) {
  const four=order(v).length===4
  const edges = opm ? algEdges[v.alg & 7] : !four ? v.type===14 && (v.alg&1) ? [] : [[0,1]]
    : [algEdges[0], [[1,2],[2,3]], algEdges[4], [[1,2]]][v.alg&3]
  const nodes = opm ? [
    [[24,46],[76,46],[128,46],[180,46]], [[35,25],[35,67],[102,46],[175,46]],
    [[32,22],[32,68],[100,68],[175,46]], [[32,22],[96,22],[96,68],[175,46]],
    [[56,24],[172,24],[56,68],[172,68]], [[50,46],[165,15],[165,46],[165,77]],
    [[50,15],[165,15],[165,46],[165,77]], [[42,18],[148,18],[42,74],[148,74]]
  ][v.alg&7] : !four ? [[50,46],[172,46]] : [
    [[24,46],[76,46],[128,46],[180,46]], [[100,21],[30,68],[100,68],[170,68]],
    [[56,24],[172,24],[56,68],[172,68]], [[170,15],[36,46],[170,46],[170,77]]
  ][v.alg&3]
  const carriers = nodes.map((_,i) => !edges.some(([x])=>x===i))
  const lines = edges.map(([a,b]) => {
    const [x,y]=nodes[a], [u,w]=nodes[b]
    return `<path d="M${x} ${y}H${(x+u)/2}V${w}H${u}"/>`
  }).join('')
  const boxes = nodes.map(([x,y],i) => `
    <rect x="${x-14}" y="${y-12}" width="28" height="24" rx="5" stroke="${colors[i]}" fill="${carriers[i]?colors[i]:'#191c21'}"/>
    <text x="${x}" y="${y+4}" fill="${carriers[i]?'#121518':colors[i]}" text-anchor="middle" font-weight="bold">${i+1}</text>`).join('')
  return `<svg viewBox="0 0 208 92" aria-label="实心为载波"><g fill="none" stroke="#87909e" stroke-width="1.5">${lines}</g>${boxes}</svg>`
}

// Qualitative envelope display. The actual rates depend on key scaling and the chip clock.
function envelope(op, opm, i, opl=false) {
  const amp = 60 * (1 - op.tl / (opm ? 127 : i && !opl ? 15 : 63))
  const max=opm?31:15, level=amp*(1-op.sl/15)
  const a=8+55*(1-op.ar/max), d=a+10+42*(1-op.dr/max)
  const y=op.ar ? 68-amp : 68, z=op.dr && op.ar ? 68-level : y
  const sr=opm?op.d2r/31:(opl?op.sus:op.ssgEnv&8)?0:op.rr/15
  const path=`M3 68Q${a/3} ${y} ${a} ${y}L${d} ${z}L147 ${z+sr*(68-z)}L${op.rr?195-43*(op.rr/15):197} ${op.rr?68:z+sr*(68-z)}`
  return `<svg viewBox="0 0 200 73"><path d="M0 23H200M0 46H200M50 0V70M100 0V70M150 0V70" stroke="#30363d"/>
    <path d="${path}V68H3Z" fill="${colors[i]}" opacity=".13"/><path d="${path}" fill="none" stroke="${colors[i]}" stroke-width="2"/></svg>`
}

// key, label, maximum, macro index in FuiVoice::opMacros, tooltip
function fields(v, i=0) {
  const opm=v.type===33||v.type===1
  return [['tl','TL',opm?127:i && v.type===13?15:63,6,'总衰减量'],['ar','AR',opm?31:15,1,'起音速率'],
    ['dr','DR',opm?31:15,2,'衰减速率'],['sl','SL',15,5,'延音电平'],['rr','RR',15,4,'释放速率'],
    ...(opm ? [['d2r','D2R',31,10,'第二衰减速率'],['rs','RS',3,8,'速率缩放']] : [['ksl','KSL',3,15,'键位电平缩放']]),
    ['mult','MUL',15,3,'倍频'],...(opm?[['dt','DT1',7,9,'微调，3 为中心'],
      v.type===1?['ssgEnv','SSG',15,11,'SSG-EG，8–15 开启']:['dt2','DT2',3,7,'粗调']]:[]),
    ['am','AM',1,0,'振幅调制'],...(!opm ? [['vib','VIB',1,17,'颤音'],['ksr','KSR',1,19,'键位速率缩放'],
      ...(v.type===14?[['sus','SUS',1,16,'保持延音'],['ws','WS',7,18,'波形']]:[['ssgEnv','EGS',1,14,'保持延音']])] : [])]
}

function groups(v, opm) {
  if(!fmTypes.includes(v.type)) return standardMacros(v)
  const basic = [[0,'音量',0,opm?127:v.type===14?63:15], [1,'琶音',-120,120], [4,'音高',-2048,2047], [14,'相位重置',0,1]]
  if (v.type===13) basic.splice(2,0,[3,'预设 Patch',0,15])
  else basic.splice(2,0,[12,'声像',0,v.type===14?15:3])
  if (v.type===33) basic.splice(2,0,[2,'噪音频率',0,32])
  const fm = v.type===14 ? [[8,'算法',0,4],[9,'反馈',0,7]]
    : v.type===1 ? [[8,'算法',0,7],[9,'反馈',0,7],[10,'PMS',0,7],[11,'AMS',0,3],[7,'LFO 速度',0,8],[15,'算子掩码',0,15]]
    : opm ? [[8,'算法',0,7],[9,'反馈',0,7],[10,'PMS',0,7],[11,'AMS',0,3],[5,'AM 深度',0,127],
    [6,'PM 深度',0,127],[7,'LFO 速度',0,255],[3,'LFO 波形',0,3],[15,'算子掩码',0,15]]
    : [[8,'延音 SUS',0,1],[9,'反馈',0,7],[10,'DC',0,1],[11,'DM',0,1]]
  return [{label:'演奏宏', list:basic, data:v.macros}, {label:'FM 宏', list:fm, data:v.macros},
    ...order(v).map((idx,i)=>({label:`OP${i+1} 宏`, data:v.opMacros[idx],
      list:fields(v,i).map(([,name,max,index,desc])=>[index,name+' · '+desc,0,max])}))]
}

// Common Furnace macros. Chip-specific binary blocks stay in originalFuiBase64.
function standardMacros(v) {
  const t=v.type
  const maxima={1:[10,11,21,49],2:[47,60],8:[36,52],31:[5,7,37,48,65],32:[15],
    63:[19,24,26,32,55,58],64:[4],127:[23,28,29,30,39,43,50,59],255:[38,41,42,46,53,54,61,62,66,67],
    4095:[27],16383:[40]}
  const max=Number(Object.keys(maxima).find(n=>maxima[n].includes(t)))||15
  const main=[[0,'音量',0,max],[1,'琶音',-120,120]]
  const duty={0:3,2:3,3:4095,5:1,6:31,7:255,9:3,10:1,12:7,16:7,17:255,20:255,21:255,22:255,
    23:1023,24:63,27:7,29:31,30:127,31:1,34:3,35:2,36:1,37:63,40:32767,43:31,44:1,47:255,
    52:2,54:7,55:3,58:3,59:7,62:65535,63:4095,64:3,65:1,66:65535}
  if(t in duty) main.push([2,t===6||t===7?'噪声频率':t===0?'噪声模式':'占空比 / 噪声',[3,63,66].includes(t)?-duty[t]:0,duty[t]])
  const wave={3:15,6:7,7:7,8:15,9:3,10:15,11:255,20:7,24:3,30:7,58:15,63:15,65:7,66:31}
  if(t in wave || [2,4,5,12,15,16,17,18,22,25,29,31,48,60,61].includes(t)) main.push([3,'波形',0,wave[t]??255])
  main.push([4,'音高',-2048,2047],[14,'相位重置',0,1])
  if([0,2,24,35,37,38,55,60,64].includes(t)) main.push([12,'声像',0,3])
  else if([4,28,40,41,50,59].includes(t)) {
    const right={4:16,28:7,40:16,41:7,50:3,59:63}[t]
    main.push([12,'声像',t===59?-64:-right,right])
  } else if([5,9,16,22,23,25,27,29,30,31,39,42,44,45,53,54,56,57,58,61,62,66,67].includes(t)) {
    const wide=[27,29,30,39,53,54,58,61,62,66].includes(t)?max:t===67?127:15
    main.push([12,'左声道',t===30?-127:0,wide],[13,'右声道',0,wide])
  }
  const extra=[]
  if(t===6||t===7)extra.push([6,'包络模式',0,15],[7,'自动包络分子',0,15],[8,'自动包络分母',0,15],
    [15,'强制周期',0,t===6?4095:65535],[16,'包络周期',0,65535])
  if(t===6)extra.push([17,'定时器效果',0,2],[18,'定时器偏移',-2048,2047],[19,'定时器分子',0,15],[10,'定时器分母',0,15],[11,'PWM 边界',0,15])
  if(t===7)extra.push([5,'占空比',0,8],[9,'噪声 AND',0,255],[10,'噪声 OR',0,255])
  if(t===15)extra.push([5,'调制深度',0,63],[6,'调制速度',0,4095],[7,'调制位置',0,127])
  if(t===17)extra.push([5,'波表位置',0,252])
  // Loaded instrument extensions remain editable without guessing a chip's inactive macros.
  v.macros.forEach((m,k)=>{
    if(m.val.length && ![...main,...extra].some(([id])=>id===k))
      extra.push([k,'扩展 '+k,-32768,32767])
  })
  const tabs=[{label:'演奏宏', data:v.macros, list:main}]
  if(extra.length)tabs.push({label:'扩展宏',data:v.macros,list:extra})
  return tabs
}

function tagPattern() { return /(?:-|\s)(noteoff|note|vol|link)[:_](.*?)(?=\s|-(?:noteoff|note|vol|link)[:_]|$)/g }
function tags(name) {
  return Object.fromEntries([...name.matchAll(tagPattern())].map(m=>[m[1],m[2]]))
}

function defaults(type, lo, hi) {
  if (!type) return []
  const range=hi-lo, step=clamp(Math.round(range*32),1,65535), mid=Math.round(lo+range*.7)
  return [lo,hi,step,0,step,mid,0,0,step,0,0,step,0,0,0,0]
}
// Furnace stores absolute arpeggio notes with bit 30 inverted, including negative notes.
const plain=n=>(n>>30===1||n>>30===-2)?n^0x40000000:n
function markerText(m) {
  return m.val.map((v,i) => (m.loop===i?'| ':'')+(m.rel===i?'/ ':'')+(v===plain(v)?'':'@')+plain(v)).join(' ')
}

function parseSequence(s,lo,hi,absolute=false) {
  const val=[]
  let loop=255,rel=255
  for (const token of s.replace(/([|/])/g,' $1 ').split(/[\s,，]+/).filter(Boolean)) {
    if(token==='|') { if(loop!==255) throw Error('只能有一个循环点'); loop=val.length }
    else if(token==='/') { if(rel!==255) throw Error('只能有一个释放点'); rel=val.length }
    else if(absolute && /^@[+-]?\d+$/.test(token) && +token.slice(1)>=lo && +token.slice(1)<=hi) val.push(Number(token.slice(1))^0x40000000)
    else if(/^[+-]?\d+$/.test(token) && +token>=lo && +token<=hi) val.push(+token)
    else throw Error(`请输入 ${lo} 至 ${hi} 的整数，可用 | 和 / 标记循环与释放`)
  }
  if(val.length>255) throw Error('序列最多 255 步')
  if((loop!==255 && loop>=val.length)||(rel!==255 && rel>=val.length)) throw Error('标记后须有数值')
  return {val,loop,rel}
}

function bars(m, lo, hi, mini=false) {
  const width=mini?110:800, height=mini?24:156
  const n=Math.max(m.val.length,1), step=width/n, y=x=>(hi-clamp(x,lo,hi))/(hi-lo)*(height-4)+2
  const base=y(0)
  const blocks=m.val.map((v,i)=>{
    const pos=y(plain(v))
    return `<rect x="${i*step+.5}" y="${Math.min(base,pos)-.5}" width="${Math.max(step*.8,step-3)}" height="${Math.abs(base-pos)+1.5}" rx="1"/>`
  }).join('')
  const marker=(ix,c)=>ix<n?`<path stroke="${c}" stroke-width="3" d="M${ix*step+1} 0v${height}"/>`:''
  return `<svg viewBox="0 0 ${width} ${height}" preserveAspectRatio="none"><path stroke="#4b535f" d="M0 ${base}H${width}"/>
     <g fill="currentColor">${blocks}</g>${marker(m.loop,'#ffb078')}${marker(m.rel,'#d89afa')}</svg>`
}

function envParams(m,lo,hi) {
  const [a=lo,b=hi]=m.val, range=Math.min(65535,Math.abs(a-b)*256+255)
  const config=[[0,'下限',lo,hi],[1,'上限',lo,hi]]
  if(m.type===1) config.push([2,'起音速率',0,range],[3,'保持时长',0,255],[4,'衰减速率',0,range],
     [5,'延音电平',Math.min(a,b),Math.max(a,b)],[6,'延音时间',0,255],[7,'延音衰减',0,range],[8,'释放速率',0,range])
  else config.push([11,'速度',0,m.val[12]===2?32768:range>>1],[13,'相位',0,1023],[12,'波形'])
  return config
}

export function openInstrument({slot,source,target,onApply,onAudition,onDecode,onEncode,tickRate=60,standalone=false}) {
  const original={source,target}
  let draft=structuredClone(original)
  let side=target?'target':'source', pane=-1, idx=0, busy=false, octave=4, invalid=false
  const undo=[], redo=[]
  const dialog=document.createElement('dialog')
  dialog.className='ie-dialog'
  dialog.setAttribute('aria-label','Furnace 乐器编辑器')
  document.body.append(dialog)
  const $=selector=>dialog.querySelector(selector)
  const all=selector=>[...dialog.querySelectorAll(selector)]
  const voice=()=>draft[side]
  const dirty=key=>JSON.stringify(draft[key])!==JSON.stringify(original[key])
  const notice=(message,error=false)=>{
    const el=$('.ie-notice')
    el.textContent=message
    el.classList.toggle('ie-err',error)
  }
  const record=()=>{
    undo.push(structuredClone(draft))
    if(undo.length>40) undo.shift()
    redo.length=0
  }
  const change=(fn,redraw=true)=>{
    record()
    fn()
    if(redraw) render()
    else refresh()
  }
  function refresh() {
    $('[data-do=undo]').disabled=!undo.length
    $('[data-do=redo]').disabled=!redo.length
    $('[data-do=apply]').disabled=invalid||!(dirty('target')||dirty('source'))
    $('.ie-flag').textContent=dirty('target')||dirty('source')?'已修改':''
  }
  function history(from,to) {
    if(!from.length || busy) return
    to.push(draft)
    draft=from.pop()
    render()
  }
  async function run(task,label='处理中…') {
    if(busy || invalid) return
    busy=true
    dialog.inert=true
    notice(label)
    try {
      await task()
      if(dialog.open) notice('')
    } catch(error) {
      notice(error.message||String(error),true)
    } finally {
      dialog.inert=false
      busy=false
    }
  }
  function close() {
    if(!busy && (!(dirty('target')||dirty('source')) || confirm('放弃本次乐器修改？'))) dialog.close()
  }
  dialog.oncancel=e=>{e.preventDefault(); close()}
  dialog.onclose=()=>dialog.remove()
  dialog.onkeydown=e=>{
    e.stopPropagation()
    if((e.ctrlKey||e.metaKey) && !/INPUT|TEXTAREA/.test(e.target.tagName)) {
      if(e.key.toLowerCase()==='z') {
        e.preventDefault()
        if(e.shiftKey)history(redo,undo)
        else history(undo,redo)
      }
      if(e.key.toLowerCase()==='y') {e.preventDefault();history(redo,undo)}
    }
  }
  dialog.onkeyup=e=>e.stopPropagation()

  function render() {
    const v=voice(), opm=v.type===33||v.type===1, list=groups(v,opm), fm=fmTypes.includes(v.type)
    if((!fm && pane<0) || pane>=list.length) pane=0
    if(pane>=0 && idx>=list[pane].list.length)idx=0
    invalid=false
    dialog.innerHTML=`
      <div class="ie-header">
        <strong>乐器编辑器</strong><code>${h(slot)}</code><span class="ie-flag"></span>
        <div class="ie-flex"></div>
        <button data-do="undo" title="撤销 Ctrl+Z">↶ 撤销</button>
        <button data-do="redo" title="重做 Ctrl+Y">↷ 重做</button>
        <button data-do="reset">还原当前乐器</button>
        <button class="ie-x" data-do="close" aria-label="关闭乐器编辑器">×</button>
      </div>
      <div class="ie-headrow">
        <div class="ie-chip">
          ${source?`<button data-side="source" aria-pressed="${side==='source'}">${standalone?'':'原版 · '}${chip(draft.source)}</button>`:''}
          ${target?`<button data-side="target" aria-pressed="${side==='target'}">${standalone?'':'移植 · '}${chip(draft.target)}</button>`:''}
        </div>
        <input class="ie-name" value="${h(v.name)}" aria-label="乐器名称" maxlength="240" placeholder="乐器名称">
        <input type="file" hidden accept=".fui">
        <button data-do="open">导入 .fui</button><button data-do="save">导出 .fui</button>
      </div>
      <div class="ie-tabs">
        ${fm?`<button data-pane="-1" aria-pressed="${pane===-1}">FM 参数</button>`:''}
        ${list.map(({label,data,list:items},i)=>{
          const active=items.filter(([k])=>data[k]?.val.length).length
          return `<button data-pane="${i}" aria-pressed="${pane===i}">${label}${active?`<b>${active}</b>`:''}</button>`
        }).join('')}
      </div>
      <div class="ie-page"></div>
      <div class="ie-bottom">
        <div class="ie-play"></div><span class="ie-notice" role="status"></span>
        <button data-do="close">取消</button><button class="ie-primary" data-do="apply">应用到工程</button>
      </div>`
    for(const button of all('[data-side]')) button.onclick=()=>{
      if(invalid) return
      side=button.dataset.side;pane=-1;render()
    }
    for(const button of all('[data-pane]')) button.onclick=()=>{
      if(invalid) return
      pane=+button.dataset.pane;idx=0;render()
    }
    const title=$('.ie-name')
    let typing=false
    title.oninput=()=>{
      if(!typing)record()
      typing=true
      v.name=title.value.trim()||slot
      const values=tags(v.name)
      for(const el of all('[data-tag]')) el.value=values[el.dataset.tag]??''
      refresh()
    }
    title.onblur=()=>{typing=false;title.value=v.name}
    const file=$('input[type=file]')
    file.onchange=()=>{
      const f=file.files[0]
      if(!f) return
      file.value=''
      run(async()=>{
        const imported=await onDecode(f)
        if(!standalone && imported.type!==v.type) throw Error('乐器类型不匹配，请切换到相应芯片再导入。')
        if(!standalone && imported.type===13 && !programs[imported.opllPreset]) throw Error('当前移植仅支持 YM2413 旋律模式。')
        change(()=>{draft[side]=imported;pane=-1;idx=0})
      },'正在读取 .fui…')
    }
    const actions={
      undo:()=>history(undo,redo), redo:()=>history(redo,undo),
      reset:()=>change(()=>{draft[side]=structuredClone(original[side]);pane=-1;idx=0}),
      close, open:()=>file.click(),
      save:()=>run(()=>onEncode(v),'正在导出 .fui…'),
      apply:()=>run(async()=>{
        const patch={}
        for(const key of ['source','target']) if(dirty(key))patch[key]=draft[key]
        if(onApply)await onApply(patch)
        else await onEncode(voice())
        dialog.close()
      },'正在更新工作版本…')
    }
    for(const el of all('[data-do]')) el.onclick=actions[el.dataset.do]
    if(!onApply)$('[data-do=apply]').textContent='保存 .fui 并关闭'
    if(pane===-1) drawFm(v,opm,list)
    else drawMacro(list[pane],opm)
    for(const field of all('input[type=number]'))field.oninput=()=>{
      if(!invalid)$('[data-do=apply]').disabled=false
    }
    drawKeyboard()
    refresh()
  }

  function drawKeyboard() {
    if(!onAudition) return
    const names=['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B']
    const el=$('.ie-play')
    el.innerHTML=`
      <button data-down aria-label="降低试听八度"${locked(octave===0)}>−</button>
      <code>OCT ${octave}</code>
      <button data-up aria-label="升高试听八度"${locked(octave===8)}>+</button>
      <div class="ie-piano">${names.map((n,i)=>`<button title="试听 ${n+octave}" aria-label="试听 ${n+octave}" class="${n.length===2?'ie-black':''}" data-note="${i}">${i?'':'C'+octave}</button>`).join('')}</div>
      <button class="ie-audition" data-note="9">▶ 试听 A${octave}</button>`
    $('[data-up]').onclick=()=>{octave++;drawKeyboard()}
    $('[data-down]').onclick=()=>{octave--;drawKeyboard()}
    for(const button of all('[data-note]')) button.onclick=()=>run(()=>onAudition(voice(),12*(octave+1)+Number(button.dataset.note)),'合成中…')
  }

  function drawFm(v,opm,list) {
    const opll=v.type===13, opl=v.type===14, isRom=opll && !!rom[v.opllPreset]
    const display=isRom?readRom(v):v
    const slider=(key,name,max,isLocked=false)=>`<label class="ie-knob">${name}<input type="range" data-fm="${key}" min="0" max="${max}" value="${display[key]}"${locked(isLocked)}><output>${display[key]}</output></label>`
    const custom=flag('SUS',v.alg,'data-fm="alg"') + flag('DC',display.fms,'data-fm="fms"',isRom) + flag('DM',display.ams,'data-fm="ams"',isRom)
    const patch=v.macros[3]
    const tagsNow=tags(v.name)
    const entry=(field,title,placeholder)=>`<label>${title}<input type="text" aria-label="${title}" data-tag="${field}" placeholder="${placeholder}" value="${h(tagsNow[field])}"></label>`
    const page=$('.ie-page')
    page.innerHTML=`
      <div class="ie-top ${opm?'ie-four':''}">
        <section class="ie-globals">
          <div class="ie-caption">${chip(v)} · ${order(v).length} OP <span>全局参数</span></div>
          ${opm ? `<div class="ie-controls">${slider('alg','算法',7)}${slider('fb','反馈',7)}${slider('fms','PMS',7)}${slider('ams','AMS',3)}</div>`:
            opl ? `<div class="ie-row"><label>模式<select data-fm="ops"><option value="2">2 OP</option><option value="4" ${v.ops===4?'selected':''}>4 OP</option></select></label>
             <label>Block <select data-fm="block">${options(['自动',0,1,2,3,4,5,6,7],v.block)}</select></label></div>
             <div class="ie-row">${slider('alg','算法',v.ops===4?3:1)}${slider('fb','反馈',7)}</div>`:
            `<div class="ie-row"><select aria-label="YM2413 预设" data-fm="opllPreset">${options(programs.map((s,i)=>pad(i)+'  '+s),v.opllPreset)}</select>
             <button class="ie-copy"${locked(!isRom)}>复制到 00</button>
             <label>Block <select data-fm="block">${options(['自动',0,1,2,3,4,5,6,7],v.block)}</select></label></div>
             <div class="ie-row">${slider('fb','反馈',7,isRom)} ${custom}</div>`}
        </section>
        <section class="ie-routing"><div class="ie-caption">算法图 <span>实心为载波</span></div><div class="ie-alg">${algorithm(v,opm)}</div></section>
        <section class="ie-active"><div class="ie-caption">已启用的宏 <span>${tickRate} Hz</span></div>
          <div class="ie-used">${list.map(({list:items,data,label},i)=>items.map(([k,name,lo,hi],j)=>{
            const m=data[k]
            if(!m?.val.length) return ''
            return `<button data-go="${i}:${j}"><span>${i>1?label.split(' ')[0]+' ':''}${name.split(' · ')[0]}</span>
              ${m.type?`<code>${m.type===1?'ADSR':'LFO'}</code>`:bars(m,lo,hi,true)}
              <code>${m.type?'':m.val.length+' 步'}</code></button>`
          }).join('')).join('') || '<button data-go="0:0">＋ 添加演奏宏</button>'}</div>
        </section>
      </div>
      <div class="ie-caption">算子矩阵 <span>${!opll?'按 Furnace 的算子顺序显示':isRom?'ROM 音色 · 复制到 00 后编辑算子':'00 自定义音色 · 全芯片共用一个槽位'}</span></div>
      <div class="ie-table"><table><thead><tr><th>OP</th>${fields(v).map(([,name,,,desc])=>`<th title="${desc}">${name}</th>`).join('')}<th title="音量灵敏度">KVS</th></tr></thead>
        <tbody>${order(v).map((index,i)=>{
          const op=display.op[index]
          return `<tr style="--op:${colors[i]}"><td>${opm?`<input type="checkbox" data-op="${index}" data-key="enable" aria-label="启用 OP${i+1}"${checked(op.enable)}>`:''} OP${i+1}</td>
            ${fields(v,i).map(([key,name,max,,desc])=>{
              const attr=`data-op="${index}" data-key="${key}" aria-label="OP${i+1} ${name}" title="${desc} · 0–${max}"`
              const lock=isRom && !(key==='tl' && i===1)
              return `<td>${max===1?`<input type="checkbox" ${attr}${checked(key==='ssgEnv'?op.ssgEnv&8:op[key])}${locked(lock)}>`:number(op[key],0,max,attr,lock)}</td>`
            }).join('')}
            <td><select data-op="${index}" data-key="kvs" aria-label="OP${i+1} KVS">${options(['关','开','自动'],op.kvs)}</select></td></tr>`
        }).join('')}</tbody>
      </table></div>
      <div class="ie-envs">${order(v).map((index,i)=>`<div style="--op:${colors[i]}"><span>OP${i+1} · 包络示意</span><div data-env="${index}">${envelope(display.op[index],opm,i,opl)}</div></div>`).join('')}</div>
      ${opll?`<div class="ie-tags"><b>演奏标签</b>${entry('note','固定音高','跟随源音')}${entry('vol','音量 0–15','跟随 TL')}${entry('noteoff','关音','self 或步数')}${entry('link','联动','ch5ins3')}</div>
       ${patch.val.length?`<button class="ie-tip" data-go="0:2">Patch 宏已启用，会在演奏中切换预设 · 查看 ${patch.type?'调制参数':patch.val.slice(0,8).join(' → ')} ↗</button>`:''}`:
       !standalone && side==='source'?'<p class="ie-hint">调节源音色会改变工作版本的转换输入。原始 VGM 保持不变。</p>':''}`
    for (const btn of all('[data-go]')) btn.onclick=()=>{
      if(invalid) return
      ;[pane,idx]=btn.dataset.go.split(':').map(Number)
      render()
    }
    if(opll) $('.ie-copy').onclick=()=>change(()=>{
      draft[side]={...display,opllPreset:0}
    })
    for(const el of all('[data-fm]')) {
      const key=el.dataset.fm
      if(el.type==='range') el.oninput=()=>{
        el.nextElementSibling.value=el.value
        if(key==='alg') $('.ie-alg').innerHTML=algorithm({...v,alg:+el.value},opm)
      }
      el.onchange=()=>change(()=>{
        v[key]=el.type==='checkbox'?+el.checked:+el.value
        if(key==='ops')v.alg&=v.ops===4?3:1
      },key==='opllPreset'||key==='ops')
    }
    for (const el of all('[data-op]')) {
      const index=+el.dataset.op,key=el.dataset.key,op=v.op[index]
      el.onchange=()=>change(()=>{
        if(key==='enable') op.enable=el.checked
        else if(key==='ssgEnv' && opll) op.ssgEnv=(op.ssgEnv&7)|(el.checked?8:0)
        else if(el.type==='checkbox') op[key]=+el.checked
        else {op[key]=el.type==='number'?nVal(el):+el.value; el.value=op[key]}
        const view=isRom?readRom(v):v
        $('[data-env="'+index+'"]').innerHTML=envelope(view.op[index],opm,order(v).indexOf(index),opl)
      },false)
    }
    const tagInputs=all('[data-tag]')
    for(const el of tagInputs) el.oninput=()=>{
      const rules={note:/^[A-Ga-g][#b-]?[0-9]$/,vol:/^(?:[0-9]|1[0-5])$/,noteoff:/^(?:self|[1-9]\d{0,3})$/,link:/^ch[1-8]ins[1-9]\d*$/}
      invalid=false
      for(const t of tagInputs) {
        const bad=t.value.trim() && (!rules[t.dataset.tag].test(t.value.trim()) ||
          (t.dataset.tag==='noteoff' && +t.value>3600))
        t.classList.toggle('ie-bad',!!bad)
        if(bad)invalid=true
      }
      notice(invalid?'请检查演奏标签，例如 B2、15、self、ch5ins3。':'',invalid)
      if(!invalid) {
        if(!el.dataset.editing)record()
        el.dataset.editing='1'
        const base=v.name.replace(tagPattern(),'').trim()||slot
        v.name=base+tagInputs.filter(t=>t.value.trim()).map(t=>'-'+t.dataset.tag+':'+t.value.trim()).join('')
        $('.ie-name').value=v.name
      }
      refresh()
    }
    for(const el of tagInputs) el.onblur=()=>delete el.dataset.editing
  }

  function drawMacro(group,opm) {
    const [key,name,lo,hi]=group.list[idx], m=group.data[key], sequence=!m.type
    const absolute=pane===0 && key===1 && (standalone || m.val.some(n=>plain(n)!==n))
    const field=(label,id,x,a,b)=>`<label>${label}${number(x,a,b,`data-prop="${id}" aria-label="${label}"`)}</label>`
    const marker=(title,k)=>field(title,k,m[k]===255?-1:m[k],-1,m.val.length-1)
    $('.ie-page').innerHTML=`<div class="ie-macro">
      <div class="ie-nav">${group.list.map(([k,title],i)=>`<button data-idx="${i}" aria-pressed="${i===idx}"><span>${title}</span>
        <code>${group.data[k]?.val.length?['●','ADSR','LFO'][group.data[k].type]:'–'}</code></button>`).join('')}</div>
      <div class="ie-work">
        <div class="ie-row"><strong>${name}</strong><code>${lo} … ${hi}</code><div class="ie-flex"></div>
          <select aria-label="宏类型" class="ie-mode">${options(['序列','ADSR','LFO'],m.type)}</select>
          <button class="ie-clear">清空宏</button></div>
        <div class="ie-timing">
          ${sequence?field('步数','length',m.val.length,0,255):''}
          ${field('速度','speed',m.speed,1,255)}
          ${field('延迟','delay',m.delay,0,255)}
          ${sequence?marker('循环点','loop')+marker('释放点','rel'):''}
          ${pane===0&&key===4?flag('累加音高',m.mode,'data-prop="mode"'):''}
          ${pane<2&&sequence?flag('主动释放',m.activeRelease,'data-prop="activeRelease"'):''}
        </div>
        ${sequence?`
          <div class="ie-graph"><div class="ie-bars"></div><span class="ie-empty">点击或拖动绘制序列</span></div>
          <div class="ie-legend"><span class="ie-readout"></span><div class="ie-flex"></div>${absolute?'<span>@ 固定音高</span>':''}
            <span style="color:#ffb078">| 循环</span> <span style="color:#d89afa">/ 释放</span> −1 关闭 · 从 0 计数</div>
          <textarea class="ie-mml" aria-label="宏序列" rows="2" spellcheck="false" placeholder="用空格分隔数值，| 表示循环点，/ 表示释放点">${h(markerText(m))}</textarea>
          <div class="ie-row"><button data-shift="-1">← 左移</button><button data-shift="1">右移 →</button>
           <button class="ie-reverse">反转</button><button class="ie-duplicate">重复一次</button>
           <div class="ie-flex"></div><span class="ie-step-ms">每步 ${(1000*m.speed/tickRate).toFixed(2)} ms</span></div>`:
          `<div class="ie-params">${envParams(m,lo,hi).map(([k,label,a,b])=>`
             <label>${label}${k===12?`<select data-param="12">${options(['三角波','锯齿波','方波'],m.val[k])}</select>`:
             number(m.val[k]??0,a,b,`data-param="${k}" aria-label="${label}"`)}</label>`).join('')}</div>`}
        ${voice().type===13 && pane>=1 && voice().opllPreset!==0 ? '<p class="ie-hint">ROM 模式下，修改自定义音色寄存器的宏只在预设 00 生效。</p>':''}
      </div></div>`
    for (const btn of all('[data-idx]')) btn.onclick=()=>{
      if(invalid)return
      idx=+btn.dataset.idx;render()
    }
    $('.ie-clear').onclick=()=>change(()=>{
      Object.assign(m,{val:[],type:0,mode:0,speed:1,delay:0,loop:255,rel:255,activeRelease:false})
    })
    $('.ie-mode').onchange=e=>change(()=>{
      m.type=+e.target.value;m.val=defaults(m.type,lo,hi);m.loop=m.rel=255
    })
    for(const el of all('[data-param]'))el.onchange=()=>change(()=>{
      const k=+el.dataset.param
      m.val[k]=el.type==='number'?nVal(el):+el.value
      for(const [i,,min,max] of envParams(m,lo,hi)) if(max!==undefined) {
        const input=$('[data-param="'+i+'"]')
        input.min=min
        input.max=max
        input.value=m.val[i]=clamp(m.val[i]??0,min,max)
      }
    },false)
    for(const el of all('[data-prop]'))el.onchange=()=>change(()=>{
      const k=el.dataset.prop
      if(k==='length') {
        const length=nVal(el)
        while(m.val.length<length) m.val.push(m.val.at(-1)??0)
        m.val.length=length
        if(m.loop>=length)m.loop=255
        if(m.rel>=length)m.rel=255
      } else if(k==='loop'||k==='rel') m[k]=nVal(el)<0?255:nVal(el)
      else if(k==='activeRelease') m[k]=el.checked
      else if(k==='mode')m[k]=+el.checked
      else m[k]=nVal(el)
      if(el.type==='number')el.value=nVal(el)
      if(sequence)sync()
    },false)
    if(!sequence)return
    const graph=$('.ie-graph'), area=$('.ie-mml')
    const paint=()=>{
      $('.ie-bars').innerHTML=bars(m,lo,hi)
      $('.ie-empty').hidden=!!m.val.length
      $('.ie-readout').textContent=`${m.val.length} 步 · ${tickRate} Hz`
      area.value=markerText(m)
      $('[data-prop="length"]').value=m.val.length
    }
    paint()
    let editing=false
    area.oninput=()=>{
      try {
        const parsed=parseSequence(area.value,lo,hi,absolute)
        if(!editing)record()
        editing=true
        Object.assign(m,parsed)
        invalid=false
        notice('')
        $('.ie-bars').innerHTML=bars(parsed,lo,hi)
        $('.ie-empty').hidden=!!parsed.val.length
      } catch(error) {
        invalid=true;notice(error.message,true)
      }
      area.classList.toggle('ie-bad',invalid)
      refresh()
    }
    function sync(){
      editing=false
      for(const k of ['loop','rel']) {
        const input=$('[data-prop="'+k+'"]')
        input.max=m.val.length-1
        input.value=m[k]===255?-1:m[k]
      }
      $('.ie-step-ms').textContent='每步 '+(1000*m.speed/tickRate).toFixed(2)+' ms'
      paint()
    }
    area.onblur=()=>{if(!invalid)sync()}
    for(const btn of all('[data-shift]'))btn.onclick=()=>change(()=>{
      if(!m.val.length)return
      if(+btn.dataset.shift===1)m.val.unshift(m.val.pop())
      else m.val.push(m.val.shift())
    })
    $('.ie-reverse').onclick=()=>change(()=>m.val.reverse())
    $('.ie-duplicate').onclick=()=>change(()=>{m.val=[...m.val,...m.val].slice(0,255)})
    let last=null
    function point(e) {
      const r=graph.getBoundingClientRect(), length=m.val.length||16
      const i=clamp(Math.floor((e.clientX-r.left)/r.width*length),0,length-1)
      const value=clamp(Math.round(hi-(e.clientY-r.top)/r.height*(hi-lo)),lo,hi)
      return {i,value}
    }
    function draw(e) {
      const {i,value}=point(e)
      if(graph.hasPointerCapture(e.pointerId)) {
        if(!last || last.i===i) m.val[i]=value
        else {
          const d=Math.sign(i-last.i)
          for(let j=last.i+d;j!==i+d;j+=d) m.val[j]=Math.round(last.value+(value-last.value)*(j-last.i)/(i-last.i))
        }
        last={i,value}
        paint()
      }
      const n=m.val[i]
      $('.ie-readout').textContent=`步 ${i} · ${n??'–'}${voice().type===13 && pane===0 && key===3 ? ' '+(programs[n]||''):''} · 指针 ${value}`
    }
    graph.onpointerdown=e=>{
      if(e.button!==0||invalid)return
      record()
      graph.setPointerCapture(e.pointerId)
      if(!m.val.length)m.val=Array(16).fill(0)
      last=null
      draw(e)
    }
    graph.onpointermove=draw
    graph.onlostpointercapture=()=>{last=null;render()}
  }
  render()
  dialog.showModal()
  dialog.focus()
  return dialog
}
