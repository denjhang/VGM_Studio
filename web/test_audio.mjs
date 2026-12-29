import test from 'node:test'
import assert from 'node:assert/strict'
import {Transport,CompositionPlayer,pressVoice,instrumentSpans} from './audio.js'
import {envelope,voiceEdits,instrumentName,namedVoice,importedVoice,libraryMatches,instrumentFilename,songInstruments} from './instrument.js'
import {readFileSync} from 'node:fs'

let clock
const urls=[],starts=[]
globalThis.document={querySelector:()=>({value:100})}
globalThis.AudioContext=class{
  constructor(){clock=this;this.currentTime=0;this.state='running'}
  createGain(){
    const gain={events:[],setTargetAtTime(...event){this.events.push(event)}}
    return {gain,connect(){},disconnect(){}}
  }
  createBuffer(channels,length,rate){
    const planes=Array.from({length:channels},()=>new Float32Array(length))
    return {length,duration:length/rate,getChannelData:i=>planes[i],copyToChannel:(a,i)=>planes[i].set(a)}
  }
  createBufferSource(){
    return {connect(){},disconnect(){},stop(t=0){this.stopTime=t},start(...args){starts.push(args)}}
  }
  async decodeAudioData(){return {duration:10}}
}
function engine(){
  return {
    ready:()=>true,install:async()=>{},
    node(ac,when,from,loop,end){
      starts.push([when,from/44100])
      return {loop:loop!=null,loopStart:loop/44100,loopEnd:end/44100,
        connect(){},disconnect(){this.stopTime=0},port:{postMessage(){},close(){}}}
    }
  }
}
globalThis.fetch=async url=>assert.fail('Unexpected media download '+url)
function player(ratio=1){
  urls.length=starts.length=0
  const t=new Transport(()=>{},err=>{throw err})
  return Object.assign(t,{total:441000,offset:22050,ratio,loop:true,loopPoint:0,
                          openChip:async(mode,url)=>{urls.push(url);return engine()},url:mode=>mode+'/live'})
}

test('default playback keeps the intro and repeats the embedded loop until stopped',async()=>{
  const t=player()
  t.reset()
  Object.assign(t,{total:88200,loopPoint:22050})
  assert.equal(t.loop,true)
  await t.play()
  assert.ok(starts.every(([,offset])=>offset===0))
  assert.ok([...t.banks].every(({live})=>live.loop&&live.loopStart===.5&&live.loopEnd===2))
  for(const seconds of [2,3.5,17]){
    clock.currentTime=t.when+seconds
    assert.equal(t.position,22050)
  }
  t.pause()
  t.range=[44100,66150];t.offset=0;t.bounds()
  assert.deepEqual([t.a,t.b,t.offset],[44100,66150,44100])
  t.range=null
  for(const p of [-1,0,88200,undefined]){
    t.loopPoint=p;t.bounds()
    assert.deepEqual([t.a,t.b],[0,88200])
  }
})

test('mute, solo and A/B preserve all sources, clock, loop and register cache',async()=>{
  const t=player()
  t.range=[0,88200]
  await t.play()
  assert.equal(new Set(urls).size,2)
  assert.equal(starts.length,2)
  assert.ok(starts.every(([when,offset])=>when===t.when&&offset===.5))
  const src=t.src, epoch=t.epoch
  clock.currentTime=t.when+2.25
  for(let i=0;i<32;i++){
    t.setMask(i%2?1:510)
    t.setMode(i%2?'target':'source')
    assert.equal(t.epoch,epoch)
    assert.equal(t.src,src)
    assert.equal(t.position,33075)
  }
  for(const {nodes,bus,mode,live} of t.banks){
    assert.equal(nodes[0].gain.gain.events.at(-1)[0],0)
    assert.equal(nodes[1].gain.gain.events.at(-1)[0],1)
    assert.deepEqual(bus.gain.events.at(-1),[+(mode==='target'),clock.currentTime,.004])
    assert.ok(live.loop&&live.loopEnd===2&&live.stopTime===undefined)
  }
  assert.equal(starts.length,2)
  t.pause()
  assert.equal(src.stopTime,0)
  await t.play()
  assert.equal(urls.length,2)
  t.pause()
})

