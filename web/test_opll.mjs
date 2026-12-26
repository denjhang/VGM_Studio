import test from 'node:test'
import assert from 'node:assert/strict'
import {readFileSync} from 'node:fs'
import {chipVoice,supported,startOpll} from './opll.js'
import {pianoOffset,selectPreset} from './instrument.js'

const core=new WebAssembly.Module(readFileSync(new URL('./opll.wasm',import.meta.url)))
function brass(){
  const op={mult:1,ar:15,dr:1,sl:1,rr:6,ssgEnv:8}
  const macros=Array.from({length:15},()=>({val:[],delay:0,speed:1,loop:255,rel:255}))
  macros[3].val=[0,6]
  macros[3].speed=10
  return {opllPreset:0,type:13,fb:7,op:[{...op,tl:24},op],opMacros:[[],[]],macros}
}
function pcm(v,midi=60,count=12000){
  const samples=new Float32Array(count)
  chipVoice(core,v,midi).fill(samples)
  return samples
}

test('selecting a ROM replaces the old patch sequence and yields 15 distinct attacks',()=>{
  const results=new Set()
  for(let i=1;i<=15;i++){
    const v=brass()
    v.macros[0].val=[15,14]
    selectPreset(v,i)
    assert.deepEqual(v.macros[0].val,[15,14])
    assert.deepEqual(v.macros[3].val,[])
    assert.ok(supported(v))
    const a=pcm(v)
    assert.ok(a.some(x=>Math.abs(x)>.01))
    results.add(Buffer.from(a.buffer).toString('base64'))
  }
  assert.equal(results.size,15)
})

test('intentional patch sequences, custom edits, pitch and fallback are distinct',()=>{
  const v=brass(),original=pcm(v)
  selectPreset(v,0)
  const plain=pcm(v)
  assert.deepEqual(original.slice(0,8286),plain.slice(0,8286))
  assert.ok(original.some((x,i)=>x!==plain[i]))
  v.op[0].tl=45
  assert.ok(pcm(v).some((x,i)=>x!==plain[i]))
  assert.notDeepEqual(pcm(v,72,100),pcm(v,60,100))
  v.macros[4].val=[12]
  assert.equal(supported(v),false)
})

test('pointer or key press schedules audio immediately and release starts the tail',()=>{
  const starts=[]
  const ac={currentTime:2,
    createGain:()=>({connect(){},disconnect(){},gain:{setTargetAtTime(){}}}),
    createBuffer:(_,size,rate)=>({getChannelData:()=>new Float32Array(size),duration:size/rate}),
    createBufferSource:()=>({connect(){},start(time){starts.push(time)}})}
  const key=startOpll(ac,{},brass(),69,60,core)
  try{assert.deepEqual(starts,[2])}finally{key.release()}
  key.release()
  assert.equal(starts.length,2)
  assert.ok(starts[1]>2)
})

test('Furnace physical keys cover two rows and leave typing and shortcuts alone',()=>{
  const offset=(code,props={})=>pianoOffset({code,target:{matches:()=>false},...props})
  assert.deepEqual(['KeyZ','KeyS','KeyM','KeyQ','Digit2','KeyW','KeyI','BracketRight'].map(c=>offset(c)),
                   [0,1,11,12,13,14,24,31])
  for(const props of [{ctrlKey:true},{altKey:true},{metaKey:true},{isComposing:true},{target:{matches:()=>true}}])
    assert.equal(offset('KeyZ',props),-1)
  assert.equal(offset('Digit2',{target:{type:'number',matches:()=>false}}),-1)
})
