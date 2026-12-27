import test from 'node:test'
import assert from 'node:assert/strict'
import {readFileSync,existsSync} from 'node:fs'
import createLibVgm from './libvgm.js'
import {renderSong} from './libvgm-core.js'

const m=await createLibVgm()
const root=new URL('../',import.meta.url)
const source=new URL('refs/libvgm/emu/SoundDevs.h',root)

test('WASM exposes every implemented device from the libvgm checkout',()=>{
  const devices=new Map()
  let cores=0
  for(let id=0;id<=255;id++){
    const ptr=m._device_name(id)
    if(!ptr)continue
    const names=[]
    for(let i=0;m._device_core(id,i);i++)names.push(m.UTF8ToString(m._device_core(id,i)))
    assert.ok(names.length&&names.every(Boolean),m.UTF8ToString(ptr))
    devices.set(id,names)
    cores+=names.length
  }
  assert.equal(devices.size,49)
  assert.equal(cores,66)
  assert.deepEqual(devices.get(0x25),['vgsound_emu'])
  if(existsSync(source)){
    const ids=readFileSync(source,'utf8').matchAll(/^#define\s+DEVID_(\w+)\s+(0x[\da-f]+)/gmi)
    for(const [,name,id] of ids){
      assert.ok(devices.has(+id),name)
    }
  }
})

test('successive imports release borrowed memory and stream contiguous stereo blocks',()=>{
  for(const chip of ['ym2151','ym2413']){
    const bytes=readFileSync(new URL('out/Spindizzy_II/01 Arsys Logo/song.'+chip+'.vgm',root))
    assert.throws(()=>renderSong(m,bytes,1).next(),/timeline/)
    let count=0,signal=false
    for(const {at,left,right} of renderSong(m,bytes,251057)){
      assert.equal(at,count)
      assert.equal(left.length,right.length)
      assert.ok(left.length<=32768)
      count+=left.length
      signal||=left.some(Boolean)||right.some(Boolean)
    }
    assert.ok(signal)
    assert.equal(count,251057)
  }
})
