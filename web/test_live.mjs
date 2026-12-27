import {test} from 'node:test'
import assert from 'node:assert/strict'
import {readFileSync} from 'node:fs'
import {Chip} from './live-core.js'

const module=new WebAssembly.Module(readFileSync(new URL('./live_opll.wasm',import.meta.url)))
// Short isolated test tones, with a timbre switch under an open gate.
const words=Uint32Array.of(0x314c504f,100000,3579545,1024,
  0,0x3070,0,0x10c0,0,0x2018,983,0x3010,
  4000,0x38b0,4000,0x18be,4000,0x2818,65537,0x2008)

test('live patch changes affect the current slot only, with the original trace preserved',async()=>{
  globalThis.AudioWorkletProcessor=class{port={postMessage(){}}}
  globalThis.registerProcessor=()=>{}
  const {LiveOPLL}=await import('./live-worklet.js')
  const base=new Chip(module,words)
  base.render(5012,true)
  const start=base.snapshot()
  const player=new LiveOPLL({processorOptions:{module,words,start,end:100000,startFrame:0}})
  const out=Array.from({length:9},()=>[new Float32Array(128)])
  const spans=[[5012,5250]]
  const saved=words.slice()
  player.port.onmessage({data:{spans,program:14,attenuation:2}})
  const reference=new Chip(module,words)
  reference.restore(start)
  reference.core.write(0x30e2)
  for(let i=0;i<3;i++){
    globalThis.currentFrame=128*i
    player.process([],out)
    base.render(128)
    assert.deepEqual(out[8][0],base.out.slice(8192,8320))
    if(i===0){
      reference.render(128)
      assert.deepEqual(out[0][0],reference.out.slice(0,128))
      assert.notDeepEqual(out[0][0],base.out.slice(0,128))
    }
  }
  assert.equal(player.chip.preview.mask,0)
  player.port.onmessage({data:null})
  assert.ok(!player.closed)
  assert.deepEqual(words,saved)
})

test('00 preview follows actual ROM handoffs and restores lower-priority channels',async()=>{
  globalThis.AudioWorkletProcessor=class{port={postMessage(){}}}
  globalThis.registerProcessor=()=>{}
  const {LiveOPLL}=await import('./live-worklet.js')
  const trace=Uint32Array.of(...words.slice(0,4),0,0x3360,0,0x2318,0,0x3600,0,0x2618,
    128,0x3300,256,0x2308,384,0x3660,512,0x3600)
  const base=new Chip(module,trace)
  const p=new LiveOPLL({processorOptions:{module,words:trace,start:base.snapshot(),end:100000,startFrame:0}})
  const out=Array.from({length:9},()=>[new Float32Array(128)])
  const spans=Array.from({length:9},(_,ch)=>ch===6?[0,640]:[])
  p.port.onmessage({data:{spans,program:null,patch:[1,2,18,4,5,6,7,8],attenuation:0}})
  for(const [i,wants] of [true,false,true,false,true,false].entries()){
    globalThis.currentFrame=i*128
    p.process([],out)
    assert.equal(p.chip.preview.custom,wants)
    assert.equal(p.chip.preview.map(2,26)&255,wants?18:26)
    if(i===1){
      const edit=p.chip.preview.edit
      p.port.onmessage({data:{...edit,customPriority:[7,4,8,1,2,3,5,6,9]}})
      assert.equal(p.chip.preview.custom,true)
      p.port.onmessage({data:{...edit,customPriority:[4,7,8,1,2,3,5,6,9]}})
      assert.equal(p.chip.preview.custom,false)
    }
  }
})