test('instrument solo follows slot changes on both clocks and restores the previous mix',async()=>{
  const notes=[{slot:'hat',start:10,baseStart:20},{slot:'hat',start:20,baseStart:40},
    {slot:'tom',start:30,baseStart:60},{slot:'hat',start:45,baseStart:90},
    {slot:'tom',start:50,baseStart:100,added:true}]
  const view={channels:[{notes}]}
  assert.deepEqual(instrumentSpans(notes,'hat','target'),[10,30,45,50])
  assert.deepEqual(instrumentSpans(notes,'hat','source'),[20,60,90])
  const t=player()
  t.setMask(1)
  await t.play()
  const messages=[]
  for(const bank of t.banks)bank.live.port.postMessage=m=>messages.push(m)
  t.soloInstrument(view,0,'hat')
  assert.deepEqual(messages.map(m=>m.isolation.spans),[[20,60,90],[10,30,45,50]])
  t.soloInstrument(view,0,'tom')
  assert.deepEqual(messages.at(-1).isolation.spans,[30,45,50])
  t.soloInstrument(null)
  assert.equal(messages.at(-1).isolation,null)
  for(const b of t.banks)assert.equal(b.nodes[0].gain.gain.events.at(-1)[0],0)
  assert.equal(starts.length,2)
  t.pause()
})

test('tempo changes align A and B by project sample and overlap the fading bank',async()=>{
  const t=player(2)
  await t.play()
  clock.currentTime=t.when+.5
  const before=t.position,old=t.src
  await t.setMode('source')
  assert.equal(before,66150)
  assert.equal(t.position,before+4410)
  assert.equal(starts.at(-1)[1],1.6)
  assert.ok([...t.banks].some(b=>b.live===old&&b.fading))
  clock.currentTime=t.when+.45
  await t.setMode('target')
  assert.equal(starts.at(-1)[1],1.05)
  assert.equal(urls.length,2)
  t.pause()
})

test('play during version load uses the latest seek and only the new target',async()=>{
  const t=player()
  t.sourceKey='same song'
  await t.prepare().wait(0)
  const pending=t.beginSwitch()
  t.set({offset:33075})
  t.toggle()
  assert.equal(t.requested,true)
  assert.equal(starts.length,0)
  t.set({offset:44100})
  t.url=mode=>mode+'/v20'
  t.prepare()
  await t.finishSwitch(pending,true)
  assert.equal(t.position,44100)
  assert.equal(starts.length,2)
  assert.ok(starts.every(([,at])=>at===1))
  assert.deepEqual(urls,['source/live','target/live','target/v20'])
  const second=t.beginSwitch()
  assert.equal(t.requested,true)
  t.pause()
  await t.finishSwitch(second,true)
  assert.equal(t.requested,false)
  assert.equal(t.src,null)
})

test('live version handoff keeps A running, follows its clock and fades only the old target',async()=>{
  const t=player()
  t.loop=false
  const nodes=[]
  const live={ready:()=>true,node(ac,when,from){
    const node={when,from,connect(){},disconnect(){},port:{postMessage(){},close(){}}}
    nodes.push(node)
    return node
  }}
  const cache={live,opm:engine(),wait:async()=>{},ready:()=>true}
  t.prepare=()=>t.cache=cache
  await t.play()
  const first=t.src
  assert.equal(first,nodes[0])
  assert.equal(starts.length,1)
  const pending=t.beginSwitch()
  assert.equal(t.src,first)
  clock.currentTime=t.when+1
  t.setMask(1)
  await t.finishSwitch(pending,true)
  assert.equal(nodes.length,2)
  assert.equal(t.src,nodes[1])
  assert.equal(t.position,66150)
  assert.equal(nodes[1].from,66150+2205)
  assert.equal(t.active.nodes[0].gain.gain.value,0)
  assert.equal(starts.length,1)
  t.pause()
})

