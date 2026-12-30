"""Build versioned, offline ZIPs from the verified ROM PCM lab output."""
import csv
import gzip
import hashlib
import io
import json
from pathlib import Path
import re
import struct
import wave
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT/'out/YM2413-ROM-PCM'
LAB = OUT/'digifm'
BUS = OUT/'bus-check'
DEST = ROOT/'out/release/ym2413-rom-pcm-v1'
NAME = 'YM2413-ROM-PCM-v1'
RATES = [44100,16000,11025,8000,6000]
NOTES = """YM2413 ROM PCM v1 · VGM Studio
Project code is covered by the included MIT license.
The SoundFonts are external reference materials. No bank files are included.
Fluid R3 GM · Frank Wen (2000–2002, 2008) and Toby Smithe (2008).
SGM-V2.01 · David Shan (2002–2007).
The listening examples use short, dry test notes rendered by TinySoundFont.
Source and measurements: https://github.com/denjhang/VGM_Studio/tree/ym2413-rom-pcm-v1/experiments/ym2413-rom-pcm
"""

def file(path):
    if path.resolve()!=path or not path.is_relative_to(ROOT):
        raise ValueError(f'Unexpected path {path}')
    return path.read_bytes()


def put(z, name, data):
    if isinstance(data,str):
        data = data.encode('utf-8')
    if not re.fullmatch(r'[A-Za-z0-9_. /-]+',name) or '..' in name or name.startswith('/'):
        raise ValueError(name)
    if name in z.NameToInfo:
        raise ValueError(f'Duplicate member {name}')
    if name != 'README.md' and name.endswith(('.html','.js','.csv','.json','.txt','.md')):
        if re.search(rb'(?i)(?:\b[a-z]:[\\/]|/Users/|/home/|github_pat_|gh[pousr]_[A-Za-z0-9]{20})',data):
            raise ValueError(f'Check private paths in {name}')
    z.writestr(ZipInfo(name,(2026,1,1,0,0,0)),data,compress_type=ZIP_DEFLATED,compresslevel=5)


def audio(z, name, path, rate=44100):
    data=file(path)
    with wave.open(io.BytesIO(data),'rb') as w:
        assert (w.getnchannels(),w.getframerate(),w.getsampwidth())==(1,rate,2)
        assert w.getnframes()>0 and len(w.readframes(w.getnframes()))==w.getnframes()*2
        frames=w.getnframes()
    put(z,name,data)
    return frames


def take(z, name, stem, row=None):
    raw=file(stem.with_suffix('.vgm'))
    packed=file(stem.with_suffix('.vgz'))
    assert raw[:4]==b'Vgm ' and gzip.decompress(packed)==raw
    assert struct.unpack_from('<I',raw,16)[0]==3579545
    if row:
        assert (len(raw),len(packed))==(row['vgm'],row['vgz'])
    frames=audio(z,name+'.wav',stem.with_suffix('.wav'))
    assert frames==struct.unpack_from('<I',raw,24)[0]
    put(z,name+'.vgm',raw)
    put(z,name+'.vgz',packed)


def collection(z):
    report=json.loads(file(OUT/'verification.json'))
    assert report['status']=='PASS' and report['counts']['verifiedPairs']==1425
    clips=json.loads(file(OUT/'listen.js').decode().removeprefix('const clips='))
    assert len(clips)==49
    count=0
    for clip in clips:
        key=clip['id']
        folder=OUT/key
        audio(z,'source/'+key+'.wav',OUT/'source'/(key+'.wav'))
        put(z,key+'/results.json',file(folder/'results.json'))
        for row in clip['results']:
            take(z,key+'/'+row['id'],folder/row['id'],row)
            count+=1
        names=['balanced-ab','p25-eco-smooth','eco-rates','smooth-rates','grid-rates']
        if clip['note'].get('bank')==128:
            names+=['drum-check','drum-rates','drumLite-rates']
        for name in names:
            audio(z,key+'/'+name+'.wav',folder/(name+'.wav'))
        if key in ('fluid-snare','sgm-snare'):
            for mode in ['reference']+[r['id'] for r in clip['results']]:
                wav='kits/'+key.split('-')[0]+'-'+mode+'.wav'
                audio(z,wav,OUT/wav)
    assert count==1425
    for item in ('index.html','style.css','app.js','listen.js','verification.json',
                 'verification-drums.json','metrics.csv','treble.csv'):
        put(z,item,file(OUT/item))
    put(z,'README.txt',"""Extract this entire ZIP and open index.html in a desktop browser.
Compare 48 solo test sounds and one nine-channel stress test across 1,425 exports.
Choose a rate family for the low-rate comparisons. Use the kit player for ten
separate percussion hits. Native audio controls work when autoplay is blocked.

Use the emu2413 core at 44,100 Hz from the beginning of each VGM or VGZ.
WAV files are supplied for reliable playback. Dense profiles exceed the physical
bus budget. See the separate offline ZIP for the serialized hardware candidates.
""")


