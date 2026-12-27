import test from 'node:test'
import assert from 'node:assert/strict'
import {openLog} from './logview.js'

test('Event Editor starts on the first block, loops the song, then honors a shorter selection',async()=>{
  const elements=new Map(),nodes=[]
  const $=s=>{
    if(!elements.has(s))elements.set(s,{classList:{toggle(){}},style:{},clientWidth:0,checked:true})
    return elements.get(s)
  }
  let worker,frame,ctx
  const total=44100,loop=11025
  globalThis.document={body:{append(){}},createElement:()=>({
    setAttribute(){},showModal(){this.open=true},remove(){},querySelector:$
  })}
  globalThis.Worker=class{constructor(){worker=this}postMessage(){}terminate(){}}
  globalThis.ResizeObserver=class{observe(){}disconnect(){}}
  globalThis.requestAnimationFrame=f=>{frame=f;return 1}
  globalThis.cancelAnimationFrame=()=>{frame=null}
  globalThis.fetch=async()=>Response.json({chips:[{name:'YM2151',clock:1}],id:'test',
    events:[],total,loop,region:[0,total],clips:[]})
  globalThis.AudioBuffer=class{
    constructor({length}){this.channels=[new Float32Array(length),new Float32Array(length)]}
    getChannelData(i){return this.channels[i]}
    copyToChannel(src,i,at=0){this.channels[i].set(src,at)}
  }
  globalThis.AudioContext=class{
    constructor(){ctx=this;this.currentTime=0}
    async resume(){}
    close(){}
    createBuffer(n,length){return new AudioBuffer({length})}
    createBufferSource(){
      return {connect(){},disconnect(){},stop(){this.stopped=true},
        start(when,offset){nodes.push(this);this.when=when;this.offset=offset}}
    }
  }
  const dlg=await openLog({file:{name:'test.vgm'}})
  const send=(at,length)=>worker.onmessage({data:{at,left:new Float32Array(length),right:new Float32Array(length)}})
  send(0,32768)
  const pending=$('[data-play]').onclick()
  await Promise.resolve()
  assert.equal(nodes.length,1)
  assert.equal(nodes[0].offset,0)
  send(32768,total-32768)
  await pending
  assert.equal(nodes[1].loop,true)
  assert.equal(nodes[1].loopStart,.25)
  assert.equal(nodes[1].loopEnd,1)
  assert.equal(nodes[1].offset,32768/total)
  ctx.currentTime=nodes[0].when+1.75
  frame()
  assert.match($('.lv-now').textContent,/^0\.250 s/)
  $('[data-play]').onclick()
  assert.ok(nodes.every(n=>n.stopped))
  $('[data-start]').onchange({target:{value:22050}})
  $('[data-end]').onchange({target:{value:33075}})
  await $('[data-region]').onclick()
  assert.equal(nodes[2].loopStart,.5)
  assert.equal(nodes[2].loopEnd,.75)
  assert.ok(frame)
  dlg.onclose()
})
