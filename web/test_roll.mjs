import test from 'node:test'
import assert from 'node:assert/strict'
import {Roll,noteBar,slotAt,mapChannel,channelCount,mixMask,zoomWindow,selectChannels,splitUnisons} from './roll.js'

test('Ctrl-selection keeps one active track and separates overlapping unisons',()=>{
  let group=selectChannels([4],4,5,true)
  group=selectChannels(group.channels,group.ch,6,true)
  assert.deepEqual(group,{channels:[4,5,6],ch:6})
  assert.deepEqual(selectChannels(group.channels,6,6,true),{channels:[4,5],ch:5})
  assert.deepEqual(selectChannels([4],4,4,true),{channels:[4],ch:4})
  assert.deepEqual(selectChannels(group.channels,6,1,false),{channels:[1],ch:1})
  const box=(ch,x,midi)=>({ch,x,y:0,len:10,height:12,n:{midi,index:1}})
  const boxes=[box(4,0,60),box(5,3,60),box(6,0,48),box(4,13,60)]
  splitUnisons(boxes)
  assert.deepEqual(boxes.map(b=>[b.y,b.height]),[[0,6],[6,6],[0,12],[0,12]])
})

test('wheel pans, Ctrl zooms time and Alt changes height independently in each pane',t=>{
  const tracks={clientHeight:264,scrollTop:45,style:{setProperty(){}}}
  const saved=globalThis.document
  globalThis.document={querySelector:id=>{assert.equal(id,'#tracks');return tracks}}
  t.after(()=>{if(saved)globalThis.document=saved;else delete globalThis.document})
  const canvas={clientWidth:600,clientHeight:242,getBoundingClientRect:()=>({top:10})}
  const roll=Object.assign(Object.create(Roll.prototype),{
    map:canvas,keys:canvas,mapFrom:0,mapSpan:441000,mapRow:30,from:1000,span:44100,
    high:82,t:{total:441000},s:{ch:0,view:{channels:[{notes:[]}]}},paint(){}
  })
  const wheel={preventDefault(){},currentTarget:canvas,ctrlKey:true,deltaX:0,deltaY:-100,offsetX:300,clientY:110}
  roll.navigate(wheel,true)
  assert.ok(roll.mapSpan<441000)
  assert.equal(roll.mapFrom+roll.mapSpan/2,220500)
  assert.equal(roll.span,44100)
  const mapSpan=roll.mapSpan
  roll.navigate(wheel,false)
  assert.ok(roll.span<44100)
  const span=roll.span
  const pitch=()=>roll.high-Math.floor((110-10-22)*roll.rows/220)
  const before=pitch(),rows=roll.rows
  const vertical={...wheel,ctrlKey:false,altKey:true}
  roll.navigate(vertical,true)
  assert.ok(roll.trackHeight>30)
  assert.ok(Math.abs((tracks.scrollTop+76)/roll.trackHeight-(45+76)/30)<1e-6)
  assert.equal(roll.rows,rows)
  roll.navigate(vertical,false)
  assert.ok(roll.rows<rows)
  assert.equal(pitch(),before)
  assert.equal(roll.span,span)
  assert.equal(roll.mapSpan,mapSpan)
  const pan={...wheel,ctrlKey:false,deltaY:50}
  const {from,mapFrom}=roll
  roll.navigate(pan,true)
  assert.ok(roll.mapFrom>mapFrom)
  assert.equal(roll.from,from)
  roll.navigate(pan,false)
  assert.ok(roll.from>from)
  assert.equal(roll.span,span)
  assert.equal(roll.mapSpan,mapSpan)
})

test('timeline zoom keeps the pointer sample fixed and bounds both ends',()=>{
  const {from,span}=zoomWindow(441000,40000,200000,.5,.75)
  assert.equal(from+span*.75,190000)
  assert.deepEqual(zoomWindow(441000,from,span,2,.75),{from:40000,span:200000})
  assert.deepEqual(zoomWindow(441000,from,span,10,.9),{from:0,span:441000})
  assert.deepEqual(zoomWindow(4000,0,4000,.5,.5),{from:0,span:4000})
  assert.equal(zoomWindow(441000,431000,10000,2,0).from,421000)
})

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