def hardware(z, cases):
    table=file(BUS/'timing.csv')
    rows=list(csv.DictReader(io.StringIO(table.decode())))
    assert len(rows)==450
    put(z,'bus/timing.csv',table)
    html=['''<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>Serialized ROM PCM · VGM Studio</title><style>
body{max-width:960px;margin:2rem auto;padding:0 1rem;background:#f6f5ef;color:#142824;font:16px/1.5 system-ui}
a{color:#006753}h2{margin:2rem 0 .4rem}section{display:flex;align-items:center;gap:1rem;flex-wrap:wrap;background:white;border-bottom:1px solid #deded7;padding:10px}
strong{min-width:7em}audio{max-width:100%;height:36px}small{flex:auto}
</style><a href="../index.html">← DigiFM listening room</a>
<h1>One register per update</h1><p>Start at 16 kHz. All 30 streams separate the setup and stop writes.
Only register 0x30 changes during the note. All passed the modeled bus intervals at 3.579545 MHz.
The audio comes from emu2413. No board recording is included.</p>
<p>Rates are update limits. The 22,050 Hz case uses the full-band input with two ticks per update.
<a href="timing.csv">Timing report</a></p>''']
    for case in cases:
        key=case['id']
        html.append(f"<h2>{case['title']}</h2>")
        for hz in (16000,11025,8000,6000,22050):
            mode='hz22050' if hz==22050 else 'grid'+str(hz)
            row,=[r for r in rows if r['name']==key and r['mode']==mode]
            assert int(row['fullOutsideSpec'])==0 and int(row['fullMinGap'])>=2
            path=key+'/'+mode
            take(z,'bus/'+path,BUS/path)
            html.append(f'<section><strong>{hz:,} Hz</strong><audio controls preload="none" src="{path}.wav"></audio>'
                        f'<small>Min gap {row["fullMinGap"]} ticks</small>'
                        +''.join(f'<a href="{path}.{ext}">{ext.upper()}</a>' for ext in ('wav','vgm','vgz'))+'</section>')
    html.append('''<script>document.addEventListener("play",event=>{
for(const audio of document.querySelectorAll("audio"))if(audio!==event.target)audio.pause()
},true)</script></html>''')
    put(z,'bus/index.html','\n'.join(html))


