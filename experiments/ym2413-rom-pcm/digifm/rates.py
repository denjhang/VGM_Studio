"""Build real PCM targets at five rates and keep the VGM timeline at 44.1 kHz."""
from concurrent.futures import ProcessPoolExecutor, as_completed
from math import gcd
from functools import lru_cache
from pathlib import Path
import argparse, json, csv, subprocess, wave, shutil, os
from run import (trial, D, OUT, MODES, CASES, BAD, ON, GAIN, SR, CLOCK, HERE,
                 load_pitch, previous, direct, search, signals, readwav, savewav, metrics)
from build import notes, replay
from codec import encode, export, load as load_static
from lowrate import DRUM_MODES
from extra import EXTRA
from lowrate import RATES as LOW, kernel
from scipy.signal import resample_poly
import numpy as np

ALL=(SR,*LOW)

def root(hz):
    return D if hz==SR else D/f'hz{hz}'

@lru_cache(maxsize=4)
def sample(name,hz):
    tracks,timing=signals(name)
    a=tracks[0]
    if hz==SR:
        return a,a,timing
    g=gcd(SR,hz)
    up,down=hz//g,SR//g
    fir=kernel(hz)
    low=resample_poly(a,up,down,window=fir)
    pcm=resample_poly(low,down,up,window=fir)[:len(a)]
    # Keep the same active interval as the original for comparisons and audits.
    last=int(np.flatnonzero(a)[-1])+1
    pcm[:ON]=0
    pcm[last:]=0
    assert pcm[last-1]!=0
    return low,pcm,timing

def baseline(name,hz,pcm,timing):
    path=root(hz)/name/'previous'
    path.parent.mkdir(exist_ok=True,parents=True)
    stop=timing[0]['stop']
    if previous(name)=='drumLite':
        width,tilt,pole=DRUM_MODES['drumLite']
        codes=encode(pcm,penalty='drumLite',onset=ON,stop=stop,width=width,smooth=(SR,tilt,pole))
    else:
        codes=encode(pcm,stride=1,penalty=(1.25,.035,12),onset=ON,stop=stop)
    export(path,codes[:,None],[stop])
    wav=path.with_suffix('.wav')
    replay(path,'.vgm',wav)
    raw=wav.read_bytes()
    replay(path,'.vgz',wav)
    assert raw==wav.read_bytes()

def render(name,hz,mode):
    dest=root(hz)
    _,pcm,timing=sample(name,hz)
    if mode=='previous':
        if hz!=SR:
            baseline(name,hz,pcm,timing)
        return name,hz,mode
    if mode in MODES:
        config=MODES[mode][2]
        method=search if config else direct
        row=trial(name,mode,method,directory=dest,pcm=pcm,**(config or {}))
    else:
        from extra import advanced
        row=advanced(name,hz,mode,pcm,dest)
    row['targetRate']=hz
    (dest/name/(mode+'.json')).write_text(json.dumps(row,indent=2))
    return name,hz,mode

def generate(jobs,modes,rates):
    load_pitch()
    if "previous" in modes:
        load_static()
    if any(m in EXTRA for m in modes):
        from extra import load_extra
        load_extra()
    with ProcessPoolExecutor(jobs) as pool:
        todo=[pool.submit(render,n,h,m) for n in CASES for h in rates for m in modes]
        for task in as_completed(todo):
            task.result()

ORDER=('previous','hybrid','light','fine','block','plus','grid','pitch','low','frozen','rom','pure','direct','pulse')
def stem(name,hz,mode):
    if mode=='previous' and hz==SR:
        return OUT/name/previous(name)
    return root(hz)/name/mode

def relative(path):
    return Path(os.path.relpath(path,D)).as_posix()

