import test from 'node:test'
import assert from 'node:assert/strict'
import {rememberSong,restoreSong,rememberInstrument,preferredInstrument,lastChannel,versionChain} from './session.js'

test('instrument selection is scoped to a song and channel and survives a changed playhead',()=>{
  const storage=new Map()
  globalThis.localStorage={setItem:(k,v)=>storage.set(k,v),getItem:k=>storage.get(k)}
  const state={id:'08',ch:4,slot:'ch5ins2',view:{voices:{ch5ins1:{},ch5ins2:{}}}}
  rememberInstrument(state)
  assert.equal(lastChannel('08',9),4)
  assert.equal(preferredInstrument(state,'ch5ins1'),'ch5ins2')
  assert.equal(preferredInstrument({...state,ch:1},'ch2ins1'),'ch2ins1')
  assert.equal(preferredInstrument({...state,id:'03'},'ch5ins1'),'ch5ins1')
  delete state.view.voices.ch5ins2
  assert.equal(preferredInstrument(state,'ch5ins1'),'ch5ins1')
})

test('version path follows parents and skips later edits on sibling branches',()=>{
  const rows=[{number:33,baseVersion:26},{number:32,baseVersion:27},{number:27,baseVersion:26},
    {number:26,baseVersion:25},{number:25}]
  assert.deepEqual(versionChain(rows,33).map(v=>v.number),[25,26,33])
  assert.deepEqual(versionChain(rows,32).map(v=>v.number),[25,26,27,32])
})

test('a single-song package opens Zoom Up on first use and after a missing bookmark',async()=>{
  let last
  globalThis.localStorage={getItem:()=>last}
  const load=async id=>{
    if(id!=='02')throw Object.assign(Error('Missing song'),{status:400})
    return id
  }
  assert.equal(await restoreSong(load,async()=>'02'),'02')
  last=JSON.stringify({id:'01',version:4})
  assert.equal(await restoreSong(load,async()=>'02'),'02')
})

test('reload follows the working song and pins an explicit comparison',async()=>{
  let last
  globalThis.localStorage={setItem:(k,v)=>last=v,getItem:()=>last}
  const calls=[],load=async(...args)=>{calls.push(args)}
  await restoreSong(load)
  rememberSong({id:'02',version:30,comparison:false})
  await restoreSong(load)
  rememberSong({id:'u123',version:20,comparison:true})
  await restoreSong(load)
  assert.deepEqual(calls,[['01'],['02'],['u123',true,20]])
  const missing=Object.assign(Error('No longer available'),{status:400})
  await restoreSong(async(...args)=>{calls.push(args);if(args[0]!=='01')throw missing})
  assert.deepEqual(calls.slice(-3),[['u123',true,20],['u123'],['01']])
  await assert.rejects(restoreSong(async()=>{throw Error('offline')}),/offline/)
  last='broken'
  await restoreSong(load)
  assert.deepEqual(calls.at(-1),['01'])
})
