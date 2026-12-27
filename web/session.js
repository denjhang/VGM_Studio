const key='vgm-studio.last-song'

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