test('audition and a preset edit cross the selection loop without restarting either clock',async()=>{
  const t=player()
  t.range=[11025,44100]
  await t.play()
  const old=t.active,epoch=t.epoch,when=t.when
  const release=pressVoice({},60,60,async()=>new ArrayBuffer(1),assert.fail,false)
  release(false)
  const pending=t.beginSwitch()
  t.url=mode=>mode+'/edited'
  t.prepare()
  assert.equal(t.active,old)
  clock.currentTime=when+.48
  await t.finishSwitch(pending,true)
  assert.equal(t.epoch,epoch)
  assert.equal(t.when,when)
  assert.equal(t.position,43218)
  assert.equal(starts.filter(([at])=>at===clock.currentTime+.05).length,1)
  assert.equal(starts.at(-1)[1],.28)
  assert.equal(old.fading,true)
  assert.equal(old.live.stopTime,undefined)
  assert.deepEqual(old.bus.gain.events.at(-1),[0,clock.currentTime+.05,.004])
  assert.deepEqual(t.active.bus.gain.events.at(-1),[1,clock.currentTime+.05,.004])
  t.pause()
})

test('a preset change on A keeps the source audible and the new target silent',async()=>{
  const t=player()
  await t.play()
  t.setMode('source')
  const source=[...t.banks].find(b=>b.mode==='source')
  const pending=t.beginSwitch()
  t.url=mode=>mode+'/edited'
  await t.finishSwitch(pending,true)
  const target=[...t.banks].find(b=>!b.fading&&b.mode==='target')
  assert.equal(t.active,source)
  assert.equal(source.bus.gain.events.at(-1)[0],1)
  assert.equal(target.bus.gain.value,0)
  assert.equal(target.bus.gain.events.length,0)
  t.setMode('target')
  assert.equal(target.bus.gain.events.at(-1)[0],1)
  t.pause()
})

test('a newer patch gesture survives an older commit, seek and target handoff',async()=>{
  const t=player(1.5),messages=[]
  const voice=val=>({opllPreset:14,op:[{},{tl:0}],macros:[{}, {val:[]},{},{val,type:0,speed:1}]})
  const view=v=>({tickRate:60,voices:{tom:{target:v}},channels:[{notes:[
    {slot:'tom',start:80,end:1500},{slot:'hat',start:1600,end:1900}]}]})
  t.view=view(voice([8,3]))
  t.openChip=async()=>({...engine(),node(...args){
    const node=engine().node(...args)
    node.port.postMessage=data=>{if(data?.wave)messages.push(data)}
    return node
  }})
  await t.play()
  const first=voice([8,4]),latest=voice([6,4])
  t.previewVoice(t.view,'tom',voice([8,1]))
  t.previewVoice(t.view,'tom',first)
  await Promise.resolve()
  const pending=t.beginSwitch()
  t.previewVoice(t.view,'tom',latest)
  t.view=view(first)
  t.confirmVoice('tom',first)
  await t.finishSwitch(pending,true)
  await t.set({offset:44000})
  assert.deepEqual(messages.map(m=>m.wave.val),[[8,4],[6,4],[6,4],[6,4]])
  assert.equal(messages.at(-1).framesPerTick,490)
  assert.deepEqual(messages.at(-1).spans,[[80,1500]])
  t.confirmVoice('tom',latest)
  assert.equal(t.voiceDraft,null)
  t.pause()
})

