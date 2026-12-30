"""Frequency-driven PCM from one YM2413 melodic channel. No SID or host audio."""
import sys, ctypes as C, gzip, json, struct, subprocess
from pathlib import Path
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parent))
from build import metrics, signals, replay, GAIN
from codec import ROOT, OUT, TOOLS, MINGW, readwav, savewav, SR, SCALE, CLOCK
import numpy as np
D=OUT/'digifm'
ON=4410
DLL=TOOLS/'pitch.dll'
lib=None

def load_pitch():
    global lib
    if lib:return lib
    if not DLL.exists() or any(p.stat().st_mtime>DLL.stat().st_mtime for p in
              (HERE/'phase.c',HERE.parent/'encode.c',ROOT/'refs/libvgm/emu/cores/emu2413.c')):
        subprocess.run([MINGW/'gcc.exe','-O3','-shared','-I',ROOT/'refs/libvgm',HERE/'phase.c',
                        ROOT/'refs/libvgm/emu/panning.c','-o',DLL],check=True)
    lib=C.CDLL(str(DLL))
    i,f,p=C.c_int,C.c_float,C.c_void_p
    lib.init_pitch.argtypes=[i,i,p]
    lib.pitch.argtypes=[i,i,p,p,i,i,i,i,i,i,f,f,p]
    lib.pitch.restype=None
    lib.park.argtypes=[i,i,p,i]
    return lib

