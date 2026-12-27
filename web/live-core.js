// Binary event pairs come from VGMPlayer, in output samples at 44.1 kHz.
// The worker and worklet instantiate the same module with fixed memory offsets.
export class Chip {
  constructor(module,words){
    this.opm=words[0]===0x314d504f
    if(words.length<6||words.length%2||(!this.opm&&words[0]!==0x314c504f)||!words[1])throw Error('Invalid FM events')
    const core=this.core=new WebAssembly.Instance(module,{env:Math}).exports
    this.words=words
    this.end=words[1]
    core.init(words[2],words[3])
    this.state=new Uint8Array(core.memory.buffer,core.statePtr(),core.stateSize())
    this.out=new Float32Array(core.memory.buffer,core.output(),(this.opm?16:9)*1024)
    this.pos=0
    this.index=4
  }
  snapshot(){
    return {pos:this.pos,index:this.index,bytes:this.state.slice()}
  }
  restore(frame){
    this.pos=frame.pos
    this.index=frame.index
    this.state.set(frame.bytes)
  }
  render(count,skip=false){
    const {core,words}=this
    const stop=this.pos+count
    let i=this.index
    while(this.pos<stop){
      while(i<words.length&&words[i]<=this.pos){
        const word=words[i+1]
        core.write(this.preview?this.preview.write(word,this.pos):word)
        i+=2
      }
      const next=i<words.length?Math.min(stop,words[i]):stop
      if(skip)core.skip(next-this.pos)
      else core.render(count-(stop-this.pos),next-this.pos)
      this.pos=next
    }
    this.index=i
  }
}