test('song bank previews reach the echo but leave an identical independent patch alone',()=>{
  const t=player(),messages=[]
  const target={name:'Drive Lead',opllPreset:10,op:[{},{tl:0}],macros:[{}, {val:[]}, {}, {val:[14,10]}]}
  const slots=['ch5ins1','ch6ins1','ch7ins1']
  const view={
    instrumentBank:{7:{name:'Drive Lead',slots:slots.slice(0,2)},8:{name:'Drive Lead 2',slots:slots.slice(2)},9:{name:'Old echo',slots:[]}},
    voices:Object.fromEntries(slots.map((slot,i)=>[slot,{target,instrumentId:i===2?'8':'7'}])),
    channels:slots.map((slot,i)=>({notes:[{slot,start:100+i*20,end:160+i*20}]}))
  }
  const bank=songInstruments(view,'ch6ins1')
  assert.equal(bank.current.label,'07 · Drive Lead')
  assert.equal(bank.current.usage,'FM5, FM6')
  assert.equal(bank.rows[1].label,'08 · Drive Lead 2')
  assert.equal(bank.rows[2].label,'09 · Old echo')
  assert.equal(bank.rows[2].usage,'Unused')
  assert.equal(instrumentFilename({...target,name:'FM6 Drive Lead'}),'Drive Lead.fui')
  t.voiceDraft={slot:slots[1],voice:target}
  t.sendVoice({speed:1,live:{port:{postMessage:m=>messages.push(m)}}},view)
  assert.deepEqual(messages[0].spans,[[100,160],[120,180],[]])
})

test('fixed-note preview uses the actual clamped pitch when leaving an over-range ARP',()=>{
  const t=player(),messages=[]
  const voice=offset=>({opllPreset:2,op:[{},{tl:0}],macros:[{}, {val:[offset]}, {}, {val:[13,13]}]})
  const preview=(a,b)=>{
    t.voiceDraft={slot:'hat',voice:voice(b)}
    t.sendVoice({speed:1,live:{port:{postMessage:m=>messages.push(m)}}},
      {voices:{hat:{fixedMidi:112,target:voice(a)}},channels:[]})
    return messages.at(-1).pitchRatio
  }
  assert.equal(preview(0,12),511/434)
  assert.equal(preview(12,24),1)
  assert.equal(preview(24,0),434/511)
  assert.equal(preview(0,-12),.5)
})

test('failed and superseded edits leave playback intact, and Stop wins over a late render',async()=>{
  const t=player(1.25)
  await t.play()
  const first=t.src
  await t.finishSwitch(t.beginSwitch(),false)
  assert.equal(t.src,first)
  const outdated=t.beginSwitch()
  const latest=t.beginSwitch()
  await t.finishSwitch(outdated,true)
  assert.equal(t.switching,latest)
  assert.equal(t.src,first)
  clock.currentTime=t.when+.2
  t.url=mode=>mode+'/latest'
  await t.finishSwitch(latest,true)
  assert.equal(starts.at(-1)[1],Math.round(22050/1.25+(.2+.05)*44100)/44100)
  let finish
  const pending=t.beginSwitch()
  t.cache.wait=()=>new Promise(resolve=>finish=resolve)
  const handoff=t.finishSwitch(pending,true)
  t.pause()
  finish()
  await handoff
  assert.equal(t.requested,false)
  assert.equal(t.banks.size,0)
})

test('changing tempo keeps live synthesis and scales the worklet seek and loop in VGM frames',async()=>{
  const t=player()
  const calls=[]
  const live={ready:()=>true,node(ac,when,from,loop,end){
    calls.push({when,from,loop,end})
    return {connect(){},disconnect(){},port:{postMessage(){},close(){}}}
  }}
  const cache={live,opm:engine(),wait:async()=>{},ready:()=>true}
  t.prepare=()=>t.cache=cache
  t.range=[11025,176400]
  await t.play()
  const before=t.active,epoch=t.epoch
  const pending=t.beginSwitch()
  t.ratio=1.5
  clock.currentTime=t.when+.45
  await t.finishSwitch(pending,true)
  assert.equal(t.epoch,epoch)
  assert.equal(before.fading,true)
  assert.deepEqual(calls.at(-1),{when:clock.currentTime+.05,from:29400,loop:7350,end:117600})
  clock.currentTime=t.when+.5
  assert.equal(t.position,77175)
  await t.set({offset:132300})
  assert.equal(calls.at(-1).from,88200)
  assert.equal(t.position,132300)
  t.pause()
})

