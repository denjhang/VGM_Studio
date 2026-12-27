"""Build independent test hits, then verify and measure the exported streams."""
import base64, json, struct, wave, zipfile
from search import ROOT, HERE, OUT, WORK, RATE, np, measure, subprocess

BIN = ROOT/'cli'/'build'
STEP = RATE//60
SPACE = 13230
COUNT = 8


def fui(title, key, note, programs, offsets, levels):
    # Standalone ROM instrument. The fixed-note directive belongs to Studio.
    macro = lambda seq: dict(val=seq,loop=255,rel=255,speed=1)
    obj=dict(type=13,opllPreset=programs[0],ops=2,op=[{},dict(tl=0)],
             name=title+'-note:'+note+'-noteoff:'+str(len(levels)),
             macros=[macro(levels),macro(offsets),macro([]),macro(programs)])
    src=WORK/'voice.json'
    src.write_text(json.dumps(obj))
    path=OUT/(title+'.fui')
    def cli(*args):
        subprocess.run([BIN/'studio.exe',*args],check=True)
    cli('encode',src,path)
    cli('decode',path,src)
    decoded=json.loads(src.read_bytes())
    assert decoded['name']==obj['name'] and decoded['opllPreset']==programs[0]
    assert [m['val'] for m in decoded['macros'][:4]]==[levels,offsets,[],programs]
    trace=WORK/'voice.bin'
    cli('audition-trace',src,trace,str(key),'60')
    events=[]
    for t,w in np.fromfile(trace,dtype='<u4')[4:].reshape(-1,2).tolist():
        r,v=w>>8,w&255
        if r<8 or t<1 or t>len(levels)*STEP:continue
        assert r in (16,32,48)
        if r==48:
            assert v>=16
            v=(v&240)+min(15,(v&15)+2)
        events.append((t-1,r,v))
    # Studio's fixed gate ends one tick after the volume reaches zero.
    events.append((len(levels)*STEP,32,next(v for _,r,v in events if r==32)&15))
    return events


def old():
    # First 50 ms of Paradise v154 FM6 White Noise SD. Silence at tick 3.
    return [(0,16,176),(0,32,19),(0,48,162),(735,48,178),(735,32,3),
            (735,32,19),(1470,48,210),(2205,48,191),(2940,48,143),
            (3675,48,191),(4410,48,79),(4448,32,3)]


def burst(seed):
    # Pseudo-random register control only. Hold the gate and the upper
    # frequency bits. Emit at most two register writes every 15 samples.
    rng=np.random.default_rng(seed)
    rows=[]
    previous=None
    for t in range(0,2205,15):
        p=13 if t==0 else 11 if t==15 else int(rng.choice([11,13]))
        if previous!=p:rows.append((t,48,p*16+2))
        rows.append((t,16,int(rng.integers(256))))
        if t==0:rows.append((t,32,31))
        previous=p
    return rows+[(2205,48,p*16+15),(2205,32,15)]


def vgm(title,hits,duration):
    data=bytearray(0x100)
    data[:4]=b'Vgm '
    writes=[]
    at=0
    def advance(t):
        nonlocal at
        assert 0<=t-at<=65535
        if at<t:data.extend(struct.pack('<BH',0x61,t-at))
        at=t
    for start,hit in hits:
        for t,r,v in hit:
            assert r in (16,32,48) and (r!=48 or v>=16)
            advance(start+t)
            data.extend((0x51,r,v))
            writes.append((at,256*r+v))
    advance(duration)
    data.append(0x66)
    for offset,value in [(4,len(data)-4),(8,0x171),(16,3579545),(24,duration),(52,0xcc)]:
        struct.pack_into('<I',data,offset,value)
    path=OUT/(title+'.vgm')
    path.write_bytes(data)
    trace=WORK/'check.bin'
    subprocess.run([BIN/'live_trace.exe',path,trace],check=True)
    words=np.fromfile(trace,dtype='<u4')
    assert words[1]==duration and np.array_equal(words[4:].reshape(-1,2),writes)
    raw=subprocess.check_output(['node',HERE/'play.mjs',trace])
    samples=np.frombuffer(raw,dtype='<f4')
    assert len(samples)==duration and np.isfinite(samples).all()
    return samples


def wav(title,samples):
    with wave.open(str(OUT/(title+'.wav')),'wb') as f:
        f.setparams((1,2,RATE,0,'NONE','not compressed'))
        f.writeframes(np.rint(samples*32767).astype('<i2').tobytes())


