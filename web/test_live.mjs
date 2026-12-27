import {test} from 'node:test'
import assert from 'node:assert/strict'
import {readFileSync} from 'node:fs'
import {Chip} from './live-core.js'

const module=new WebAssembly.Module(readFileSync(new URL('./live_opll.wasm',import.meta.url)))
// Short isolated test tones, with a timbre switch under an open gate.
const words=Uint32Array.of(0x314c504f,100000,3579545,1024,
  0,0x3070,0,0x10c0,0,0x2018,983,0x3010,
  4000,0x38b0,4000,0x18be,4000,0x2818,65537,0x2008)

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
