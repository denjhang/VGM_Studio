"""Exercise the IRQ grid, duration-scaled warmup, and every published comparison."""
import json
from pathlib import Path
import subprocess

import numpy as np
import replay
import flow_build

HERE=Path(__file__).resolve().parent
SR=replay.RATE


def check_schedule():
    for hz in range(replay.MIN_HZ,replay.MAX_HZ+1):
        frames=[[(4,0,15,True),(5,440,4,True)]]*hz
        events,lanes=replay._score(hz,frames)
        data=replay._vgm(hz,events)
        stats=replay._audit(data,hz,lanes,hz)
        assert stats['samples']==SR
        n,r=divmod(SR,hz)
        waits={str(n):hz-r}
        if r: waits[str(n+1)]=r
        assert stats['waits']==waits
        first=replay.HEADER+3*len(events[0])
        assert data[first]==0x61
        data[first+1]^=1
        try:
            replay._audit(data,hz,lanes,hz)
        except ValueError:
            continue
        raise AssertionError(f'Missed an invalid wait at {hz} Hz')


def preparation_test(hz):
    """Compare the first 04 duration at fixed total preparation time."""
    first=(hz+59)//60
    ticks=first+round(hz/30)
    rows=[[(4 if i<t else 7,0,15,True) for t in (1,first)] for i in range(ticks)]
    rows+=[[(5,303,3,True)]*2]*round(.1*hz)
    y=replay.render(hz,rows)[:,ticks*SR//hz:]
    f=np.fft.rfftfreq(y.shape[1],1/SR)
    mag=abs(np.fft.rfft(y*np.hanning(y.shape[1])))**2
    ratio=mag[:,abs(f-303)<40].sum(axis=1)/mag.sum(axis=1)
    return dict(ticks=first,one_tick=round(float(ratio[0]),5),
                scaled=round(float(ratio[1]),5))


def validate():
    check_schedule()
    rates=(45,60,90,97,120,180,257,400)
    print('Duration controls', {h:preparation_test(h) for h in rates},flush=True)
    data=json.loads((HERE/'audio/flow.json').read_text(encoding='utf-8'))
    items={**flow_build.ORIGINAL,**data['items']}
    used=set()
    for family,group in data['groups'].items():
        for rate,pair in group.items():
            assert set(pair)=={'flow','control'}
            for key in pair.values():
                used.add(key)
                item=items[key]
                assert item['hz']==int(rate) and item['roundtrip_ok']
                assert f"{item['language']}-{item['variant']}"==family
                assert item['lanes']==items[pair['control']]['lanes']
                assert item['lanes']<=3
                assert 0<data['stats'][key]['play_gain']<=1
                assert replay._trace(HERE/'audio'/(key+'.vgm'))==replay._trace(HERE/'audio'/(key+'.vgz'))
    assert set(data['items'])<=used
    check=json.loads(subprocess.check_output(['node',HERE/'clean_check.mjs',*items]))
    assert check==data['check']
    print(check,flush=True)


if __name__=='__main__':
    validate()