test('a seek during an edit keeps the old clock until the latest selection is ready',async()=>{
  const t=player()
  t.total=88200
  await t.play()
  const active=t.active,epoch=t.epoch
  const pending=t.beginSwitch()
  t.set({offset:42000})
  const swap=t.finishSwitch(pending,true)
  t.set({offset:13230,range:[13230,22050],loop:true})
  assert.equal(t.active,active)
  assert.equal(t.src.stopTime,undefined)
  await swap
  assert.equal(t.epoch,epoch)
  assert.equal(t.position,13230)
  assert.equal(t.src.loopStart,.3)
  assert.equal(t.src.loopEnd,.5)
  assert.equal(active.fading,true)
  clock.currentTime=t.when+.25
  assert.equal(t.position,15435)
  await t.set({range:null,loop:false})
  assert.equal(t.src.loop,false)
  assert.equal(t.epoch,epoch)
  t.pause()
})

test('composer swaps a rendered instrument on the running loop and discards stale renders',async()=>{
  const p=new CompositionPlayer(true,assert.fail)
  const render=async()=>new ArrayBuffer(1)
  await p.replace(render)
  const old=p.voice
  let resolve
  const stale=p.replace(()=>new Promise(done=>resolve=done))
  clock.currentTime=p.start+11
  assert.ok(Math.abs(p.currentTime-1)<1e-8)
  assert.equal(old.stopTime,undefined)
  await p.replace(render)
  assert.ok(Math.abs(starts.at(-1)[1]-1.025)<1e-8)
  assert.ok(old.stopTime>starts.at(-1)[0])
  const latest=p.voice
  resolve(await render())
  await stale
  assert.equal(p.voice,latest)
  const late=p.replace(render)
  p.stop()
  await late
  assert.equal(p.voice,null)
})

test('a missing WASM core, failed worklet install or node failure never requests PCM',async()=>{
  for(const stage of ['source','target','install','node']){
    const t=player(),errors=[]
    t.fail=e=>errors.push(e.message)
    const open=t.openChip
    const fail=()=>{throw Error(stage)}
    t.openChip=async(mode,url)=>{
      if(mode===stage)fail()
      const chip=await open(mode,url)
      if(mode==='target'&&['install','node'].includes(stage))chip[stage]=fail
      return chip
    }
    await t.play()
    assert.deepEqual(errors,[stage])
    assert.equal(t.requested,false)
    assert.equal(t.banks.size,0)
    assert.equal(t.cache.error.message,stage)
    t.openChip=open
    await t.play()
    assert.equal(t.banks.size,2)
    t.pause()
  }
})

test('a failed live replacement keeps the existing chip and reports the failure',async()=>{
  const t=player(),errors=[]
  t.fail=e=>errors.push(e.message)
  await t.play()
  const current=t.active
  t.url=mode=>mode+'/broken'
  t.openChip=async mode=>{if(mode==='target')throw Error('broken trace');return engine()}
  await t.finishSwitch(t.beginSwitch(),true)
  assert.deepEqual(errors,['broken trace'])
  assert.equal(t.active,current)
  assert.equal(starts.length,2)
  t.pause()
})

test('stop during preparation never starts a stale transport',async()=>{
  const t=player()
  const pending=t.play()
  await Promise.resolve()
  t.setMode('source')
  t.reset()
  await pending
  assert.equal(t.src,null)
  assert.equal(starts.length,0)
})

test('both chips prewarm before Play and a processor fault stops the transport',async()=>{
  const t=player(),errors=[]
  t.fail=e=>errors.push(e.message)
  const prepared=t.prepare()
  assert.equal(urls.length,2)
  await t.play()
  assert.equal(t.cache,prepared)
  assert.equal(starts.length,2)
  assert.deepEqual([...t.banks].map(bank=>bank.nodes.length),[8,9])
  t.src.onprocessorerror({message:'processor fault'})
  assert.match(errors[0],/YM2413.*processor fault/)
  assert.equal(t.requested,false)
  assert.equal(starts.length,2)
})

