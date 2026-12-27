import test from 'node:test'
import assert from 'node:assert/strict'
import {Transport,CompositionPlayer,pressVoice} from './audio.js'
import {envelope,voiceEdits,instrumentName,namedVoice,libraryMatches,instrumentFilename} from './instrument.js'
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
function packet(lanes,size,total){
  const header=total?[total,size]:[size]
  const data=new Uint8Array((header.length+lanes*size)*4)
  new Uint32Array(data.buffer).set(header)
  return data
}
globalThis.fetch=async url=>{
  urls.push(url)
  return new Response(packet(url.startsWith('source')?8:9,88200,88200))
}
function player(ratio=1){
  urls.length=starts.length=0
  const t=new Transport(()=>{},err=>{throw err})
  return Object.assign(t,{total:441000,offset:22050,ratio,loop:true,loopPoint:0,
                          url:(mode,mask)=>mode+'/'+mask})
}

test('default playback keeps the intro and repeats the embedded loop until stopped',async()=>{
  const t=player()
  t.reset()
  Object.assign(t,{total:88200,loopPoint:22050})
  assert.equal(t.loop,true)
  await t.play()
  assert.ok(starts.every(([,offset])=>offset===0))
  assert.ok([...t.banks].every(bank=>bank.nodes.every(({src})=>src.loop&&src.loopStart===.5&&src.loopEnd===2)))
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

test('mute, solo and A/B preserve all sources, clock, loop and decoded cache',async()=>{
  const t=player()
  t.range=[0,88200]
  await t.play()
  assert.equal(new Set(urls).size,2)
  assert.equal(starts.length,17)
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
  for(const {nodes,bus,mode} of t.banks){
    assert.equal(nodes[0].gain.gain.events.at(-1)[0],0)
    assert.equal(nodes[1].gain.gain.events.at(-1)[0],1)
    assert.deepEqual(bus.gain.events.at(-1),[+(mode==='target'),clock.currentTime,.004])
    assert.ok(nodes.every(({src})=>src.loop&&src.loopEnd===2&&src.stopTime===undefined))
  }
  assert.equal(starts.length,17)
  t.pause()
  assert.equal(src.stopTime,0)
  await t.play()
  assert.equal(urls.length,2)
  t.pause()
})

test('tempo changes align A and B by project sample and overlap the fading bank',async()=>{
  const t=player(2)
  await t.play()
  clock.currentTime=t.when+.5
  const before=t.position,old=t.src
  t.setMode('source')
  assert.equal(before,66150)
  assert.equal(t.position,before)
  assert.equal(starts.at(-1)[1],1.5)
  assert.ok(old.stopTime>t.when)
  old.onended()
  assert.equal(t.banks.size,1)
  clock.currentTime+=.5
  t.setMode('target')
  assert.equal(starts.at(-1)[1],1)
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
  assert.equal(starts.length,17)
  assert.ok(starts.every(([,at])=>at===1))
  assert.deepEqual(urls,['source/undefined','target/undefined','target/v20'])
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
  const cache={live,wait:async()=>({source:Array(8).fill({length:441000})}),available:()=>441000}
  t.prepare=()=>t.cache=cache
  await t.play()
  const first=t.src
  assert.equal(first,nodes[0])
  assert.equal(starts.length,8)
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
  assert.equal(starts.length,8)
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
  assert.equal(starts.filter(([at])=>at===clock.currentTime+.05).length,9)
  assert.equal(starts.at(-1)[1],.28)
  assert.equal(old.fading,true)
  assert.equal(old.nodes[0].src.stopTime,undefined)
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
  const tracks={source:Array(8).fill({length:t.total})}
  const cache={live,tracks,wait:async()=>tracks,available:()=>t.total}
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

test('an unfinished PCM render keeps scheduling the old target until the new bank is ready',async test=>{
  const feeds=new Map()
  test.mock.method(globalThis,'fetch',async url=>new Response(new ReadableStream({
    start(controller){
      const lanes=url.startsWith('source')?8:9
      if(!url.endsWith('replacement'))controller.enqueue(packet(lanes,44100,88200))
      feeds.set(url,()=>{
        controller.enqueue(url.endsWith('replacement')?packet(lanes,88200,88200):packet(lanes,44100))
        controller.close()
      })
    }
  })))
  const t=player()
  t.total=88200
  t.sourceKey='same'
  await t.play()
  const old=t.active,pending=t.beginSwitch()
  t.url=mode=>mode+'/replacement'
  const handoff=t.finishSwitch(pending,true)
  assert.equal(old.cache.controller.signal.aborted,false)
  feeds.get('source/undefined')()
  feeds.get('target/undefined')()
  await old.cache.next
  assert.equal(old.complete,true)
  assert.equal(old.fading,undefined)
  assert.equal(t.active,old)
  feeds.get('target/replacement')()
  await handoff
  assert.equal(old.fading,true)
  assert.notEqual(t.active,old)
  t.pause()
})

test('a later seek plays from a cached window while the full stream is still at the intro',async test=>{
  const feeds=[]
  test.mock.method(globalThis,'fetch',async url=>{
    const lanes=url.startsWith('source')?8:9
    if(url.includes('&at=')){
      assert.ok(url.endsWith('&at=132300'))
      const chunk=packet(lanes,44100,220500)
      new Int16Array(chunk.buffer,8)[0]=16384
      return new Response(chunk)
    }
    return new Response(new ReadableStream({start(controller){
      controller.enqueue(packet(lanes,44100,220500))
      feeds.push(()=>{controller.enqueue(packet(lanes,176400));controller.close()})
    }}))
  })
  const t=player()
  t.loop=false;t.total=220500;t.offset=132300
  await t.play()
  assert.equal(t.src.buffer.getChannelData(0)[0],.5)
  assert.equal(starts.length,17)
  for(const feed of feeds)feed()
  await t.cache.wait(200000)
  assert.equal(starts.length,34)
  assert.ok(starts.slice(17).every(([when,at])=>when===t.when+1&&at===4))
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

test('prerender starts both chips before play and schedules the tail on the same sample',async t=>{
  const feeds=[]
  t.mock.method(globalThis,'fetch',async url=>new Response(new ReadableStream({
    start(controller){
      const lanes=url.startsWith('source')?8:9
      const head=packet(lanes,44100,132300)
      controller.enqueue(head.subarray(0,3))
      controller.enqueue(head.subarray(3))
      feeds.push(()=>{controller.enqueue(packet(lanes,88200));controller.close()})
    }
  })))
  const a=player()
  a.total=132300
  a.loopPoint=44100
  const prepared=a.prepare()
  assert.equal(feeds.length,2)
  await a.play()
  assert.equal(a.cache,prepared)
  assert.equal(starts.length,17)
  a.setMask(510)
  a.setMode('source')
  for(const send of feeds)send()
  await prepared.wait(120000)
  assert.equal(starts.length,34)
  assert.ok(starts.slice(17).every(([when,offset])=>when===a.when+.5&&offset===1))
  for(const bank of a.banks)assert.equal(bank.nodes[1].gain.gain.events.at(-1)[0],0)
  a.src.onended()
  clock.currentTime=a.when+3
  assert.equal(a.position,66150)
  a.pause()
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

test('shared FM edits preserve local volume and independent time slots',()=>{
  const patch={opllPreset:0,fb:7,macros:[{},{},{},{val:[]}],op:[{tl:38},{tl:4}]}
  const voices=Object.fromEntries(['a','b','c','d'].map(k=>[k,{target:structuredClone(patch)}]))
  voices.b.target.op[1].tl=8
  const channels=['a','b','c','d'].map((slot,i)=>({notes:[{slot,start:i*5,end:i*5+(i===2?5:6)}]}))
  const changes=voiceEdits({voices,channels},'a',{target:{...patch,fb:5}})
  assert.deepEqual(changes.map(c=>c.slot),['a','b','c'])
  assert.equal(changes[1].target.fb,5)
  assert.equal(changes[1].target.op[1].tl,undefined)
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