def prime(phase):
    m,c=phase
    assert not ((m|c)&1) and 0<=m<1024 and 0<=c<1024
    x,y=((2*m-c)//2*171)%512,((2*c-m)//2*171)%512
    st=(C.c_int*9)()
    if not load_pitch().init_pitch(x,y,st) or tuple(st[:2])!=phase:
        raise RuntimeError(f"Could not prepare pitch model at {phase}: {list(st)}")
    return x,y,st

def search(a,roms,vol=0,width=6,stride=4,highest=511,pattern=0,price=0.,shape=.1,phase=(0,0)):
    x,y,st=prime(phase)
    assert 0<width<=24 and stride>0 and 0<=highest<=511 and -1<=vol<=15
    data=np.ascontiguousarray(a*SCALE,dtype=np.float32)
    out=np.zeros(len(a),np.int32)
    last=np.flatnonzero(a)[-1].item()+1
    assert ON<last<=len(a)-1000
    assert set(roms) and set(roms)<=set(ROMS)
    # A sustain preset must be available on every envelope boundary.
    stable={1,4,5,6,7,8,9}
    if pattern:
        assert {(pattern>>(4*i))&15 for i in range(4)} <= (set(roms)&stable)
    assert set(roms)&stable
    mask=sum(1<<i for i in set(roms))
    load_pitch().pitch(ON,last,st,data.ctypes.data,mask,vol,width,stride,highest,pattern,price,shape,out.ctypes.data)
    return out[ON:last],phase

def stream(words,phase,n,block_model=None):
    x,y,_=prime(phase)
    prefix=[(0,48,143),(0,32,16)]
    if x or y:
        for t,j,f in [(4000,5,x),(4007,6,y),(4014,8,0)]:
            prefix.extend([(t,48,16*j+15),(t,16,f&255),(t,32,30+(f>>8) if j!=8 else 16)])
    t0=ON+len(words)
    # The first event at the onset configures ROM and pitch together.
    # After the source falls silent, park and attenuate, then release the key.
    words=np.ascontiguousarray(words,np.int32)
    park=block_model.park_blocks if block_model is not None else load_pitch().park
    f=park(phase[1],ON,words.ctypes.data,len(words))
    assert t0+8<n-1000 and 0<=f<=511
    suffix=[(t0,48,143),(t0,16,f&255),(t0,32,30+(f>>8)),(t0+8,16,0),(t0+8,32,16),(n-1000,32,0)]
    events=[np.array(prefix+suffix,dtype=np.int64)]
    block=words>>17 if block_model is not None else 7
    for reg,v,old in [(48,(words>>9)&255,143),(16,words&255,0),(32,16+2*block+((words>>8)&1),16)]:
        at=np.flatnonzero(np.diff(v,prepend=old))
        events.append(np.column_stack((at+ON,np.full(len(at),reg),v[at])))
    events=np.vstack(events)
    t,r,v=events[events[:,0].argsort(kind='stable')].T
    gap=np.diff(t,append=n)
    chunks,rem=divmod(gap,65535)
    sizes=3+3*chunks+(rem>0)+2*(rem>16)
    pos=sizes.cumsum()-sizes
    b=np.empty(sizes.sum()+1,'u1')
    b[pos]=0x51;b[pos+1]=r;b[pos+2]=v
    for i in np.flatnonzero(chunks):
        a=pos[i]+3
        b[a:a+3*chunks[i]].reshape(-1,3)[:]=(0x61,255,255)
    p=pos+3+3*chunks
    lo=(rem>0)&(rem<=16);hi=rem>16
    b[p[lo]]=0x6f+rem[lo]
    b[p[hi]]=0x61;b[p[hi]+1]=rem[hi]&255;b[p[hi]+2]=rem[hi]>>8
    b[-1]=0x66
    header=bytearray(256)
    header[:4]=b'Vgm '
    for off,value in [(4,252+len(b)),(8,0x171),(0x10,CLOCK),(0x18,n),(0x34,204)]:
        struct.pack_into('<I',header,off,value)
    return bytes(header)+b.tobytes(),dict(writes=len(t),writesSec=len(t)*SR/n,
        activeSec=len(words)/SR,countRegs=[int((r==k).sum()) for k in (16,32,48)])

def trial(name,mode,method,directory=D,pcm=None,emit=stream,**kwargs):
    tracks,timing=signals(name)
    a=tracks[0]
    path=directory/name/mode
    path.parent.mkdir(exist_ok=True,parents=True)
    words,phase=method(a if pcm is None else pcm,**kwargs)
    assert len(words)==np.flatnonzero(a)[-1]+1-ON
    payload,counts=emit(words,phase,len(a))
    zipped=gzip.compress(payload,compresslevel=9,mtime=0)
    path.with_suffix('.vgm').write_bytes(payload)
    path.with_suffix('.vgz').write_bytes(zipped)
    wav=path.with_suffix('.wav')
    log=replay(path,'.vgm',wav)
    assert log['frames']==len(a) and not log['railSamples']
    before=wav.read_bytes()
    replay(path,'.vgz',wav)
    assert wav.read_bytes()==before
    b=readwav(wav)
    row=dict(id=name,mode=mode,**counts,vgm=len(payload),vgz=len(zipped),phase=phase,**metrics(a,b,timing))
    print(name,mode,'SNR %.2f attack %.2f DC %.1f stop %.1f'%(row['snr'],row['attack'],row['dc']*32768,row['postStopPeakDb']),counts['countRegs'],len(zipped),flush=True)
    return row

def direct(a):
    last=np.flatnonzero(a)[-1]+1
    unsigned=np.rint((a[ON:last]+1)*127.5).astype(np.int32)
    return (0x40<<9)|unsigned,(0,0)

CASES={'sgm-kick':'SGM · Kick','sgm-snare':'SGM · Snare','sgm-closedhat':'SGM · Closed hi-hat',
       'fluid-piano':'Fluid · Piano','sgm-guitar':'SGM · Electric guitar','fluid-bass':'Fluid · Bass'}
ROMS=[i for i in range(1,16) if i!=12]
MODES={
 'hybrid':('Hybrid','Fourteen ROMs, variable attenuation and eight possible pitches. Write cost 6.',
            dict(roms=ROMS,vol=-1,stride=64,price=6)),
 'light':('Hybrid Lite','Four possible pitches and a higher write cost of 10 for smaller VGZ files.',
           dict(roms=ROMS,vol=-1,stride=128,price=10)),
 'fine':('Hybrid Fine','Eight pitches with finer phase steps. Write cost 3, with the same starting phases as Pitch disabled.',
         dict(roms=ROMS,vol=-1,stride=73,price=3,phase=(1000,720))),
 'pitch':('Pitch + ROM','Attenuation locked at 0. Search 64 pitches and fourteen ROMs.',
          dict(roms=ROMS,vol=0,stride=8,price=4)),
 'low':('Low byte + ROM','Attenuation locked at 0. Only the low pitch byte and the ROM number can change.',
        dict(roms=ROMS,vol=0,stride=16,highest=255,price=4)),
 'frozen':('Pitch disabled','Same starting phases, search and write cost as Hybrid Fine. No pitch changes allowed.',
           dict(roms=ROMS,vol=-1,highest=0,phase=(1000,720),price=3)),
 'rom':('ROM only','Both pitch and attenuation are fixed. Only the ROM number can change.',
        dict(roms=ROMS,vol=0,highest=0,phase=(1000,720),price=4)),
 'pure':('Pitch only','Fixed ROM 04 and attenuation 0. Search the next frequency using both operator phases.',
         dict(roms=[4],vol=0,width=7,stride=4,phase=(512,0))),
 'direct':('Direct byte','Unsigned 8-bit PCM goes straight to the low pitch byte. Fixed ROM 04 and attenuation 0.',None),
 'pulse':('Pulse density','Two ROMs (03 and 08) at zero frequency and fixed attenuation. Error feedback controls pulse density.',
           dict(roms=[3,8],vol=0,highest=0,phase=(256,372),shape=.94)),
}
BAD=('rom','direct','pure','pulse')

def previous(name):
    return 'drumLite' if name in ('sgm-kick','sgm-snare','sgm-closedhat') else 'adaptive'

def extra_cores(name,mode,a,timing,vgm):
    stats={}
    for core in ('mame','nuked'):
        wav=D/name/(mode+'-'+core+'.wav')
        log=replay(vgm,'.vgz',wav,core)
        stats[core]=dict(rails=log['railSamples'],**metrics(a,readwav(wav),timing))
    return stats

if __name__=='__main__':
    from rates import main
    main()