test('instrument labels hide slot keys and preserve Furnace directives on rename',()=>{
  assert.equal(instrumentName('ch5ins1-BD3-note:B2-vol:15-noteoff:6'),'Bass Drum 3')
  assert.equal(instrumentName('ch2ins1-trum'),'Trumpet')
  assert.equal(instrumentName('ch3ins2-eguitar5-fast-rel'),'Electric Guitar 5 · Fast Release')
  assert.equal(instrumentName('ch3ins2'),'')
  assert.equal(instrumentName('ch1ins1-Mellow Brass · Lead'),'Mellow Brass · Lead')
  const voice={name:'ch9ins1-SD2-HF-link:ch5ins3-noteoff_self-note:C-4-vol:14'}
  assert.equal(instrumentName(voice.name),'Snare Drum 2 · HF')
  assert.equal(namedVoice(voice,'Snare Layer').name,'Snare Layer-link:ch5ins3-noteoff_self-note:C-4-vol:14')
  assert.equal(instrumentName('Custom 303'),'Custom 303')
})

test('FUI imports use the filename without changing the patch or embedded directives',()=>{
  for(const name of ['', 'Bass', 'Acoustic Bass']){
    const original={name,opllPreset:14,macros:[{val:[15,0]}]}
    const renamed=importedVoice(original,'White Noise.FUI')
    assert.deepEqual(renamed,{...original,name:'White Noise'})
    assert.equal(original.name,name)
  }
  const drum={name:'Bass-note:F8-noteoff:6-vol:12'}
  assert.equal(importedVoice(drum,'YM2413/Noise - Attack.v2.fui').name,
    'Noise - Attack.v2-note:F8-noteoff:6-vol:12')
  assert.equal(importedVoice(drum,'C:\\Bank\\White Noise-vol:9.fui').name,
    'White Noise-note:F8-noteoff:6-vol:12')
})

test('library resolves aliases and exact patch sequences, including the Arsys custom patch',()=>{
  const bank=JSON.parse(readFileSync(new URL('../instruments/index.json',import.meta.url)))
  const [custom]=libraryMatches(bank,13,'Custom - Mellow Brass')
  assert.equal(custom.custom,true)
  assert.equal(custom.sources.length,3)
  assert.equal(libraryMatches(bank,33,'Custom - Mellow Brass').length,0)
  assert.equal(libraryMatches(bank,13,'eguitar-preset5-ok').length,1)
  assert.equal(libraryMatches(bank,13,'15 → 11 → 4').length,3)
  assert.ok(libraryMatches(bank,13,'1-4').every(r=>r.wave[0]===1))
  assert.equal(instrumentFilename({name:'Mellow Brass',type:13,opllPreset:0}),'Custom - Mellow Brass.fui')
  assert.equal(instrumentFilename({name:custom.name,type:13,opllPreset:0}),'Custom - Mellow Brass.fui')
  assert.equal(instrumentFilename({name:'Brass',type:33,opllPreset:0}),'Brass.fui')
})

test('released noise instruments keep their source, envelope and pre-roll on load and undo',async()=>{
  const bank=JSON.parse(readFileSync(new URL('../instruments/index.json',import.meta.url)))
  const noise=libraryMatches(bank,13,'white noise')
  const q=noise.filter(e=>e.sources.some(s=>s.path.includes('08-Quadrant-2/YM2413-v221')))
  assert.deepEqual(q.map(e=>e.name),['WN Low','WN Mid','WN Snap','WN Tick'])
  for(const e of q){
    assert.deepEqual(e.wave,[6,4,4])
    assert.equal(e.primeSilentTick,true)
    assert.ok(e.sources.some(s=>s.slot.startsWith('ch2ins')))
  }
  const tick=q.find(e=>e.name==='WN Tick')
  assert.deepEqual(tick.arpeggio,[0,58,59])
  assert.deepEqual(tick.volume,[0,14,9,0])
  const {instrumentWriter}=await import('./instrument.js')
  const target={name:'WN Tick-note:G3-noteoff:4',opllPreset:6}
  const original={target,primeSilentTick:false}
  const changes=[]
  const writer=instrumentWriter(original,change=>changes.push(voiceEdits({voices:{hit:{target}}},'hit',change)),assert.fail)
  await writer.push({target,primeSilentTick:tick.primeSilentTick})
  await writer.push(original)
  assert.deepEqual(changes,[true,false].map(primeSilentTick=>[{op:'voice',slot:'hit',target,primeSilentTick}]))
})

