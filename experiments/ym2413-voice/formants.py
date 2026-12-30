"""Three melodic channels, either F1/F2/F3 or a harmonic source plus F1/F2."""
import csv
from pathlib import Path

import numpy as np

import replay
from wavefit import release

ROOT = Path(__file__).resolve().parents[2]
# Before harmonic snapping, from kVowels in cli/src/cli/csm2203.cpp.
VOWELS = dict(A=(730,1090,2440), I=(270,2290,3010), U=(300,870,2240),
              E=(530,1840,2480), O=(570,840,2410))
MULT = {6:2, 13:.5}
SR = replay.RATE


def prime(hz, mode, lanes=3):
    """Equal pre-roll length for all controls. Patch IDs are decimal."""
    ticks = hz//6
    recipe = [(5,514,True)]*ticks
    if isinstance(mode, int):
        recipe = [(mode,514,True)]*ticks
    elif mode == 'warm':
        recipe = [(4,514,True)]+[(7,514,True)]*(hz//30)
    elif mode == 'fast':
        recipe = [(7,4200,True),(2,19 if hz==60 else 80,True),(14,80,True),(11,514,True)]
    elif mode in ('quick','rekey'):
        recipe = [(10,4200,True)]*(hz//15)+[(14,4200,True),(11,4200,True)]
        if mode=='rekey':
            recipe += [(11,4200,False)]
    else:
        raise ValueError('Unknown pre-roll')
    recipe = [(recipe[0][0],514,False)]*(ticks-len(recipe)) + recipe
    return [[(p,f,15,on)]*lanes for p,f,on in recipe]


def vowels(hz, mode, glide=False):
    score = prime(hz, mode)
    spans = []
    p = mode if isinstance(mode,int) else 5
    order = 'AIUEO' if not glide else 'AIUEOA'
    for i,symbol in enumerate(order):
        target = np.array(VOWELS[symbol],dtype=float)
        old = np.array(VOWELS[order[i-1]])
        count = hz*3//5
        spans.append(dict(label=symbol, start=len(score)*SR//hz,
                          end=(len(score)+count)*SR//hz, target=target.tolist()))
        for j in range(count):
            t = (j+.5)/count
            if glide:
                # Only one physical attack. Ease between articulations.
                alpha = .5-.5*np.cos(np.pi*min(1,t/.65)) if i else 1
                centers = old+(target-old)*alpha
                amp = 1.2-1.2*np.cos(np.pi*t) if i else 0
                if i==0 and t<.15:
                    amp = (1-t/.15)*10
                if i==len(order)-1 and t>.65:
                    amp += (t-.65)*30
            else:
                centers = target
                amp = max(0, 12-120*t, 110*(t-.78))
            score.append([(p,float(f/MULT.get(p,1)),min(15,round(v+amp)),True)
                          for f,v in zip(centers,(2,3,5))])
    return score+release(score[-1],hz), spans


def measure(x, spans):
    """Find resolved peaks in the full mix, allowing a miss or extra harmonics."""
    out=[]
    for span in spans:
        a=span['start']+SR//5
        y=x[a:a+SR//5].astype(float)
        spec=abs(np.fft.rfft((y-y.mean())*np.hanning(len(y)),SR))**2
        f=np.arange(len(spec))
        total=max(1e-15,spec[65:10001].sum())
        mask=np.zeros(len(f),bool)
        hits=[]
        for goal in span['target']:
            band=abs(f-goal)<=max(.55*110,.06*goal)
            mask |= band
            peak=int(np.argmax(np.where(band,spec,0)))
            relative=10*np.log10(max(1e-15,spec[band].sum()/total))
            resolved=relative>=-18 and spec[peak-1]<spec[peak]>spec[peak+1]
            hits.append(dict(hz=peak if resolved else None, power_db=round(float(relative),2)))
        out.append(dict(**span, peaks=hits, share=round(float(spec[mask].sum()/total),6)))
    valid=[abs(p['hz']-t) for s in out for p,t in zip(s['peaks'],s['target']) if p['hz']]
    return dict(rows=out,share=round(float(np.mean([r['share'] for r in out])),6),
                hits=len(valid),mae=round(float(np.mean(valid)),2) if valid else None)


def speech(hz, language, variant='reed'):
    """The four-band CSV is a score. No source audio is loaded in this path."""
    pattern = {'zh':'zh_ni*.csv','en':'en_hello*.csv'}[language]
    path = next((ROOT/'out/speech/v5/opl3').glob(pattern))
    with path.open(encoding='utf-8-sig') as src:
        rows=list(csv.DictReader(src))
    starts=np.array([int(r['start_sample']) for r in rows])
    end=starts[-1]+int(rows[-1]['period_samples'])
    rng=np.random.default_rng(320)
    lead=prime(hz,'warm')
    # Two narrow lines remain keyed through the whole passage. The first
    # lane can release and re-enter as a rich low source or a noise gesture.
    reed=variant=='reed'
    if reed:
        for row in lead:
            row[0]=(7,130,15,False)
    frames=lead
    marks=[]
    prev=None
    stretch=1.12
    for i in range(round(end*stretch*hz/SR)):
        now=(i+.5)*SR/hz/stretch
        r=rows[max(0,np.searchsorted(starts,now,side='right')-1)]
        tl=np.array([int(r['tl'+str(k)]) for k in range(4)])
        f0=float(r['f0_hz'])*1.32
        centers=[float(r[f'f{k}_hz']) for k in (2,3,4)]
        kind='breath' if int(r['aux']) else ('gap' if min(tl)>=127 else 'vowel')
        if kind!=prev:
            marks.append(dict(start=len(frames)*SR//hz,kind=kind))
            run=0
        if kind=='gap':
            row=[(5,444+127*c,15,True) for c in range(3)]
            if reed:
                row[0]=(7,124,15,False)
        elif kind=='breath':
            # Low G followed by upper-register Flute on the same key.
            # Perturb the brighter lines on the IRQ grid only.
            center=max(1450,min(4050,centers[1]))
            row=[(5,float(center*rng.uniform(.75,1.6)),int(rng.integers(10,14)),True)
                 for _ in range(3)]
            if reed:
                if not run:
                    row[0]=(6,196,15,True)
                else:
                    row[0]=(4,float(rng.uniform(3900,5900)),6 if center>2000 else 8,True)
        else:
            # The lowest logged band carries a nasal/voicing component.
            # Use a harmonic approximation for acoustic F1, F2 and F3.
            F=[max(f0,round(f/f0)*f0) for f in centers]
            levels=np.clip(np.rint((tl[1:]-20)*.25)+[3,4,5],1,15).astype(int)
            row=[(5,f,int(v),True) for f,v in zip(F,levels)]
            if reed:
                base=int(np.clip(round((min(tl[0],tl[1]+2)-20)*.25)+3,2,13))
                if tl[0]<tl[1]:
                    base=max(2,base-2)
                # One real low tick before the voiced key after frication.
                row=[(7,f0,15 if prev=='breath' else base,prev!='breath'), *row[:2]]
        frames.append(row)
        run+=1
        prev=kind
    return frames+release(frames[-1],hz), marks
