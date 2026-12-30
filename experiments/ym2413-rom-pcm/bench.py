"""Repeated steady replay timing. File I/O and player setup are outside renderMs."""
from build import OUT, TOOLS, replay, SR
from statistics import median
from tempfile import TemporaryDirectory
import json

def main():
    stats={}
    with TemporaryDirectory(dir=TOOLS) as temp:
        for name in ['fluid-piano','nine']:
            for mode in ['dense','adaptive','p6','hz11025']:
                path=OUT/name/mode
                row={}
                for ext in ('.vgm','.vgz'):
                    for i in range(6):
                        wav=f'{temp}/{name}-{mode}-{i}{ext}.wav'
                        data=replay(path,ext,wav)
                        with open(wav,'rb') as f: assert f.read()==path.with_suffix('.wav').read_bytes()
                        if i: row.setdefault(ext,[]).append(data['renderMs'])
                    row[ext+'MedianMs']=median(row[ext])
                    row[ext+'Realtime']=data['frames']/SR*1000/median(row[ext])
                stats[name+'/'+mode]=row
                print(name,mode,*[round(row[k],2) for k in ('.vgmMedianMs','.vgzMedianMs','.vgzRealtime')],flush=True)
    (OUT/'bench.json').write_text(json.dumps(stats,indent=2))

if __name__=='__main__':
    main()