def concat(wav,paths):
    pieces=[readwav(p) for p in paths]
    assert len(set(map(len,pieces)))==1
    gap=SR//4
    step=gap+len(pieces[0])
    joined=np.zeros(len(pieces)*step-gap)
    for i,piece in enumerate(pieces):
        joined[i*step:i*step+len(piece)]=piece
    savewav(wav,joined)
    actual=readwav(wav)
    assert all(np.array_equal(actual[i*step:i*step+len(x)],x) for i,x in enumerate(pieces))
    return relative(wav)

def reference(name,hz):
    low,pcm,timing=sample(name,hz)
    out=root(hz)/name
    savewav(out/'reference.wav',pcm*GAIN)
    if hz!=SR:
        # Keep an actual low-rate mono WAV as well as the timing-matched A.
        p=out/'input.wav'
        data=np.rint(low*GAIN*32768)
        assert np.max(np.abs(data))<32768
        with wave.open(str(p),'wb') as f:
            f.setparams((1,2,hz,len(data),'NONE',''))
            f.writeframes(data.astype('<i2').tobytes())
        with wave.open(str(p),'rb') as f:
            assert (f.getnframes(),f.getframerate())==(len(data),hz)
    return pcm,timing

def audit_case(name):
    paths=[stem(name,hz,mode).with_suffix('.vgm') for hz in ALL for mode in ORDER]
    events=json.loads(subprocess.check_output(['node',HERE/'verify.mjs',*paths]))
    assert len(events)==len(paths)
    return iter(events)

def case_report(name):
    from run import extra_cores
    events=audit_case(name)
    original=signals(name)[0][0]
    by_rate={}
    logs=[]
    for hz in ALL:
        pcm,timing=reference(name,hz)
        rows=[]
        for mode in ORDER:
            path=stem(name,hz,mode)
            check=next(events)
            assert check['id']==name and check['mode']==path.name
            check.update(targetRate=hz,method=mode)
            logs.append(check)
            active=check['active']
            if mode=='previous':
                label='Previous · '+('Drum Lite' if previous(name)=='drumLite' else 'Adaptive')
                desc='Original lab encoder with stationary phases, using this PCM rate.'
            elif mode in EXTRA:
                label,desc=EXTRA[mode]
                if mode=='grid':
                    assert active.get('offGridWrites',0)==0
                if mode=='block':
                    assert active['registerCounts']['0x10']==0
            else:
                label,desc,config=MODES[mode]
                if config is None or config['vol']==0:
                    assert active['attenuations']==[0]
                if mode in ('pure','direct'):
                    assert active['instruments']==[4]
                if mode in ('frozen','rom','pulse'):
                    assert not active['fnumChanges']
                if mode in ('low','direct'):
                    assert not active['fnumHighChanges']
                if mode=='pulse':
                    assert active['instruments']==[3,8]
            b=readwav(path.with_suffix('.wav'))
            if mode!='previous':
                if mode not in ('block','plus'):
                    assert active['blocks']==[7]
                assert not np.any(b[timing[0]['stop']:])
            vgm=path.with_suffix('.vgm').stat().st_size
            vgz=path.with_suffix('.vgz').stat().st_size
            score=metrics(original,b,timing)
            matched=metrics(pcm,b,timing) if hz!=SR else score
            row=dict(id=name,mode=mode,title=label,description=desc,bad=mode in BAD,
                path=relative(path),targetRate=hz,gridHz=hz if mode=='grid' else SR,
                active=active,writes=check['writes'],writesSec=check['writes']*SR/len(b),
                vgm=vgm,vgz=vgz,compressionSavedPct=100*(1-vgz/vgm),
                vgmMBmin=vgm*60*SR/len(b)/1e6,vgzMBmin=vgz*60*SR/len(b)/1e6,
                targetSnr=matched['snr'],targetAttack=matched['attack'],
                targetHfErrorDb=matched['hfErrorDb'],**score)
            if hz==SR and mode in ('hybrid','pitch'):
                row['alternateCores']=extra_cores(name,mode,original,timing,path)
            if mode!='previous':
                saved=json.loads(path.with_suffix('.json').read_text())
                assert all(saved[k]==row[k] for k in ['writes','vgm','vgz'])
                assert saved.get('targetRate',SR)==hz
                row.update(phase=saved['phase'],countRegs=saved['countRegs'])
            rows.append(row)
        folder=root(hz)/name
        ref=folder/'reference.wav'
        wavs=[stem(name,hz,k).with_suffix('.wav') for k in ('previous','pitch','hybrid')]
        by_rate[str(hz)]=dict(rows=rows,reference=relative(ref),
            input=relative(ref if hz==SR else folder/'input.wav'),
            compare=concat(folder/'compare.wav',[ref,*wavs]))
    all_rates={}
    for index,mode in enumerate(ORDER):
        if mode not in BAD:
            files=[stem(name,hz,mode).with_suffix('.wav') for hz in ALL]
            all_rates[mode]=concat(D/name/(mode+'-rates.wav'),files)
        for records in by_rate.values():
            row=records['rows'][index]
            row['vgzSavedVs44100Pct']=100*(1-row['vgz']/by_rate[str(SR)]['rows'][index]['vgz'])
    print('Verified',name,len(logs),flush=True)
    return dict(id=name,title=CASES[name],source=notes()[name],rates=by_rate,allRates=all_rates,
                rows=by_rate[str(SR)]['rows']),logs

