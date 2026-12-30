"""Optional kick screen for pitch-only and fixed ROM schedules."""
from concurrent.futures import ProcessPoolExecutor
import json
import subprocess
from run import trial, load_pitch, D, HERE, search

DEST=D/'screens'
NAME='sgm-kick'

def options():
    for rom in (4,5,6,7,9):
        for start in (0,512):
            yield f'rom{rom}-phase{start}',dict(roms=[rom],phase=(start,0),stride=4,width=7)
    yield 'rom4-all512',dict(roms=[4],phase=(512,0),stride=1,width=12)
    for pattern in (0x5656,0x4646,0x4949,0x6767,0x4569,0x6664,0x4446):
        yield f'cycle{pattern:04x}',dict(roms=[4,5,6,7,9],pattern=pattern,phase=(512,0),stride=8,width=10)
    for second in (6,9):
        yield f'choose4{second}',dict(roms=[4,second],stride=8,price=4)

def measure(item):
    mode,params=item
    row=trial(NAME,mode,search,directory=DEST,vol=0,**params)
    return dict(**row,params=params)

if __name__=='__main__':
    load_pitch()
    with ProcessPoolExecutor(4) as pool:
        results=list(pool.map(measure,options()))
    files=[DEST/NAME/(r['mode']+'.vgm') for r in results]
    audit=json.loads(subprocess.check_output(['node',HERE/'verify.mjs',*files]))
    for row,log in zip(results,audit,strict=True):
        a=log['active']
        assert log['mode']==row['mode'] and a['attenuations']==[0]
        if row['mode'].startswith('rom'):
            assert a['instrumentChanges']==0
        row['active']=a
    (DEST/'summary.json').write_text(json.dumps(results,indent=2))
