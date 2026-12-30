// A dictionary atom is an entire tick of one evolving OPLL operator pair.
// Both dictionaries use the identical joint magnitude/phase objective.
const plans = new Map()
function plan(n) {
  if (plans.has(n)) return plans.get(n)
  const N = n>512 ? 1024 : 512
  const bins = N/4
  const re = new Float64Array(N), im = new Float64Array(N)
  const index = Uint32Array.from(re,(_,i)=>{
    let r=0
    for(let m=1;m<N;m*=2){ r=r*2+(i&1); i>>=1 }
    return r
  })
  const window = Float64Array.from({length:n},(_,j)=>
    .5-.5*Math.cos(Math.PI*Math.min(1,Math.min(j,n-1-j)*8/n)))
  const cos = re.map((_,i)=>Math.cos(-2*Math.PI*i/N))
  const sin = re.map((_,i)=>Math.sin(-2*Math.PI*i/N))
  const weight = re.slice(0,bins).map((_,k)=>1+Math.min(1.7,k*44100/N/1600))
  function fft(x) {
    re.fill(0); im.fill(0)
    for(let j=0;j<n;j++) re[index[j]]=x[j]*window[j]
    for(let h=1;h<N;h*=2){
      for(let j=0;j<N;j+=h*2) for(let k=0;k<h;k++){
        const a=j+k,b=a+h,t=k*N/(h*2)
        const u=re[b]*cos[t]-im[b]*sin[t],v=re[b]*sin[t]+im[b]*cos[t]
        re[b]=re[a]-u; im[b]=im[a]-v
        re[a]+=u; im[a]+=v
      }
    }
    const z=new Float32Array(3*bins)
    for(let k=0;k<bins;k++){
      const r=re[k]*weight[k], i=im[k]*weight[k]
      z[3*k]=r; z[3*k+1]=i; z[3*k+2]=Math.sqrt(r*r+i*i)
    }
    return z
  }
  plans.set(n,fft)
  return fft
}

const gain = Array.from({length:16},(_,v)=>10**(-3*v/20))
const phase = .34
export function choose(target,bank,n,previous){
  const fft=plan(n), ref=fft(target), mix=new Float32Array(ref.length)
  const selected=bank.map(()=>null), ids=bank.map((_,c)=>c)
  for(const rows of bank) for(const a of rows){
    const z=a.z=fft(a.x)
    let norm=1e-12
    for(let j=2;j<z.length;j+=3) norm+=z[j]*z[j]
    a.norm=norm
  }
  function update(b,s){
    const z=b.a.z,g=gain[b.v]*s
    for(let j=0;j<mix.length;j+=3){
      mix[j]+=g*z[j]; mix[j+1]+=g*z[j+1]
      mix[j+2]=Math.sqrt(mix[j]**2+mix[j+1]**2)
    }
  }
  function search(cs){
    let best=Infinity, result
    for(const c of cs){
      const [prevP,prevF]=previous[c]
      for(const a of bank[c]){
        const z=a.z
        let amp=0,time=0
        for(let j=0;j<z.length;j+=3){
          amp+=(ref[j+2]-mix[j+2])*z[j+2]
          time+=(ref[j]-mix[j])*z[j]+(ref[j+1]-mix[j+1])*z[j+1]
        }
        const opt=((1-phase)*amp+phase*time)/a.norm
        const center=Math.max(0,Math.min(15,Math.round(-20/3*Math.log10(Math.max(opt,.001)))))
        const jump=Math.abs(a.f-prevF)/prevF
        const penalty=(jump<.045 && a.p===prevP) ? -.045 : jump>.3 ? .02 : 0
        for(let v=Math.max(0,center-1);v<=Math.min(15,center+1);v++){
          const g=gain[v]
          let mag=0
          for(let j=0;j<z.length;j+=3){
            const r=mix[j]+g*z[j],i=mix[j+1]+g*z[j+1]
            const e=Math.sqrt(r*r+i*i)-ref[j+2]
            mag+=e*e
          }
          const cost=(1-phase)*mag+phase*g*(g*a.norm-2*time)+penalty*g*g*a.norm
          if(cost<best){best=cost;result={c,a,v}}
        }
      }
    }
    selected[result.c]=result
    update(result,1)
  }
  for(const _ of ids) search(ids.filter(c=>!selected[c]))
  for(const c of ids){ update(selected[c],-1); search([c]) }
  return selected.map(({a,v})=>[a.p,a.f,v,true])
}
