import {$,clamp} from './roll.js'

// Splitters use the same geometry for pointer drags and keyboard adjustments.
function split(parent,id,title,vertical,read,apply,setting){
 const el=document.createElement('div')
 el.id=id;el.className=vertical?'splitter vertical':'splitter horizontal'
 el.title=title+' · Double-click to reset';el.tabIndex=0
 el.setAttribute('role','separator');el.setAttribute('aria-label',title)
 el.setAttribute('aria-orientation',vertical?'vertical':'horizontal')
 parent.append(el)
 const key=()=> 'studio.layout.'+setting()
 function update(value,save=false){
   const v=Number.isFinite(value)?Math.round(value):null
   apply(v)
   if(save){
     if(v===null)localStorage.removeItem(key())
     else localStorage.setItem(key(),String(v))
   }
 }
 function restore(){
   const v=localStorage.getItem(key())
   update(v===null?null:Number(v))
 }
 const axis=e=>vertical?e.clientX:e.clientY
 let dragging=false
 function begin(e){
   if(e.button||dragging)return
   dragging=true
   e.preventDefault()
   const start=axis(e),size=read(),pointer=e.pointerId!==undefined
   const move=pointer?'pointermove':'mousemove',up=pointer?'pointerup':'mouseup'
   function drag(event){
     if(event.pointerId===e.pointerId)update(size+axis(event)-start)
   }
   function finish(event){
     if(event.type===up&&event.pointerId!==e.pointerId)return
     if(event.type===up)drag(event)
     dragging=false
     el.classList.remove('dragging')
     update(read(),true)
     window.removeEventListener(move,drag,true)
     window.removeEventListener(up,finish,true)
     window.removeEventListener('pointercancel',finish)
     window.removeEventListener('blur',finish)
   }
   el.classList.add('dragging')
   window.addEventListener(move,drag,true)
   window.addEventListener(up,finish,true)
   window.addEventListener('pointercancel',finish)
   window.addEventListener('blur',finish)
   if(pointer&&e.isTrusted)el.setPointerCapture(e.pointerId)
 }
 el.onpointerdown=el.onmousedown=begin
 el.ondblclick=()=>update(null,true)
 el.onkeydown=e=>{
   if(e.key==='Home'){e.preventDefault();update(null,true);return}
   const delta=({ArrowLeft:-1,ArrowRight:1,ArrowUp:-1,ArrowDown:1})[e.key]
   if(delta){e.preventDefault();e.stopPropagation();update(read()+delta*(e.shiftKey?32:8),true)}
 }
 restore()
 return restore
}
function right(root,sidebar,id){
 const editing=()=>!!root.querySelector('.ie-dialog[open]')
 const el=()=>root.querySelector('.ie-dialog[open]')||sidebar
 const restore=split(root,id,'Right sidebar width',true,()=>-el().offsetWidth,value=>{
   const width=editing()?Math.min(590,innerWidth*.48):Math.min(345,Math.max(270,innerWidth*.23))
   root.style.setProperty('--right',clamp(value===null?width:-value,editing()?380:238,Math.max(380,root.clientWidth-480))+'px')
 },()=>id+(editing()?'.instrument':'.inspector'))
 new MutationObserver(restore).observe(root,{childList:true})
 window.addEventListener('resize',restore)
}
export function arrangeDocks(roll){
 const ws=$('.workspace')
 right(ws,$('#inspector'),'rightSplit')
 split($('.strips'),'tracksSplit','Track list width',true,()=>$('#tracks').offsetWidth,value=>{
   ws.style.setProperty('--tracks',clamp(value??innerWidth*.167,134,360)+'px')
 },()=> 'tracks')
 split(ws,'rowsSplit','Arrangement and piano roll heights',false,()=>$('.arrangement').offsetHeight,value=>{
   if(value===null)ws.style.removeProperty('--upper')
   else ws.style.setProperty('--upper',clamp(value,220,Math.max(220,ws.clientHeight-186))+'px')
 },()=> 'rows')
 split($('#roll'),'fxSplit','Pitch FX height',false,()=>-roll.fxHeight,value=>{
   roll.fxSize=value===null?null:-value
   roll.paint()
 },()=> 'fx')
}
export function composeDocks(){
 const root=$('#creation')
 if($('#composeSplit'))return
 right(root,$('#cside'),'composeSplit')
 split(root,'composeRows','Arrangement and step editor heights',false,()=>$('#carr').offsetHeight,value=>{
   if(value===null)root.style.removeProperty('--upper')
   else root.style.setProperty('--upper',clamp(value,140,root.clientHeight-303)+'px')
 },()=> 'composeRows')
 split(root,'composeTracks','Track list width',true,()=>parseFloat(getComputedStyle($('#composeTracks')).marginLeft),value=>{
   root.style.setProperty('--trackWidth',clamp(value??252,156,365)+'px')
 },()=> 'composeTracks')
}
