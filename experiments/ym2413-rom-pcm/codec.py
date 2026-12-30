"""Register-only ROM PCM encoder and minimal non-looping VGM writer."""
import ctypes as C
import gzip
import os
import struct
import subprocess
import wave
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / 'out/YM2413-ROM-PCM'
TOOLS = OUT / 'tools'
TOOLS.mkdir(exist_ok=True, parents=True)
MINGW = Path(os.getenv('MINGW_BIN', r'D:\msys64\mingw64\bin'))
os.environ['PATH'] = str(MINGW) + os.pathsep + os.environ['PATH']
SR, CLOCK = 44100, 3579545
PRIME = [4000,4031,4060,4090,4120,4150,4181,4212,4240]
T1, T2, START = PRIME[0], PRIME[0]+7, 4300
SCALE = 1600
PHASE = (1000, 720)
dll = TOOLS / 'encode.dll'
lib = None

def load():
    global lib
    if lib:
        return lib
    if not dll.exists() or dll.stat().st_mtime < max((HERE/f).stat().st_mtime for f in ('encode.c','smooth.h','holds.h')):
        subprocess.run([MINGW/'gcc.exe','-O3','-shared','-I',ROOT/'refs/libvgm',
                        HERE/'encode.c',ROOT/'refs/libvgm/emu/panning.c','-o',dll],check=True)
    lib = C.CDLL(str(dll))
    lib.coverage.restype = C.c_float
    lib.encode.argtypes = [C.c_int,C.c_int,C.c_void_p,C.c_void_p,C.c_void_p,
                           C.c_int,C.c_int,C.c_float,C.c_void_p]
    lib.encode.restype = None
    lib.smooth.argtypes = lib.encode.argtypes[:-1] + [C.c_float,C.c_void_p]
    lib.smooth.restype = None
    lib.segments.argtypes = lib.smooth.argtypes
    lib.segments.restype = C.c_int
    return lib

