"""Run python held.py for the stationary 15-partial control at both IRQ rates.

Each of the three lanes makes one pitch/level/program choice for 1.1 seconds.
The source is specified analytically, without any reference to a chip waveform.
The fit targets magnitudes, so waveform correlation may be low or negative.
"""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np
from scipy.io import wavfile

import coverage
import replay
import wavefit

HERE = Path(__file__).resolve().parent
AUDIO = HERE / 'audio'
SR = 44100
F0 = 182.
PARTIALS = F0 * np.arange(1, 16)
SIZE = SR * 11 // 10


def source():
    t = np.arange(SIZE) / SR
    shape = np.arange(1, 16) ** -.78
    shape *= (1 + .75*np.exp(-.5*((PARTIALS-700)/165)**2)
              + .9*np.exp(-.5*((PARTIALS-1750)/235)**2))
    x = shape @ np.sin(2*np.pi*PARTIALS[:, None]*t)
    # Short tapers on the diagnostic source only. No processing on the chip.
    x *= np.minimum(1., np.minimum(t, 1.1-t)*200)
    path = AUDIO / 'held-source.wav'
    wavfile.write(path, SR, np.rint(22000*x/abs(x).max()).astype('<i2'))
    return wavefit.load(path)


def score_frames(hz, patches):
    # Entries are (prefix ROM or 'deep', held ROM, input harmonic, attenuation).
    deep = wavefit.prepare(hz, 1, 'deep')
    prefix = [[row[0] if pre == 'deep' else (pre, 514., 15, True)
               for pre, _, _, _ in patches] for row in deep]
    held = [(p, root*F0, att, True) for _, p, root, att in patches]
    frames = prefix + [held]*(hz*11//10) + wavefit.release(held, hz)
    return frames, len(prefix)


def bank(hz, pool):
    # Independent one-lane experiments batched on the nine physical pairs.
    # Only the chosen three lanes are ever written to the exported files.
    candidates = [('deep', 5, root, 0) for root in range(1,16)]
    candidates += [(pre, p, root, 0)
                   for pre in (2, 5, 7, 8, 9, 14)
                   for p in (1, 4, 5, 6, 7, 8, 9)
                   for root in (1, 2, 3, 4, 5)]
    def batch(i):
        frames, start = score_frames(hz, candidates[i:i+9])
        skip = start*SR//hz
        return replay.render(hz, frames)[:, skip:skip+SIZE]
    return candidates, np.concatenate(list(pool.map(batch, range(0,len(candidates),9))))


def pursuit(x, data, recipes):
    """Greedy magnitude fitting then two coordinate passes, using complex sums.

    Score band energy in +/-40 Hz neighborhoods of source partials and
    penalize all remaining power, including harmonics above the 15th.
    Retain phase interference in overlapping partials. Quantized gain is
    estimated at 3 dB per step here and rendered exactly for final metrics.
    """
    n = SR//20
    starts = np.linspace(0,SIZE-n,9).round().astype(int)
    bins = np.fft.rfftfreq(n, 1/SR)
    targets = np.array([np.argsort(abs(bins-f))[:4] for f in PARTIALS])
    windows = np.lib.stride_tricks.sliding_window_view(
        np.vstack((x,data)), n, axis=1)[:, starts]
    spec = np.fft.rfft(windows*np.hanning(n),axis=-1)
    spec[:,:,0] = 0
    band = spec[:,:,targets]
    spec[:,:,targets] = 0
    wanted = np.linalg.norm(band[0],axis=-1)
    wanted /= np.linalg.norm(wanted)
    atoms = band[1:].astype(np.complex64)
    rest = spec[1:].reshape(len(data),-1).astype(np.complex64)
    outside = np.real(rest @ rest.conj().T)
    best = []
    levels = np.arange(11)
    gains = 10.**(-3*levels/20)
    trials = 0
    for k in list(range(3))*3:
        # At first pick the timbre alone. Later additions may rebalance it.
        old = [entry for j,entry in enumerate(best) if j!=k]
        prior = np.zeros(len(atoms))
        for j,level in old:
            prior[j] = gains[level]
        acc = sum((atoms[j]*gains[v] for j,v in old), np.zeros_like(atoms[0]))
        cross = outside @ prior
        const = prior @ cross
        best_cost = np.inf
        for v in (levels if old else [0]):
            g = gains[v]
            z = acc[None,...] + g*atoms
            a = np.sqrt((z.real**2+z.imag**2).sum(-1))
            off = np.maximum(0,const+2*g*cross+g*g*outside.diagonal())
            scale = np.maximum(1e-9,np.sqrt((a*a).sum((1,2))+off))
            fit = a / scale[:,None,None]
            err = ((fit-wanted)**2).sum((1,2)) + 1.2*off/(scale**2)
            # Weight weak partials as well as high-energy peaks.
            err += .025*np.minimum(1, ((fit-wanted)/wanted)**2).mean((1,2))
            for j,_ in old:
                err[j] = np.inf
            j = int(err.argmin())
            trials += len(atoms)-len(old)
            if err[j] < best_cost:
                best_cost = float(err[j])
                choice = j,int(v)
        if k < len(best):
            best[k] = choice
        else:
            best.append(choice)
    return [(*recipes[i][:3],v) for i,v in best], trials, best_cost


def render(x, hz, variant, recipes, data):
    name = f'held-{variant}-{hz}'
    limit = 15 if variant == 'sine' else len(recipes)
    chosen, trials, cost = pursuit(x,data[:limit],recipes[:limit])
    frames, first = score_frames(hz,chosen)
    start = first*SR//hz
    base = AUDIO / name
    audit = replay.export(base,hz,frames)
    words = replay._trace(base.with_suffix('.vgz'))
    events = np.frombuffer(words,dtype='<u4')[4:].reshape(-1,2)
    interior = (events[:,0]>start) & (events[:,0]<start+SIZE)
    assert not interior.any() and audit['key_ons']==3
    lanes = replay._play(words,3)[:,start:start+SIZE]
    assert np.array_equal(lanes,replay.render(hz,frames)[:,start:start+SIZE])
    y = wavefit.load(base.with_suffix('.wav'))[start:]
    audit.update(kind='wave',language='held',variant=variant,prefix=start,
                 trials=trials,search_replay_ok=True,**wavefit.metrics(x,y),
                 coverage=coverage.evaluate(x,lanes,hz),
                 held=dict(f0=F0, harmonics=15, samples=SIZE, interior_writes=0,
                           prefix_frames=frames[:first], body=frames[first],
                           bank_size=limit, search_cost=round(cost,6),
                           choices=chosen))
    print(name,chosen,audit['spectrum'],audit['coverage']['all'],flush=True)
    return name,audit


if __name__ == '__main__':
    AUDIO.mkdir(exist_ok=True)
    target = source()
    results = {}
    with ThreadPoolExecutor(3) as pool:
        for rate in (60,120):
            recipes, data = bank(rate,pool)
            results.update(render(target,rate,v,recipes,data) for v in ('harmonic','sine'))
    (HERE/'held-results.json').write_text(json.dumps(results,indent=2)+'\n',encoding='utf-8')
