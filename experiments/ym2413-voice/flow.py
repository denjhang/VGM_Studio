"""Rate-independent peak tracking and history-aware ROM fitting for WAV input."""
from itertools import combinations, groupby, permutations
from pathlib import Path
import argparse
import json
import struct
import subprocess

import numpy as np
from scipy.io import wavfile
from scipy.signal import find_peaks

import flow_metrics
import levels
import replay
import wavefit

HERE=Path(__file__).resolve().parent
SR=replay.RATE


def analyze(x,hz,lanes,start,tracking=1.):
    """Minimize the cost of a sequence of peak assignments over the entire input.

    The spectral grid has a fixed duration even when the IRQ clock changes.
    Use combinations for the dynamic program and assign channel identities
    after backtracking. Phase and the chip spectra are fitted in a second pass.
    """
    nfft=4096
    freq=np.fft.rfftfreq(nfft,1/SR)
    pre=start*SR//hz
    n=(len(x)*hz+SR-1)//SR
    edges=np.arange(start,start+n+1)*SR//hz-pre
    pad=794
    signal=np.pad(x,(pad,pad+1024))
    window=np.hanning(2*pad)
    costs=[]
    previous=None
    paths=[]
    rows=[]
    for a,b in zip(edges,edges[1:]):
        center=(a+b)//2
        local=x[a:b]
        energy=float(np.sqrt(np.mean(local**2))) if len(local) else 0
        quiet=not len(local) or np.max(np.abs(local))<.002
        v=signal[center:center+2*pad]
        mag=abs(np.fft.rfft((v-v.mean())*window,nfft))
        power=mag**2
        high=float(power[freq>=1300].sum()/max(1e-12,power.sum()))
        noisy=(high>.81 and energy<.095 or high>.40 and energy<.025) and not quiet
        k=find_peaks(mag)[0]
        k=k[(freq[k]>60)&(freq[k]<5900)]
        emphasis=np.sqrt(1+(8.4*np.sin(np.pi*freq/SR))**2)
        k=k[np.argsort(-(mag[k]*emphasis[k]))]
        peaks=[]
        for j in k:
            l,m,r=mag[j-1:j+2]
            p=(j+.5*(r-l)/max(1e-12,2*m-l-r))*SR/nfft
            if all(abs(p-z[0])>max(60, .035*p) for z in peaks):
                peaks.append([float(p),float(m*emphasis[j]),float(m)])
            if len(peaks)>=7: break
        if not peaks: peaks=[[150.,1.,1.]]
        while len(peaks)<lanes:
            peaks.append([peaks[-1][0]*1.5,.00001,.00001])
        data=np.array(peaks)
        combo=np.array(list(combinations(range(len(peaks)),lanes)))
        f=np.sort(data[combo,0],axis=1)
        w=data[combo,1]/max(1e-9,data[0,1])
        # Reward distinct bands without requiring a high line on every vowel.
        gain=np.sum(w**1.25,axis=1)
        if lanes>1:
            gain+=.29*np.sum(np.diff(np.log(f),axis=1)>.53,axis=1)*np.min(w,axis=1)**.35
        if previous is None or quiet or rows[-1]['quiet'] or rows[-1]['noise']!=noisy:
            link=np.full(len(f),int(np.argmin(costs)) if len(costs) else 0)
            best=np.zeros(len(f))
        else:
            # Compare unordered sets. A single new line can enter below
            # the others without forcing every existing lane to jump.
            dist=abs(np.log(f[:,None,:,None]/previous[None,:,None,:]))
            price=np.minimum(1.2,(dist/.24)**1.3)
            change=(price.min(axis=2).sum(2)+price.min(axis=3).sum(2))*.5
            transitions=costs[None,:]+tracking*(.38 if noisy else .58)*change
            link=transitions.argmin(axis=1)
            best=transitions.min(axis=1)
        costs=best-gain*60/hz
        costs-=costs.min()
        paths.append((link,f))
        rows.append(dict(quiet=bool(quiet),noise=bool(noisy),rms=energy,
                         hiss=float(power[freq>=6000].sum()/max(1e-12,power.sum())),
                         peaks=[z[0] for z in peaks],
                         amplitudes=[2*z[2]/window.sum() for z in peaks]))
        previous=f
    idx=int(costs.argmin())
    for i in reversed(range(len(paths))):
        link,f=paths[i]
        rows[i]['track']=f[idx].tolist()
        idx=link[idx]
    for i,row in enumerate(rows):
        if i and not row['quiet'] and not rows[i-1]['quiet']:
            before=np.array(rows[i-1]['track'])
            def distance(p):
                return np.minimum(1.5,abs(np.log(p/before))/.25).sum()
            row['track']=list(min(permutations(row['track']),key=distance))
        if row['noise']:
            row['track'].sort()
    return rows


