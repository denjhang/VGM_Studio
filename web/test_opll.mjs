import test from 'node:test'
import assert from 'node:assert/strict'
import {readFileSync} from 'node:fs'
import {chipVoice,supported,startOpll,fixedNoteMidi,fixedPitch} from './opll.js'
import {instrumentWriter,pianoOffset,selectPreset} from './instrument.js'

const core=new WebAssembly.Module(readFileSync(new URL('./opll.wasm',import.meta.url)))

test('live edits serialize, skip superseded states and save an undo during a pending save',async()=>{
  const writes=[],original={target:{fb:1},source:{name:'Original'}}
  let done
  const editor=instrumentWriter(original,async patch=>{
    writes.push(patch)
    if(writes.length===1)await new Promise(resolve=>done=resolve)
  },assert.fail)
  const v=structuredClone(original)
  v.target.fb=2
  const first=editor.push(v)
  v.target.fb=3
  editor.push(v)
  editor.push(original)
  assert.equal(editor.pending,true)
  done()
  assert.equal(await first,true)
  assert.deepEqual(writes,[{target:{fb:2}},{target:{fb:1}}])
  assert.equal(editor.pending,false)
  await editor.push(original)
  assert.equal(writes.length,2)
})

test('closing flushes typing and a failed save leaves a retryable edit',async()=>{
  const original={target:{name:'Pluck'}},errors=[]
  let count=0
  const editor=instrumentWriter(original,async patch=>{
    assert.equal(patch.target.name,'Pluck 2')
    if(!count++)throw Error('conflict')
  },error=>errors.push(error.message))
  editor.push({target:{name:'Pluck '}},500)
  editor.push({target:{name:'Pluck 2'}},500)
  assert.equal(await editor.flush(),false)
  assert.equal(editor.pending,true)
  assert.deepEqual(errors,['conflict'])
  assert.equal(await editor.flush(),true)
  assert.equal(editor.pending,false)
  assert.equal(count,2)
})

test('editing a held key changes the running chip without restarting its sequence',()=>{
  const v=brass()
  selectPreset(v,14)
  const first=chipVoice(core,structuredClone(v),60),second=chipVoice(core,structuredClone(v),60)
  const a=new Float32Array(1024),b=new Float32Array(1024)
  first.fill(a);second.fill(b)
  assert.deepEqual(a,b)
  selectPreset(v,10)
  first.update(v)
  first.fill(a);second.fill(b)
  assert.notDeepEqual(a,b)
  first.release()
  first.update(v)
})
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

test('the Paradise noise sequence uses the same YM2413 words on every audition key',()=>{
  const v=brass()
  v.name='White Noise SD-note:G3-noteoff:6'
  v.opllPreset=6
  v.macros[0].val=[13,13,12,11,10,0]
  v.macros[1].val=[0,58,59]
  v.macros[3].val=[6,4,4]
  v.macros[3].speed=1
  const root=fixedNoteMidi(v)
  assert.equal(root,55)
  assert.deepEqual(v.macros[1].val.map(d=>{
    const {block,fnum}=fixedPitch(root+d)
    return [block,fnum]
  }),[[3,258],[7,460],[7,487]])
  const ref=pcm(v,55,4972)
  assert.ok(ref.some(x=>x!==0))
  for(const key of [36,60,69,84])assert.deepEqual(pcm(v,key,4972),ref)
  for(const [note,expected] of [['C-4',60],['F#8',114],['Bb4',70],['G9',127],['A9',undefined]]){
    assert.equal(fixedNoteMidi({...v,name:'Kit-note_'+note+'-vol:12'}),expected)
  }
  assert.equal(fixedNoteMidi({...v,type:33}),undefined)
  delete v.name
  assert.notDeepEqual(pcm(v,55),pcm(v,60))
})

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
