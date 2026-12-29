import {fixedPitch} from './opll.js'
// Furnace FM inspector. Keep imported data in Furnace order (OP1, OP3, OP2, OP4).
const colors = ['#78ded0', '#91b5ff', '#d89afa', '#ffb078']
const programs = ['Custom', 'Violin', 'Guitar', 'Piano', 'Flute', 'Clarinet', 'Oboe', 'Trumpet',
  'Organ', 'Horn', 'Synth', 'Harpsichord', 'Vibraphone', 'Synth Bass', 'Acoustic Bass', 'Electric Guitar']
// YM2413 patch bank from FmVoice.cpp. Only used to inspect the ROM or copy it into slot zero.
const rom = [null, '71611e17d0780017','13411a0dd8f72313','13019900f2d42123','11610e078d647027',
  '32211e06e1760128','31221605e0710018','21611d0782811107','33212d13b0700007','61611b0664651017',
  '41610b1885f08107','33018311eaef1004','17c12407f8f82212','61500c05d2f54042','01015503e4900302','41418903f1e4c013']

// Each instrument owns its parameters. Preset 00 is shared only on the
// chip, at the samples where multiple custom notes are actually keyed on.
export function voiceEdits(view,slot,change) {
  if(change.customPriority){
    const {customPriority:channels,...voice}=change
    const edits=Object.keys(voice).length?voiceEdits(view,slot,voice):[]
    return [...edits,{op:'customPriority',channels}]
  }
  const names=[]
  for(const [side,voice] of Object.entries(change)){
    const original=view.voices[slot][side]
    if(!original||!voice.name||voice.name===original.name||
      JSON.stringify({...voice,name:original.name})!==JSON.stringify(original)||
      JSON.stringify(tags(voice.name))!==JSON.stringify(tags(original.name)))break
    names.push({op:'rename',slot,side,name:voice.name})
  }
  if(names.length&&names.length===Object.keys(change).length)return names
  const edit={op:'voice',slot,...change}
  const v=change.target
  if(v&&(v.opllPreset===0||v.macros?.[3]?.val?.includes(0)))edit.customPriority='channel'
  return [edit]
}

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
  return `<svg viewBox="0 0 208 92" aria-label="Filled nodes are carriers"><g fill="none" stroke="#87909e" stroke-width="1.5">${lines}</g>${boxes}</svg>`
}

// Furnace insTabFM.cpp drawFMEnv and guiConst.cpp default envelope colors.
// The triangle shows release separately from the key-down contour.
export function envelope(op, opm, i, opl=false, globalSus=false) {
  const max=opm?31:15, maxTl=opm?127:i&&!opl?15:63
  const peak=(op.tl&maxTl)/maxTl, sl=(op.sl&15)/15
  const level=peak+sl*(1-peak)
  const ar=op.ar&max, dr=op.dr&max
  const d2r=opm?op.d2r&31:(op.rr&15)*2
  const rr=!opm&&!opl&&globalSus?5:op.rr&15
  const attack=(1-ar/max)/2
  const decay=attack+sl*(1-dr/max)/2
  const end=decay+(1-sl)*(1-d2r/31)/2
  const hold=!d2r||(!opm&&(opl?op.sus:op.ssgEnv&8))
  const guide=ar&&(!sl||dr)
  const point=(x,y)=>`${x*100} ${y*100}`
  let line='M0 100'
  if(!ar)line+=`H${end*100}`
  else {
    line+='L'+point(attack,peak)
    if(!dr&&sl)line+='H100'
    else line+='L'+point(decay,level)+(hold?'H100':'L'+point(end,1))
  }
  return `<svg viewBox="0 0 100 100" preserveAspectRatio="none" role="img" aria-label="Operator ${i+1} envelope">
    <path d="M0 ${peak*100}L${point(1-rr/15,1)}H0Z" fill="#4d80cc" fill-opacity=".4"/>
    ${guide?`<path d="M100 ${level*100}H${decay*100}V100" fill="none" stroke="#4d80cc" stroke-opacity=".4"/>`:''}
    <path d="${line}" fill="none" stroke="white"/>
  </svg>`
}

// key, label, maximum, macro index in FuiVoice::opMacros, tooltip
function fields(v, i=0) {
  const opm=v.type===33||v.type===1
  return [['tl','TL',opm?127:i && v.type===13?15:63,6,'Total level (attenuation)'],['ar','AR',opm?31:15,1,'Attack rate'],
    ['dr','DR',opm?31:15,2,'Decay rate'],['sl','SL',15,5,'Sustain level'],['rr','RR',15,4,'Release rate'],
    ...(opm ? [['d2r','D2R',31,10,'Second decay rate'],['rs','RS',3,8,'Rate scaling']] : [['ksl','KSL',3,15,'Key scale level']]),
    ['mult','MUL',15,3,'Multiplier'],...(opm?[['dt','DT1',7,9,'Detune (center 3)'],
      v.type===1?['ssgEnv','SSG',15,11,'SSG-EG, 8–15 enabled']:['dt2','DT2',3,7,'Coarse detune']]:[]),
    ['am','AM',1,0,'Amplitude modulation'],...(!opm ? [['vib','VIB',1,17,'Vibrato'],['ksr','KSR',1,19,'Key scale rate'],
      ...(v.type===14?[['sus','SUS',1,16,'Hold sustain'],['ws','WS',7,18,'Waveform']]:[['ssgEnv','EGS',1,14,'Hold sustain']])] : [])]
}

function groups(v, opm) {
  if(!fmTypes.includes(v.type)) return standardMacros(v)
  const basic = [[0,'Volume',0,opm?127:v.type===14?63:15], [1,'Arpeggio',-120,120], [4,'Pitch',-2048,2047], [14,'Phase reset',0,1]]
  if (v.type===13) basic.splice(2,0,[3,'Preset Patch',0,15])
  else basic.splice(2,0,[12,'Pan',0,v.type===14?15:3])
  if (v.type===33) basic.splice(2,0,[2,'Noise frequency',0,32])
  const fm = v.type===14 ? [[8,'Algorithm',0,4],[9,'Feedback',0,7]]
    : v.type===1 ? [[8,'Algorithm',0,7],[9,'Feedback',0,7],[10,'PMS',0,7],[11,'AMS',0,3],[7,'LFO Rate',0,8],[15,'Operator mask',0,15]]
    : opm ? [[8,'Algorithm',0,7],[9,'Feedback',0,7],[10,'PMS',0,7],[11,'AMS',0,3],[5,'AM Depth',0,127],
    [6,'PM Depth',0,127],[7,'LFO Rate',0,255],[3,'LFO Waveform',0,3],[15,'Operator mask',0,15]]
    : [[8,'Sustain SUS',0,1],[9,'Feedback',0,7],[10,'DC',0,1],[11,'DM',0,1]]
  return [{label:'Performance macros', list:basic, data:v.macros}, {label:'FM Macros', list:fm, data:v.macros},
    ...order(v).map((idx,i)=>({label:`OP${i+1} Macros`, data:v.opMacros[idx],
      list:fields(v,i).map(([,name,max,index,desc])=>[index,name+' · '+desc,0,max])}))]
}

