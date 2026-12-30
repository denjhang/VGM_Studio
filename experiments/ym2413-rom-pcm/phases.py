"""Coarse ROM coverage search followed by a short real-replay shootout."""
import tempfile
import json
import subprocess
from pathlib import Path
import numpy as np
from codec import OUT, TOOLS, SCALE, load, prepare, readwav, encode, export

def main():
    lib = load()
    prepare((420,630))
    top = sorted((lib.coverage(m,a),m,a) for m in range(0,1024,10) for a in range(620,920,10))
    names = ['fluid-piano','sgm-snare','fluid-guitar','sgm-bass']
    a = np.concatenate([readwav(OUT/'source'/f'{name}.wav')[4410:7490] for name in names])
    a = np.pad(a,(4410,100))
    results = []
    with tempfile.TemporaryDirectory(dir=TOOLS) as d:
        for i,(_,m,c) in enumerate(top[:45]+[(0,420,630),(0,996,762),(0,780,750)]):
            p = Path(d)/f'{i}'
            s = encode(a,phase=(m,c),width=5,stop=len(a)-50)
            r = export(p,s[:,None],[len(a)-50],phase=(m,c))
            subprocess.check_output([TOOLS/'replay.exe','emu2413',p.with_suffix('.vgz'),p.with_suffix('.wav')])
            b = readwav(p.with_suffix('.wav'))
            err = a-b/(SCALE/8192)
            snrs = [round(float(10*np.log10((u@u)/(v@v))),2) for u,v in
                    zip(np.split(a[4410:-100],4),np.split(err[4410:-100],4))]
            results.append((round(float(np.mean(snrs)),2),m,c,snrs,r['vgz']))
    results.sort(reverse=True)
    print(results[:8])
    (OUT/'phases.json').write_text(json.dumps(dict(clips=names,
        fields=['meanDb','modPhase','carPhase','snrDb','vgzBytes'],rows=results),indent=2))

if __name__=='__main__':
    main()
