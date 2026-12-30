"""Additional search profiles for the rate matrix."""
from functools import lru_cache, partial
import subprocess
import ctypes as C
from run import ON, SR, SCALE, MINGW, ROOT, TOOLS, HERE, prime, trial, stream
import numpy as np

EXTRA={
    'block':('Block + AM','All eight blocks and 15 ROMs, including the AM carrier. One pitch register changes.'),
    'plus':('Joint Plus','Block, frequency, 15 ROMs, AM and level. Lower rates favor smoother, sparser writes.'),
    'grid':('Strict grid','Hold each command until the next PCM sample boundary. The chip keeps running during the hold.'),
}

@lru_cache(maxsize=1)
def load_extra():
    libs=[]
    for name in ('blocks','grid'):
        dst=TOOLS/f'pitch-{name}.dll'
        src=HERE/f'{name}.c'
        if not dst.exists() or any(p.stat().st_mtime>dst.stat().st_mtime for p in
            [src,HERE/'phase.c',HERE.parent/'encode.c',ROOT/'refs/libvgm/emu/cores/emu2413.c']):
            subprocess.run([MINGW/'gcc.exe','-O3','-shared','-I',ROOT/'refs/libvgm',src,
                            ROOT/'refs/libvgm/emu/panning.c','-o',dst],check=True)
        lib=C.CDLL(str(dst))
        lib.init_pitch.argtypes=[C.c_int,C.c_int,C.c_void_p]
        libs.append(lib)
    b,g=libs
    i,p,f=C.c_int,C.c_void_p,C.c_float
    b.blocks.argtypes=[i,i,p,p,i,i,p,f,p]
    b.blocks.restype=None
    b.park_blocks.argtypes=[i,i,p,i]
    g.grid.argtypes=[i,i,p,p,i,p]
    g.grid.restype=None
    return b,g

def encode(pcm,hz,mode):
    phase=(1000,720)
    x,y,st=prime(phase)
    b,g=load_extra()
    lib=g if mode=='grid' else b
    if not lib.init_pitch(x,y,st):
        raise RuntimeError('Failed to prepare the auxiliary chip model')
    src=np.ascontiguousarray(pcm*SCALE,dtype=np.float32)
    last=int(np.flatnonzero(pcm)[-1])+1
    out=np.zeros(len(pcm),np.int32)
    shared=(ON,last,st,src.ctypes.data)
    if mode=='grid':
        lib.grid(*shared,hz,out.ctypes.data)
    else:
        more=mode=='plus'
        if more:
            base,tilt={44100:(3.,0.),16000:(5.,.25),11025:(6.,.45),8000:(8.,.7),6000:(10.,1.)}[hz]
        else:
            base,tilt=6.,0.
        prices=np.full(len(pcm),base,np.float32)
        lib.blocks(*shared,6,int(more),prices.ctypes.data,tilt,out.ctypes.data)
    return out[ON:last],phase

def advanced(name,hz,mode,pcm,dest):
    method=partial(encode,hz=hz,mode=mode)
    emit=stream if mode=='grid' else partial(stream,block_model=load_extra()[0])
    return trial(name,mode,method,directory=dest,pcm=pcm,emit=emit)