test('continuous two-step patch editing follows attacks and loop wraps without changing the key or level',async()=>{
  globalThis.AudioWorkletProcessor=class{port={postMessage(){}}}
  globalThis.registerProcessor=()=>{}
  const {LiveOPLL}=await import('./live-worklet.js')
  const trace=Uint32Array.of(...words.slice(0,-2),5060,0x3083,5121,0x3042)
  const ref=new Chip(module,trace)
  ref.render(5000,true)
  const start=ref.snapshot()
  const p=new LiveOPLL({processorOptions:{module,words:trace,start,loop:start,end:5256,startFrame:0}})
  const out=Array.from({length:9},()=>[new Float32Array(128)])
  const edit=val=>p.port.onmessage({data:{spans:[[5000,5256]],wave:{val,speed:1,loop:255,rel:255},
    attenuation:0,framesPerTick:80}})
  function check(frame,writes){
    globalThis.currentFrame=frame
    p.process([],out)
    const samples=[]
    for(const [word,length] of writes){
      ref.core.write(word)
      ref.core.render(0,length)
      samples.push(...ref.out.slice(0,length))
    }
    assert.deepEqual(out[0][0],Float32Array.from(samples))
  }
  edit([8,4])
  edit([6,4])
  check(0,[[0x3060,60],[0x3063,20],[0x3043,41],[0x3042,7]])
  // Editing step two during sustain must not return to the attack patch.
  edit([6,2])
  check(128,[[0x3022,128]])
  ref.restore(start)
  check(256,[[0x3060,60],[0x3063,20],[0x3023,41],[0x3022,7]])
})

test('an ARP change transposes a sounding note and its bends without touching other voices',async()=>{
  globalThis.AudioWorkletProcessor=class{port={postMessage(){}}}
  globalThis.registerProcessor=()=>{}
  const {LiveOPLL}=await import('./live-worklet.js')
  const trace=Uint32Array.of(...words.slice(0,-2),5060,0x10e0,5060,0x2019)
  const base=new Chip(module,trace)
  base.render(5012,true)
  const start=base.snapshot()
  const player=new LiveOPLL({processorOptions:{module,words:trace,start,end:100000,startFrame:0}})
  const out=Array.from({length:9},()=>[new Float32Array(128)])
  player.port.onmessage({data:{spans:[[5012,6000]],pitchRatio:.25,attenuation:0}})
  const adjusted=trace.slice()
  adjusted[adjusted.length-1]=0x2015
  const reference=new Chip(module,adjusted)
  reference.restore(start)
  reference.core.write(0x1080)
  reference.core.write(0x2013)
  reference.render(128)
  base.render(128)
  globalThis.currentFrame=0
  player.process([],out)
  assert.deepEqual(out[0][0],reference.out.slice(0,128))
  assert.notDeepEqual(out[0][0],base.out.slice(0,128))
  assert.deepEqual(out[8][0],base.out.slice(8192,8320))
  player.port.onmessage({data:null})
  assert.equal(player.chip.preview,null)
})

test('instrument solo gates a shared channel inside the quantum while other oscillators keep running',async()=>{
  globalThis.AudioWorkletProcessor=class{port={postMessage(){}}}
  globalThis.registerProcessor=()=>{}
  const {LiveOPLL}=await import('./live-worklet.js')
  const base=new Chip(module,words)
  base.render(5012,true)
  const player=new LiveOPLL({processorOptions:{module,words,start:base.snapshot(),end:100000,startFrame:0}})
  player.port.onmessage({data:{kind:'solo',isolation:{channel:0,spans:[5022,5076,5100]}}})
  const out=Array.from({length:9},()=>[new Float32Array(128)])
  globalThis.currentFrame=0
  player.process([],out)
  base.render(128)
  const expected=base.out.slice(0,128)
  expected.fill(0,0,10);expected.fill(0,64,88)
  assert.ok(expected.some(Boolean))
  assert.deepEqual(out[0][0],expected)
  assert.ok(!out[8][0].some(Boolean))
  player.port.onmessage({data:{kind:'solo',isolation:null}})
  globalThis.currentFrame=128
  player.process([],out)
  base.render(128)
  assert.deepEqual(out[8][0],base.out.slice(8192,8320))
  assert.ok(out[8][0].some(Boolean))
})

