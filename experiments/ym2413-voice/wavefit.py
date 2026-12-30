"""Encode a sound as 1–3 YM2413 ROM channels. No linguistic side information."""
import argparse
import json
from math import ceil, gcd
from pathlib import Path
import struct
import subprocess
import warnings

import numpy as np
from scipy.io import wavfile
from scipy.signal import find_peaks, resample_poly
import replay

HERE = Path(__file__).resolve().parent
SR = replay.RATE


def load(path):
    with warnings.catch_warnings():
        warnings.simplefilter('ignore', wavfile.WavFileWarning)
        sr, x = wavfile.read(path)
    if not len(x) or not (4000 <= sr <= 384000):
        raise ValueError('Expected a nonempty WAV at 4–384 kHz')
    if x.dtype.kind == 'u':
        x = x.astype(float) - 128
    else:
        x = x.astype(float)
    if x.ndim == 2:
        x = x.mean(axis=1)
    if sr != SR:
        g = gcd(sr, SR)
        x = resample_poly(x, SR//g, sr//g)
    if not np.isfinite(x).all():
        raise ValueError('Non-finite samples')
    x -= np.mean(x)
    return x / max(abs(x).max(), 1e-10)


def prepare(hz, lanes, start='short'):
    if start == 'deep':
        recipe = [(10, 4200)]*(hz//15) + [(14, 4200), (11, 4200)]
    elif start == 'cold':
        recipe = [(5, 514)]*(hz//10)
    else:
        recipe = [(4, 514)] + [(7, 514)]*(hz//30)
    frames = [[(p, f, 15, True)]*lanes for p, f in recipe]
    # De-correlate the carriers before the sound begins.
    frames.append([(5, 514+hz*c/lanes, 15, True) for c in range(lanes)])
    return frames


def release(frame, hz):
    return [[(5, f, 15, False) for _, f, _, _ in frame]] * (hz//10)


def analyze(x, hz, weight=5, window_ms=None):
    """Multi-resolution peak proposals. Volume and phase are fitted later."""
    nfft = 4096
    f = np.fft.rfftfreq(nfft, 1/SR)
    emphasis = np.sqrt(1+(2*weight*np.sin(np.pi*f/SR))**2)
    result = []
    for i in range(ceil(len(x)*hz/SR)):
        a, b = i*SR//hz, (i+1)*SR//hz
        if np.max(np.abs(x[a:b]), initial=0) < .003:
            result.append([])
            continue
        pad = ((b-a)//3 if window_ms is None else
               max(0,round((window_ms*SR/1000-(b-a))/2)))
        y = x[max(0, a-pad):b+pad]
        mag = abs(np.fft.rfft(y*np.hanning(len(y)), nfft))
        idx = find_peaks(mag)[0]
        idx = idx[(f[idx]>=58) & (f[idx]<5900)]
        # Retain both high-energy and edge-rich components.
        order = np.argsort(-(mag[idx]*emphasis[idx]))
        freq = []
        for j in idx[order]:
            l, m, r = mag[j-1:j+2]
            v = (j+.5*(r-l)/max(1e-12,2*m-l-r))*SR/nfft
            if all(abs(v-u)>.72*hz for u in freq):
                freq.append(float(v))
            if len(freq) == 7:
                break
        result.append(freq or [140.])
    return result


def groups(x, hz, peaks):
    """Vote for missing fundamentals using resolved peaks over ~50 ms."""
    out=[]
    nfft=8192
    grid=np.fft.rfftfreq(nfft,1/SR)
    for i, short in enumerate(peaks):
        center=int((i+.5)*SR/hz)
        a=x[max(0,center-1102):center+1103]
        mag=abs(np.fft.rfft(a*np.hanning(len(a)),nfft))
        k=find_peaks(mag)[0]
        k=k[(grid[k]>63)&(grid[k]<5700)]
        k=k[np.argsort(-mag[k])[:15]]
        if not len(k) or not short:
            out.append([])
            continue
        f=grid[k]
        proposals=(f[:8,None]/np.arange(1,9)).ravel()
        proposals=proposals[(proposals>65)&(proposals<1750)]
        if not len(proposals):
            out.append([])
            continue
        multiple=np.maximum(1,np.rint(f/proposals[:,None]))
        err=f-multiple*proposals[:,None]
        score=np.sum(np.sqrt(mag[k])*np.exp(-.5*(err/17)**2)/multiple**.35,axis=1)
        roots=[]
        for j in np.argsort(-score):
            p=float(proposals[j])
            if all(abs(p-r)>max(22,p*.06) for r in roots):
                roots.append(p)
            if len(roots)==5:
                break
        out.append(roots)
    return out


def fit(x, hz=120, lanes=3, mode='fit', start='short', tuning=None):
    if not isinstance(hz,int) or not 45 <= hz <= 400 or lanes not in (1,2,3):
        raise ValueError('Use 1–3 voices at an integer IRQ rate from 45 to 400 Hz')
    if not np.max(abs(x)):
        raise ValueError('Source is silent')
    prefix = prepare(hz, lanes, start)
    tuning = dict(tuning or {})
    if mode=='smooth':
        tuning.setdefault('edge',300)
    peaks = analyze(x, hz, {'flat':0,'detail':8}.get(mode,5),tuning.get('window_ms'))
    roots=None
    if mode in ('harmonic','sine'):
        roots=groups(x,hz,peaks)
        prefix=prepare(hz,lanes,'deep')
        if mode=='harmonic':
            # Lane 1 keeps its modulation. Lane 2 has a different harmonic
            # profile. The remaining lane is the narrow residual carrier.
            for i,row in enumerate(prefix):
                row[0]=(7,514,15,True)
                if lanes==3:
                    row[1]=(5,514+hz/3,15,True)
    params = json.dumps(dict(hz=hz, channels=lanes, prefix=prefix, proposals=peaks,
                             mode=mode,roots=roots,tuning=tuning)).encode()
    n = (len(peaks)+len(prefix))*SR//hz-len(prefix)*SR//hz
    target = np.pad(x*.38, (0, n-len(x))).astype('<f4')
    buf = struct.pack('<I',len(params)) + params + target.tobytes()
    raw = subprocess.run(['node', HERE/'fit.mjs'], input=buf, check=True, stdout=subprocess.PIPE).stdout
    size, = struct.unpack_from('<I',raw)
    result = json.loads(raw[4:4+size])
    frames = result['frames']
    actual = np.frombuffer(raw[4+size:],dtype='<f4')
    frames += release(frames[-1], hz)
    verify = replay.render(hz,frames).sum(0)[:len(actual)]
    if not np.array_equal(actual, verify):
        raise ValueError(f'Trial vs. sequencer mismatch: {abs(actual-verify).max():.6f}')
    return frames, dict(prefix=len(prefix)*SR//hz, trials=result['trials'], search_replay_ok=True)


def metrics(x, y):
    """Sample-aligned scores with one constant scale and no lag optimization."""
    y = y[:len(x)].astype(float)
    x, y = x - x.mean(), y - y.mean()
    dot = lambda a,b: float(np.sum(a*b))
    corr = dot(x,y)/max(1e-12, np.sqrt(dot(x,x)*dot(y,y)))
    err = x-y*max(0, dot(x,y))/max(1e-12,dot(y,y))
    snr = 10*np.log10(dot(x,x)/max(1e-12,dot(err,err)))
    def spec(z):
        a = np.lib.stride_tricks.sliding_window_view(np.pad(z, 882),1764)[::441]
        return abs(np.fft.rfft(a*np.hanning(1764)))[:,3:241]
    sx, sy = spec(x),spec(y)
    env = lambda s: np.sqrt(np.sum(s*s,axis=1))
    sim = lambda a,b: dot(a,b)/max(1e-12,np.sqrt(dot(a,a)*dot(b,b)))
    return dict(correlation=round(float(corr),4), snr_db=round(float(snr),2),
                spectrum=round(float(sim(sx,sy)),4), envelope=round(float(sim(env(sx),env(sy))),4))


def encode(path, base, hz=120, lanes=3, mode='fit', start='short', tuning=None):
    x = load(path)
    frames, info = fit(x,hz,lanes,mode,start,tuning)
    audit = replay.export(base,hz,frames)
    y = load(str(base)+'.wav')[info['prefix']:]
    return dict(audit, **info, **metrics(x,y))


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('wav', type=Path)
    ap.add_argument('output', type=Path, help='Output stem without extension')
    ap.add_argument('--hz', type=int, default=120, help='Integer interrupt rate, 45 to 400 Hz')
    ap.add_argument('--lanes', type=int, choices=[1,2,3], default=3)
    ap.add_argument('--mode', choices=['fit','flat','single','detail','harmonic','sine','smooth'], default='fit')
    ap.add_argument('--start', choices=['short','deep','cold'], default='short')
    args = ap.parse_args()
    if any(Path(str(args.output)+ext).exists() for ext in ('.wav','.vgm','.vgz')):
        ap.error('Choose a new output stem to avoid overwriting files')
    print(json.dumps(encode(args.wav,args.output,args.hz,args.lanes,args.mode,args.start), indent=2))