def listening_page(names,metrics):
    html = ['''<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>YM2413 noise study · VGM Studio</title>
<style>
*{box-sizing:border-box}body{background:#10141b;color:#eef2fa;margin:5vh auto;padding:0 20px;max-width:860px;font:15px/1.5 system-ui}
h1{font-size:clamp(26px,5vw,42px);margin:8px 0}small{letter-spacing:2px;color:#6ae2c0;font-weight:700}
p,footer{color:#afbdd0}article{padding:16px 20px;margin:12px 0;background:#1b222d;border-radius:10px;border:1px solid #303949}
header{display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap}
b{font-size:17px}code{color:#aebdd4}svg,audio{display:block;width:100%;height:42px;margin-top:10px}
audio{height:34px;color-scheme:dark}footer{font-size:13px;margin:20px 0 36px}
</style><small>VGM STUDIO &nbsp; / &nbsp; YM2413</small>
<h1>How close can one channel get to white noise?</h1>
<p>ROM presets only · Eight level-matched hits per test · No rhythm mode<br>
Look for fewer narrow peaks and lower repetition. Compare B and C at 60 Hz with the faster register changes in D.</p>''']
    for name,color in zip(names,['#ffb679','#81b9ff','#65dfbf','#c1a1ff']):
        path=OUT/(name+'.wav')
        with wave.open(str(path)) as f:
            hits=np.frombuffer(f.readframes(f.getnframes()),'<i2').reshape(COUNT,-1)[:,:2205].astype(float)
        power=(abs(np.fft.rfft(hits*np.hanning(2205)))**2).mean(0)[1:751].reshape(150,5).mean(1)
        y=np.clip(40+10*np.log10(np.maximum(1e-10,power/power.max())),1,40)
        bars=''.join(f'M{5*i} 42v-{height:.1f}' for i,height in enumerate(y))
        src=base64.b64encode(path.read_bytes()).decode()
        flat,_,ac=metrics[name][:3]
        html.append(f'''<article><header><b style="color:{color}">{name}</b>
<code>Flatness {flat:.3f} &nbsp; Repetition {ac:.3f}</code></header>
<svg viewBox="0 0 750 42" preserveAspectRatio="none" aria-label="Mean spectrum up to 15 kHz"><path d="{bars}" stroke="{color}" stroke-width="3"/></svg>
<audio controls preload="none" aria-label="{name}" src="data:audio/wav;base64,{src}"></audio></article>''')
    html.append('''<footer>Each spectrum covers 0–15 kHz and 40 dB relative to its own peak. Gaussian reference for the same 50 ms analysis: flatness 0.969, repetition 0.065. Recorded in libvgm emu2413. Hardware untested.</footer>
<script>document.addEventListener("play",e=>{for(const a of document.querySelectorAll("audio"))if(a!==e.target){a.pause();a.currentTime=0}},true)</script></html>''')
    (OUT/'Listen.html').write_text(''.join(html),encoding='utf8')


def main():
    OUT.mkdir(parents=True,exist_ok=True)
    WORK.mkdir(parents=True,exist_ok=True)
    b='B - White SD 01-04'
    c='C - White SD 06-04'
    d='D - White SD 13-11 Fast'
    s='S - Noise Sustain 01-04'
    # Two alternatives that work with Studio's ordinary 60 Hz instrument clock.
    cases={'A - Paradise v154 SD':old(),
           b:fui(b,109,'C#8',[1,4,4],[],[15,15,15,0]),
           c:fui(c,55,'G3',[6,4,4],[0,58,59],[15,15,15,0]),
           d:None}
    metrics={}
    compare=[]
    for title,ev in cases.items():
        x=vgm(title,[(SPACE*i,ev or burst(4400+i)) for i in range(COUNT)],SPACE*COUNT)
        windows=x.reshape(COUNT,-1)[:,:2205]
        m=measure(windows)
        assert m[:,5].min()>.001
        ref=m.mean(0)
        metrics[title]=[round(float(ref[i]),4) for i in (1,2,3,4,5)]
        print(title,metrics[title],flush=True)
        # Only the listening WAVs use a scalar gain. No filters or mixed-in audio.
        x=x*(.065/np.sqrt(np.mean(windows**2)))
        assert abs(x).max()<.97
        wav(title,x)
        compare.extend([x,np.zeros(26460)])
    wav('ABCD',np.concatenate(compare))
    long=fui(s,109,'C#8',[1,4],[],[15]*30+[0])
    audio=vgm(s,[(0,long)],RATE)
    wav(s,audio*(.065/np.sqrt(np.mean(audio[:22050]**2))))
    print('S',measure(audio[:22050].reshape(-1,2205)).mean(0).round(4))
    reference=measure(np.random.default_rng(379).normal(size=(256,2205))).mean(0)
    metrics['White reference (analysis only)']=[round(float(reference[i]),4) for i in (1,2,3,4)]
    (OUT/'metrics.json').write_text(json.dumps(metrics,indent=2))
    listening_page(cases,metrics)
    files=[OUT/'ABCD.wav', OUT/'metrics.json', OUT/'Listen.html']
    for name in [*cases,s]:
        files.extend(OUT/(name+ext) for ext in ('.vgm','.wav'))
    files.extend(OUT/(name+'.fui') for name in (b,c,s))
    with zipfile.ZipFile(OUT/'YM2413-Noise.zip','w',zipfile.ZIP_DEFLATED) as z:
        for path in files:z.write(path,path.name)
        if (HERE/'README.md').exists():z.write(HERE/'README.md','README.md')


if __name__=='__main__':
    main()
