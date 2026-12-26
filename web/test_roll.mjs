import test from 'node:test'
import assert from 'node:assert/strict'
import {noteBar,slotAt,mapChannel,channelCount,mixMask} from './roll.js'

test('YM2151 has eight selectable rows and no hidden FM9 solo',()=>{
  assert.equal(channelCount('source'),8)
  assert.equal(channelCount('target'),9)
  assert.equal(mapChannel('source',203,204),7)
  assert.equal(mapChannel('target',203,204),8)
  assert.equal(mixMask('source',0,256),0)
  assert.equal(mixMask('target',0,256),255)
  assert.equal(mixMask('source',4,257),254)
})

test('track labels follow instrument changes, including backward seeks',()=>{
  const notes=['brass','guitar','brass'].map((slot,i)=>({slot,baseStart:100+i*80}))
  assert.equal(slotAt([],0),undefined)
  assert.deepEqual([0,179,180,260,201].map(t=>slotAt(notes,t)),['brass','brass','guitar','brass','guitar'])
})

const vibrato={type:'vibrato',start:4410,end:48510,rateHz:6,depthCents:35}

function draw(effects,{x=0,scale=1/147,mini=false,len=400}={}){
  const bars=[],points=[]
  const point=(x,y)=>points.push([x,y])
  const g={moveTo:point,lineTo:point,save(){},restore(){},beginPath(){},stroke(){}}
  const canvas={g,w:400,rect:(x,y,width,h,color)=>{if(color==='mint')bars.push([x,width])}}
  const labelWidth=noteBar(canvas,effects,x,0,len,mini?3:10,scale,'mint',mini)
  return {bars,points,labelWidth}
}

test('plain and non-vibrato notes retain a solid bar',()=>{
  for(const effects of [undefined,[{type:'slide'}],[{type:'bend'}]]){
    assert.deepEqual(draw(effects),{bars:[[0,400]],points:[],labelWidth:400})
  }
})

test('overview and piano roll draw only the six cycles between onset and release',()=>{
  for(const mini of [false,true]){
    const {bars,points,labelWidth}=draw([vibrato],{mini})
    assert.deepEqual(bars,[[0,30],[330,70]])
    assert.equal(labelWidth,30)
    const ys=points.map(p=>p[1])
    assert.equal(ys.filter((v,i)=>v<ys[i-1]&&v<ys[i+1]).length,6)
    assert.equal(ys[0],ys.at(-1))
  }
})

test('zooming scales the onset and rendering stays bounded for offscreen notes',()=>{
  assert.equal(draw([vibrato],{scale:2/147}).labelWidth,60)
  const {points}=draw([{...vibrato,start:0,end:44100*600}],{x:-1e6,scale:1,len:2e6})
  assert.ok(points.length>1&&points.length<500)
  assert.ok(points.every(([x,y])=>x>=-6&&x<=406&&y>=0&&y<=10))
})
