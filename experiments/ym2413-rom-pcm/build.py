"""Build the entire matrix. All output WAVs on side B come directly from libvgm."""
import os
os.environ['OPENBLAS_NUM_THREADS']='1'
import argparse
from concurrent.futures import ProcessPoolExecutor
import json
import subprocess
import time
import tempfile
import numpy as np
from codec import HERE, OUT, TOOLS, SR, SCALE, PHASE, PRIME, load, readwav, savewav, encode, export
from lowrate import CONFIG, DRUM_MODES, lane_options, target

# (id, stride, change penalty in native output counts, dense)
MODES = [('dense',1,0,True),('dedup',1,0,False),
         ('adaptive',1,(1.25,.035,12),False),('compact',1,(2.5,.065,22),False),
         ('p3',1,3,False),('p6',1,6,False),('p10',1,10,False),
         ('p16',1,16,False),('p25',1,25,False),
         ('hz22050',2,0,False),('hz14700',3,0,False),
         ('hz11025',4,0,False),('hz7350',6,0,False)]
MODES.extend((name,None,opt['penalty'],False) for name,opt in CONFIG.items() if opt['penalty'] not in DRUM_MODES)
MODES.extend((name,1,name,False) for name in DRUM_MODES)
MODES.extend((name,None,opt['penalty'],False) for name,opt in CONFIG.items() if opt['penalty'] in DRUM_MODES)
MIX = ['fluid-guitar','sgm-guitar','fluid-piano','sgm-piano','sgm-soft',
       'fluid-bass','sgm-bass','fluid-snare','sgm-snare']
GAIN = SCALE/8192
def notes(collection=None):
    files=[OUT/'source'/f'{collection or "manifest"}.json']
    if not collection:
        for name in ('extra','drums'):
            path=OUT/'source'/f'{name}.json'
            if path.exists():
                files.append(path)
    return {r['id']:r for file in files for r in json.loads(file.read_text())['notes']}

def signals(name):
    items=notes()
    ids=MIX if name=='nine' else [name]
    timing=[]
    for j,note in enumerate(ids):
        r=items[note]
        off=round(.061*SR*j)
        timing.append(dict(id=note,offset=off,on=off+r['noteOnFrame'],off=off+r['noteOffFrame'],
                        stop=off+r['frames']-1000,prime=PRIME[j],end=off+r['frames']))
    length=max(row['end'] for row in timing)
    tracks=np.zeros((len(ids),length))
    for x,k in zip(tracks,timing):
        x[k['offset']:k['end']]=readwav(OUT/'source'/f"{k['id']}.wav")
        assert not np.any(x[k['stop']:])
    return tracks,timing

def db(x):
    return float(20*np.log10(max(1e-12,x)))
def rms(x):
    return float(np.sqrt(np.mean(x*x))) if x.size else 0.
def snr(x,e):
    return db(rms(x))-db(rms(e))

def metrics(a,b,timing):
    # Fixed, analytical chip gain. No lag search, DC subtraction or fitting.
    y=b/GAIN
    e=y-a
    attack=np.zeros(len(a),bool)
    for k in timing:
        attack[k['on']:k['on']+int(.065*SR)]=True
    tail=slice(max(k['off'] for k in timing),None)
    lead=slice(0,min(k['on'] for k in timing))
    n=len(a)//882
    def env(x):
        return np.sqrt(np.mean(x[:n*882].reshape(n,-1)**2,axis=1))
    # Magnitude error over 23 ms Hann windows, and error power above 10 kHz.
    def mag(x):
        return abs(np.fft.rfft(np.lib.stride_tricks.sliding_window_view(x,1024)[::512]*np.hanning(1024)))
    ma,my=mag(a),mag(y)
    f=np.fft.rfftfreq(len(e),1/SR)
    high=np.fft.rfft(e)/len(e)
    return dict(snr=snr(a,e),attack=snr(a[attack],e[attack]),release=snr(a[tail],e[tail]),
        corr=float(np.corrcoef(a,b)[0,1]),rmse=rms(e),mae=float(np.mean(abs(e))),
        spectrum=snr(ma,my-ma),envelope=snr(env(a),env(y)-env(a)),
        hfErrorDb=db(np.sqrt(2*np.sum(abs(high[f>=10000])**2))),
        rmsDb=db(rms(b)),refDb=db(rms(a)),peakDb=db(max(abs(b))),
        dc=float(b.mean()),leadPeakDb=db(max(abs(b[lead]))),
        levelDeltaDb=db(rms(y))-db(rms(a)),postStopPeakDb=db(max(abs(b[max(k['stop'] for k in timing):]))))

def replay(path,ext,wav,core='emu2413'):
    return json.loads(subprocess.check_output([TOOLS/'replay.exe',core,path.with_suffix(ext),wav]))

def live(path,tracks,timing,b):
    with tempfile.TemporaryDirectory(dir=TOOLS) as d:
        prefix=os.path.join(d,'split')
        result=json.loads(subprocess.check_output(['node',HERE/'live.mjs',path.with_suffix('.vgz'),prefix]))
        lanes=np.fromfile(prefix+'.pcm','<i2').reshape(9,-1).astype(float)/32768
    delta=(lanes.sum(axis=0)-b)*32768
    result.update(mixMaxLsb=float(np.max(abs(delta))),mixRmsLsb=rms(delta),
        laneMetrics=[metrics(x,y,[k]) for x,y,k in zip(tracks,lanes,timing)])
    return result

