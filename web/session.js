const key='vgm-studio.last-song'

export function rememberSong({id,version,comparison}){
  // Follow the working version across external edits. Pin explicit comparisons.
  try{localStorage.setItem(key,JSON.stringify({id,version:comparison?version:null}))}catch{}
}

export async function restoreSong(load){
  let saved
  try{saved=JSON.parse(localStorage.getItem(key))}catch{}
  const id=typeof saved?.id==='string'&&saved.id?saved.id:'01'
  if(Number.isSafeInteger(saved?.version)&&saved.version>0){
    try{return await load(id,true,saved.version)}catch(e){
      if(![400,404,409].includes(e.status))throw e
    }
  }
  try{return await load(id)}catch(e){
    if(id==='01'||![400,404].includes(e.status))throw e
    return load('01')
  }
}
