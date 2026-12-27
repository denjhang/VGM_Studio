// Batch unrelated one-channel experiments on the nine independent ROM voices.
// No user patch writes, rhythm registers, PCM input or post-processing.
import fs from 'node:fs'

const bytes=fs.readFileSync(new URL('../../web/live_opll.wasm',import.meta.url))
const chip=new WebAssembly.Instance(new WebAssembly.Module(bytes),{env:Math}).exports
const block=new Float32Array(chip.memory.buffer,chip.output(),9*1024)
const input=fs.readFileSync(0)
const n=input.readUInt32LE(0), steps=input.readUInt32LE(4), total=input.readUInt32LE(8)
const durations=new Uint32Array(input.buffer,input.byteOffset+12,steps)
const data=input.subarray(12+4*steps)
if(data.length!==n*steps*4)throw Error('Bad sequence size')
const output=new Float32Array(n*total)
for(let i=0;i<n;i+=9){
  chip.init(3579545,1024)
  const lanes=Math.min(9,n-i)
  let pos=0
  for(let j=0;j<steps;j++){
    for(let c=0;c<lanes;c++){
      const k=((i+c)*steps+j)*4
      const lo=data[k],hi=data[k+1],pv=data[k+2],reset=data[k+3]
      if(pv<16)throw Error('Preset 00 is not allowed')
      chip.write(((0x30+c)<<8)|pv)
      chip.write(((0x10+c)<<8)|lo)
      if(reset)chip.write(((0x20+c)<<8)|(hi&15))
      chip.write(((0x20+c)<<8)|hi)
    }
    for(let left=durations[j];left>0;){
      const size=Math.min(1024,left)
      chip.render(0,size)
      for(let c=0;c<lanes;c++)
        output.set(block.subarray(c*1024,c*1024+size),(i+c)*total+pos)
      left-=size
      pos+=size
    }
  }
  if(pos!==total)throw Error('Bad event durations')
}
fs.writeFileSync(1,output)
