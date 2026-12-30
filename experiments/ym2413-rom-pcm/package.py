"""Publish only into the local experiment output. No network access."""
import csv
import json
import shutil
from zipfile import ZipFile
import numpy as np
from codec import OUT, HERE, SR, readwav, savewav
from lowrate import RATES, DRUM_MODES

KIT_ORDER=('kick','snare','stick','clap','closedhat','openhat','hightom','lowtom','ride','crash')

def sequence(folder, filename, modes):
    """Assemble native replays in the requested order, with 250 ms gaps."""
    gap=np.zeros(SR//4)
    parts=[readwav(folder/f'{mode}.wav') for mode in modes]
    path=folder/filename
    savewav(path,np.concatenate([p for x in parts for p in (x,gap)][:-1]))
    joined=readwav(path)
    for i,x in enumerate(parts):
        pos=i*(len(x)+len(gap))
        assert np.array_equal(joined[pos:pos+len(x)],x)

def kit_files(clips):
    """Single isolated hits in menu order, with no overlapping or processed B audio."""
    by_id={c['id']:c for c in clips if c['note'].get('bank')==128}
    folder=OUT/'kits'
    folder.mkdir(exist_ok=True)
    gap=np.zeros(SR//4)
    originals=('eco6000','drumLite','drum')
    all_rates={mode for family in DRUM_MODES for mode in [family]+[f'{family}{r}' for r in RATES]}
    with (ZipFile(folder/'ym2413-drums.zip','w') as bundle,
          ZipFile(folder/'ym2413-drums-all-rates.zip','w') as extended):
        for library in ('sgm','fluid'):
            notes=[by_id[f'{library}-{key}'] for key in KIT_ORDER]
            for mode in ['reference']+[r['id'] for r in notes[0]['results']]:
                parts=[]
                for i,c in enumerate(notes,1):
                    if mode=='reference':
                        x=readwav(OUT/'source'/(c['id']+'.wav'))*c['gain']
                    else:
                        f=OUT/c['id']/mode
                        x=readwav(f.with_suffix('.wav'))
                        title=c['note']['label']
                        entry=f'{library}/{mode}/{i:02d} {title}.vgz'
                        if mode in originals:
                            bundle.write(f.with_suffix('.vgz'),entry)
                        if mode in all_rates:
                            extended.write(f.with_suffix('.vgz'),entry)
                    parts.extend((x,gap))
                path=folder/f'{library}-{mode}.wav'
                savewav(path,np.concatenate(parts[:-1]))
                y=readwav(path)
                start=0
                for x in parts[:-1]:
                    assert np.array_equal(y[start:start+len(x)],np.rint(x*32768)/32768)
                    start+=len(x)
                assert start==len(y)
    with ZipFile(folder/'ym2413-drums.zip') as z:
        assert z.testzip() is None and len(z.namelist())==len(KIT_ORDER)*6
    with ZipFile(folder/'ym2413-drums-all-rates.zip') as z:
        assert z.testzip() is None and len(set(z.namelist()))==2*len(KIT_ORDER)*len(all_rates)

def archive(solos, family, rates):
    """Group the original gzip streams by input rate and SoundFont."""
    suffix='-all-rates' if len(rates)>1 else f'-{rates[0]}'
    path=OUT/f'ym2413-{family}{suffix}.zip'
    names={'fluid':'Fluid R3 GM','sgm':'SGM-V2.01'}
    with ZipFile(path,'w') as z:
        for rate in rates:
            for c in solos:
                n=c['note']
                title=f"{n['label']} - key {n['key']} vel {n['velocity']}"
                z.write(OUT/c['id']/f'{family}{rate}.vgz',
                        f"{rate} Hz/{names[n['library']]}/{title}.vgz")
    with ZipFile(path) as z:
        assert z.testzip() is None and len(set(z.namelist()))==len(solos)*len(rates)
    print(path.name, path.stat().st_size, 'bytes')

def peaks(path,scale):
    y=readwav(path)/scale
    n=640
    b=np.arange(n)*len(y)//n
    return np.rint(10000*np.maximum.reduceat(abs(y),b)).astype(int).tolist()

def main():
    source=json.loads((OUT/'source/manifest.json').read_text())
    extra=OUT/'source/extra.json'
    notes=source['notes'].copy()
    if extra.exists():
        expanded=json.loads(extra.read_text())
        assert source['gain']==expanded['gain']
        notes.extend(expanded['notes'])
        notes.sort(key=lambda r:(r['library'],r['bank'],r['program']))
    original={n['id'] for n in notes}
    drums=OUT/'source/drums.json'
    if drums.exists():
        kit=json.loads(drums.read_text())
        assert kit['gain']==source['gain']
        notes.extend(kit['notes'])
        notes.sort(key=lambda r:(r['library'],r['bank'],KIT_ORDER.index(r['id'].split('-')[1])
                                  if r['bank']==128 else r['program']))
    treble=json.loads((OUT/'treble.json').read_text())
    bands={(r['clip'],r['mode'],r['region']):r for r in treble['rows']}
    clips=[]
    rows=[]
    for note in [dict(id='nine',label='Nine voices',library='mix')]+notes:
        name=note['id']
        folder=OUT/name
        data=json.loads((folder/'results.json').read_text())
        data['note']=note
        data['peaks']=peaks(OUT/'source'/f'{name}.wav',data['referenceScale'])
        # A convenient browser-independent comparison. B is copied at native gain.
        a=readwav(OUT/'source'/f'{name}.wav')*data['gain']/data['referenceScale']
        b=readwav(folder/'adaptive.wav')
        pair=folder/'balanced-ab.wav'
        savewav(pair,np.concatenate((a,np.zeros(SR//4),b)))
        assert np.array_equal(readwav(pair)[-len(b):],b)
        sequence(folder,'p25-eco-smooth.wav',('p25','eco8000','smooth8000'))
        if drums.exists() and note.get('bank')==128:
            sequence(folder,'drum-check.wav',('eco6000','drumLite','drum'))
            for family in DRUM_MODES:
                sequence(folder,f'{family}-rates.wav',[family]+[f'{family}{r}' for r in RATES])
        for family in ('eco','smooth','grid'):
            sequence(folder,f'{family}-rates.wav',[f'{family}{rate}' for rate in RATES])
        for r in data['results']:
            region='sustain' if name.endswith('-guitar') else 'full'
            measure=bands[name,r['id'],region]
            assert measure['vgzBytes']==r['vgz']
            r.update(trebleDb=measure['hfDb'],trebleRegion=region,
                     trebleDelta=measure['hfDb']-measure['hfADb'],
                     trebleSnr=measure['hfADb']-measure['hfErrorDb'],
                     lowSnr=measure['commonSnrDb'],lowDelta=measure['commonDeltaDb'])
            row={k:v for k,v in r.items() if isinstance(v,(int,float,str))}
            row.update(clip=name,duration=data['frames']/SR,channels=len(data['timing']),
                       railSamples=r['render']['railSamples'],renderMs=r['render']['renderMs'],
                       vgmSaving=1-r['vgm']/data['results'][0]['vgm'],
                       vgzSaving=1-r['vgz']/data['results'][0]['vgz'])
            rows.append(row)
            r['peaks']=peaks(folder/(r['id']+'.wav'),data['gain'])
        clips.append(data)
    with (OUT/'metrics.csv').open('w',newline='') as f:
        keys=dict.fromkeys(k for row in rows for k in row)
        writer=csv.DictWriter(f,fieldnames=['clip','channels','duration']+
            [k for k in keys if k not in ('clip','channels','duration')])
        writer.writeheader()
        writer.writerows(rows)
    if drums.exists():
        kit_files(clips)
    legacy=[c for c in clips if c['id'] in original]
    for family in ('eco','smooth','grid'):
        archive(legacy,family,RATES)
    archive(legacy,'eco',[6000])
    (OUT/'listen.js').write_text('const clips='+json.dumps(clips,separators=(',',':'),allow_nan=False)+'\n',encoding='utf-8')
    for file in ['index.html','style.css','app.js']:
        shutil.copyfile(HERE/file,OUT/file)
    print(len(rows),'versions for',len(clips),'clips')
    for r in clips[0]['results']:
        k=r['id']
        singles=[next(a for a in c['results'] if a['id']==k) for c in clips[1:]]
        mins=sum(c['frames'] for c in clips[1:])/SR/60
        size=lambda field:sum(a[field] for a in singles)/1e6/mins
        avg=lambda field:np.mean([a[field] for a in singles])
        print(f"| {k} | {size('vgm'):.2f} | {size('vgz'):.2f} | {avg('snr'):.2f} | {avg('attack'):.2f} | {avg('release'):.2f} | {r['vgmMBmin']:.2f} | {r['vgzMBmin']:.2f} | {r['snr']:.2f} | {r['attack']:.2f} | {r['writesSec']:,.0f} |")

if __name__=='__main__':
    main()