test('the intro plays once and the worklet captures the first pass at the exact loop sample',async()=>{
  globalThis.AudioWorkletProcessor=class{port={postMessage(){}}}
  globalThis.registerProcessor=()=>{}
  const {LiveOPLL}=await import('./live-worklet.js')
  const ref=new Chip(module,words)
  ref.render(6011,true)
  const start=ref.snapshot()
  ref.render(100)
  const p=new LiveOPLL({processorOptions:{module,words,start,loopStart:6046,end:6111,startFrame:0}})
  const out=Array.from({length:9},()=>[new Float32Array(128)])
  for(let frame=0;frame<384;frame+=128){
    globalThis.currentFrame=frame
    assert.equal(p.process([],out),true)
    for(let c=0;c<9;c++)for(let i=0;i<128;i++){
      const at=i+frame
      assert.equal(out[c][0][i],ref.out[c*1024+(at<100?at:35+(at-100)%65)])
    }
  }
})

test('a late replacement catches up across the loop instead of replaying old samples',async()=>{
  globalThis.AudioWorkletProcessor=class{port={postMessage(){}}}
  globalThis.registerProcessor=()=>{}
  const {LiveOPLL}=await import('./live-worklet.js')
  const chip=new Chip(module,words)
  chip.render(6000,true)
  const opts={module,words,start:chip.snapshot(),loopStart:6050,end:6260,startFrame:0}
  const running=new LiveOPLL({processorOptions:opts})
  const incoming=new LiveOPLL({processorOptions:opts})
  const lanes=()=>Array.from({length:9},()=>[new Float32Array(128)])
  const expected=lanes(),actual=lanes()
  for(let frame=0;frame<=768;frame+=128){
    globalThis.currentFrame=frame
    running.process([],expected)
    if(frame>=640){
      incoming.process([],actual)
      assert.deepEqual(actual,expected)
      assert.ok(actual[0][0].some(Boolean))
    }
  }
})

test('restored WASM checkpoints reproduce all nine lanes across sample rate boundaries',()=>{
  const linear=new Chip(module,words),fast=new Chip(module,words)
  for(const n of [0,100,883,2550,38017,2550,20007,22050]){
    for(let left=n;left>0;left-=512)linear.render(Math.min(left,512))
    fast.render(n,true)
    const resumed=new Chip(module,words)
    resumed.restore(fast.snapshot())
    linear.render(128);fast.render(128,true);resumed.render(128)
    for(let ch=0;ch<9;ch++){
      const i=ch*1024
      assert.deepEqual(resumed.out.slice(i,i+128),linear.out.slice(i,i+128))
    }
  }
})

test('worklet starts inside a quantum and restores the loop in the same render call',async()=>{
  globalThis.AudioWorkletProcessor=class{port={postMessage(){}}}
  globalThis.registerProcessor=()=>{}
  const {LiveOPLL}=await import('./live-worklet.js')
  const ref=new Chip(module,words)
  ref.render(6000,true)
  const loop=ref.snapshot()
  ref.render(96)
  const first=ref.out.slice()
  const start=ref.snapshot()
  ref.render(8)
  const processor=new LiveOPLL({processorOptions:{module,words,start,loop,end:6104,startFrame:24}})
  globalThis.currentFrame=0
  const out=Array.from({length:9},()=>[new Float32Array(128)])
  assert.equal(processor.process([],out),true)
  for(let ch=0;ch<9;ch++){
    const i=ch*1024
    assert.deepEqual(out[ch][0].slice(0,24),new Float32Array(24))
    assert.deepEqual(out[ch][0].slice(24,32),ref.out.slice(i,i+8))
    assert.deepEqual(out[ch][0].slice(32),first.slice(i,i+96))
    assert.equal(out[ch][0].some(Boolean),ch===0||ch===8)
  }
  processor.port.onmessage()
  assert.equal(processor.process([],out),false)
})
