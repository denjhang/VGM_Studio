"""Hold a 60 Hz score over pairs of 120 Hz interrupts. Compare the actual exports."""
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import wave

import numpy as np

import replay

HERE = Path(__file__).resolve().parent
AUDIO = HERE / 'audio'
TEMP = HERE / '.temp' / 'rates'
STEMS = ('zh-one', 'zh-two', 'zh-fit', 'zh-fixed', 'zh-lines', 'zh-reed', 'en-fit')
SR = replay.RATE


def pcm(path):
    with wave.open(str(path)) as stream:
        assert (stream.getframerate(), stream.getnchannels(), stream.getsampwidth()) == (SR, 1, 2)
        return stream.readframes(stream.getnframes())


def recover(path, info):
    hz, lanes = info['hz'], info['lanes']
    data = path.read_bytes()
    replay._audit(data, hz, lanes, info['frames'])
    offset = 52 + int.from_bytes(data[52:56], 'little')
    regs = bytearray(64)
    frames = []
    while data[offset] != 0x66:
        while data[offset] == 0x51:
            regs[data[offset+1]] = data[offset+2]
            offset += 3
        assert data[offset] == 0x61
        offset += 3
        row = []
        for c in range(lanes):
            hi, pv = regs[32+c], regs[48+c]
            f = (regs[16+c] + 256*(hi & 1)) * 2**((hi>>1)&7) * replay.UNIT
            row.append((pv>>4, f, pv&15, bool(hi&16)))
        frames.append(row)
    assert replay._vgm(hz, replay._score(hz, frames)[0]) == data
    return frames


def statistics(path, info, frames, length, mask):
    """Use the same active sample mask within each pair of WAVs."""
    start = info['prefix'] if 'prefix' in info else info['marks'][0]['start']
    y = np.frombuffer(pcm(path), '<i2').astype(float)
    peak = abs(y).max()
    y = y[start:start+length]
    assert len(y) == len(mask)
    hz = info['hz']
    ts = np.arange(len(frames))*SR//hz
    p, f, a, on = np.array(frames)[(ts>=start)&(ts<start+length)].transpose(2,0,1)
    held = (on[:-1]>0)&(on[1:]>0)
    live = held & (a[:-1]<15) & (a[1:]<15)
    carrier = f*np.where(p==6, 2, np.where(p==13, .5, 1))
    pitch = abs(np.diff(np.log2(np.maximum(carrier, 1)), axis=0))*12
    level = abs(np.diff(a, axis=0))
    def rate(m):
        return round(float(m.sum())*SR/length, 3)
    def rms_db(s):
        return round(float(20*np.log10(np.sqrt(np.mean(s*s))/peak)), 3)
    return dict(body_rms_db_peak=rms_db(y), active_rms_db_peak=rms_db(y[mask]),
                level_per_s=rate(held & (level>0)), level_3steps_per_s=rate(held & (level>=3)),
                patch_per_s=rate(held & (np.diff(p, axis=0)!=0)),
                pitch_7st_per_s=rate(live & (pitch>=7)), pitch_12st_per_s=rate(live & (pitch>=12)),
                raw_pitch_7st_per_s=rate(live & (abs(np.diff(np.log2(np.maximum(f,1)),axis=0))*12>=7)))


def compare(stem, catalog):
    originals = [AUDIO/f'{stem}-{hz}' for hz in (60,120)]
    info = [catalog[path.name] for path in originals]
    frames = [recover(path.with_suffix('.vgm'), meta) for path,meta in zip(originals,info)]
    count = len(frames[0])
    with TemporaryDirectory(dir=TEMP) as tmp:
        src = Path(tmp)/'source.vgm'
        src.write_bytes(originals[0].with_suffix('.vgm').read_bytes())
        ref = replay._trace(src)
        out = Path(tmp)/'doubled'
        audit = replay.export(out, 120, [row for row in frames[0] for _ in range(2)])
        assert audit['waits'] == {'367':count, '368':count}
        assert ref == replay._trace(out.with_suffix('.vgm')) == replay._trace(out.with_suffix('.vgz'))
        samples = pcm(originals[0].with_suffix('.wav'))
        assert samples == pcm(out.with_suffix('.wav'))
    if 'prefix' in info[0]:
        x = np.frombuffer(pcm(AUDIO/f"{stem.split('-')[0]}-source.wav"), '<i2').astype(float)
        power = np.add.reduceat(x*x, np.arange(0,len(x),441))/441
        mask = np.repeat(power>power.max()*.001,441)[:len(x)]
    else:
        length = min(meta['samples']-SR//10-meta['marks'][0]['start'] for meta in info)
        mask = np.ones(length, dtype=bool)
        for meta in info:
            marks = meta['marks']
            for a,b in zip(marks, marks[1:]):
                if a['kind']=='gap':
                    mask[a['start']-marks[0]['start']:b['start']-marks[0]['start']] = False
    stats = [statistics(path.with_suffix('.wav'),meta,rows,len(mask),mask)
             for path,meta,rows in zip(originals,info,frames)]
    result = dict(same_trace=True, same_pcm16=True, samples=len(samples)//2,
                  trace_sha256=sha256(ref).hexdigest(), pcm_sha256=sha256(samples).hexdigest(),
                  doubled_waits=audit['waits'], body_samples=len(mask), active_samples=int(mask.sum()),
                  original_60=stats[0], original_120=stats[1],
                  delta_120_minus_60={k:round(stats[1][k]-v,3) for k,v in stats[0].items()})
    print(stem, 'identical', stats, flush=True)
    return stem,result


if __name__=='__main__':
    TEMP.mkdir(parents=True, exist_ok=True)
    catalog = json.loads((HERE/'results.json').read_text(encoding='utf-8'))['items']
    with ThreadPoolExecutor(2) as pool:
        tests = dict(pool.map(lambda name: compare(name,catalog), STEMS))
    out = dict(control='Each original 60 Hz register state held for two 120 Hz ticks. No write on odd ticks. '
               'Byte comparisons use libvgm event streams and mono PCM16. The VGM files differ.',
               levels='RMS relative to the corresponding whole-file WAV peak. Body excludes preparation and release. '
               'For wave fits the active mask uses 10 ms source power above -30 dB relative to the strongest bin. '
               'Score clips exclude marked gaps from either rate. Both rates use the same body duration and mask. '
               'RMS is not perceptual loudness.',
               rates='Counts across all lanes per body second, held gates only. Level steps are ~3 dB. '
               'Pitch jumps omit transitions with either attenuation at 15. Pitch uses nominal carrier '
               '(ROM 06 x2, 13 x0.5), raw pitch uses F-number and block. Neither estimates heard fundamental.',
               tests=tests)
    (AUDIO/'rate-control.json').write_text(json.dumps(out,indent=2)+'\n',encoding='utf-8')
