// One libvgm instance per worker. MemoryLoader borrows its input until close.
export function* renderSong(m,bytes,total){
  if(!bytes.length||bytes.length>32*1024*1024)throw Error('Invalid VGM length')
  const input=m._malloc(bytes.length)
  if(!input)throw Error('Insufficient memory for VGM')
  try{
    m.HEAPU8.set(bytes,input)
    if(m._song_open(input,bytes.length)!==total)throw Error('VGM timeline mismatch')
    const pcm=m._song_pcm()>>>1
    let at=0
    while(at<total){
      const length=Math.min(32768,total-at)
      const left=new Float32Array(length),right=new Float32Array(length)
      for(let i=0;i<length;){
        const n=m._song_render(Math.min(2048,length-i))
        if(!n)throw Error('Incomplete VGM render')
        // ROM uploads can grow memory and replace the typed array.
        const samples=m.HEAP16
        for(let j=0;j<n;j++,i++){
          left[i]=samples[pcm+j*2]/32768
          right[i]=samples[pcm+j*2+1]/32768
        }
      }
      yield {at,left,right}
      at+=length
    }
  }finally{
    m._song_close()
    m._free(input)
  }
}
