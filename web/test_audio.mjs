import test from 'node:test'
import assert from 'node:assert/strict'
import {Transport} from './audio.js'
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