// Common Furnace macros. Chip-specific binary blocks stay in originalFuiBase64.
function standardMacros(v) {
  const t=v.type
  const maxima={1:[10,11,21,49],2:[47,60],8:[36,52],31:[5,7,37,48,65],32:[15],
    63:[19,24,26,32,55,58],64:[4],127:[23,28,29,30,39,43,50,59],255:[38,41,42,46,53,54,61,62,66,67],
    4095:[27],16383:[40]}
  const max=Number(Object.keys(maxima).find(n=>maxima[n].includes(t)))||15
  const main=[[0,'Volume',0,max],[1,'Arpeggio',-120,120]]
  const duty={0:3,2:3,3:4095,5:1,6:31,7:255,9:3,10:1,12:7,16:7,17:255,20:255,21:255,22:255,
    23:1023,24:63,27:7,29:31,30:127,31:1,34:3,35:2,36:1,37:63,40:32767,43:31,44:1,47:255,
    52:2,54:7,55:3,58:3,59:7,62:65535,63:4095,64:3,65:1,66:65535}
  if(t in duty) main.push([2,t===6||t===7?'Noise frequency':t===0?'Noise mode':'Duty cycle / Noise',[3,63,66].includes(t)?-duty[t]:0,duty[t]])
  const wave={3:15,6:7,7:7,8:15,9:3,10:15,11:255,20:7,24:3,30:7,58:15,63:15,65:7,66:31}
  if(t in wave || [2,4,5,12,15,16,17,18,22,25,29,31,48,60,61].includes(t)) main.push([3,'Waveform',0,wave[t]??255])
  main.push([4,'Pitch',-2048,2047],[14,'Phase reset',0,1])
  if([0,2,24,35,37,38,55,60,64].includes(t)) main.push([12,'Pan',0,3])
  else if([4,28,40,41,50,59].includes(t)) {
    const right={4:16,28:7,40:16,41:7,50:3,59:63}[t]
    main.push([12,'Pan',t===59?-64:-right,right])
  } else if([5,9,16,22,23,25,27,29,30,31,39,42,44,45,53,54,56,57,58,61,62,66,67].includes(t)) {
    const wide=[27,29,30,39,53,54,58,61,62,66].includes(t)?max:t===67?127:15
    main.push([12,'Left',t===30?-127:0,wide],[13,'Right',0,wide])
  }
  const extra=[]
  if(t===6||t===7)extra.push([6,'Envelope mode',0,15],[7,'Auto envelope numerator',0,15],[8,'Auto envelope denominator',0,15],
    [15,'Forced period',0,t===6?4095:65535],[16,'Envelope period',0,65535])
  if(t===6)extra.push([17,'Timer effect',0,2],[18,'Timer offset',-2048,2047],[19,'Timer numerator',0,15],[10,'Timer denominator',0,15],[11,'PWM Boundary',0,15])
  if(t===7)extra.push([5,'Duty cycle',0,8],[9,'Noise AND',0,255],[10,'Noise OR',0,255])
  if(t===15)extra.push([5,'Modulation depth',0,63],[6,'Modulation speed',0,4095],[7,'Modulation position',0,127])
  if(t===17)extra.push([5,'Wavetable position',0,252])
  // Loaded instrument extensions remain editable without guessing a chip's inactive macros.
  v.macros.forEach((m,k)=>{
    if(m.val.length && ![...main,...extra].some(([id])=>id===k))
      extra.push([k,'Extra '+k,-32768,32767])
  })
  const tabs=[{label:'Performance macros', data:v.macros, list:main}]
  if(extra.length)tabs.push({label:'Extra macros',data:v.macros,list:extra})
  return tabs
}

function tagPattern() { return /(?:-|\s)(noteoff|note|vol|link)[:_](.*?)(?=\s|-(?:noteoff|note|vol|link)[:_]|$)/g }
function tags(name) {
  return Object.fromEntries([...name.matchAll(tagPattern())].map(m=>[m[1],m[2]]))
}