def report(jobs):
    with ProcessPoolExecutor(min(3,jobs)) as pool:
        results=list(pool.map(case_report,CASES))
    cases=[result[0] for result in results]
    audits=[entry for _,logs in results for entry in logs]
    data=dict(sequence=['A · SF2','B · Previous','C · Pitch + ROM','D · Hybrid'],
              rate=SR,rates=ALL,clock=CLOCK,gain=GAIN,cases=cases)
    # Publish only after every replay and every concatenated segment has passed.
    for filename,obj in [('audit.json',audits),('summary.json',data)]:
        path=D/filename
        tmp=path.with_suffix('.pending')
        tmp.write_text(json.dumps(obj,indent=2,allow_nan=False),encoding='utf8')
        tmp.replace(path)
    keys=('id mode targetRate gridHz vgm vgz compressionSavedPct vgzSavedVs44100Pct vgmMBmin vgzMBmin '
          'targetSnr targetAttack targetHfErrorDb snr attack release hfErrorDb spectrum envelope corr dc peakDb '
          'levelDeltaDb writes writesSec activeWrites activeSeconds updateTicks updateHz writeHz offGridWrites '
          'fnumChanges blockChanges instrumentChanges attenuationChanges path').split()
    with (D/'compare.csv').open('w',newline='') as file:
        csvfile=csv.DictWriter(file,keys,extrasaction='ignore')
        csvfile.writeheader()
        for case in cases:
            for i in range(len(ORDER)):
                for hz in ALL:
                    row=case['rates'][str(hz)]['rows'][i]
                    csvfile.writerow(dict({**row['active'],**row},activeWrites=row['active']['writes']))
    shutil.copyfile(HERE/'index.html',D/'index.html')
    print('Published',len(audits),'VGM/VGZ pairs at',ALL,flush=True)

def main():
    cli=argparse.ArgumentParser()
    cli.add_argument('--jobs',type=int,default=4)
    cli.add_argument('--modes',choices=ORDER,nargs='+',help='Update selected methods after a complete build')
    cli.add_argument('--rates',choices=ALL,type=int,nargs='+',help='Update selected rates after a complete build')
    cli.add_argument('--report-only',action='store_true',help='Check current files and rebuild the comparisons')
    args=cli.parse_args()
    subprocess.run(['node',HERE.parent/'replay.mjs','--build'],check=True)
    if not args.report_only:
        generate(args.jobs,args.modes or ORDER,args.rates or ALL)
    report(args.jobs)

if __name__=='__main__':
    main()