test('renames send labels only and reuse both chips across revisions',async()=>{
  const target={name:'Noise-note:F8',opllPreset:14}
  const view={voices:{hit:{target}}}
  const rename={...target,name:'White Noise-note:F8'}
  assert.deepEqual(voiceEdits(view,'hit',{target:rename}),
    [{op:'rename',slot:'hit',side:'target',name:rename.name}])
  assert.equal(voiceEdits(view,'hit',{target:{...rename,opllPreset:7}})[0].op,'voice')
  assert.equal(voiceEdits(view,'hit',{target:{...rename,name:'Noise-note:C4'}})[0].op,'voice')
  const t=player()
  t.audioKey='unchanged'
  await t.play()
  const live=t.src,cache=t.cache
  t.url=mode=>mode+'/renamed'
  assert.equal(t.prepare(),cache)
  assert.equal(t.src,live)
  assert.equal(urls.length,2)
  assert.equal(starts.length,2)
  t.pause()
})

test('priority moves one FM lane and saves separately from its voice',async()=>{
  const {movePriority,instrumentWriter}=await import('./instrument.js')
  const original={customPriority:[4,7,8,1,2,3,5,6,9]}
  const channels=movePriority(original.customPriority,8,0)
  assert.deepEqual(channels,[8,4,7,1,2,3,5,6,9])
  const changes=[]
  const writer=instrumentWriter(original,change=>changes.push(voiceEdits({},'ch8ins3',change)),assert.fail)
  await writer.push({customPriority:channels})
  await writer.push(original)
  assert.deepEqual(changes,[[{op:'customPriority',channels}],[{op:'customPriority',channels:original.customPriority}]])
})

test('custom FM edits stay local even when another lane bridges two independent slots',()=>{
  const patch={opllPreset:0,fb:7,macros:[{},{},{},{val:[]}],op:[{tl:38},{tl:4}]}
  const voices=Object.fromEntries(['a','b','c','d'].map(k=>[k,{target:structuredClone(patch)}]))
  voices.b.target.op[1].tl=8
  voices.c.target.macros[3].val=[6,6,6,0]
  const channels=['a','b','c','d'].map((slot,i)=>({notes:[{slot,start:i*5,end:i*5+(i===2?5:6)}]}))
  const changes=voiceEdits({voices,channels},'a',{target:{...patch,fb:5}})
  assert.deepEqual(changes.map(c=>c.slot),['a'])
  assert.equal(changes[0].customPriority,'channel')
  assert.equal(changes[0].target.fb,5)
  assert.equal(voices.b.target.fb,7)
  assert.equal(voices.c.target.fb,7)
  assert.equal(voiceEdits({voices,channels},'a',{target:{...patch,alg:1}}).length,1)
})

test('Furnace FM envelope uses a release triangle and solid guides without markers',()=>{
  const op={tl:0,ar:31,dr:16,sl:8,rr:6,d2r:0}
  const plot=envelope(op,true,0)
  assert.match(plot,/preserveAspectRatio="none"/)
  assert.doesNotMatch(plot,/dasharray|<i |circle/)
  assert.match(plot,/M0 0L60 100H0Z/)
  assert.match(plot,/H100" fill="none" stroke="white"/)
  assert.match(envelope({...op,ar:0},true,1),/M0 100H/)
  assert.match(envelope({...op,dr:0},true,1),/M0 100L0 0H100/)
  assert.match(envelope({...op,d2r:14},true,1),/ 100" fill="none" stroke="white"/)
  assert.notEqual(envelope(op,false,0,false,true),envelope(op,false,0))
  const trumpet={tl:29,ar:8,dr:2,sl:1,rr:1,ssgEnv:8}
  assert.match(envelope(trumpet,false,0),/L23\.33[\d.]* 46\.03[\d.]*L26\.22[\d.]* 49\.62[\d.]*H100/)
})