// Slot IDs are lookup keys. Keep the performance directives in the serialized
// name for Furnace round trips, separate from the editable display text.
const aliases=new Map(Object.entries({
  trum:'Trumpet',bd:'Bass Drum',sd:'Snare Drum',hh:'Hi-Hat',vib:'Vibraphone',
  eguitar:'Electric Guitar',ebass:'Electric Bass','syn bass':'Synth Bass',
  'pad sq':'Square Pad','light pad sq':'Light Square Pad','pad sine':'Sine Pad',
  'pad sq detune':'Detuned Square Pad','pad sq vib':'Square Pad · Vibrato',
  'eguitar-preset2':'Electric Guitar · Preset 2'
}))
export function instrumentName(name=''){
  const base=name.replace(tagPattern(),'').replace(/^(?:ch\d+ins\d+|fm\s*\d+)(?:[-_ ·]+|$)/i,'').trim()
  const [,stem,variant,detail]=base.match(/^(.*?)(\d*)(-HF|-fast-rel)?$/i)
  const key=stem.trim().toLowerCase()
  let label=aliases.get(key)
  if(!label&&/^(?:pad|celesta|trumpet|vibraphone|acid bass|synth bass|slap bass|slap bass shot|guitar|clean guitar|(?:clean|light|dark) vibraphone)$/.test(key))
    label=key.replace(/\b[a-z]/g,c=>c.toUpperCase())
  if(!label)return base
  return label+(variant?' '+variant:'')+(detail?detail.toLowerCase()==='-hf'?' · HF':' · Fast Release':'')
}
export function songInstruments(view,slot){
  const id=view.voices[slot]?.instrumentId
  if(!id||!view.instrumentBank?.[id])return null
  const rows=Object.entries(view.instrumentBank).map(([key,item])=>{
    const channels=[...new Set(item.slots.map(s=>'FM'+s.match(/^ch(\d+)/)[1]))]
    const usage=channels.length?channels.join(', '):'Unused'
    const number=key.padStart(2,'0')
    const name=instrumentName(item.name)||'Instrument'
    return {id:key,name,number,usage,label:number+' · '+name}
  })
  return {id,rows,current:rows.find(row=>row.id===id),shared:view.instrumentBank[id].slots.length>1}
}
export function namedVoice(voice,label=instrumentName(voice.name)){
  const suffix=voice.name.match(tagPattern())?.join('')||''
  return {...voice,name:(label.trim()||'Untitled')+suffix}
}
export function importedVoice(voice,filename){
  // A FUI's embedded name may be empty or just the underlying ROM preset.
  // Only its embedded directives should affect playback.
  const stem=filename.split(/[\\/]/).pop().replace(/\.fui$/i,'').replace(tagPattern(),'').trim()
  if(!stem)return voice
  return namedVoice(voice,stem)
}
export function instrumentFilename(voice){
  const name=(instrumentName(voice.name)||'Instrument').replace(/[\\/:*?"<>|]/g,'_')
  const custom=voice.type===13&&(voice.opllPreset===0||voice.macros?.[3]?.val.includes(0))
  return (custom&&!/^Custom\b/.test(name)?'Custom - ':'')+name+'.fui'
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
  for (const token of s.replace(/([|/])/g,' $1 ').split(/[\s,\uFF0C]+/).filter(Boolean)) {
    if(token==='|') { if(loop!==255) throw Error('Only one loop point is allowed'); loop=val.length }
    else if(token==='/') { if(rel!==255) throw Error('Only one release point is allowed'); rel=val.length }
    else if(absolute && /^@[+-]?\d+$/.test(token) && +token.slice(1)>=lo && +token.slice(1)<=hi) val.push(Number(token.slice(1))^0x40000000)
    else if(/^[+-]?\d+$/.test(token) && +token>=lo && +token<=hi) val.push(+token)
    else throw Error(`Enter integers from ${lo} to ${hi} and use | and / to mark loop and release`)
  }
  if(val.length>255) throw Error('Sequence limit 255 steps')
  if((loop!==255 && loop>=val.length)||(rel!==255 && rel>=val.length)) throw Error('Markers must precede a value')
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
  const config=[[0,'Minimum',lo,hi],[1,'Maximum',lo,hi]]
  if(m.type===1) config.push([2,'Attack rate',0,range],[3,'Hold',0,255],[4,'Decay rate',0,range],
     [5,'Sustain level',Math.min(a,b),Math.max(a,b)],[6,'Sustain time',0,255],[7,'Sustain decay',0,range],[8,'Release rate',0,range])
  else config.push([11,'Rate',0,m.val[12]===2?32768:range>>1],[13,'Phase',0,1023],[12,'Waveform'])
  return config
}

export function libraryMatches(entries,type,search=''){
  const chip=({13:'YM2413',33:'YM2151'})[type]
  const query=search.toLowerCase().trim().replace(/\s*(?:→|->)\s*/g,'-')
  if(/^\d+(-\d+)+$/.test(query))
    return entries.filter(e=>e.chip===chip&&('-'+e.wave?.join('-')+'-').includes('-'+query+'-'))
  return entries.filter(entry=>entry.chip===chip&&[
    entry.name,...entry.aliases,...entry.sources.flatMap(s=>[s.original,s.path]),
    entry.wave?.join('-')||''
  ].some(s=>s.toLowerCase().includes(query)))
}

// Physical key positions from Furnace's DEFAULT_NOTE_KEYS (gui.h).
const pianoCodes = [
  'KeyZ','KeyS','KeyX','KeyD','KeyC','KeyV','KeyG','KeyB','KeyH','KeyN','KeyJ','KeyM',
  'KeyQ','Digit2','KeyW','Digit3','KeyE','KeyR','Digit5','KeyT','Digit6','KeyY','Digit7','KeyU',
  'KeyI','Digit9','KeyO','Digit0','KeyP','BracketLeft',null,'BracketRight'
]
export function pianoOffset(e){
  const el=e.target
  if(e.ctrlKey||e.metaKey||e.altKey||e.isComposing||el.isContentEditable||
     el.matches('textarea,input:not([type=range],[type=checkbox],[type=number])')||
     (el.type==='number'&&e.code.startsWith('Digit')))return -1
  return pianoCodes.indexOf(e.code)
}

export function selectPreset(v,preset){
  v.opllPreset=preset
  // Explicit ROM selection replaces the preset sequence. Undo restores both.
  const wave=v.macros[3]
  Object.assign(wave,{val:[],type:0,mode:0,speed:1,delay:0,loop:255,rel:255,activeRelease:false})
}

// Keep exactly one write in flight. Undo during a write must compare with
// the acknowledged snapshot, even if it restores the value at editor open.
export function instrumentWriter(original,apply,onError){
  let saved=original,latest=original,running,timer,failed=false
  const diff=next=>{
    const patch=Object.fromEntries(['source','target','customPriority'].filter(k=>
      JSON.stringify(next[k])!==JSON.stringify(saved[k])).map(k=>[k,next[k]]))
    if(next.primeSilentTick!==saved.primeSilentTick)
      Object.assign(patch,{target:next.target,primeSilentTick:next.primeSilentTick})
    return patch
  }
  async function drain(){
    while(!timer){
      const next=latest,patch=diff(next)
      if(!Object.keys(patch).length)return true
      try{await apply(patch)}
      catch(error){
        if(next!==latest)continue
        failed=true
        onError(error)
        return false
      }
      saved=next
    }
    return true
  }
  function flush(){
    clearTimeout(timer)
    timer=null
    failed=false
    return running??=drain().finally(()=>{running=null})
  }
  return {
    push(next,delay=0){
      latest=structuredClone(next)
      clearTimeout(timer)
      if(delay)timer=setTimeout(flush,delay)
      else return flush()
    },
    flush,
    get pending(){return !!running||!!Object.keys(diff(latest)).length},
    get failed(){return failed},
    cancel(){clearTimeout(timer)}
  }
}

export function movePriority(order,channel,index){
  const next=order.filter(n=>n!==channel)
  next.splice(index,0,channel)
  return next
}

export function openInstrument({slot,source,target,onApply,onPreview,onAudition,onDecode,onEncode,onLibrary,tickRate=60,standalone=false,initialSide,readOnly=false,onSide,customPriority,primeSilentTick=false,
  choices,onSelect,isSolo,onSolo,onClose,channel,settings={},getFixedMidi,getBank,onAssign,channelSettings}) {
  const dock=document.querySelector(standalone?'#creation':'.workspace')
  const old=dock.querySelector('.ie-dialog[open]')
  if(old&&!old.dismiss())return
  const original={source,target,primeSilentTick}
  if(customPriority)original.customPriority=customPriority
  let draft=structuredClone(original)
  let side=source&&initialSide==='source'?'source':target?'target':'source', pane=settings.pane??-1, idx=settings.idx??0, busy=false, octave=settings.octave??4, invalid=false
  const undo=[], redo=[]
  let bank
  const dialog=document.createElement('dialog')
  dialog.className='ie-dialog'
  dialog.setAttribute('aria-label','Furnace Instrument Editor')
  dock.append(dialog)
  dialog.dataset.slot=slot
  dialog.dataset.channel=channel??''
  dialog.settings=()=>({pane,idx,octave})
  dialog.isDirty=()=>busy||invalid||!!gesture||(writer?writer.pending:dirty('target')||dirty('source'))
  const $=selector=>dialog.querySelector(selector)
  const all=selector=>[...dialog.querySelectorAll(selector)]
  const voice=()=>draft[side]
  const dirty=key=>JSON.stringify(draft[key])!==JSON.stringify(original[key])
  const notice=(message,error=false)=>{
    const el=$('.ie-notice')
    el.textContent=message
    el.classList.toggle('ie-err',error)
  }
  let gesture=null,closing=false
  const writer=onApply&&!readOnly?instrumentWriter(original,onApply,error=>{
    onPreview?.(null)
    notice(error.message||String(error),true)
    $('.ie-flag').textContent='Unsaved'
  }):null
  function edited(delay=0){
    if(invalid||!writer)return
    if(writer.failed)notice('')
    $('.ie-flag').textContent=''
    writer.push(draft,delay)
  }
  function preview(){
    if(!writer||invalid)return
    if(side==='target')onPreview?.(draft.target)
    if(activeKey!=null)releaseKey?.update?.(voice())
  }
  const record=()=>{
    undo.push(structuredClone(draft))
    if(undo.length>40) undo.shift()
    redo.length=0
  }
  const change=(fn,redraw=true)=>{
    record()
    fn()
    preview()
    edited()
    if(redraw) render()
    else refresh()
  }
  function refresh() {
    $('[data-do=undo]').disabled=!undo.length
    $('[data-do=redo]').disabled=!redo.length
    if(!writer&&!readOnly)$('[data-do=apply]').disabled=invalid
    $('.ie-flag').textContent=writer?.failed?'Unsaved':''
  }
  function history(from,to) {
    if(!from.length || busy) return
    to.push(draft)
    draft=from.pop()
    render()
    preview()
    edited()
  }
  async function run(task,label='') {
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
  async function finish(){
    if(busy||closing)return false
    if(invalid||writer?.failed||(!writer&&dialog.isDirty())){
      if(!confirm('Discard unsaved instrument edits?'))return false
      if(writer&&!writer.failed&&!await writer.flush())return false
    }else if(writer){
      closing=true
      dialog.inert=true
      const ok=await writer.push(draft)
      dialog.inert=false
      closing=false
      if(!ok)return false
    }
    dialog.close()
    return true
  }
  function close(){
    if(dialog.isDirty()){finish();return false}
    dialog.close()
    return true
  }
  dialog.dismiss=close
  dialog.finish=finish
  dialog.selectChip=key=>{
    if(!draft[key]||invalid||busy||side===key)return
    keyUp(true)
    side=key;pane=-1;render()
  }
  dialog.oncancel=e=>{e.preventDefault(); close()}
  const listeners=new AbortController()
  const capture={capture:true,signal:listeners.signal}
  let activeKey,releaseKey,activeOffset
  function keyUp(cancel=false){
    activeKey=null
    for(const el of all('.ie-playing'))el.classList.remove('ie-playing')
    releaseKey?.(cancel)
    if(cancel)releaseKey=null
  }
  function keyDown(id,offset){
    if(busy||invalid||!onAudition||!dialog.open)return
    keyUp(true)
    const midi=12*(octave+1)+offset
    if(midi>127)return
    activeKey=id
    activeOffset=offset
    $('.ie-piano [data-note="'+offset%12+'"]')?.classList.add('ie-playing')
    // A slider can still be held by the mouse when a letter key is pressed.
    let v=voice()
    const field=document.activeElement
    if(dialog.contains(field)&&field.matches('input[type=range],input[type=number]')){
      const {op,key,fm}=field.dataset
      if(op!==undefined||fm){
        v=structuredClone(v)
        if(fm)v[fm]=nVal(field)
        else v.op[op][key]=nVal(field)
      }
    }
    releaseKey=onAudition(v,midi,tickRate)
  }
  function keyboard(e){
    if(e.type==='keyup'){
      if(e.code===activeKey)keyUp()
      return
    }
    if(!dialog.open||!dialog.getClientRects().length||document.querySelector('dialog[open]:not(.ie-dialog)'))return
    const offset=pianoOffset(e)
    if(offset<0||!onAudition)return
    e.preventDefault()
    e.stopPropagation()
    if(!e.repeat)keyDown(e.code,offset)
  }
  document.addEventListener('keydown',keyboard,capture)
  document.addEventListener('keyup',keyboard,capture)
  window.addEventListener('blur',()=>keyUp(true),{signal:listeners.signal})
  document.addEventListener('visibilitychange',()=>{if(document.hidden)keyUp(true)},capture)
  dialog.onclose=()=>{writer?.cancel();listeners.abort();keyUp(true);dialog.remove();onClose?.()}
  dialog.onkeydown=e=>{
    if(!standalone&&!e.ctrlKey&&!e.metaKey&&!/INPUT|TEXTAREA|SELECT/.test(e.target.tagName)
        &&['a','b',' '].includes(e.key.toLowerCase()))return
    e.stopPropagation()
    if(e.key==='Escape'){e.preventDefault();close();return}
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
        <strong>Instrument Editor</strong>${standalone?`<code>${h(slot)}</code>`:''}<span class="ie-flag"></span>
        <div class="ie-flex"></div>
        <button data-do="undo" title="Undo Ctrl+Z">↶</button>
        <button data-do="redo" title="Redo Ctrl+Y">↷</button>
        ${onLibrary&&[13,33].includes(v.type)&&!readOnly?'<button data-do="library" aria-expanded="false">Library</button>':''}
        <button data-do="reset">Reset</button>
        <button class="ie-x" data-do="close" aria-label="Close instrument editor">×</button>
      </div>
      <div class="ie-headrow">
        <div class="ie-chip">
          ${source?`<button data-side="source" aria-pressed="${side==='source'}">${standalone?'':'A · '}${chip(draft.source)}</button>`:''}
          ${target?`<button data-side="target" aria-pressed="${side==='target'}">${standalone?'':'B · '}${chip(draft.target)}</button>`:''}
        </div>
        ${choices?`<div class="ie-picker">
          <select aria-label="FM${channel+1} instrument" title="Instruments used on FM${channel+1}"></select>
          <input class="ie-name" hidden value="${h(instrumentName(v.name))}" aria-label="Instrument name" maxlength="240">
          <button data-do="rename" ${readOnly?'disabled':''}>Rename</button>
          <button data-do="solo" aria-label="Solo instrument" title="Solo this instrument on FM${channel+1}" aria-pressed="${isSolo()}">Solo</button>
        </div>`:`<input class="ie-name" value="${h(instrumentName(v.name))}" aria-label="Instrument name" maxlength="240" placeholder="Instrument name">`}
        <input type="file" hidden accept=".fui">
        <button data-do="open">Import .fui</button><button data-do="save">Export .fui</button>
      </div>
      <div class="ie-library" hidden></div>
      <div class="ie-tabs">
        ${fm?`<button data-pane="-1" aria-pressed="${pane===-1}">FM Parameters</button>`:''}
        ${list.map(({label,data,list:items},i)=>{
          const active=items.filter(([k])=>data[k]?.val.length).length
          return `<button data-pane="${i}" aria-pressed="${pane===i}">${label}${active?`<b>${active}</b>`:''}</button>`
        }).join('')}
      </div>
      <div class="ie-page"></div>
      <div class="ie-bottom">
        <div class="ie-play"></div><span class="ie-notice" role="status"></span>
        ${!onApply&&!readOnly?'<button class="ie-primary" data-do="apply">Save .fui and close</button>':''}
      </div>`
    for(const button of all('[data-side]')) button.onclick=()=>{
      if(invalid) return
      dialog.selectChip(button.dataset.side)
      onSide?.(side)
    }
    for(const button of all('[data-pane]')) button.onclick=()=>{
      if(invalid) return
      pane=+button.dataset.pane;idx=0;render()
    }
    const title=$('.ie-name')
    const picker=$('.ie-picker select')
    if(picker){
      const rows=choices(side)
      const pool=side==='target'&&getBank?.()
      if(pool){
        picker.classList.add('ie-slot')
        picker.setAttribute('aria-label','Channel slot')
        const section=document.createElement('div')
        section.className='ie-song-bank'
        section.innerHTML='<span>Song bank</span><select aria-label="Song instrument" title="Assign an instrument from this song"></select><button data-do="copy" title="Create an independent instrument for this slot">Make unique</button>'
        $('.ie-picker').after(section)
        const list=section.querySelector('select')
        for(const item of pool.rows)list.add(new Option(item.label,item.id))
        list.value=pool.id
        list.onchange=()=>{
          const id=list.value
          list.value=pool.id
          if(!busy&&!invalid&&id!==pool.id)onAssign(id)
        }
        section.querySelector('button').onclick=()=>{if(!busy&&!invalid)onAssign('copy')}
        if(pool.shared){
          list.title='Shared instrument · edits apply to '+pool.current.usage
          section.querySelector('span').textContent='Shared'
          section.classList.add('shared')
        }
        if(channelSettings){
          const panel=document.createElement('div')
          panel.className='priorityPanel'
          section.after(panel)
          channelSettings(panel)
        }
      }
      for(const row of rows){
        const name=row.slot===slot?instrumentName(v.name)||row.label:row.label
        const duplicate=rows.filter(other=>other.label===row.label).length>1
        const display=pool?'Slot '+String(rows.indexOf(row)+1).padStart(2,'0')+' · '+name:name+(duplicate?' · '+(rows.indexOf(row)+1):'')
        picker.add(new Option(display,row.slot,row.slot===slot,row.slot===slot))
      }
      picker.value=slot
      picker.onchange=async()=>{
        const next=picker.value
        picker.value=slot
        if(invalid||busy||next===slot)return
        await onSelect(next,dialog.settings())
      }
      const rename=$('[data-do=rename]')
      const finishName=save=>{
        if(title.hidden)return
        const name=title.value.replace(tagPattern(),'').trim()
        title.hidden=true;picker.hidden=false;rename.textContent='Rename'
        if(save&&name&&name!==instrumentName(v.name)){
          record()
          v.name=namedVoice(v,name).name
          edited()
          refresh()
          const label=instrumentName(v.name)
          picker.selectedOptions[0].textContent=(pool?'Slot '+String(picker.selectedIndex+1).padStart(2,'0')+' · ':'')+label
          if(pool)$('.ie-song-bank select').selectedOptions[0].textContent=pool.current.number+' · '+label
        }
      }
      title.onkeydown=e=>{
        if(e.isComposing||!['Escape','Enter'].includes(e.key))return
        e.stopPropagation();e.preventDefault();finishName(e.key==='Enter')
      }
      title.onblur=e=>{if(e.relatedTarget!==rename)finishName(true)}
      rename.onclick=()=>{
        if(!title.hidden)return finishName(true)
        if(invalid||busy)return
        title.value=instrumentName(v.name)
        picker.hidden=true;title.hidden=false;rename.textContent='Save'
        title.focus();title.select()
      }
      const solo=$('[data-do=solo]')
      solo.onclick=()=>{onSolo();solo.setAttribute('aria-pressed',isSolo())}
    }
    let typing=false
    if(!picker)title.oninput=()=>{
      if(!typing)record()
      typing=true
      v.name=namedVoice(v,title.value.replace(tagPattern(),'')).name
      edited(400)
      refresh()
    }
    if(!picker)title.onblur=()=>{typing=false;title.value=instrumentName(v.name)}
    const file=$('input[type=file]')
    function loadVoice(decoded,filename,entry){
      const imported=importedVoice(decoded,filename)
      if(!standalone && imported.type!==v.type) throw Error('Instrument type mismatch. Switch to the matching chip before importing.')
      if(!standalone && imported.type===13 && !programs[imported.opllPreset]) throw Error('Conversion supports only YM2413 melodic mode.')
      if(!standalone) delete imported.originalFuiBase64
      change(()=>{
        draft[side]=imported
        if(!standalone&&side==='target'&&typeof entry?.primeSilentTick==='boolean')
          draft.primeSilentTick=entry.primeSilentTick
        pane=-1;idx=0
      })
    }
    file.onchange=()=>{
      const f=file.files[0]
      if(!f) return
      file.value=''
      run(async()=>loadVoice(await onDecode(f),f.name))
    }
    const actions={
      library:async()=>{
        const box=$('.ie-library'), button=$('[data-do=library]')
        if(!box.hidden){box.hidden=true;button.setAttribute('aria-expanded','false');return}
        await run(async()=>{bank??=await onLibrary()})
        if(!bank||invalid||!box.isConnected)return
        box.innerHTML='<input type="search" aria-label="Search instruments" placeholder="Name, alias or patch sequence"><select aria-label="Library instruments"></select><button>Load</button>'
        const input=box.querySelector('input'), list=box.querySelector('select'), load=box.querySelector('button')
        input.oninput=()=>{
          const rows=libraryMatches(bank,v.type,input.value)
          const options=rows.map(item=>{
            const patches=item.wave?.length?' · '+item.wave.join(' → '):''
            const option=new Option(item.name+patches,item.file)
            option.title=[item.name,...item.aliases].join(' / ')
            if(item.volume)option.title+='\nVolume '+item.volume.join(' ')+'\nArpeggio '+item.arpeggio.join(' ')+
              '\n'+item.sources.map(s=>s.path).join('\n')
            return option
          })
          list.replaceChildren(...(options.length?options:[new Option('No matches','')]))
          list.disabled=load.disabled=!options.length
          input.placeholder=libraryMatches(bank,v.type).length+' instruments · Search name or patch sequence'
        }
        input.oninput()
        load.onclick=()=>run(async()=>{
          const filename=list.value
          loadVoice(await onLibrary(filename),filename,bank.find(item=>item.file===filename))
        })
        box.hidden=false
        button.setAttribute('aria-expanded','true')
        input.focus()
      },
      undo:()=>history(undo,redo), redo:()=>history(redo,undo),
      reset:()=>change(()=>{draft[side]=structuredClone(original[side]);pane=-1;idx=0}),
      close, open:()=>file.click(),
      save:()=>run(()=>{
        const patch=namedVoice(v)
        if(getBank&&side==='target')patch.name=patch.name.replace(/(?:-|\s)link[:_]ch[1-8]ins\d+/g,'')
        return onEncode(patch)
      },'Exporting .fui…'),
      apply:()=>run(async()=>{
        await onEncode(voice())
        dialog.close()
      })
    }
    for(const el of all('[data-do]'))if(actions[el.dataset.do])el.onclick=actions[el.dataset.do]
    if(pane===-1) drawFm(v,opm,list)
    else drawMacro(list[pane],opm)
    drawKeyboard()
    refresh()
    if(readOnly){
      for(const el of all('.ie-page input,.ie-page select,.ie-page textarea,.ie-name,[data-do=open],[data-do=reset],.ie-copy,.ie-clear,.ie-reverse,.ie-duplicate,[data-shift]'))el.disabled=true
      $('.ie-flag').textContent='Read-only'
    }
  }

  function drawKeyboard() {
    if(!onAudition) return
    // Rebuilding controls after a preset switch must not silence a held
    // computer key. Pointer capture belongs to the old piano element.
    if(typeof activeKey!=='string'||activeKey==='click'||!releaseKey?.update)keyUp(true)
    const names=['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B']
    const el=$('.ie-play')
    el.innerHTML=`
      <button data-down aria-label="Octave down"${locked(octave===0)}>−</button>
      <code>OCT ${octave}</code>
      <button data-up aria-label="Octave up"${locked(octave===8)}>+</button>
      <div class="ie-piano">${names.map((n,i)=>`<button aria-label="Audition ${n+octave}" aria-keyshortcuts="${pianoCodes[i].slice(-1)}" class="${n.length===2?'ie-black':''}" data-note="${i}">${pianoCodes[i].slice(-1)}</button>`).join('')}</div>
      <button class="ie-audition" data-note="9">▶ Audition A${octave}</button>`
    if(activeKey!=null)$('.ie-piano [data-note="'+activeOffset%12+'"]')?.classList.add('ie-playing')
    $('[data-up]').onclick=()=>{keyUp(true);octave++;drawKeyboard()}
    $('[data-down]').onclick=()=>{keyUp(true);octave--;drawKeyboard()}
    for(const button of all('[data-note]')){
      const offset=Number(button.dataset.note)
      const piano=button.parentElement.classList.contains('ie-piano')
      button.onpointerdown=e=>{
        if(e.button!==0)return
        e.preventDefault()
        button.focus({preventScroll:true})
        button.setPointerCapture(e.pointerId)
        keyDown(e.pointerId,offset)
        if(!piano)oneShot()
      }
      if(piano)button.onpointerup=button.onpointercancel=button.onlostpointercapture=e=>{
        if(activeKey===e.pointerId)keyUp(e.type==='pointercancel')
      }
      function oneShot(){
        const release=releaseKey
        setTimeout(()=>{if(releaseKey===release)keyUp()},650)
      }
      // Assistive technology and keyboard-generated clicks have no pointerdown.
      button.onclick=e=>{if(!e.detail){keyDown('click',offset);oneShot()}}
    }
  }

  function bindContinuous(el,update,redraw=false){
    el.oninput=()=>{
      if(readOnly||el.value===''||!el.validity.valid)return
      if(gesture!==el){record();gesture=el}
      update(nVal(el))
      preview()
    }
    el.onchange=()=>{
      if(readOnly)return
      if(gesture!==el)record()
      gesture=null
      el.value=nVal(el)
      update(+el.value)
      preview()
      edited()
      if(redraw)render()
      else refresh()
    }
    el.onblur=()=>{if(gesture===el)el.onchange()}
  }

  function drawFm(v,opm,list) {
    const opll=v.type===13, opl=v.type===14, isRom=opll && !!rom[v.opllPreset]
    const display=isRom?readRom(v):v
    // Furnace insTabFM.cpp, fmDetails + Alternate (fmLayout=4).
    const slider=(key,name,max,lock=false)=>`<label class="fm-global">${name}<input type="range" data-fm="${key}" min="0" max="${max}" value="${display[key]}"${locked(lock)}><output>${display[key]}</output></label>`
    const block=`<label>Block<select data-fm="block">${options(['Auto',1,2,3,4,5,6,7,8],v.block)}</select></label>`
    const patch=v.macros[3], tagsNow=tags(v.name)
    const entry=(field,title,placeholder)=>`<label>${title}<input type="text" aria-label="${title}" data-tag="${field}" placeholder="${placeholder}" value="${h(tagsNow[field])}"></label>`
    const attr=(index,key,name)=>`data-op="${index}" data-key="${key}" aria-label="OP${order(v).indexOf(index)+1} ${name}"`
    const ops=order(v).map((index,i)=>{
      const op=display.op[index], params=fields(v,i)
      const controls=(keys,vertical)=>keys.map(key=>{
        const field=params.find(x=>x[0]===key)
        if(!field)return ''
        const [,name,max,,desc]=field, disabled=isRom&&!(key==='tl'&&i===1)
        const data=attr(index,key,name)
        if(max===1)return flag(name,key==='ssgEnv'?op.ssgEnv&8:op[key],data,disabled)
        return `<div class="fm-param ${vertical?'vert':'hor'}" title="${desc} · 0–${max}">
          <span>${name}</span><input type="range" min="0" max="${max}" value="${op[key]}" ${data}${locked(disabled)}>
          ${number(op[key],0,max,attr(index,key,name+' value'),disabled)}</div>`
      }).join('')
      const carrier=opm?!algEdges[v.alg&7].some(([from])=>from===i):i===1||opl&&(v.alg&1)
      const half=opll&&(i===0?display.ams:display.fms)
      const wave=Array.from({length:81},(_,x)=>{
        const y=Math.sin(x*Math.PI/40)
        return x+','+(18-15*(half?Math.max(0,y):y))
      }).join(' ')
      return `<section class="fm-unit ${carrier?'carrier':'modulator'}">
        <div class="fm-opname">${opm?flag('OP'+(i+1),op.enable,attr(index,'enable','Enable')):'OP'+(i+1)}
          <span>${carrier?'Carrier':'Modulator'}</span>
          <label>KVS<select ${attr(index,'kvs','KVS')}>${options(['Off','On','Auto'],op.kvs)}</select></label>
        </div>
        <div class="fm-group">
          <div class="fm-rates">${controls(['ar','dr','sl','d2r','rr'],true)}</div>
          <div class="fm-other">${!opm?`<svg class="fm-wave" viewBox="0 0 80 36" preserveAspectRatio="none"><path d="M0 18H80" stroke="#485564"/><polyline points="${wave}" fill="none" stroke="currentColor" stroke-width="1.5"/></svg>`:''}
            ${controls(opm?['mult','dt','dt2','rs','ssgEnv']:['mult','ksl','ws'],false)}
            ${!opm?`<div class="fm-flags">${controls(['am','ksr','vib','ssgEnv','sus'],false)}</div>`:''}
          </div>
          <div class="fm-env"><small>Envelope</small><div data-env="${index}">${envelope(op,opm,i,opl,v.alg)}</div></div>
          <div class="fm-total">${controls(['tl'],true)}${opm?controls(['am'],false):''}</div>
        </div></section>`
    }).join('')
    const page=$('.ie-page')
    page.innerHTML=`<div class="fm-details">
      <div>${slider('fb','FB',7,isRom)}${opm?slider('fms','FMS',7):block}
        ${isRom?`<label class="fm-global">VOL<input type="range" min="0" max="15" value="${v.op[1].tl}" ${attr(1,'tl','Volume')}><output>${v.op[1].tl}</output></label>`:''}</div>
      <div>${opll?flag('SUS',v.alg,'data-fm="alg"')+`<div class="fm-checks">${flag('DC',display.fms,'data-fm="fms"',isRom)}${flag('DM',display.ams,'data-fm="ams"',isRom)}</div>`:
        slider('alg','ALG',opm?7:v.ops===4?3:1)+(opm?slider('ams','AMS',3):`<select data-fm="ops"><option value="2">2 OP</option><option value="4" ${v.ops===4?'selected':''}>4 OP</option></select>`)}</div>
      <div><div class="ie-alg">${algorithm(v,opm)}</div>${opll?`<select aria-label="YM2413 Preset" data-fm="opllPreset">${options(programs.map((s,i)=>pad(i)+'  '+s),v.opllPreset)}</select>`:''}</div>
      </div>
      <div class="fm-operators">${ops}</div>
      ${opll?`<div class="fm-patch"><span>${isRom?'ROM · '+pad(v.opllPreset)+'  '+programs[v.opllPreset]:'00 · Custom patch'}</span>
        ${!isRom&&draft.customPriority&&!channelSettings?`<label class="fm-priority" title="Shared preset 00 priority by channel. 1 wins during overlaps.&#10;${draft.customPriority.map(n=>'FM'+n).join(' → ')}">FM${channel+1} Priority
          <select aria-label="FM${channel+1} Custom priority" data-priority>${options(draft.customPriority.map((_,i)=>String(i+1)),draft.customPriority.indexOf(channel+1))}</select></label>`:
          isRom?`<button class="ie-copy"${locked(!isRom)}>Copy to 00</button>`:''}</div>
        <div class="ie-tags">${entry('note','NOTE','Original') }${entry('vol','VOL','0–15')}${entry('noteoff','OFF','self')}${entry('link','LINK','ch5ins3')}</div>`:''}
      <div class="ie-used">${list.map(({list:items,data,label},i)=>items.map(([k,name,lo,hi],j)=>{
        const m=data[k]
        if(!m?.val.length)return ''
        return `<button data-go="${i}:${j}"><span>${i>1?label.split(' ')[0]+' ':''}${name.split(' · ')[0]}</span>
         ${m.type?`<code>${m.type===1?'ADSR':'LFO'}</code>`:bars(m,lo,hi,true)}
         <code>${m.type?'':m===patch?m.val.slice(0,8).join(' → '):m.val.length+' steps'}</code></button>`
      }).join('')).join('')}</div>`
    for (const btn of all('[data-go]')) btn.onclick=()=>{
      if(invalid) return
      ;[pane,idx]=btn.dataset.go.split(':').map(Number)
      render()
    }
    const priority=$('[data-priority]')
    if(priority)priority.onchange=()=>{
      record()
      draft.customPriority=movePriority(draft.customPriority,channel+1,+priority.value)
      edited()
      render()
    }
    if(opll&&$('.ie-copy')) $('.ie-copy').onclick=()=>change(()=>{
      draft[side]=display
      selectPreset(display,0)
    })
    for(const el of all('[data-fm]')) {
      const key=el.dataset.fm
      if(el.type==='range'){
        bindContinuous(el,value=>{
          v[key]=value
          el.nextElementSibling.value=el.value
          if(key==='alg') $('.ie-alg').innerHTML=algorithm(v,opm)
        },key==='alg')
        continue
      }
      el.onchange=()=>change(()=>{
        if(key==='opllPreset')selectPreset(v,+el.value)
        else v[key]=el.type==='checkbox'?+el.checked:+el.value
        if(key==='ops')v.alg&=v.ops===4?3:1
      },['opllPreset','ops','alg','fms','ams'].includes(key))
    }
    for (const el of all('[data-op]')) {
      const index=+el.dataset.op,key=el.dataset.key,op=v.op[index]
      function preview(value){
        for(const twin of all('[data-op="'+index+'"][data-key="'+key+'"]')){
          if(twin!==el)twin.value=value
          if(twin.nextElementSibling?.tagName==='OUTPUT')twin.nextElementSibling.value=value
        }
        const view=isRom?display:v
        $('[data-env="'+index+'"]').innerHTML=envelope({...view.op[index],[key]:value},opm,order(v).indexOf(index),opl,v.alg)
      }
      if(el.type==='range'||el.type==='number'){
        bindContinuous(el,value=>{op[key]=value;preview(value)})
        continue
      }
      el.onchange=()=>change(()=>{
        if(key==='enable') op.enable=el.checked
        else if(key==='ssgEnv' && opll) op.ssgEnv=(op.ssgEnv&7)|(el.checked?8:0)
        else if(el.type==='checkbox') op[key]=+el.checked
        else op[key]=+el.value
        $('[data-env="'+index+'"]').innerHTML=envelope((isRom?readRom(v):v).op[index],opm,order(v).indexOf(index),opl,v.alg)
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
      notice(invalid?'Check performance tags, e.g.  B2, 15, self, ch5ins3.':'',invalid)
      if(!invalid) {
        if(!el.dataset.editing)record()
        el.dataset.editing='1'
        const base=v.name.replace(tagPattern(),'').trim()||slot
        v.name=base+tagInputs.filter(t=>t.value.trim()).map(t=>'-'+t.dataset.tag+':'+t.value.trim()).join('')
        $('.ie-name').value=instrumentName(v.name)
        edited(350)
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
          <select aria-label="Macro type" class="ie-mode">${options(['Sequence','ADSR','LFO'],m.type)}</select>
          <button class="ie-clear">Clear macro</button></div>
        <div class="ie-timing">
          ${sequence?field('Length','length',m.val.length,0,255):''}
          ${field('Rate','speed',m.speed,1,255)}
          ${field('Delay','delay',m.delay,0,255)}
          ${sequence?marker('Loop point','loop')+marker('Release point','rel'):''}
          ${pane===0&&key===4?flag('Relative pitch',m.mode,'data-prop="mode"'):''}
          ${pane<2&&sequence?flag('Instant release',m.activeRelease,'data-prop="activeRelease"'):''}
        </div>
        ${sequence?`
          <div class="ie-graph"><div class="ie-bars"></div><span class="ie-empty">Click or drag to draw a sequence</span></div>
          <div class="ie-legend"><span class="ie-readout"></span><div class="ie-flex"></div>${absolute?'<span>@ Fixed pitch</span>':''}
            <span style="color:#ffb078">| Loop</span> <span style="color:#d89afa">/ Release</span> −1 Off · Count from 0  </div>
          <textarea class="ie-mml" aria-label="Macro sequence" rows="2" spellcheck="false" placeholder="Separate values with spaces. | marks the loop, / marks release">${h(markerText(m))}</textarea>
          <div class="ie-row"><button data-shift="-1">← Shift left</button><button data-shift="1">Shift right →</button>
           <button class="ie-reverse">Reverse</button><button class="ie-duplicate">Duplicate</button>
           <div class="ie-flex"></div><span class="ie-step-ms">Per step ${(1000*m.speed/tickRate).toFixed(2)} ms</span></div>`:
          `<div class="ie-params">${envParams(m,lo,hi).map(([k,label,a,b])=>`
             <label>${label}${k===12?`<select data-param="12">${options(['Triangle','Sawtooth','Square'],m.val[k])}</select>`:
             number(m.val[k]??0,a,b,`data-param="${k}" aria-label="${label}"`)}</label>`).join('')}</div>`}
        ${voice().type===13 && pane>=1 && voice().opllPreset!==0 ? '<p class="ie-hint">ROM mode. Custom patch register macros only work with preset 00.</p>':''}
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
    const readout=()=>{
      const midi=getFixedMidi?.()
      const fixed=voice().type===13&&pane===0&&key===1&&Number.isInteger(midi)&&
        m.val.length===1&&!m.mode&&!m.delay&&Math.abs(m.val[0])<=120&&!voice().macros[4]?.val?.length
      const pitch=fixed&&fixedPitch(midi+m.val[0])
      const el=$('.ie-readout')
      el.textContent=pitch?Math.round(pitch.hz)+' Hz'+(pitch.limited?' · Limit':''):`${m.val.length} steps · ${tickRate} Hz`
      el.title=pitch?'YM2413 base frequency before operator multipliers':''
      el.style.color=pitch.limited?'#ffb078':''
    }
    const paint=()=>{
      $('.ie-bars').innerHTML=bars(m,lo,hi)
      $('.ie-empty').hidden=!!m.val.length
      readout()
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
        readout()
        preview()
        edited(300)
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
      $('.ie-step-ms').textContent='Per step '+(1000*m.speed/tickRate).toFixed(2)+' ms'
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
        preview()
      }
      const n=m.val[i]
      $('.ie-readout').textContent=`Step ${i} · ${n??'–'}${voice().type===13 && pane===0 && key===3 ? ' '+(programs[n]||''):''} · Cursor ${value}`
    }
    graph.onpointerdown=e=>{
      if(e.button!==0||invalid||readOnly)return
      record()
      gesture=graph
      graph.setPointerCapture(e.pointerId)
      if(!m.val.length)m.val=Array(16).fill(0)
      last=null
      draw(e)
    }
    graph.onpointermove=draw
    graph.onpointerleave=readout
    graph.onlostpointercapture=()=>{last=null;gesture=null;edited();render()}
  }
  render()
  dialog.show()
  dialog.focus()
  return dialog
}
