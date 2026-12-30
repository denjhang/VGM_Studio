"""Build side-by-side ROM speech comparisons. Keep the release samples intact."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import numpy as np
from scipy.io import wavfile

import build
import continuity
import flow_metrics
import levels
import replay
import segments
import wavefit

HERE=Path(__file__).resolve().parent
AUDIO=HERE/'audio'
SR=replay.RATE
ORIGINAL={**json.loads((HERE/'results.json').read_text(encoding='utf-8'))['items'],
          **json.loads((AUDIO/'comparison.json').read_text(encoding='utf-8'))['items']}


def control(x,hz,lanes):
    frames,info=wavefit.fit(x,hz,lanes,mode='smooth',
                            tuning=dict(edge=80,fine=True,window_ms=27.78))
    first=round(info['prefix']*hz/SR)
    count=len(frames)-first-hz//10
    frames,pred=levels.alternatives(frames,hz,first,count)(400)
    end=(first+count)*SR//hz
    assert np.array_equal(replay.render(hz,frames).sum(0)[:end],pred[:end])
    return frames,info


def read(name,item):
    sr,y=wavfile.read(AUDIO/(name+'.wav'))
    assert sr==SR
    score=item['kind']=='score'
    pre=item['marks'][0]['start'] if score else item['prefix']
    if score:
        y=y[pre:-(item['hz']//10*SR//item['hz'])]
        x=None
    else:
        x=wavefit.load(AUDIO/(item['language']+'-source.wav'))
        y=y[pre:pre+len(x)]
    return x,y.astype(float)/32768,pre


def stats(name,item):
    x,y,pre=read(name,item)
    extra=flow_metrics.measure(x,y) if x is not None else dict(flutter=None,leak=None,gap_db=None)
    if x is not None:
        windows={k:[(round(a*SR/1000),round(b*SR/1000)) for _,a,b in intervals]
                 for k,intervals in segments.SPANS[item['language']].items()}
    else:
        marks=item['marks']+[dict(start=pre+len(y))]
        windows={kind:[(a['start']-pre,b['start']-pre) for a,b in zip(marks,marks[1:])
                       if a['kind']==kind] for kind in ('vowel','breath','gap')}
    extra['motion']={k:flow_metrics.movement(y,v) for k,v in windows.items()}
    if x is not None:
        extra['source_motion']={k:flow_metrics.movement(x,v) for k,v in windows.items()}
    m=continuity.evaluate(x if x is not None else y,y,item['hz'],prefix_samples=pre)['output']
    return dict(**m, rms_db=round(float(20*np.log10(y.std())),4),**extra)


def make(job):
    family,hz,method=job
    language,variant=family.split('-')
    score=variant in ('lines','reed')
    name=f'{family}-{method}-{hz}'
    lanes={'one':1,'two':2}.get(variant,3)
    if score:
        import formants,score_flow
        frames,marks=(formants.speech if method=='control' else score_flow.generate)(hz,language,variant)
        info=dict(marks=marks)
    else:
        x=wavefit.load(AUDIO/(language+'-source.wav'))
        if method=='control':
            frames,info=control(x,hz,lanes)
        else:
            import flow
            frames,info=flow.fit(x,hz,lanes)
    item=replay.export(AUDIO/name,hz,frames)
    item.update(kind='score' if score else 'wave', language=language,variant=variant,method=method,**info)
    assert item['lanes']==lanes and item['timing_ok'] and item['roundtrip_ok']
    if not score:
        x,y,pre=read(name,item)
        item.update(wavefit.metrics(x,y),segments=segments.evaluate(language,x,y))
    item['diagnostics']=stats(name,item)
    build.picture(name)
    print(name, item.get('spectrum'),item.get('correlation'),
          {k:v for k,v in item['diagnostics'].items() if not isinstance(v,dict)},flush=True)
    return name,item


def run(jobs,workers=2):
    with ThreadPoolExecutor(workers) as pool:
        return dict(pool.map(make,jobs))


def baseline(family,hz):
    if family.endswith(('lines','reed')):
        base=f'{family}-{hz}'
    else:
        base=f'{family}-refine-{hz}'
    return base if base in ORIGINAL else f'{family}-control-{hz}'


def publish(items):
    all_items={**ORIGINAL,**items}
    groups={}
    metrics={}
    for name,item in items.items():
        if item['method']!='flow':
            continue
        family=name.rsplit('-',2)[0]
        hz=item['hz']
        a=baseline(family,hz)
        if a not in all_items:
            raise ValueError('Missing control: '+a)
        groups.setdefault(family,{})[str(hz)]=dict(control=a,flow=name)
        for key in (a,name):
            metrics[key]=stats(key,all_items[key])
    for rates in groups.values():
        family=[metrics[key] for pair in rates.values() for key in pair.values()]
        floor=min(r['rms_db'] for r in family)
        for row in family:
            row['play_gain']=round(10**((floor-row['rms_db'])/20),7)
    check=json.loads(subprocess.check_output(['node',HERE/'clean_check.mjs',*all_items]))
    assert check['ok'] and check['max_lanes']<=3
    data=dict(check=check,groups=groups,stats=metrics,items=items)
    path=AUDIO/'flow.json'
    tmp=path.with_suffix('.part')
    tmp.write_text(json.dumps(data,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    os.replace(tmp,path)
    print(check,flush=True)


DEFAULTS={'zh-two':[60,90,97,120,180], 'zh-one':[60,90,120,180], 'zh-fit':[60,90,120,180],
          'en-fit':[60,120], 'zh-lines':[60,90,120,180], 'zh-reed':[60,90,120,180]}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--families',choices=DEFAULTS,nargs='+')
    parser.add_argument('--hz',type=int,nargs='+')
    parser.add_argument('--workers',type=int,default=2)
    parser.add_argument('--refresh',action='store_true',help='Recalculate diagnostics without encoding')
    args=parser.parse_args()
    path=AUDIO/'flow.json'
    items=json.loads(path.read_text(encoding='utf-8'))['items'] if path.exists() else {}
    if not args.refresh:
        jobs=[]
        for family in args.families or DEFAULTS:
            for hz in args.hz or DEFAULTS[family]:
                replay.check_hz(hz)
                if baseline(family,hz) not in ORIGINAL:
                    jobs.append((family,hz,'control'))
                jobs.append((family,hz,'flow'))
        items.update(run(jobs,args.workers))
    publish(items)


if __name__=='__main__':
    main()
