const key='vgm-studio.last-song'

// The playback cursor and the user's editing target have separate lifetimes.
export function rememberInstrument({id,ch,slot}){
  if(!slot)return
  try{
    localStorage.setItem('vgm-studio.voice.'+id+'.'+ch,slot)
    localStorage.setItem('vgm-studio.channel.'+id,String(ch))
  }catch{}
}
export function lastChannel(id,count){
  try{
    const ch=Number(localStorage.getItem('vgm-studio.channel.'+id))
    if(Number.isInteger(ch)&&ch>=0&&ch<count)return ch
  }catch{}
  return 0
}
export function preferredInstrument({id,ch,view},fallback){
  try{
    const slot=localStorage.getItem('vgm-studio.voice.'+id+'.'+ch)
    if(slot&&Object.hasOwn(view.voices,slot)&&
       (slot.startsWith('ch'+(ch+1)+'ins')||view.channels[ch].notes.some(n=>n.slot===slot)))return slot
  }catch{}
  return fallback
}

export function versionChain(versions,number){
  const byId=new Map(versions.map(row=>[row.number,row]))
  const chain=[]
  while(byId.has(number)){
    const row=byId.get(number)
    chain.push(row)
    byId.delete(number)
    number=row.baseVersion
  }
  return chain.reverse()
}

export function rememberSong({id,version,comparison}){
  // Follow the working version across external edits. Pin explicit comparisons.
  try{localStorage.setItem(key,JSON.stringify({id,version:comparison?version:null}))}catch{}
}

export async function restoreSong(load,firstSong=async()=>'01'){
  let saved
  try{saved=JSON.parse(localStorage.getItem(key))}catch{}
  if(typeof saved?.id!=='string'||!saved.id)return load(await firstSong())
  const id=saved.id
  if(Number.isSafeInteger(saved?.version)&&saved.version>0){
    try{return await load(id,true,saved.version)}catch(e){
      if(![400,404,409].includes(e.status))throw e
    }
  }
  try{return await load(id)}catch(e){
    if(![400,404].includes(e.status))throw e
    const fallback=await firstSong()
    if(fallback===id)throw e
    return load(fallback)
  }
}
