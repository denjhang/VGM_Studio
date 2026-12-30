"""Generate an additional WAV comparison set. All earlier takes are read-only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import json
import os
import subprocess

import numpy as np
import build
import clarity
import flow_build as previous
import rate_control
import replay
import segments
import wavefit

BASE=Path(__file__).resolve().parent
AUDIO=BASE/'audio'
SR=replay.RATE
OLDER=json.loads((AUDIO/'flow.json').read_text(encoding='utf-8'))
EXAMPLES={**previous.ORIGINAL,**OLDER['items']}
INTERVALS={'zh':[('x',310,410),('sh',710,800),('j',1140,1190)],'en':[('h',20,60)]}


def assess(x,y,lang):
    """Only the evaluator has access to the marked consonant intervals."""
    z=np.stack([x,y[:len(x)]],axis=0).astype(float)
    z-=z.mean(axis=1,keepdims=True)
    z/=np.maximum(1e-9,z.std(axis=1,keepdims=True))
    result={}
    for phoneme,a,b in INTERVALS[lang]:
        section=z[:,round(.001*a*SR):round(.001*b*SR)]
        frames=np.lib.stride_tricks.sliding_window_view(section,882,axis=1)[:,::441]
        mag=abs(np.fft.rfft((frames-frames.mean(2,keepdims=True))*np.hanning(882)))[:,:,2:]
        p=mag**2
        def diff(power):
            return round(float(10*np.log10(max(1e-15,power[1])/max(1e-15,power[0]))),2)
        band=p[:,:,78:218].sum(axis=(1,2))
        core=p[:,:,:118]
        stripe=np.max(np.lib.stride_tricks.sliding_window_view(core,3,axis=2).sum(3),axis=2)
        share=(stripe/np.maximum(1e-12,core.sum(axis=2))).mean(axis=1)
        broad=np.add.reduceat(p[:,:,:218],[0,25,52,78,118],axis=2)
        db=10*np.log10(broad+np.maximum(1e-12,.004*broad[0].sum(axis=1,keepdims=True)))
        result[phoneme]=dict(level_db=diff(p.sum(axis=(1,2))),upper_db=diff(band),
                             band_error_db=round(float(np.mean(abs(db[1]-db[0]))),3),
                             peak_share=round(float(share[1]),3),source_peak_share=round(float(share[0]),3))
    return result


def prepare(family,hz):
    pair=OLDER['groups'][family][str(hz)]
    old=pair['flow']
    meta=EXAMPLES[old]
    x=wavefit.load(AUDIO/(meta['language']+'-source.wav'))
    frames=rate_control.recover(AUDIO/(old+'.vgm'),meta)
    info={k:meta[k] for k in ('prefix','trials','search_replay_ok','noise_ticks')}
    return x,frames,info


def make(job):
    family,hz=job
    lang,variant=family.split('-')
    name=f'{family}-clear-{hz}'
    x,frames,info=prepare(family,hz)
    frames,info=clarity.restore(x,hz,frames,info)
    meta=replay.export(AUDIO/name,hz,frames)
    meta.update(**info,method='clear',kind='wave',language=lang,variant=variant,
                parent=f'{family}-flow-{hz}')
    _,y,pre=previous.read(name,meta)
    meta.update(**wavefit.metrics(x,y),segments=segments.evaluate(lang,x,y))
    meta['diagnostics']=previous.stats(name,meta)
    meta['consonants']=assess(x,y,lang)
    build.picture(name)
    print(name,meta['level_edits'],meta['spectrum'],meta['diagnostics']['excess_ppm'],
          [(k,v['level_db'],v['upper_db'],v['band_error_db']) for k,v in meta['consonants'].items()],flush=True)
    return name,meta


def publish(items):
    stats={}
    for name,v in items.items():
        old=v['parent']
        stats[name]=dict(v['diagnostics'])
        parent=OLDER['stats'][old]
        stats[name]['play_gain']=round(min(1.,parent['play_gain']*10**((parent['rms_db']-stats[name]['rms_db'])/20)),7)
        for prev in OLDER['groups'][old.rsplit('-',2)[0]][str(v['hz'])].values():
            x,y,_=previous.read(prev,EXAMPLES[prev])
            stats.setdefault(prev,dict(consonants=assess(x,y,v['language'])))
        stats[name]['consonants']=v['consonants']
    audit=json.loads(subprocess.check_output(['node',BASE/'clean_check.mjs',*EXAMPLES,*items]))
    assert audit['ok'] and audit['max_lanes']<=3
    out=AUDIO/'clarity.json'
    tmp=out.with_suffix('.part')
    tmp.write_text(json.dumps(dict(check=audit,stats=stats,items=items),indent=2,allow_nan=False)+'\n',encoding='utf-8')
    os.replace(tmp,out)
    print(audit,flush=True)


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--families',nargs='+',default=['zh-two','zh-fit','zh-one','en-fit'])
    ap.add_argument('--hz',nargs='+',type=int)
    ap.add_argument('--jobs',type=int,default=2)
    args=ap.parse_args()
    out=AUDIO/'clarity.json'
    items=json.loads(out.read_text(encoding='utf-8'))['items'] if out.exists() else {}
    jobs=[(f,int(h)) for f in args.families for h in OLDER['groups'][f]
          if (not args.hz or int(h) in args.hz) and EXAMPLES[OLDER['groups'][f][h]['flow']]['kind']=='wave']
    with ThreadPoolExecutor(args.jobs) as pool:
        items.update(pool.map(make,jobs))
    publish(items)


if __name__=='__main__':
    main()
