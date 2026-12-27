import test from 'node:test'
import assert from 'node:assert/strict'
import {rememberSong,restoreSong} from './session.js'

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
