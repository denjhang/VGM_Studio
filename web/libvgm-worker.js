import createLibVgm from './libvgm.js'
import {renderSong} from './libvgm-core.js'

self.onmessage=async({data:{id,total}})=>{
  try{
    const [m,response]=await Promise.all([
      createLibVgm(),fetch('/api/log/source?'+new URLSearchParams({id}))
    ])
    if(!response.ok)throw Error('Missing VGM source')
    const bytes=new Uint8Array(await response.arrayBuffer())
    for(const chunk of renderSong(m,bytes,total))
      self.postMessage(chunk,[chunk.left.buffer,chunk.right.buffer])
  }catch(e){
    self.postMessage({error:e.message||'VGM playback failed'})
  }finally{self.close()}
}