def articulate(plan,hz,lanes,opts):
    """Route one lane through an unvoiced gesture on sufficiently long runs.

    The two registers that select the frequency and the gate stay on the
    regular grid. Both key transitions and envelope recovery consume ticks.
    """
    if lanes==1 or not opts.get('breath',True):
        return
    for noisy,group in groupby(range(len(plan)),lambda i:plan[i]['noise']):
        indices=list(group)
        if not noisy or len(indices)<max(5,round(.067*hz)):
            continue
        a,b=indices[0],indices[-1]+1
        hiss=np.mean([plan[i]['hiss'] for i in indices])
        rms=np.sqrt(np.mean([plan[i]['rms']**2 for i in indices]))
        if a and plan[a-1]['rms']<.03 and not plan[a-1]['quiet']:
            a-=1
        warm=(hz+59)//60
        pre=min(warm,(b-a-3)//2)
        s=a+pre+1
        e=b-pre-1
        if e<=s: continue
        bright=hiss>.045
        noise_count=min(e-s,max(1,round(.027*hz))) if bright else 0
        # A reset is reserved for a breath, never for short weak vowels.
        plan[a]['gesture']=[5,0,15,False]
        for i in range(a+1,s):
            plan[i]['gesture']=[6 if bright else 5,196,15,True]
        level=int(np.clip(np.rint(-20/3*np.log10(max(.0001,rms)*2.4)),7,14))
        for i in range(s,e):
            if i-s<noise_count:
                plan[i]['gesture']=[4,3600,min(15,level+1),True]
            else:
                plan[i]['gesture']=[7,515 if not bright else 620,level,True]
        plan[e]['gesture']=[5,0,15,False]
        for i in range(e+1,b):
            plan[i]['gesture']=[4,514,15,True]


def fit(x,hz=60,lanes=2,options=None):
    hz=replay.check_hz(hz)
    if lanes not in (1,2,3) or not np.max(abs(x)):
        raise ValueError('Use a non-silent input and one to three channels')
    opts=dict(options or {})
    # The shortest periods contain only part of a low-frequency cycle.
    # Give tracked energy more weight and search a wider attenuation range
    # as the available waveform context becomes shorter than 8.33 ms.
    short=min(1.,max(0.,(hz-120)/60))
    opts.setdefault('phase',.31+.23*short)
    opts.setdefault('level',500+200*short if lanes==3 else 400+300*short)
    opts.setdefault('delta',2 if hz>120 or lanes==3 else 1)
    duration=(hz+59)//60
    # Zero pitch keeps the lead-in quiet. The final low frequency sets
    # different carrier phases without a pre-roll whistle.
    prefix=[[(4 if i<duration else 7,0,15,True)]*lanes
            for i in range(duration+round(hz/30))]
    prefix.append([(5,hz*(c+.12)/lanes,15,True) for c in range(lanes)])
    first=len(prefix)
    pre=first*SR//hz
    plan=analyze(x,hz,lanes,first,opts.get('track',1.))
    articulate(plan,hz,lanes,opts)
    cfg=json.dumps(dict(hz=hz,channels=lanes,prefix=prefix,plan=plan,options=opts)).encode()
    size=(first+len(plan))*SR//hz-pre
    target=np.pad(x*opts.get('scale',.48),(0,size-len(x))).astype('<f4')
    buf=struct.pack('<I',len(cfg))+cfg+target.tobytes()
    raw=subprocess.check_output(['node',HERE/'flow.mjs'],input=buf)
    length,=struct.unpack_from('<I',raw)
    result=json.loads(raw[4:4+length])
    frames=result['frames']
    rendered=np.frombuffer(raw[4+length:],dtype='<f4')
    frames+=wavefit.release(frames[-1],hz)
    if not np.array_equal(rendered,replay.render(hz,frames).sum(0)[:len(rendered)]):
        raise RuntimeError('The winning history did not replay continuously')
    if opts['level']:
        frames,pred=levels.alternatives(frames,hz,first,len(plan),delta=opts['delta'])(opts['level'])
        if not np.array_equal(pred[:len(rendered)],replay.render(hz,frames).sum(0)[:len(rendered)]):
            raise RuntimeError('Attenuation optimization disagrees with forward playback')
    # Avoid persistent DC steps from changes of attenuation on parked lanes.
    frames=[[(p,f,15 if not f or not gate else v,gate) for p,f,v,gate in frame]
            for frame in frames]
    return frames,dict(prefix=pre,trials=result['trials'],search_replay_ok=True,
                       noise_ticks=sum(row['noise'] for row in plan))


def encode(path,base,hz=60,lanes=2,options=None):
    x=wavefit.load(path)
    frames,info=fit(x,hz,lanes,options)
    audit=replay.export(base,hz,frames)
    _,pcm=wavfile.read(str(base)+'.wav')
    y=pcm[info['prefix']:][:len(x)].astype(float)/32768
    return dict(**audit,**info,**wavefit.metrics(x,y),**flow_metrics.measure(x,y))


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wav',type=Path)
    parser.add_argument('output',type=Path)
    parser.add_argument('--hz',type=int,default=60)
    parser.add_argument('--lanes',type=int,choices=[1,2,3],default=2)
    args=parser.parse_args()
    if any(Path(str(args.output)+ext).exists() for ext in ('.wav','.vgm','.vgz')):
        parser.error('Choose a new output stem')
    print(json.dumps(encode(args.wav,args.output,args.hz,args.lanes),indent=2))