def build(name,selected):
    tracks,timing=signals(name)
    n=tracks.shape[1]
    path=OUT/name
    path.mkdir(exist_ok=True)
    a=tracks.sum(axis=0)
    if name=='nine' and (not selected or not (OUT/'source/nine.wav').exists()):
        savewav(OUT/'source/nine.wav',a*.5)
    results=[]
    targets={}
    stops=[k['stop'] for k in timing]
    kit=(OUT/'source/drums.json').exists() and name!='nine' and notes()[name]['bank']==128
    for key,stride,penalty,dense in MODES:
        if selected and key not in selected: continue
        if not kit and penalty in DRUM_MODES: continue
        p=path/key
        t=time.perf_counter()
        cfg=CONFIG.get(key)
        if key in DRUM_MODES:
            width,tilt,pole=DRUM_MODES[key]
            codes=encode(tracks[0],penalty=key,onset=timing[0]['on'],stop=stops[0],
                         width=width,smooth=(SR,tilt,pole))[:,None]
        elif cfg:
            source_rate=cfg['sourceRate']
            if source_rate not in targets:
                targets[source_rate]=np.stack([target(x,source_rate) for x in tracks])
            filt=targets[source_rate]
            settings=[lane_options(key,signal) for signal in tracks]
            codes=np.stack([encode(track,penalty=opt['penalty'],onset=k['on'],stop=k['stop'],lane=j,
                       width=opt['width'],span=opt.get('span'),
                       smooth=(opt['gridHz'],opt['tilt'],opt['pole']))
                       for j,(track,k,opt) in enumerate(zip(filt,timing,settings))],axis=1)
        elif key!='dedup' or 'dense' not in [r['id'] for r in results]:
            codes=np.stack([encode(track,stride=stride,penalty=penalty,onset=k['on'],stop=k['stop'],lane=j)
                       for j,(track,k) in enumerate(zip(tracks,timing))],axis=1)
        stats=export(p,codes,stops,dense=dense)
        stats['encodeExportMs']=1000*(time.perf_counter()-t)
        stats['laneRates']=[]
        for j,k in enumerate(timing):
            changed=np.r_[True,np.diff(codes[:,j])!=0]
            def rate(lo,hi):
                return float(changed[lo:hi].mean()*SR)
            split=k['on']+int(.065*SR)
            stats['laneRates'].append(dict(activeHz=rate(k['on'],k['stop']),
                attackHz=rate(k['on'],split),sustainHz=rate(split,k['off']),
                releaseHz=rate(k['off'],k['stop'])))
        wav=p.with_suffix('.wav')
        raw=replay(p,'.vgm',wav)
        with tempfile.TemporaryDirectory(dir=TOOLS) as d:
            zwav=os.path.join(d,'from-vgz.wav')
            compressed=replay(p,'.vgz',zwav)
            with open(zwav,'rb') as f: assert f.read()==wav.read_bytes()
        assert raw['frames']==n and raw['railSamples']==0
        if key=='dedup':
            assert (path/'dense.wav').read_bytes()==wav.read_bytes()
        b=readwav(wav)
        row=dict(id=key,step=stride,penalty=penalty,**stats,
            render=raw,vgzRenderMs=compressed['renderMs'],vgzIdentical=True,
            vgmMBmin=stats['vgm']*60*SR/n/1e6,vgzMBmin=stats['vgz']*60*SR/n/1e6,
            writesSec=stats['writes']*SR/n,**metrics(a,b,timing))
        if cfg:
            low=filt.sum(axis=0)
            row.update(**cfg,cutoffHz=.41*source_rate,targetSnr=snr(low,b/GAIN-low))
            if settings!=[cfg]*len(tracks):
                row['laneSettings']=settings
        if key in DRUM_MODES:
            row.update(width=width,tilt=tilt,pole=pole,gridHz=SR,fullBand=True)
        if name=='nine' or (name=='fluid-piano' and key in ('dense','dedup','p10','adaptive','p6')):
            row['live']=live(p,tracks,timing,b)
            assert row['live']['totalWrites']==stats['writes']
        if name in ('nine','fluid-piano') and key in ('dense','p10','hz11025','adaptive'):
            row['alternate']={}
            for core in ['nuked','mame']:
                other=path/f'{key}-{core}.wav'
                log=replay(p,'.vgz',other,core)
                row['alternate'][core]=dict(log,**metrics(a,readwav(other),timing))
        results.append(row)
        print(name,key,stats['vgz'],round(row['snr'],2),round(row['attack'],2),flush=True)
    file=path/'results.json'
    if selected and file.exists():
        old=json.loads(file.read_text())['results']
        index={v['id']:v for v in old+results}
        results=[index[v[0]] for v in MODES if v[0] in index]
    file.write_text(json.dumps(dict(id=name,frames=n,timing=timing,results=results,
                phase=PHASE,gain=GAIN,referenceScale=.5 if name=='nine' else 1),indent=2))
    return name

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('--jobs',type=int,default=4)
    group=cli.add_mutually_exclusive_group()
    group.add_argument('--ids',nargs='+')
    group.add_argument('--extra',action='store_true',help='Build only the extra instruments')
    group.add_argument('--drums',action='store_true',help='Build only the additional kit sounds')
    cli.add_argument('--modes',nargs='+',choices=[m[0] for m in MODES])
    args=cli.parse_args()
    if not args.ids:
        collection='drums' if args.drums else 'extra' if args.extra else None
        args.ids=list(notes(collection)) if collection else ['nine',*notes()]
        if args.drums:
            args.ids.extend(name for name,r in notes('manifest').items() if r['bank']==128)
    load()
    if not (TOOLS/'replay.exe').exists():
        subprocess.run(['node',HERE/'replay.mjs','--build'],check=True)
    with ProcessPoolExecutor(args.jobs) as pool:
        tasks=[pool.submit(build,name,args.modes) for name in args.ids]
        for task in tasks: print('Completed',task.result(),flush=True)
