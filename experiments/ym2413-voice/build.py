"""Rebuild the listening set, full-file traces, plots and tables."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import hashlib
import json
import os

import numpy as np
from scipy.io import wavfile
from PIL import Image

import formants
import coverage
import replay
import segments
import wavefit

HERE=Path(__file__).resolve().parent
AUDIO=HERE/'audio'
SR=replay.RATE


def test_signal():
    """Three simultaneous nonmusical frequency sweeps with independent envelopes."""
    t=np.arange(int(SR*1.5))/SR
    x=np.sin(2*np.pi*(220*t+180*t*t))*(.45+.2*np.cos(16*t))
    x+=np.sin(2*np.pi*(1850*t-390*t*t)+.4)*(.30+.2*np.sin(12*t))
    x+=np.sin(2*np.pi*(2800*t+55*np.sin(5*t))+.87)*(.22+.15*np.cos(20*t))
    x*=np.minimum(1,np.minimum(t,1.5-t)*14)
    wavfile.write(AUDIO/'sweep-source.wav',SR,np.rint(22000*x/abs(x).max()).astype('<i2'))
    # Synthetic voiced excitation with gliding resonance and vibrato. This
    # reference has no YM2413 parameters. Both encoders only receive the WAV.
    t=np.arange(int(SR*1.8))/SR
    F0=176+27*np.sin(np.pi*t/1.8)+5*np.sin(2*np.pi*5.3*t)
    phase=2*np.pi*np.cumsum(F0)/SR
    bend=.5-.5*np.cos(2*np.pi*t/1.8)
    x=np.zeros_like(t)
    for h in range(1,29):
        f=F0*h
        gain=(.75+3.7*np.exp(-.5*((f-740+445*bend)/135)**2)
              +4*np.exp(-.5*((f-1100-1150*bend)/170)**2)
              +2.7*np.exp(-.5*((f-2610-320*bend)/195)**2))
        x+=h**(-.85)*gain*np.sin(h*phase+.12*h**2)
    x*=np.clip(np.minimum(t,1.8-t)*10,0,1)
    wavfile.write(AUDIO/'vocal-source.wav',SR,np.rint(24000*x/abs(x).max()).astype('<i2'))


def picture(name):
    """Time in columns, 0–6 kHz in rows. Fixed 60 dB Hann magnitude range."""
    x=wavefit.load(AUDIO/(name+'.wav'))
    starts=np.rint(np.linspace(0,len(x),900,endpoint=False)).astype(int)
    views=np.lib.stride_tricks.sliding_window_view(np.pad(x,882),1764)[starts]
    mag=abs(np.fft.rfft(views*np.hanning(1764)))[:,:241]
    db=20*np.log10(np.maximum(1e-7,mag/mag.max()))
    q=np.clip((db[:,::-1].T+60)/60,0,1)
    lut=np.array([[12,24,30],[24,58,68],[39,127,127],[99,214,179],[248,229,150],[255,251,225]])
    rgb=np.stack([np.interp(q,np.linspace(0,1,len(lut)),v) for v in lut.T],axis=-1)
    Image.fromarray(rgb.astype(np.uint8)).save(AUDIO/(name+'.png'))


def make(job):
    kind, language, variant, hz = job
    name=f'{language}-{variant}-{hz}'
    path=AUDIO/name
    if kind=='vowels':
        mode={'fixed':5,'flute':4,'glide':'quick'}.get(variant,variant)
        frames,spans=formants.vowels(hz,mode,variant=='glide')
        audit=replay.export(path,hz,frames)
        x=wavefit.load(str(path)+'.wav')
        audit['vowels']=formants.measure(x,spans) if variant!='glide' else dict(rows=spans)
    elif kind=='score':
        frames,marks=formants.speech(hz,language,variant)
        audit=replay.export(path,hz,frames)
        audit['marks']=marks
    else:
        src=AUDIO/(language+'-source.wav')
        lanes={'one':1,'two':2}.get(variant,3)
        mode={'fixed':'single','one':'fit','two':'fit','prepared':'single'}.get(variant,variant)
        start='cold' if variant=='fixed' else 'short'
        audit=wavefit.encode(src,path,hz,lanes,mode,start)
        if language in segments.SPANS:
            x=wavefit.load(src)
            y=wavefit.load(str(path)+'.wav')[audit['prefix']:]
            audit['segments']=segments.evaluate(language,x,y)
    audit.update(kind=kind,language=language,variant=variant)
    assert audit['lanes']<=3 and audit['roundtrip_ok'] and audit['timing_ok']
    picture(name)
    print(name,audit.get('correlation',audit.get('vowels',{}).get('share','')),flush=True)
    return name,audit


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--jobs',type=int,default=2)
    parser.add_argument('--only',choices=['vowels','score','wave','groups','analysis'])
    args=parser.parse_args()
    AUDIO.mkdir(exist_ok=True)
    test_signal()
    for source in ('zh','en','sweep','vocal'):
        picture(source+'-source')
    jobs=[]
    for hz in (60,120):
        jobs.extend(('vowels','vowel',v,hz) for v in ('fixed','flute','warm','quick','fast','rekey','glide'))
        for lang in ('zh','en','vocal','sweep'):
            jobs.extend(('wave',lang,v,hz) for v in ('sine','harmonic'))
        for lang in ('zh','en'):
            jobs.extend(('score',lang,v,hz) for v in ('lines','reed'))
            jobs.extend(('wave',lang,v,hz) for v in ('fit','flat','detail','fixed'))
        jobs.extend(('wave','zh',v,hz) for v in ('one','two','prepared'))
        jobs.append(('wave','sweep','fit',hz))
    output=HERE/'results.json'
    if args.only=='groups':
        jobs=[job for job in jobs if job[2] in ('harmonic','sine','fast')]
    elif args.only:
        jobs=[job for job in jobs if job[0]==args.only]
    results=json.loads(output.read_text())['items'] if args.only and output.exists() else {}
    with ThreadPoolExecutor(args.jobs) as pool:
        results.update(pool.map(make,jobs))
    # Coverage is measured on each actual VGZ replay with common gain.
    for name,item in results.items():
        if item['kind']=='wave' and item['language']!='held' and item['lanes']==3:
            if item['variant'] in ('harmonic','sine','fit','flat'):
                lanes=replay._play(replay._trace(AUDIO/(name+'.vgz')),3)[:,item['prefix']:]
                x=wavefit.load(AUDIO/(item['language']+'-source.wav'))
                item['coverage']=coverage.evaluate(x,lanes,item['hz'])
    held=HERE/'held-results.json'
    if held.exists():
        fixed=json.loads(held.read_text(encoding='utf-8'))
        results.update(fixed)
        for name in [*fixed,'held-source']:
            picture(name)
    for name,item in results.items():
        if item['kind']=='wave' and item['variant'] in ('harmonic','sine'):
            samples=replay._play(replay._trace(AUDIO/(name+'.vgz')),3)
            item['solos']=[]
            for c,y in enumerate(samples,1):
                stem=name+'-ch'+str(c)
                pcm=np.rint(y.astype(float)*item['gain']*32767)
                if abs(pcm).max()>32767:
                    raise ValueError('Individual lane would clip: '+stem)
                wavfile.write(AUDIO/(stem+'.wav'),SR,pcm.astype('<i2'))
                picture(stem)
                item['solos'].append(stem)
    core=(HERE.parents[1]/'web/live_opll.wasm').read_bytes()
    report=dict(core_sha256=hashlib.sha256(core).hexdigest(),clock=replay.CLOCK,rate=SR,
                items=dict(sorted(results.items())))
    tmp=output.with_suffix('.part')
    tmp.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    os.replace(tmp,output)
    print('Verified',len(results),'pairs of VGM and VGZ files.')


if __name__=='__main__':
    main()
