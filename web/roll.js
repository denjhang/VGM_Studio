export const colors=['#78e3c1','#79b7ff','#b49bff','#ffb477','#fb859b','#e6d27d','#71d6e7','#b1dc82','#ed91d8']
export const $=s=>document.querySelector(s)
export const clamp=(v,a,b)=>Math.max(a,Math.min(b,v))
export const pitch=n=>n.midi??n.pitch??(25+n.kc-(n.kc>>2)+n.transpose)
export const channelCount=mode=>mode==='source'?8:9
export function selectChannels(channels,ch,i,toggle){
 if(!toggle)return {channels:[i],ch:i}
 if(!channels.includes(i))return {channels:[...channels,i],ch:i}
 if(channels.length===1)return {channels,ch}
 const remaining=channels.filter(c=>c!==i)
 return {channels:remaining,ch:i===ch?remaining.at(-1):ch}
}
// Notes on the same key can overlap in time on different tracks. Split only
// those rows so both notes remain visible and individually clickable.
export function splitUnisons(boxes){
 const pitches=new Map()
 for(const box of boxes){
   const key=pitch(box.n)
   if(!pitches.has(key))pitches.set(key,[])
   pitches.get(key).push(box)
 }
 for(const group of pitches.values()){
   group.sort((a,b)=>a.x-b.x)
   for(let i=0;i<group.length;){
     let end=group[i].x+group[i].len,j=i+1
     const channels=[group[i].ch]
     while(j<group.length&&group[j].x<end){
       const next=group[j++]
       if(!channels.includes(next.ch))channels.push(next.ch)
       end=Math.max(end,next.x+next.len)
     }
     for(;i<j;i++){
       const box=group[i]
       box.height/=channels.length
       box.y+=channels.indexOf(box.ch)*box.height
     }
   }
 }
}
export function mapChannel(mode,y,height){
 const count=channelCount(mode)
 return clamp(Math.floor((y-24)*count/(height-24)),0,count-1)
}
export function mixMask(mode,mute,solo){
 const available=(1<<channelCount(mode))-1
 const active=solo&available
 return (active?~active|mute:mute)&available
}
// The transport uses source samples. Hold the last instrument through release.
export function slotAt(notes,sample){
 let lo=0,hi=notes.length
 while(lo<hi){
   const mid=(lo+hi)>>>1
   if(notes[mid].baseStart<=sample)lo=mid+1
   else hi=mid
 }
 return notes[Math.max(0,lo-1)]?.slot
}
export const name=p=>['C','C♯','D','D♯','E','F','F♯','G','G♯','A','A♯','B'][(p%12+12)%12]+(Math.floor(p/12)-1)
export const stamp=s=>{
 const ms=Math.floor(s/44.1), pad=n=>String(n).padStart(2,'0')
 return pad(Math.floor(ms/60000))+':'+pad(Math.floor(ms/1000)%60)+'.'+String(ms%1000).padStart(3,'0')
}
const left=60, top=22
const fxNames={vibrato:'Vibrato',slide:'Slide',bend:'Bend',pitch:'Pitch'}
const fxColors={vibrato:'#78e3c1',slide:'#ffbc80',bend:'#fb91ad',pitch:'#b49bff'}
function effectText(f,tempo){
 const title=fxNames[f.type]||'Pitch'
 if(f.type==='vibrato')return title+'  '+Number((f.rateHz*tempo).toFixed(2))+' Hz  ±'+Math.round(f.depthCents)+'¢'
 const delta=Math.round(f.type==='bend'?f.deltaCents:f.targetCents??f.deltaCents)
 return delta?title+(f.type==='slide'?' → ':'  ')+(delta>0?'+':'')+delta+'¢':title
}
// The ribbon is a visual cue. Exact, unsmoothed KC/KF steps stay in the FX lane.
// Keep the original hit box, including the gaps between crests and troughs.
export function noteBar({g,w,rect},effects,x,y,len,h,scale,color,mini=false){
 const right=x+len,mid=y+h/2
 const straight=(a,b)=>{
   if(b<=a)return
   rect(a,y,b-a,h,color)
   if(!mini)rect(a,y+h-2,b-a,2,'#00000029')
 }
 let cursor=x,labelWidth=len
 for(const f of effects||[]){
   if(f.type!=='vibrato')continue
   const a=Math.max(cursor,x+f.start*scale),b=Math.min(right,x+f.end*scale)
   if(b-a<3)continue
   straight(cursor,a)
   labelWidth=Math.min(labelWidth,a-x)
   cursor=b
   if(b<0||a>w)continue
   // Respect the source phase when panning. At small scales limit the
   // density so that adjacent oscillations don't merge into a solid bar.
   const period=Math.max(7,44100*scale/f.rateHz)
   const amp=(mini?2.6:h*.37)*clamp(.55+f.depthCents/75,.62,1)
   const taper=Math.min(4,period*.16,(b-a)/4)
   const start=Math.max(a,-6),end=Math.min(b,w+6)
   const steps=Math.ceil((end-start)/Math.min(2,period/16))
   g.save()
   g.strokeStyle=color;g.lineWidth=mini?Math.min(h,2.5):Math.max(1.6,h*.46)
   g.lineJoin='round';g.lineCap='butt'
   g.beginPath()
   for(let j=0;j<=steps;j++){
     const px=start+(end-start)*j/steps
     const fade=Math.min(1,(px-a)/taper,(b-px)/taper)
     const py=mid-amp*fade*Math.sin(2*Math.PI*(px-a)/period)
     if(j===0)g.moveTo(px,py)
     else g.lineTo(px,py)
   }
   g.stroke();g.restore()
 }
 straight(cursor,right)
 return labelWidth
}
// Every line is measured from the same origin. Dropping subdivisions when zoomed
// out must preserve beat positions, including for triplets.
function* ticks(from,to,origin,beat,sub,scale,pulse=1){
 if(!(beat>0&&scale>0))return
 if(sub>pulse&&pulse>1&&sub%pulse===0&&beat*scale/sub<4)sub=pulse
 while(sub>1&&beat*scale/sub<4)sub=sub%2?1:sub/2
 let stride=1
 while(stride*beat*scale<10)stride*=4
 const step=beat*stride/sub
 for(let i=Math.ceil((from-origin)/step);origin+i*step<to;i++){
   yield [origin+i*step,i*stride/sub]
 }
}
function pen(el){
 const w=el.clientWidth,h=el.clientHeight,r=window.devicePixelRatio||1
 if(el.width!==Math.floor(w*r))el.width=w*r
 if(el.height!==Math.floor(h*r))el.height=h*r
 const g=el.getContext('2d')
 g.setTransform(r,0,0,r,0,0);g.clearRect(0,0,w,h)
 g.font='11px Consolas,monospace';g.textBaseline='middle'
 return {g,w,h,rect:(x,y,w,h,color)=>{g.fillStyle=color;g.fillRect(x,y,w,h)},text:(x,y,t,c)=>{g.fillStyle=c;g.fillText(t,x,y)}}
}
export function zoomWindow(total,from,span,factor,anchor){
 const next=Math.min(total,Math.max(4410,span*factor))
 return {span:next,from:clamp(from+clamp(anchor,0,1)*(span-next),0,total-next)}
}
// Work in project samples so dropped frames and tempo changes never accumulate drift.
export function followWindow(mode,p,from,span,total,loop){
 if(mode==='off'||!span||span>=total)return from
 const limit=total-span
 if(loop&&loop[1]-loop[0]<=span&&p>=loop[0]&&p<loop[1]){
   // A short selection should stay still across the loop boundary.
   return clamp(from,Math.max(0,loop[1]-span),Math.min(loop[0],limit))
 }
 if(p<from)return clamp(p-span*.125,0,limit)
 if(p<from+span*.75)return from
 return clamp(p-span*(mode==='page' ? .125 : .75),0,limit)
}
const pitchRanges=new WeakMap()
function pitchRange(notes){
 if(!pitchRanges.has(notes)){
   let lo=Infinity,hi=-Infinity
   for(const n of notes){const p=pitch(n);lo=Math.min(lo,p);hi=Math.max(hi,p)}
   pitchRanges.set(notes,[lo,hi])
 }
 return pitchRanges.get(notes)
}
// Keep the point grabbed inside the thumb under the pointer, including when
// the thumb is wider than the true visible fraction on a long song.
function bindRail(el,move,dragging=()=>{}){
 const vertical=el.classList.contains('vertical')
 const set=value=>{el.value=value;move(+el.value)}
 el.oninput=()=>move(+el.value)
 el.onpointerdown=e=>{
   if(e.button||el.disabled)return
   e.preventDefault()
   const box=el.getBoundingClientRect(),size=parseFloat(el.style.getPropertyValue('--size'))
   const pos=p=>vertical?p.clientY-box.top:p.clientX-box.left
   const travel=(vertical?box.height:box.width)-size
   if(travel<=0)return
   const grab=pos(e)-travel*el.value/el.max,offset=grab>=0&&grab<=size?grab:size/2
   const drag=p=>{if(p.pointerId===e.pointerId)set((pos(p)-offset)*el.max/travel)}
   const end=p=>{
     if(p.pointerId!=null&&p.pointerId!==e.pointerId)return
     if(p.type==='pointerup')drag(p)
     dragging(false)
     window.removeEventListener('pointermove',drag)
     window.removeEventListener('pointerup',end)
     window.removeEventListener('pointercancel',end)
     window.removeEventListener('blur',end)
   }
   if(e.isTrusted)el.setPointerCapture(e.pointerId)
   dragging(true)
   window.addEventListener('pointermove',drag)
   window.addEventListener('pointerup',end)
   window.addEventListener('pointercancel',end)
   window.addEventListener('blur',end)
   drag(e)
 }
 el.onkeydown=e=>{
   const step=vertical?1:Math.max(1,Math.round(el.max/100))
   const next={Home:0,End:+el.max,ArrowDown:+el.value+step,ArrowUp:el.value-step,
     ArrowLeft:el.value-step,ArrowRight:+el.value+step}[e.key]
   if(next!==undefined){e.preventDefault();set(next)}
 }
}
function rail(id,value,visible,total,step=1){
 const el=$(id),max=Math.max(0,total-visible)
 el.disabled=!max
 el.max=max;el.step=step;el.value=value
 const length=el.classList.contains('vertical')?el.clientHeight:el.clientWidth
 el.style.setProperty('--size',clamp(length*visible/total,Math.min(length,22),length)+'px')
}
export class Roll{
 constructor(state,transport,actions){
   this.s=state;this.t=transport;this.a=actions
   this.map=$('#map');this.keys=$('#keys')
   this.span=44100*6;this.from=0;this.high=72;this.drawMode=false
   this.mapMode='smooth';this.rollMode='page'
   new ResizeObserver(()=>this.paint()).observe($('#roll'))
   new ResizeObserver(()=>this.paint()).observe($('#overview'))
   this.bindMap()
   this.bindPiano()
   $('#snap').addEventListener('change',()=>this.paint())
   bindRail($('#scroll'),x=>{this.from=x;this.hold(false);this.paint()},on=>this.hold(false,on))
   bindRail($('#rollY'),y=>{this.high=127-y;this.paintPiano()})
   bindRail($('#mapX'),x=>{this.mapFrom=x;this.hold(true);this.paint()},on=>this.hold(true,on))
   bindRail($('#mapY'),y=>{$('#tracks').scrollTop=y;this.paint()})
   $('#tracks').onwheel=e=>this.navigate(e,true)
 }
 resetMap(){
   this.mapFrom=0;this.mapSpan=null;this.resumeFollow()
   $('#tracks').scrollTop=0
 }
 get notes(){return this.s.view.channels[this.s.ch].notes}
 get origin(){return this.s.origin??0}
 get beat(){return this.s.beatSamples||44100*60/this.s.refBpm}
 get sub(){return +$('#snap').value/4||this.s.subdivision||4}
 get step(){return this.beat/this.sub}
 snap(sample){
   if($('#snap').value==='0')return Math.round(sample)
   return Math.round(this.origin+Math.round((sample-this.origin)/this.step)*this.step)
 }
 get fxLayout(){
   const h=this.keys.clientHeight-top
   const pitch=this.notes.some(n=>n.curve?.length||n.effects?.length)
   const volume=this.t.mode==='target'&&this.notes.some(n=>n.volumeCurve?.length)
   const count=Number(pitch)+Number(volume)
   if(!count||h<84)return {height:0,volume:0}
   const height=Math.min(h-40,Math.max(30*count,this.fxSize??Math.min(60*count,Math.round(h*(count===2 ? .48 : .27)))))
   return {height,volume:volume?Math.round(height/count):0}
 }
 get fxHeight(){return this.fxLayout.height}
 get rows(){
   const h=this.keys.clientHeight-top-this.fxHeight
   if(this.pitchHeight)return clamp(Math.round(h/this.pitchHeight),2,128)
   return clamp(Math.max(8,Math.floor(h/11),Math.min(this.fitRows||0,Math.floor(h/7))),8,128)
 }
 fit(at=this.from){
   const visible=this.s.channels.flatMap(i=>this.s.view.channels[i].notes.filter(n=>n.baseEnd>at&&n.baseStart<at+this.span&&n.baseStart<n.baseEnd))
   const ps=visible.map(pitch).sort((a,b)=>a-b)
   const lo=ps[0]??60,hi=ps.at(-1)??60
   this.fitRows=hi-lo+3
   const rows=this.rows,center=hi-lo<rows?(hi+lo)/2:ps[Math.floor(ps.length/2)]
   this.high=clamp(Math.round(center+(rows-1)/2),rows-1,127)
   this.lastRows=rows
 }
 zoom(f,anchor=(this.t.position-this.from)/this.span){
   Object.assign(this,zoomWindow(this.t.total,this.from,this.span,f,anchor))
   this.hold(false)
   this.paint()
 }
 zoomMap(f,anchor=.5){
   const next=zoomWindow(this.t.total,this.mapFrom,this.mapSpan,f,anchor)
   this.mapFrom=next.from;this.mapSpan=next.span;this.hold(true);this.paint()
 }
 zoomRows(map,f,y){
   if(!this.s.view)return
   if(map){
     const tracks=$('#tracks'),h=tracks.clientHeight-24
     const at=clamp(y==null?h/2:y-24,0,h)
     const row=this.mapRow,anchor=(tracks.scrollTop+at)/row
     this.trackHeight=clamp(row/f,26,Math.max(160,h))
     tracks.style.setProperty('--laneHeight',this.trackHeight+'px')
     tracks.scrollTop=anchor*this.trackHeight-at
   }else{
     const h=this.keys.clientHeight-top-this.fxHeight
     const at=clamp(y==null ? .5 : (y-top)/h,0,1)
     const rows=this.rows
     this.pitchHeight=clamp((this.pitchHeight||h/rows)/f,7,48)
     this.lastRows=this.rows
     this.high=clamp(this.high+Math.floor(at*this.rows)-Math.floor(at*rows),this.rows-1,127)
   }
   this.paint()
 }
 navigate(e,map){
   e.preventDefault()
   if(!this.s.view)return
   const x0=map?0:left,el=map?this.map:this.keys
   const span=map?this.mapSpan:this.span
   const px=e.deltaMode?26:1
   const factor=Math.exp(clamp(e.deltaY*px,-120,120)*.0025)
   if(e.altKey){
     return this.zoomRows(map,factor,e.clientY-el.getBoundingClientRect().top)
   }else if(e.ctrlKey||e.metaKey){
     const anchor=e.currentTarget===el?(e.offsetX-x0)/(el.clientWidth-x0):.5
     if(!map)return this.zoom(factor,anchor)
     return this.zoomMap(factor,anchor)
   }
   const delta=(Math.abs(e.deltaX)>Math.abs(e.deltaY)?e.deltaX:e.deltaY)*px*span/(el.clientWidth-x0)
   if(map)this.mapFrom+=delta
   else this.from+=delta
   this.hold(map)
   this.paint()
 }
 hold(map,dragging){
   const key=map?'mapHold':'rollHold'
   if(dragging===undefined&&this[key]===Infinity)return
   this[key]=dragging?Infinity:this.t.src?performance.now()+2500:0
 }
 resumeFollow(){this.mapHold=this.rollHold=0}
 follow(automatic=false,p=this.t.position,onlyMap=null){
   if(!automatic)this.resumeFollow()
   if(this.anchor!=null||this.drag||!this.s.view)return
   const now=performance.now(),{total,loop,range}=this.t
   const next=(mode,from,span,until)=>automatic
     ?now<until?from:followWindow(mode,p,from,span,total,loop&&range)
     :clamp(p,0,total-span)
   const map=onlyMap===false?this.mapFrom:next(this.mapMode,this.mapFrom,this.mapSpan,this.mapHold)
   const piano=onlyMap===true?this.from:next(this.rollMode,this.from,this.span,this.rollHold)
   const moveMap=map!==this.mapFrom,movePiano=piano!==this.from
   if(!moveMap&&!movePiano)return
   if(movePiano&&(!automatic||this.rollMode==='page'||p<this.from||p>=this.from+this.span))this.fit(piano)
   this.mapFrom=map;this.from=piano
   this.paint(moveMap,movePiano)
 }
 paint(map=true,piano=true){
   if(!this.s.view||!this.keys.clientWidth)return
   const total=this.t.total
   this.span=Math.min(this.span,total)
   this.from=clamp(this.from,0,total-this.span)
   this.mapSpan=Math.min(this.mapSpan||total,total)
   this.mapFrom=clamp(this.mapFrom||0,0,total-this.mapSpan)
   if(map&&this.map.clientWidth)this.paintMap()
   const scale=this.map.clientWidth/this.mapSpan
   $('#region').style.cssText='left:'+(this.from-this.mapFrom)*scale+'px;width:'+this.span*scale+'px'
   if(piano){
     rail('#scroll',this.from,this.span,total,'any')
     this.paintPiano()
   }
   this.cursor()
 }
 paintMap(){
   const total=this.t.total,s=this.s,count=channelCount(this.t.mode)
   const canvas=pen(this.map),{g,w,h,rect,text}=canvas,tracks=$('#tracks')
   const startTime=this.mapFrom,endTime=startTime+this.mapSpan,scale=w/this.mapSpan
   const row=this.mapRow=Math.max(this.trackHeight||26,(h-24)/count),scroll=tracks.scrollTop
   const at=t=>(t-startTime)*scale
   rail('#mapX',startTime,this.mapSpan,total,'any')
   rail('#mapY',scroll,h-24,tracks.scrollHeight-24)
   rect(0,0,w,24,'#171a1f')
   const div=[.01,.02,.05,.1,.2,.5,1,2,5,10,15,30,60,120,300,600].find(v=>44100*v*scale>75)||1200
   const interval=Math.round(div*44100)
   for(let sample=Math.floor(startTime/interval)*interval;sample<endTime;sample+=interval){
     const x=Math.floor(at(sample))
     rect(x,19,1,5,'#ffffff44');text(x+4,12,stamp(sample).slice(0,div<1?9:5),'#8c95a1')
     for(let j=1;j<4;j++)rect(Math.floor(x+44100*div*scale*j/4),20,1,4,'#ffffff30')
   }
   g.save();g.beginPath();g.rect(0,24,w,h-24);g.clip()
   for(let i=0;i<count;i++){
     const y=24+i*row-scroll
     rect(0,y,w,row-1,s.channels.includes(i)?colors[i]+'11':i%2?'#181b20':'#15181e')
   }
   for(const [p,b] of ticks(startTime,endTime,this.origin,this.beat,1,scale)){
     rect(Math.round(at(p)),24,1,h-24,b%4===0?'#ffffff30':'#ffffff14')
   }
   const clip=this.t.range
   if(clip)rect(at(clip[0]),0,(clip[1]-clip[0])*scale,h,'#c0f66a17')
   s.view.channels.slice(0,count).forEach(({notes},i)=>{
     const y=24+i*row-scroll
     if(!notes.length||y>=h||y+row<=24)return
     const [lo,hi]=pitchRange(notes)
     g.globalAlpha=this.t.mask&(1<<i)?.19:1
     for(const n of notes){
       if(n.baseStart>=endTime)break
       if(n.baseStart>=n.baseEnd||n.baseEnd<=startTime)continue
       const x=at(n.baseStart),dy=(hi-pitch(n))/(hi-lo||1)*(row-12)
       const len=Math.max(1,(n.baseEnd-n.baseStart)*scale-.45),height=clamp(row*.101,2.5,5)
       noteBar(canvas,n.effects,x,y+4+dy,len,height,scale,colors[i],true)
       if(this.t.mode==='target'&&n.volumeCurve?.length){
         for(let k=0;k<n.volumeCurve.length;k++){
           const [dt,v]=n.volumeCurve[k]
           const end=n.volumeCurve[k+1]?.[0]??(n.baseEnd-n.baseStart)
           rect(x+dt*scale,y+row-6+(15-v)*.3,Math.max(1,(end-dt)*scale),2,'#ffc575')
         }
       }
       if(len>18)for(const f of n.effects||[]){
         if(f.type==='vibrato')continue
         const start=at(n.baseStart+f.start)
         rect(start,y+4+dy+height,Math.max(1,(f.end-f.start)*scale),1.5,fxColors[f.type]||colors[i])
       }
     }
     g.globalAlpha=1
   })
   if(!clip&&this.t.loopPoint>0&&this.t.loopPoint<total){
     const x=at(this.t.loopPoint)
     rect(x,24,1,h-24,'#ffbc6c99')
     rect(x,24,6,4,'#ffbc6c')
   }
   g.restore()
 }
 paintPiano(){
   if(this.keys.clientWidth<=left||this.keys.clientHeight<=top)return
   const canvas=pen(this.keys),{g,w,h,rect,text}=canvas,s=this.s,c=colors[s.ch]
   const fx=this.fxLayout
   const rows=this.rows,bottom=h-fx.height,row=(bottom-top)/rows
   if(this.lastRows!==rows){
     this.high=clamp(this.high+Math.round((rows-(this.lastRows||rows))/2),rows-1,127)
     this.lastRows=rows
   }
   this.lane=row;this.bottom=bottom
   rail('#rollY',127-this.high,rows,128)
   const handle=$('#fxSplit')
   if(handle){handle.hidden=bottom===h;handle.style.top=bottom+'px'}
   rect(0,0,w,top,'#181b21')
   rect(0,bottom,w,h-bottom,'#11151b')
   for(let i=0;i<rows;i++){
     const p=this.high-i,y=top+i*row,black=[1,3,6,8,10].includes(p%12)
     rect(left,y,w-left,row-1,black?'#12151a':'#1b1e25')
     rect(0,y,left-2,row-1,black?'#343943':'#adb5bf')
     if(black)rect(0,y,37,row-1,'#22262e')
     if(p%12===0||p%12===7||row>16)text(37,y+row/2,name(p),black?'#f1f6fc':'#20232a')
     if(p%12===0)rect(left,y+row-1,w-left,1,'#404550')
   }
   const scale=(w-left)/this.span,beat=this.beat
   const pulse=$('#snap').value==='auto'?s.timing?.subdivision||1:1
   let lastLabel=-Infinity
   for(const [p,b] of ticks(this.from,this.from+this.span,this.origin,beat,this.sub,scale,pulse)){
     const x=Math.round(left+(p-this.from)*scale),bar=b%4===0
     const accent=Math.abs(b*pulse-Math.round(b*pulse))<1e-6
     rect(x,top,1,h-top,bar?'#616a76':Number.isInteger(b)?'#444e5b':accent?'#ffffff22':'#ffffff10')
     if(b>=0&&Number.isInteger(b)&&(beat*scale>38||bar&&x>=lastLabel+42)){
       text(x+4,11,Math.floor(b/4)+1+'.'+(b%4+1),bar?'#e2e5e9':'#939fab')
       lastLabel=x
     }
   }
   text(8,11,'FM '+(s.ch+1),c)
   g.save();g.beginPath();g.rect(left,top,w-left,bottom-top);g.clip()
   this.boxes=[]
   const expressions=[],levels=[],bars=[]
   for(const ch of s.channels)for(const source of s.view.channels[ch].notes){
     const n=this.drag?.note===source?this.drag.next:source
     if(n.baseStart>=n.baseEnd)continue
     const x=left+(n.baseStart-this.from)*scale,y=top+(this.high-pitch(n))*row
     const len=Math.max(2,(n.baseEnd-n.baseStart)*scale-1)
     if(x>w||x+len<left)continue
     const stretch=(n.baseEnd-n.baseStart)/(source.baseEnd-source.baseStart),fxScale=scale*stretch
     if(ch===s.ch&&fx.volume)levels.push({n,x,len,scale:fxScale})
     if(ch===s.ch&&bottom<h&&(n.curve?.length||n.effects?.length)){
       expressions.push({n,x,len,scale:fxScale,stretch})
     }
     if(y<top-.1||y>=bottom-.1)continue
     bars.push({n,ch,x,y,len,fxScale,height:row})
   }
   if(s.channels.length>1)splitUnisons(bars)
   for(const bar of bars){
     const {n,ch,x,y,len,fxScale,height}=bar
     const isSel=ch===s.ch&&s.selected.has(n.index)
     const pad=Math.min(1,height*.12)
     const labelWidth=noteBar(canvas,n.effects,x,y+pad,len,height-2*pad,fxScale,isSel?'#f4ffdc':colors[ch],height<4)
     if(n.attack===false)rect(x,y+pad,Math.min(3,len),height-2*pad,'#1c253599')
     for(const fx of n.effects||[])if(fx.type==='slide'){
       const fxX=x+fx.start*fxScale,fxY=y+height/2
       const toX=x+fx.end*fxScale,toY=fxY-fx.targetCents*row/100
       g.beginPath();g.moveTo(fxX,fxY);g.lineTo(toX,toY);g.lineTo(x+len,toY)
       g.strokeStyle=fxColors.slide;g.lineWidth=2;g.stroke()
       rect(toX-2,toY-2,4,4,fxColors.slide)
     }
     if(labelWidth>32&&height>=10){
       const effect=n.effects?.[0],tag=labelWidth>78&&effect?'  '+(fxNames[effect.type]||'Pitch'):''
       text(x+4,y+height/2,name(pitch(n))+tag,'#152029')
     }
     this.boxes.push(bar)
   }
   g.restore()
   if(bottom<h-fx.volume)this.paintEffects({...canvas,h:h-fx.volume},expressions,c)
   if(fx.volume)this.paintVolume(canvas,levels,h-fx.volume)
 }
 paintVolume({g,w,h,rect,text},notes,y){
   const color='#ffc575',height=h-y
   rect(0,y,w,1,'#46505c');rect(0,y+1,left-2,height-1,'#202630')
   text(2,y+10,'Volume FX',color)
   if(height>=30)text(6,h-8,'0 – 15','#abb7c5')
   g.save();g.beginPath();g.rect(left,y+1,w-left,height-1);g.clip()
   for(const {n,x,len,scale} of notes){
     const curve=n.volumeCurve||[[0,n.volume]],active=!!n.volumeCurve
     const selected=this.s.selected.has(n.index)
     const ink=selected?'#fff2d8':active?color:'#9d8766'
     let prev
     for(let j=0;j<curve.length;j++){
       const [offset,value]=curve[j],a=x+offset*scale
       const b=j+1<curve.length?x+curve[j+1][0]*scale:x+len
       const level=h-4-value*(height-10)/15
       rect(a,level,b-a,h-level,active?'#ffc57521':'#ffc5750b')
       rect(a,level,b-a,active?2:1,ink)
       if(prev!==undefined)rect(a-1,Math.min(prev,level),2,Math.abs(level-prev)+1,ink)
       if(active){
         rect(a-2,level-2,5,5,ink)
         const label=Math.max(a,left)+5
         if(b-label>15)text(label,level<y+16?level+10:level-7,String(value),ink)
       }
       prev=level
     }
     this.boxes.push({x,y,len,height,n,ch:this.s.ch,fx:'volume'})
   }
   g.restore()
 }
 paintEffects({g,w,h,rect,text},notes,color){
   const y=this.bottom,mid=(h+y+14)/2
   let max=25
   for(const {n} of notes)for(const [,cents] of n.curve||[])max=Math.max(max,Math.abs(cents))
   const depth=Math.ceil(max/25)*25,scaleY=(h-mid-3)/depth
   rect(0,y,w,1,'#46505c');rect(0,y+1,left-2,h-y-1,'#202630')
   text(7,y+10,'Pitch FX',color);text(7,mid,'±'+depth+'¢','#abb7c5')
   rect(left,Math.floor(mid),w-left,1,'#3c4755')
   g.save();g.beginPath();g.rect(left,y+1,w-left,h-y-1);g.clip()
   for(const {n,x,len,scale,stretch} of notes){
     const selected=this.s.selected.has(n.index)
     if(selected)rect(x,y+1,len,h-y-1,'#ffffff0d')
     for(const f of n.effects||[]){
       const from=x+f.start*scale,to=x+f.end*scale,fg=fxColors[f.type]||color
       rect(from,y+1,to-from,h-y-1,fg+'12')
       rect(from,y+1,1,h-y-1,fg+'88')
       const label=effectText(f,(this.t.mode==='target'?this.s.tempo:1)/stretch),begin=Math.max(left,from)+5
       if(to-begin>26)text(begin,y+9,g.measureText(label).width+4<to-begin?label:fxNames[f.type],fg)
     }
     // Held KC/KF values change at discrete positions. Draw the staircase under
     // one continuous note and keep selection attached to its attack.
     if(n.curve?.length){
       g.beginPath()
       let lastY=mid
       g.moveTo(x,lastY)
       for(const [offset,cents] of n.curve){
         const at=x+offset*scale
         g.lineTo(at,lastY);lastY=mid-cents*scaleY;g.lineTo(at,lastY)
       }
       g.lineTo(x+len,lastY)
       g.strokeStyle=selected?'#f4ffdc':color;g.lineWidth=1.35;g.stroke()
     }
     this.boxes.push({x,y,len,height:h-y,n,ch:this.s.ch,fx:'pitch'})
   }
   g.restore()
 }
 cursor(){
   const p=this.t.position
   $('#overview .head').style.left=(p-this.mapFrom)/this.mapSpan*100+'%'
   const x=(p-this.from)/this.span
   $('#roll .head').style.left=(x>=0&&x<=1?left+x*(this.keys.clientWidth-left):-10)+'px'
 }
 bindMap(){
   const map=this.map
   const pos=e=>clamp(Math.round(this.mapFrom+this.mapSpan*e.offsetX/map.clientWidth),0,this.t.total-1)
   map.onwheel=e=>this.navigate(e,true)
   map.onpointerdown=e=>{
     if(!this.s.view)return
     const ch=mapChannel(this.t.mode,e.offsetY+$('#tracks').scrollTop,$('#tracks').scrollHeight)
     if(e.offsetY>=24&&(e.ctrlKey||e.metaKey))return this.a.channel(ch,true)
     map.setPointerCapture(e.pointerId)
     this.anchor=pos(e)
     this.anchorChannel=e.offsetY>=24?ch:null
   }
   map.onpointermove=e=>{
     if(this.anchor==null)return
     const z=pos(e)
     this.t.range=[Math.min(this.anchor,z),Math.max(this.anchor,z)]
     this.paint()
   }
   map.onpointerup=e=>{
     if(this.anchor==null)return
     const p=pos(e),r=Math.abs(p-this.anchor)>this.mapSpan*4/map.clientWidth
     const start=r?Math.min(p,this.anchor):p
     const range=r?[start,Math.max(p,this.anchor)]:null
     if(r)this.span=Math.max(4410,range[1]-start)
     this.t.set({range,offset:start,loop:r||this.t.loop})
     this.anchor=null;this.resumeFollow();this.from=clamp(start,0,this.t.total-this.span)
     if(this.anchorChannel!=null)this.a.channel(this.anchorChannel,false,true,start)
     else{this.fit();this.paint()}
   }
   map.onpointercancel=()=>this.anchor=null
 }
 bindPiano(){
   const el=this.keys,tip=$('#tip'),s=this.s
   const pos=e=>Math.round(this.from+(e.offsetX-left)*this.span/(el.clientWidth-left))
   const tone=e=>this.high-Math.floor((e.offsetY-top)/this.lane)
   const hit=e=>e.offsetX>=left&&this.boxes?.find(b=>e.offsetX>=b.x&&e.offsetX<=b.x+b.len&&e.offsetY>=b.y&&e.offsetY<b.y+b.height)
   const add=e=>{
     if(s.comparison||e.offsetY>=this.bottom)return
     const start=clamp(this.snap(pos(e)),0,this.t.total-1),midi=tone(e)
     this.a.add(start,clamp(this.snap(start+this.step),start+1,this.t.total),midi)
   }
   el.ondblclick=e=>{if(!this.drawMode&&!hit(e)&&e.offsetX>=left&&e.offsetY>top)add(e)}
   el.oncontextmenu=e=>{e.preventDefault();const b=hit(e);if(!s.comparison&&b&&!b.fx){this.a.select(b.n,false,b.ch);this.a.remove()}}
   el.onwheel=e=>this.navigate(e,false)
   el.onpointerdown=e=>{
     if(e.button!==0||!s.view)return
     tip.hidden=true
     if(e.offsetX<left){if(e.offsetY>top&&e.offsetY<this.bottom)this.a.audition(tone(e));return}
     if(e.offsetY<top){this.resumeFollow();this.t.set({offset:clamp(pos(e),0,this.t.total-1)});return}
     const b=hit(e)
     if(!b){if(this.drawMode)add(e);else this.a.select(null,false);return}
     this.a.select(b.n,e.shiftKey||e.ctrlKey,b.ch)
     if(s.comparison||b.fx||e.ctrlKey||e.shiftKey)return
     el.setPointerCapture(e.pointerId)
     this.drag={ch:b.ch,x:e.offsetX,y:e.offsetY,resize:b.len>6&&b.x+b.len-e.offsetX<6,note:b.n,next:b.n}
   }
   el.onpointermove=e=>{
     const d=this.drag
     if(!d){
       const b=hit(e)
       el.style.cursor=b?.fx?'pointer':b?(b.len>6&&b.x+b.len-e.offsetX<6?'ew-resize':'grab'):this.drawMode&&e.offsetY<this.bottom?'crosshair':'default'
       tip.hidden=!b
       if(b){
         const n=b.n
         const fx=n.effects?.find(f=>pos(e)-n.baseStart>=f.start&&pos(e)-n.baseStart<=f.end)||n.effects?.[0]
         const detail=b.fx==='volume'?'Volume FX · '+(n.volumeCurve?.map(p=>p[1]).join(' → ')??n.volume):fx?effectText(fx,this.t.mode==='target'?s.tempo:1):n.kc!=null?'KC '+n.kc+'   KF '+n.kf+'   TL '+n.tl:'Drawn note'
         tip.textContent='FM '+(b.ch+1)+' · '+name(pitch(n))+' · '+this.a.label(n.slot)+'\n'+n.baseStart+' – '+n.baseEnd+' samples\n'+detail
         tip.style.left=Math.min(window.innerWidth-260,e.clientX+12)+'px';tip.style.top=Math.min(window.innerHeight-94,e.clientY+12)+'px'
       }
       return
     }
     const n=d.note,dx=e.offsetX-d.x,dy=Math.round((d.y-e.offsetY)/this.lane)
     if(Math.abs(dx)<3&&!dy)return
     const ds=Math.round(dx*this.span/(el.clientWidth-left)),len=n.baseEnd-n.baseStart
     d.next={...n}
     if(d.resize)d.next.baseEnd=clamp(this.snap(n.baseEnd+ds),n.baseStart+1,this.t.total)
     else{
       d.next.baseStart=Math.abs(dx)<3?n.baseStart:clamp(this.snap(n.baseStart+ds),0,this.t.total-len)
       d.next.baseEnd=d.next.baseStart+len
       d.next.midi=clamp(pitch(n)+dy,0,127)
     }
     this.paintPiano()
   }
   el.onpointerleave=()=>tip.hidden=true
   el.onpointercancel=()=>{this.drag=null;this.paintPiano()}
   el.onpointerup=()=>{
     const d=this.drag
     if(!d)return
     this.drag=null
     const n=d.note,m=d.next
     if(m===n||d.ch!==s.ch)return
     const set={}
     if(n.baseStart!==m.baseStart)set.start=m.baseStart
     if(n.baseEnd!==m.baseEnd)set.end=m.baseEnd
     if(pitch(n)!==pitch(m))set.transpose=(n.transpose||0)+pitch(m)-pitch(n)
     if(Object.keys(set).length)this.a.change(n,set)
   }
 }
}