def offline(z):
    data=json.loads(file(LAB/'summary.json'))
    audit=json.loads(file(LAB/'audit.json'))
    assert len(data['cases'])==6 and data['rates']==RATES and len(audit)==420
    checks={(r['id'],r['targetRate'],r['method']):r for r in audit}
    assert len(checks)==420 and all(r['maxDiff']==r['railSamples']==0 for r in audit)
    for case in data['cases']:
        key=case['id']
        for hz in RATES:
            group=case['rates'][str(hz)]
            folder=('' if hz==44100 else f'hz{hz}/')+key
            for field, filename in [('reference','reference.wav'),('compare','compare.wav'),('input','input.wav')]:
                if hz==44100 and field=='input':
                    assert group[field]==group['reference']
                    continue
                name=folder+'/'+filename
                assert group[field]==name
                audio(z,name,LAB/name,hz if field=='input' else 44100)
            assert len(group['rows'])==14
            for row in group['rows']:
                mode=row['mode']
                check=checks.pop((key,hz,mode))
                assert check['writes']==row['writes']
                name=folder+'/'+mode
                stem=LAB/name
                if hz==44100 and mode=='previous':
                    base='drumLite' if case['source']['bank']==128 else 'adaptive'
                    assert row['path']=='../'+key+'/'+base
                    stem=OUT/key/base
                    row['path']=name
                else:
                    assert row['path']==name
                take(z,name,stem,row)
        case['rows']=case['rates']['44100']['rows']
        for mode,name in case['allRates'].items():
            assert name==f'{key}/{mode}-rates.wav'
            audio(z,name,LAB/name)
    assert not checks
    # Replace the six external references in the CSV as well as in the JSON.
    csv_text=file(LAB/'compare.csv').decode()
    for case in data['cases']:
        key=case['id']
        original='drumLite' if case['source']['bank']==128 else 'adaptive'
        csv_text=csv_text.replace(f'../{key}/{original}',key+'/previous')
    assert '../' not in csv_text
    put(z,'compare.csv',csv_text)
    put(z,'audit.json',file(LAB/'audit.json'))
    raw=json.dumps(data,separators=(',',':'),allow_nan=False)
    put(z,'summary.json',raw)
    put(z,'summary.js','const offlineData = '+raw.replace('<',r'\u003c')+';\n')
    page=file(HERE/'digifm/index.html').decode()
    first=page.index("  const response = await fetch('./summary.json'")
    end=page.index('  cases = data.cases;',first)
    page=page[:first]+'  const data = offlineData;\n'+page[end:]
    page=page.replace('<script>','<script src="summary.js"></script>\n<script>',1)
    page=page.replace("  history.replaceState(null, '', url);",
                      "  if (location.protocol !== 'file:') history.replaceState(null, '', url);")
    page=page.replace('<a href="./compare.csv">','<a href="bus/index.html">Bus timing</a> · <a href="./compare.csv">')
    assert 'fetch(' not in page and 'bus/index.html' in page and 'src="summary.js"' in page
    put(z,'index.html',page)
    hardware(z,data['cases'])
    put(z,'README.txt',"""Extract the complete ZIP and open index.html in a desktop browser.
Six isolated test sounds, five real target PCM rates and fourteen strategies.
Select Joint Plus for emu2413 playback. Choose Play all rates to compare the
five rates for one method. Play A–D always ends with the original Hybrid.
Use the native controls if the browser blocks scripted playback. Lower the
volume before opening any WAV marked Diagnostic.

Open bus/index.html for 30 serialized single-register examples. Start with
Fixed grid at 16,000 Hz. These passed a bus timing model. No hardware recording
is included. Other emulators may change the sound or level substantially.
VGM timing and replay WAVs use 44,100 Hz. VGZ is a gzip copy of the VGM.

See the separate converter ZIP to encode WAV files, and the collection ZIP
for the original 48 solo sounds and staggered nine-channel example.
""")


def converter(z):
    sources=('convert.py','bus_check.py','build.py','codec.py','lowrate.py',
             'encode.c','smooth.h','holds.h','digifm/phase.c','digifm/blocks.c',
             'digifm/grid.c','digifm/run.py','digifm/extra.py')
    for name in sources:
        put(z,'experiments/ym2413-rom-pcm/'+name,file(HERE/name))
    audio(z,'example.wav',LAB/'sgm-kick/reference.wav')
    put(z,'README.md',file(HERE/'CONVERT.md'))


def build(kind, function):
    name=DEST/f'{NAME}-{kind}.zip'
    tmp=name.with_suffix('.zip.tmp')
    with ZipFile(tmp,'w') as z:
        put(z,'LICENSE',file(ROOT/'LICENSE'))
        put(z,'CREDITS.txt',NOTES)
        function(z)
    with ZipFile(tmp) as z:
        assert z.testzip() is None
        assert not any(p.lower().endswith(('.dll','.exe','.sf2','.sf3','.pdb','.pyc')) for p in z.namelist())
        print(name.name,len(z.namelist()),'members',tmp.stat().st_size,'bytes',flush=True)
    tmp.replace(name)
    return name


def main():
    if not __debug__:
        raise SystemExit('Run without -O to keep validation enabled.')
    DEST.mkdir(parents=True,exist_ok=True)
    assets=[build('offline',offline),build('collection',collection),build('converter',converter)]
    for title,source in [('Fixed-16K-piano',BUS/'fluid-piano/grid16000.vgz'),
                         ('Fixed-16K-piano',BUS/'fluid-piano/grid16000.wav'),
                         ('Joint-Plus-kick-rates',LAB/'sgm-kick/plus-rates.wav'),
                         ('Nine-voices-AB',OUT/'nine/balanced-ab.wav')]:
        path=DEST/(title+source.suffix)
        path.write_bytes(file(source))
        assets.append(path)
    lines=[]
    for path in assets:
        with path.open('rb') as f:
            lines.append(hashlib.file_digest(f,'sha256').hexdigest()+'  '+path.name)
    (DEST/'SHA256SUMS.txt').write_text('\n'.join(lines)+'\n',encoding='ascii',newline='\n')


if __name__=='__main__':
    main()
