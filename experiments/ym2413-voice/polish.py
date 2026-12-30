"""Build an additive A/B catalog. All original audio and manifests stay intact."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import sys

import numpy as np
from scipy.io import wavfile

import build
import continuity
import levels
import rate_control
import replay
import score_rate
import segments
import wavefit

HERE = Path(__file__).resolve().parent
AUDIO = HERE/'audio'
SR = replay.RATE
ORIGINAL = json.loads((HERE/'results.json').read_text(encoding='utf-8'))['items']
# Relative cost of a seam vs changing body samples, selected on the Mandarin
# development clip. The same value is used on the English cross-check.
WEIGHT = 400
BASES = ['zh-one','zh-two','zh-fit','en-fit','zh-flat','zh-detail','zh-lines','zh-reed','en-lines','en-reed']


def signal(name, item):
    rate,y=wavfile.read(AUDIO/(name+'.wav'))
    assert rate==SR
    pre=item['prefix'] if 'prefix' in item else item['marks'][0]['start']
    count=len(y)-pre-SR//10
    if item['kind']=='wave':
        count=len(wavefit.load(AUDIO/(item['language']+'-source.wav')))
    return pre,y[pre:pre+count].astype(float)/32768


def stats(name, item):
    pre,y=signal(name,item)
    x=wavefit.load(AUDIO/(item['language']+'-source.wav')) if item['kind']=='wave' else y
    m=continuity.evaluate(x,y,item['hz'],prefix_samples=pre)['output']
    return dict(**m, rms_db=round(float(20*np.log10(y.std())),4))


def build_one(job):
    stem,hz,method=job
    old=f'{stem}-{hz}'
    info=ORIGINAL[old]
    language,variant=info['language'],info['variant']
    name=f'{stem}-{method}-{hz}'
    pre,y0=signal(old,info)
    start=round(pre*hz/SR)
    init=rate_control.recover(AUDIO/(old+'.vgm'),info)
    count=len(init)-start-hz//10
    extra={}
    if method=='pace':
        frames,marks=score_rate.improved(hz,language,variant)
        extra.update(marks=marks)
    else:
        if method=='refine':
            x=wavefit.load(AUDIO/(language+'-source.wav'))
            seed,search=wavefit.fit(x,hz,info['lanes'],mode='smooth',
                                    tuning=dict(edge=80,fine=True,window_ms=27.78))
            assert search['prefix']==pre
            extra.update(search)
        else:
            seed=init
        solve=levels.alternatives(seed,hz,start,count)
        frames,predicted=solve(WEIGHT)
        del solve
        delta=[b[2]-a[2] for u,v in zip(seed,frames) for a,b in zip(u,v)]
        assert all(tuple(a[:2])==tuple(b[:2]) and a[3]==b[3] for u,v in zip(seed,frames) for a,b in zip(u,v))
        assert max(map(abs,delta))<=2
        extra.update(changed_levels=int(sum(d!=0 for d in delta)),max_steps=int(max(map(abs,delta))))
        if info['kind']=='score':
            extra.update(marks=info['marks'])
    item=replay.export(AUDIO/name,hz,frames)
    if method!='pace':
        rendered=replay._play(replay._trace(AUDIO/(name+'.vgz')),info['lanes']).sum(0)
        end=(start+count)*SR//hz
        if not np.array_equal(predicted[:end],rendered[:end]):
            raise ValueError('Level table disagrees with full replay: '+name)
    item.update(kind=info['kind'],language=language,variant=variant,baseline=old,method=method,**extra)
    if info['kind']=='wave':
        item.update(prefix=pre)
        x=wavefit.load(AUDIO/(language+'-source.wav'))
        _,y=signal(name,item)
        item.update(wavefit.metrics(x,y),segments=segments.evaluate(language,x,y))
        item['correlation_to_original']=round(float(np.corrcoef(y0,y)[0,1]),5)
    item['diagnostics']=stats(name,item)
    build.picture(name)
    print(name,'edge',item['diagnostics']['excess_ppm'],'corr',item.get('correlation'),
          'spectrum',item.get('spectrum'),flush=True)
    return name,item


def main():
    flags=sys.argv[1:]
    target=AUDIO/'comparison.json'
    records=json.loads(target.read_text())['items'] if flags and target.exists() else {}
    jobs=[(stem,hz,'level') for stem in BASES for hz in (60,120)]
    jobs+=[(stem,120,'pace') for stem in BASES if stem.endswith(('lines','reed'))]
    jobs+=[(stem,hz,'refine') for stem in BASES[:4] for hz in (60,120)]
    if flags:
        jobs=[j for j in jobs if j[2] in flags]
    with ThreadPoolExecutor(2) as workers:
        records.update(workers.map(build_one,jobs))
    groups={}
    for stem in BASES:
        for hz in (60,120):
            old=f'{stem}-{hz}'
            groups[old]=dict(original=stats(old,ORIGINAL[old]),
                             takes={v['method']:k for k,v in records.items() if v['baseline']==old})
        # Use one playback gain for each take to match the quietest member
        # of the same comparison set, including both rates. No PCM edits.
        family=[groups[f'{stem}-{hz}'] for hz in (60,120)]
        rows=[g['original'] for g in family]+[records[k]['diagnostics'] for g in family for k in g['takes'].values()]
        minimum=min(v['rms_db'] for v in rows)
        for row in rows:
            row['play_gain']=round(10**((minimum-row['rms_db'])/20),7)
    # The optional variable-rate catalog is verified independently at build time.
    check=json.loads(subprocess.check_output(['node',HERE/'clean_check.mjs',*ORIGINAL,*records]))
    report=dict(check=check,weight=WEIGHT,groups=groups,items=records)
    tmp=target.with_suffix('.part')
    tmp.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    os.replace(tmp,target)
    print(check,flush=True)


if __name__=='__main__':
    main()
