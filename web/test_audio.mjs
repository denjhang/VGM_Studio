import test from 'node:test'
import assert from 'node:assert/strict'
import {Transport} from './audio.js'
import {envelope} from './instrument.js'

let clock
const urls=[],starts=[]
globalThis.document={querySelector:()=>({value:100})}
globalThis.AudioContext=class{
  constructor(){clock=this;this.currentTime=0;this.state='running'}
  createGain(){
    const gain={events:[],setTargetAtTime(...event){this.events.push(event)}}
    return {gain,connect(){},disconnect(){}}
  }
  createBufferSource(){
    return {connect(){},disconnect(){},stop(t=0){this.stopTime=t},start(...args){starts.push(args)}}
  }
  async decodeAudioData(){return {duration:10}}
}
globalThis.fetch=async url=>{
  urls.push(url)
  return {ok:true,arrayBuffer:async()=>new ArrayBuffer(0)}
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
  assert.equal(new Set(urls).size,17)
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
  assert.equal(urls.length,17)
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
  assert.equal(urls.length,17)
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

test('FM envelope marks attack, sustain and release, including silent and held shapes',()=>{
  const op={tl:0,ar:31,dr:16,sl:8,rr:6,d2r:0}
  const plot=envelope(op,true,0)
  assert.match(plot,/preserveAspectRatio="none"/)
  for(const name of ['Peak','Sustain level','Release','Hold'])assert.ok(plot.includes(name))
  assert.match(envelope({...op,ar:0},true,1),/Silent/)
  assert.match(envelope({...op,d2r:14},true,1),/title="End"/)
  assert.notEqual(envelope(op,false,0,false,true),envelope(op,false,0))
})