def prepare(phase):
    m,c = phase
    # Each seven-tick burst advances eight native samples at block 7.
    # 05 = 2:1 and 06 = 1:2. 171 is the inverse of 3 modulo 512.
    x,y = ((2*m-c)//2*171)%512, ((2*c-m)//2*171)%512
    state = (C.c_int*9)()
    assert load().prepare(T1,T2,START,x,y,state)
    assert tuple(state[:2]) == phase and state[8]==0, list(state)
    return x,y,state

def readwav(path):
    with wave.open(str(path),'rb') as f:
        assert (f.getframerate(),f.getnchannels(),f.getsampwidth()) == (SR,1,2)
        return np.frombuffer(f.readframes(f.getnframes()),'<i2').astype(float)/32768

def savewav(path,x):
    assert np.max(np.abs(x)) < 1
    with wave.open(str(path),'wb') as f:
        f.setparams((1,2,SR,len(x),'NONE',''))
        f.writeframes(np.round(x*32768).astype('<i2').tobytes())

def drum_cost(signal, lite):
    """Price holds from local brightness without filtering the chip target."""
    from scipy.signal import butter, sosfilt
    def envelope(x):
        half=176
        total=np.pad(x.astype(float)**2,(half,half)).cumsum()
        return np.sqrt(np.maximum(0,total[2*half:]-total[:-2*half])/(2*half))
    body=envelope(signal)
    upper=envelope(sosfilt(butter(3,4000,fs=SR,btype='highpass',output='sos'),signal))
    bright=np.minimum(1,upper/(body+1))
    # Keep the changes in bright tails affordable. Do not drive a quiet
    # cymbal toward a long flat hold just because its absolute RMS is low.
    unit=np.minimum(80,9+.32*body) if lite else np.minimum(38,2.1+.11*body)
    return np.square(unit*(1-.52*bright)).astype(np.float32)

def encode(signal, phase=PHASE, stride=1, penalty=0., width=6, shape=.36,
           onset=4410, stop=None, lane=0, smooth=None, span=None):
    x,y,state = prepare(phase)
    assert 1<=width<=12 and 1<=stride<=16
    end = len(signal) if stop is None else stop
    code = np.full(len(signal),0x8f,np.uint8)
    a = np.ascontiguousarray(signal[:end]*SCALE,np.float32)
    # The cost is paid only for a changed byte. Protect the attack for 65 ms.
    if penalty in ('drum','drumLite'):
        cost=drum_cost(a,penalty=='drumLite')
    elif isinstance(penalty,tuple):
        # 20 ms centered RMS. Lower the error budget in quiet passages.
        floor,slope,cap = penalty
        power = np.pad(a.astype(float)**2, (441,441)).cumsum()
        local = np.sqrt((power[882:]-power[:-882])/882)
        cost = np.minimum(cap,floor+slope*local).astype(np.float32)**2
    else:
        cost = np.full(end,penalty**2,np.float32)
    cost[onset:onset+int(.065*SR)] *= .06
    if smooth is None:
        lib.encode(START,end,state,a.ctypes.data,cost.ctypes.data,
                   stride,width,shape,code.ctypes.data)
    else:
        grid,tilt,pole = smooth
        if not 3000<=grid<=SR or not 0<=pole<1 or tilt<0:
            raise ValueError('Invalid smoothing parameters')
        if span:
            if grid!=SR or not lib.segments(START,end,state,a.ctypes.data,cost.ctypes.data,
                                          span,width,tilt,pole,code.ctypes.data):
                raise ValueError('Invalid variable hold configuration or allocation failure')
        else:
            lib.smooth(START,end,state,a.ctypes.data,cost.ctypes.data,
                       grid,width,tilt,pole,code.ctypes.data)
    t=PRIME[lane]
    if lane:
        check=(C.c_int*9)()
        assert lib.prepare(t,t+7,START,x,y,check) and list(check)==list(state)
    code[t:t+7]=0x5f
    code[t+7:t+14]=0x6f
    return code

def vgm(codes,stops,phase=PHASE,dense=False):
    """Write 0x51 commands. Equal timestamps are represented by a single batch."""
    n,voices=codes.shape
    assert len(stops)==voices and 1<=voices<=9 and np.min(codes)>=16
    x,y,_=prepare(phase)
    t,c = np.nonzero(np.ones_like(codes,bool) if dense else
                     np.vstack((np.ones(voices,bool),codes[1:]!=codes[:-1])))
    vals=codes[t,c]
    extra=[]
    for i,stop in enumerate(stops):
        a=PRIME[i]
        for when,addr,value in [(0,0x20,16),(a,0x10,x&255),(a,0x20,30+(x>>8)),
                                (a+7,0x10,y&255),(a+7,0x20,30+(y>>8)),
                                (a+14,0x10,0),(a+14,0x20,16),(stop,0x20,0)]:
            extra.append((when,addr+i,value))
    e=np.array(extra,dtype=np.int64)
    ti=np.r_[t,e[:,0]]
    ix=ti.argsort(kind='stable')
    ti=ti[ix]
    reg=np.r_[c+48,e[:,1]][ix].astype('u1')
    val=np.r_[vals,e[:,2]][ix].astype('u1')
    dt=np.diff(ti,append=n)
    assert ti[0]==0 and ti[-1]<n
    # A quiet release can hold one byte for longer than a 16-bit wait.
    # Keep the write timeline intact, splitting only the delay.
    chunks,rem=divmod(dt,65535)
    sizes=3+chunks*3+(rem>0).astype(int)+2*(rem>16)
    pos=sizes.cumsum()-sizes
    data=np.empty(sizes.sum()+1,'u1')
    data[pos]=0x51
    data[pos+1]=reg
    data[pos+2]=val
    for i in np.flatnonzero(chunks):
        start=pos[i]+3
        data[start:start+3*chunks[i]].reshape(-1,3)[:]=(0x61,255,255)
    wait=pos+3+3*chunks
    small=(rem>0)&(rem<=16)
    data[wait[small]]=0x6f+rem[small]
    long=rem>16
    data[wait[long]]=0x61
    data[wait[long]+1]=rem[long]&255
    data[wait[long]+2]=rem[long]>>8
    data[-1]=0x66
    header=bytearray(256)
    header[:4]=b'Vgm '
    for off,v in [(4,len(data)+252),(8,0x171),(0x10,CLOCK),(0x18,n),(0x34,204)]:
        struct.pack_into('<I',header,off,v)
    stats=dict(writes=len(ix),maxBatch=int(np.bincount(ti).max()),ticks=int((dt>0).sum()),
               laneUpdates=np.bincount(c,minlength=voices).tolist(),
               laneChanges=(1+np.count_nonzero(codes[1:]!=codes[:-1],axis=0)).tolist(),
               addressChanges=int(1+np.count_nonzero(reg[1:]!=reg[:-1])),
               oneTickGaps=int((dt==1).sum()),sameTickGaps=int((dt==0).sum()))
    return bytes(header)+data.tobytes(),stats

def export(path,codes,stops,phase=PHASE,dense=False):
    b,stats=vgm(codes,stops,phase,dense)
    z=gzip.compress(b,compresslevel=9,mtime=0)
    path.with_suffix('.vgm').write_bytes(b)
    path.with_suffix('.vgz').write_bytes(z)
    return dict(stats,vgm=len(b),vgz=len(z))
