"""Recover consonant energy from a WAV on a strict YM2413 interrupt grid.

Only the waveform and the selected chip stream enter this module. A local
band-power fit is followed by a sequence search over attenuation settings.
All measurements and all audio exports use fresh, uninterrupted replays.
"""
import argparse
from itertools import product
import json
from pathlib import Path
import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfilt

import flow
import flow_metrics
import levels
import replay
import wavefit

SR=replay.RATE
BANDS=np.array([150,1350,2700,4000,6000,11000,20000])
NFFT=1024
CUTS=np.searchsorted(np.fft.rfftfreq(NFFT,1/SR),BANDS)


def compressed(p):
    return 10*np.log10(np.maximum(1e-12,p))


def spectra(x):
    """Power in perceptually relevant bands, with one row per potential lane."""
    y=x-x.mean(axis=-1,keepdims=True)
    w=np.hanning(y.shape[-1])
    s=np.fft.rfft(y*w,NFFT)
    return s*np.sqrt(2/(NFFT*(w@w)))


def bands(s):
    return np.add.reduceat(abs(s)**2,CUTS,axis=-1)[...,:-1]


def detect(x,edges):
    """Find short bursts as well as long, diffuse high-frequency runs."""
    z=sosfilt(butter(2,125,btype='highpass',fs=SR,output='sos'),x)
    span=441
    z=np.pad(z,(span,span+1024))
    v=np.lib.stride_tricks.sliding_window_view(z,span*2)[(edges[:-1]+edges[1:])//2]
    s=spectra(v)
    p=bands(s)
    level=np.sqrt(p.sum(axis=1))
    high=p[:,1:5].sum(axis=1)/np.maximum(1e-12,p.sum(axis=1))
    # Exclude isolated narrow lines. A single overtone in a voiced vowel
    # should not be turned into a consonant.
    ps=abs(s[:,CUTS[0]:CUTS[-2]])**2
    stripe=np.lib.stride_tricks.sliding_window_view(ps,4,axis=1).sum(2).max(axis=1)
    concentration=stripe/np.maximum(1e-12,ps.sum(axis=1))
    mask=(level>max(.0009,x.std()*.018)) & (high>.40) & (concentration<.68)
    for j,(a,b) in enumerate(zip(edges,edges[1:])):
        if b-a<2 or a>=len(x)-1 or np.ptp(x[a:b])<.001:
            mask[j]=False
    # Ignore isolated vowel overtones but keep genuine short, diffuse bursts.
    isolated=mask & ~np.r_[False,mask[:-1]] & ~np.r_[mask[1:],False]
    mask[isolated & ((high<.75) | (concentration>.4))]=False
    return mask,p,concentration


def candidates(lanes,row,target,editable,amount,peak,stripe):
    """Estimate register combinations. The zero-offset path is always available."""
    lv=np.array([int(v) for p,f,v,k in row])
    options=[range(max(0,v-4),min(15,v+2)+1) if editable and gate and f else [v]
             for v,(p,f,_,gate) in zip(lv,row)]
    settings=np.array(list(product(*options)),dtype=int)
    shift=settings-lv
    gain=10**(-3*shift/20)
    s=spectra(lanes)
    # Cross terms include phase cancellation among the participating lanes.
    gram=np.array([(s[:,a:b]@s[:,a:b].conj().T).real for a,b in zip(CUTS,CUTS[1:])])
    p=np.maximum(0,np.einsum('li,bij,lj->lb',gain,gram,gain))
    t=target.sum()+1e-12
    floor=t*.004+1e-12
    target_db=compressed(target+floor)
    err=compressed(p+floor)-target_db
    strength=np.sqrt(target/t)
    weights=(.14+strength)*np.array([.50,.93,1.16,1.14,.80,.35])
    energy=compressed(p.sum(axis=1)+floor)-compressed(t+floor)
    # A small tolerance for underestimation helps avoid a burst of hiss
    # when no ROM output covers a missing target band.
    loss=((err**2)*weights).sum(axis=1)/weights.sum()+.66*energy**2
    loss+=amount*(shift**2).sum(axis=1)
    # Penalize an isolated whistle even if its broad band has the right
    # energy. A short tick spreads the peak, including on a pure carrier.
    if editable:
        bins=abs(np.einsum('ci,ik->ck',gain,s[:,CUTS[0]:CUTS[4]]))**2
        width=max(4,round(NFFT*2.3/lanes.shape[1]))
        integral=np.pad(bins.cumsum(axis=1),((0,0),(1,0)))
        share=(integral[:,width:]-integral[:,:-width]).max(axis=1)/np.maximum(1e-12,bins.sum(axis=1))
        loss+=stripe*np.maximum(0,share-peak-.06)**2
    keep=np.argsort(loss,kind='stable')[:22]
    base=np.flatnonzero(np.all(shift==0,axis=1))[0]
    if base not in keep:
        keep=np.r_[keep,base]
    return settings[keep],gain[keep],loss[keep],np.clip(err[keep],-14,14)


def alternatives(frames,hz,start,mask,edges,original):
    """Audition different carriers on the lane reserved for an existing breath.

    Independent melodic copies are packed into the nine-lane renderer for
    offline trials. Discard any choice that changes the following vowel.
    """
    if len(frames[0])==1:
        return {}
    gate=np.array([row[-1][3] for row in frames])
    releases=np.flatnonzero(gate[:-1] & ~gate[1:])+1
    runs=[]
    for left,right in zip(releases,releases[1:]):
        if right-left>round(.65*hz):
            continue
        ticks=[i for i in range(left+1,right) if frames[i][-1][0] in (4,7)
               and 0<=i-start<len(mask) and mask[i-start]]
        if not ticks or any(not gate[i] for i in range(left+1,right)):
            continue
        a,b=ticks[0]-start,ticks[-1]-start+1
        if not mask[a:b].all():
            continue
        while b<len(mask) and mask[b]:
            b+=1
        if right-start<b:
            runs.append((a,b,ticks))
    if not runs:
        return {}
    choices=[(7,380),(7,650),(7,820),(7,1080),(7,1420),(7,1750),
             (8,1320),(8,2120),(8,3100),(4,1550),(4,2830),(4,4180),
             (6,880),(6,1640),(5,4200),(7,2320),(7,3010),(8,3690)]
    bank={}
    for j in range(0,len(choices),9):
        recipes=choices[j:j+9]
        trial=[[row[-1]]*len(recipes) for row in frames]
        for a,b,ticks in runs:
            for i in ticks:
                # Preserve the actual 06 to 04 noise onset on brighter
                # breaths. Vary the body that follows the onset.
                _,_,v,k=frames[i][-1]
                if frames[i][-1][0]==7:
                    trial[i]=[(p,f,v,k) for p,f in recipes]
        audio=replay.render(hz,trial)
        for index,(a,b,ticks) in enumerate(runs):
            l,r=edges[a],edges[b]
            last=edges[runs[index+1][0]] if index+1<len(runs) else original.shape[1]
            # A change of modulation history can alter the next key-on
            # even when its register stream is identical. Test actual PCM.
            before=edges[runs[index-1][1]] if index else 0
            for u in range(len(recipes)):
                if (not np.array_equal(audio[u,before:l],original[-1,before:l]) or
                        not np.array_equal(audio[u,r:last],original[-1,r:last])):
                    continue
                change={i:trial[i][u] for i in ticks if frames[i][-1]!=trial[i][u]}
                if change:
                    bank.setdefault(a,[]).append((change,l,r,audio[u,l:r].copy()))
    return bank


def restore(x,hz,frames,info,*,amount=.35,motion=.35,seam=90.,stripe=195.,rom=True):
    """Protect the original key trajectory and all unselected samples."""
    pre=info['prefix']
    start=round(pre*hz/SR)
    n=len(frames)-start-hz//10
    times=np.arange(start,start+n+1)*SR//hz
    original=replay.render(hz,frames).astype(float)
    mix=original.sum(axis=0)
    rms=mix[pre:pre+len(x)].std()
    scale=rms/max(x.std(),1e-12)
    mask,ref,peak=detect(x,times-pre)
    ref*=scale**2
    bank=alternatives(frames,hz,start,mask,times,original) if rom else {}
    new=list(frames)
    selected=[]
    trials=0
    rom_trials=rom_edits=0
    # Group by the marked runs, including their immediate fixed neighbors
    # for phase continuity. Even a single short run can qualify.
    boundaries=np.flatnonzero(np.diff(np.r_[False,mask,False].astype(int)))
    def search(begin,end,variant):
        nonlocal trials
        edits,l,r,clip=variant
        if edits:
            original[-1,l:r]=clip
        back=[]
        score=None
        for j in range(begin-1,end+1):
            idx=start+j
            a,b=idx*SR//hz,(idx+1)*SR//hz
            row=frames[idx] if idx not in edits else [*frames[idx][:-1],edits[idx]]
            fragment=original[:,a:b]
            ref_j=ref[np.clip(j,0,n-1)]
            settings,gain,cost,err=candidates(fragment,row,ref_j,begin<=j<end,amount,peak[min(j,n-1)],stripe)
            trials+=len(cost)
            if score is None:
                score=np.zeros(len(cost))
                link=None
            else:
                # A chip interpolation may straddle the write. Approximate
                # its split using the observed original first sample.
                step=(gain@fragment[:,1])[None,:]-prev[:,None,1]
                dv=prev[:,None,1]-prev[:,None,0]
                df=(gain@(fragment[:,2]-fragment[:,1]))[None,:]
                norm=max(1e-16,rms**2*.03,ref_j.sum())
                edge=((step-dv-df)**2)/norm
                old=(fragment[:,1].sum()-mix[a-1])-(mix[a-1]-mix[a-2])-(mix[a+2]-mix[a+1])
                excess=np.maximum(0,edge-old**2/norm)
                penalty=seam*excess
                if j>begin and j<end:
                    penalty+=motion*np.mean((prev_err[:,None,:]-err[None,:,:])**2,axis=2)
                m=score[:,None]+penalty
                link=m.argmin(axis=0)
                score=cost+m.min(axis=0)
            prev=gain@fragment[:,-2:]
            prev_err=err
            back.append((idx,row,settings,link))
        pos=int(np.argmin(score))
        result={}
        for idx,row,settings,link in reversed(back):
            if start+begin<=idx<start+end:
                result[idx]=[(p,f,int(v),gate) for (p,f,_,gate),v in zip(row,settings[pos])]
            if link is not None:
                pos=link[pos]
        return float(score.min()),result
    for begin,end in boundaries.reshape(-1,2):
        win,result=search(begin,end,({},0,0,None))
        for a in range(begin,end):
            if a not in bank:
                continue
            saved=original[-1,times[a]:times[end]].copy()
            for variant in bank[a]:
                score,candidate=search(begin,end,variant)
                rom_trials+=1
                if score<win:
                    win,result=score,candidate
            original[-1,times[a]:times[end]]=saved
        for i,row in result.items():
            new[i]=row
        selected.append([int(begin),int(end)])
    actual=replay.render(hz,new).astype(float)
    changed=0
    for i,(u,v) in enumerate(zip(frames,new)):
        for c,(a,b) in enumerate(zip(u,v)):
            assert a[3]==b[3]
            if a[:2]!=b[:2]:
                assert 0<=i-start<n and mask[i-start]
                rom_edits+=1
            if a[2]!=b[2]:
                assert 0<=i-start<n and mask[i-start]
                changed+=1
    # Compare the exact forward render beyond the interpolator's carry.
    allowed=np.zeros(len(mix),dtype=bool)
    for a,b in selected:
        allowed[times[a]:times[b]+3]=True
    if not np.array_equal(actual[:,~allowed],original[:,~allowed]):
        if rom:
            return restore(x,hz,frames,info,amount=amount,motion=motion,seam=seam,stripe=stripe,rom=False)
        raise ValueError('Register edits affected an unselected interval')
    return new,dict(info,consonant_ticks=int(mask.sum()),runs=selected,
                    level_edits=changed,level_candidates=trials,rom_trials=rom_trials,
                    timbre_edits=rom_edits,unchanged_elsewhere=True)


def fit(x,hz=60,lanes=2):
    frames,info=flow.fit(x,hz,lanes)
    return restore(x,hz,frames,info)


def refine(x,hz,lanes):
    """The original joint precision fit, independent of any lab catalog."""
    frames,info=wavefit.fit(x,hz,lanes,mode='smooth',
                            tuning=dict(edge=80,fine=True,window_ms=27.78))
    first=round(info['prefix']*hz/SR)
    count=len(frames)-first-hz//10
    frames,pred=levels.alternatives(frames,hz,first,count)(400)
    end=(first+count)*SR//hz
    if not np.array_equal(replay.render(hz,frames).sum(0)[:end],pred[:end]):
        raise RuntimeError('Joint refinement disagrees with forward replay')
    return frames,info


def encode(path,base,hz=60,lanes=2,mode='clear'):
    x=wavefit.load(path)
    if mode=='refine':
        frames,info=refine(x,hz,lanes)
    else:
        frames,info=fit(x,hz,lanes)
    audit=replay.export(base,hz,frames)
    _,pcm=wavfile.read(str(base)+'.wav')
    y=pcm[info['prefix']:][:len(x)].astype(float)/32768
    return dict(**audit,**info,**wavefit.metrics(x,y),**flow_metrics.measure(x,y))


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('wav',type=Path)
    ap.add_argument('output',type=Path)
    ap.add_argument('--hz',type=int,default=60)
    ap.add_argument('--lanes',type=int,choices=[1,2,3],default=2)
    ap.add_argument('--mode',choices=['clear','refine'],default='clear')
    args=ap.parse_args()
    if any(Path(str(args.output)+ext).exists() for ext in ('.wav','.vgm','.vgz')):
        ap.error('Choose a new output stem')
    print(json.dumps(encode(args.wav,args.output,args.hz,args.lanes,args.mode),indent=2))
