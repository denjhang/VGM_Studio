"""Optimize only the existing per-interrupt attenuation of a melodic VGM.

The ROM, F-number, gate, pre-roll and release are fixed. All decisions are
made offline on the original IRQ grid. No gain envelope is applied to audio.
"""
from itertools import product
import json
from pathlib import Path

import numpy as np
import replay
from rate_control import recover
from continuity import evaluate
import wavefit

HERE = Path(__file__).resolve().parent
AUDIO = HERE/'audio'
SR = replay.RATE


def alternatives(frames, hz, first, count, delta=2):
    """Render every adjacent pair of per-lane attenuation offsets.

    Attenuation on this core changes carrier output but not operator phase,
    envelope clocks or modulation. The linear output interpolator carries a
    final sample from the preceding tick. Alternating offsets in both orders
    tabulates that dependency. Verify the resulting PCM after path selection.
    """
    d = 2*delta+1
    size = len(frames[0])
    options = np.array(list(product(range(d), repeat=size)))
    index = np.arange(size)
    def adjust(row, j):
        p,f,v,gate=row
        return p,f,max(0,min(15,v+j-delta)),gate
    trials = []
    for odd, even in product(range(d), repeat=2):
        trials.append([[adjust(row,odd if (i-first)%2 else even) for row in frame]
                       if first<=i<first+count else frame for i,frame in enumerate(frames)])
    result=[]
    batch=9//size
    for i in range(0,len(trials),batch):
        packed=[sum(parts,[]) for parts in zip(*trials[i:i+batch])]
        result.append(replay.render(hz,packed))
    signals=np.concatenate(result).reshape(d,d,size,-1)
    starts=np.arange(first,first+count+1)*SR//hz
    base=signals[delta,delta].sum(0).astype(float)
    def transition(i,a,b,previous):
        bank=signals if i%2==0 else signals.swapaxes(0,1)
        # After the first three samples the output is independent of the
        # preceding volume. Use a complete rendered tick for the fit error.
        body=bank[delta,options,index,a:b].sum(1).astype(float)
        first3=np.zeros((len(options),len(options),3))
        for c in range(size):
            first3+=bank[options[:,c,None],options[None,:,c],c,a:a+3]
        # Prefix and suffix never vary. No artificial target at the onset.
        z=base[a:b]
        step=first3[:,:,0]-previous[:,1,None]
        loss=((step-(previous[:,1]-previous[:,0])[:,None])**2
              +(first3[:,:,1]-first3[:,:,0]-step)**2
              +(first3[:,:,2]-2*first3[:,:,1]+first3[:,:,0])**2)
        local=((body[:,3:]-z[3:])**2).sum(1)
        local+=4*((np.diff(body[:,3:],axis=1)-np.diff(z[3:]))**2).sum(1)
        cost=local[None,:]+((first3-z[:3])**2).sum(2)
        return loss,cost,body[:,-2:].copy()
    def solve(weight):
        # Keep only backpointers. Storing every transition matrix for a
        # long three-channel recording would cost several gigabytes.
        best=np.zeros(len(options))
        links=[]
        previous=np.tile(base[starts[0]-2:starts[0]],(len(options),1))
        for i,(a,b) in enumerate(zip(starts,starts[1:])):
            loss,cost,previous=transition(i,a,b,previous)
            m=best[:,None]+cost+loss*weight
            links.append(m.argmin(0))
            best=m.min(0)
        path=[int(best.argmin())]
        for link in reversed(links):
            path.append(int(link[path[-1]]))
        path.reverse()
        out=list(frames)
        predicted=base.copy()
        for i,(a,b) in enumerate(zip(starts,starts[1:])):
            v,w=path[i:i+2]
            out[first+i]=[adjust(row,j) for row,j in zip(frames[first+i],options[w])]
            bank=signals if i%2==0 else signals.swapaxes(0,1)
            predicted[a:b]=bank[options[v],options[w],index,a:b].sum(0,dtype=float)
        return out,predicted
    return solve


def prepare(name,info):
    frames=recover(AUDIO/(name+'.vgm'),info)
    first=round(info['prefix']*info['hz']/SR)
    count=len(frames)-first-info['hz']//10
    return alternatives(frames,info['hz'],first,count)


if __name__=='__main__':
    import sys
    catalog=json.loads((HERE/'results.json').read_text())['items']
    for name in (sys.argv[1:] or ['zh-fit-120']):
        info=catalog[name]
        hz,pre=info['hz'],info['prefix']
        x=wavefit.load(AUDIO/(info['language']+'-source.wav'))
        solve=prepare(name,info)
        old=solve(0)[1][pre:][:len(x)]
        for weight in (0,25,80,250,600,1600,4000):
            frames,y=solve(weight)
            body=y[pre:][:len(x)]
            stats=wavefit.metrics(x,body)
            print(name,weight,stats['correlation'],stats['spectrum'],
                  evaluate(x,body,hz,prefix_samples=pre)['output']['excess_ppm'],
                  round(float(np.corrcoef(body,old)[0,1]),4),flush=True)
        assert np.array_equal(y[:pre+len(x)],replay.render(hz,frames).sum(0)[:pre+len(x)])
