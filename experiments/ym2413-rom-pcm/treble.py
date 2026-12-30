"""Measure high-frequency output and in-band errors in the original replay WAVs.

Run after build.py. This offline check never filters or rewrites the audio.
"""
import argparse
import csv
import json
from pathlib import Path
import wave

import numpy as np

OUT = Path(__file__).resolve().parents[2] / 'out/YM2413-ROM-PCM'
SR = 44100


def wav(path):
    with wave.open(str(path), 'rb') as f:
        if (f.getframerate(), f.getnchannels(), f.getsampwidth()) != (SR, 1, 2):
            raise ValueError(f'Expected mono PCM16 at {SR} Hz in {path}')
        return np.frombuffer(f.readframes(f.getnframes()), '<i2').astype(float) / 32768


def reference(data):
    # Sum the original notes before the half-gain rounding of source/nine.wav.
    a = np.zeros(data['frames'])
    for k in data['timing']:
        a[k['offset']:k['end']] += wav(OUT/'source'/(k['id']+'.wav'))
    return a


def regions(data):
    yield 'full', 0, data['frames']
    if data['id'] == 'nine':
        yield 'overlap', round(.600*SR), round(.900*SR)
    else:
        on = data['timing'][0]['on']
        yield 'attack', on, on+int(.065*SR)
        if data['id'].endswith('-guitar'):
            yield 'sustain', round(.25*SR), round(2.30*SR)


def spectrum(x, n):
    # Average power across windows. Return bin powers so that integration
    # over a band does not depend on the FFT length or number of windows.
    w = np.hanning(n)
    blocks = np.lib.stride_tricks.sliding_window_view(x, n)[::n//4]
    p = np.mean(np.abs(np.fft.rfft(blocks*w))**2, axis=0)/(n*np.sum(w*w))
    p[1:(n+1)//2] *= 2
    return np.fft.rfftfreq(n, 1/SR), p


def db(power, base=1.0):
    """Power ratio in dB, clipped at -240 dB for exact silence."""
    return round(float(10*np.log10(max(power, 1e-24)/max(base, 1e-24))), 4)


def narrow_peaks(a, b, fs, norm):
    # Long-window line search. Integrate near each centre to include slow drift.
    f, pa = spectrum(a, len(a))
    _, pb = spectrum(b, len(b))
    _, pe = spectrum(b-a, len(a))
    def line(p, centre):
        return db(p[np.abs(f-centre) <= 15].sum(), norm)
    score = np.where((f >= 3400) & (f <= 16000), pe, 0.)
    peaks = []
    for _ in range(6):
        i = score.argmax()
        if not score[i]:
            break
        centre = f[i]
        peaks.append(dict(hz=round(float(centre), 2), aDb=line(pa, centre),
                          bDb=line(pb, centre), errorDb=line(pe, centre)))
        score[np.abs(f-centre) < 100] = 0
    # Check both first-order images of the three strongest source lines.
    # A frequency match is a diagnostic hypothesis, not proof of causation.
    score = np.where((f >= 60) & (f < fs/2), pa, 0.)
    images = []
    for _ in range(3):
        i = score.argmax()
        if not score[i]:
            break
        for image in (fs-f[i], fs+f[i]):
            if 0 < image < SR/2-15:
                images.append(dict(fundamentalOrPartialHz=round(float(f[i]), 2),
                              imageHz=round(float(image), 2), aDb=line(pa, image),
                              bDb=line(pb, image), errorDb=line(pe, image)))
        score[np.abs(f-f[i]) < 100] = 0
    return peaks, images


def measure(a, b, fs, sustain):
    n = min(len(a), 4096)
    f, pa = spectrum(a, n)
    _, pb = spectrum(b, n)
    _, pe = spectrum(b-a, n)

    def band(lo, hi):
        use = (f >= lo) & (f < hi)
        return [p[use].sum() for p in (pa, pb, pe)]

    base, low, error = band(30, 2000)
    ref, sig, diff = band(30, .35*fs)
    _, stop, stop_err = band(.5*fs, SR/2+1) if fs < SR else (0, None, None)
    out = dict(fftFrames=n, passHz=.35*fs, stopHz=.5*fs if fs < SR else None,
               commonADbfs=db(base), commonSnrDb=db(base, error), commonDeltaDb=db(low, base),
               passSnrDb=db(ref, diff), passDeltaDb=db(sig, ref),
               stopDb=db(stop, ref) if stop is not None else None,
               stopErrorDb=db(stop_err, ref) if stop is not None else None,
               maskedSnrDb=db(ref, diff+stop) if stop is not None else None)
    for name, lo, hi in [('hf', 4000, 16000), ('presence', 3400, 8000),
                         ('upper', 8000, 16000), ('top', 16000, SR/2+1),
                         ('above4k', 4000, SR/2+1)]:
        aa, bb, ee = band(lo, hi)
        out[name+'ADb'] = db(aa, base)
        out[name+'Db'] = db(bb, base)
        out[name+'ErrorDb'] = db(ee, base)
    peaks, images = narrow_peaks(a, b, fs, base) if sustain else ([], [])
    out['peakHz'] = peaks[0]['hz'] if peaks else None
    out['peakErrorDb'] = peaks[0]['errorDb'] if peaks else None
    return out, peaks, images


METHOD = {
    'sampleRate': SR,
    'scale': 'A is the sum of original SF2 notes. B is the native replay divided by the declared gain. No other gain, lag or filtering.',
    'regions': 'Frame indices are zero-based, end exclusive. Full includes setup and tail. Attack is the first 65 ms after note-on. Guitar sustain is 0.25 to 2.30 s. Nine-voice overlap is 0.60 to 0.90 s.',
    'power': 'One-sided Hann window FFT. Average bin powers across complete windows, 75% overlap. Integrate bins in [lo, hi), including Nyquist in the top band. All levels use 10 log10 of the power ratio. Absolute power floor 1e-24.',
    'bandsHz': {'common': [30, 2000], 'hf': [4000, 16000], 'presence': [3400, 8000],
                'upper': [8000, 16000], 'top': [16000, 22050], 'above4k': [4000, 22050]},
    'hf': 'For hf, presence, upper, top and above4k, suffix ADb measures A, Db measures B and ErrorDb measures B-A. All are relative to A power at 30–2000 Hz. Compare the same clip and region.',
    'pass': 'common uses 30–2000 Hz for comparisons across all rates. pass uses 30 Hz up to 0.35 × analysisRate. SnrDb compares A to B-A. DeltaDb compares B level to A level. Levels use unweighted power.',
    'rate': 'analysisRate is sourceRate when declared. Otherwise use the legacy nominal register grid 44100/step. Grid rate is not a PCM input rate. writesSec is the file-wide count including all channels.',
    'stop': 'At rates below 44100, stopDb and stopErrorDb measure B and B-A from 0.5 × analysisRate through Nyquist relative to passband A. maskedSnrDb compares passband A to passband error plus stopband B. This ideal band-limited proxy omits the transition band and is not an actual target waveform.',
    'lines': 'Guitar sustain only. One full-region Hann window. Rank six B-A FFT peaks from 3400 to 16000 Hz at least 100 Hz apart. Integrate ±15 Hz per line relative to common A. Image candidates use analysisRate ± three strongest A lines below analysisRate/2. These are predicted frequencies, not proof of a spur.'
}


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--modes', nargs='+', help='Profile IDs, default all available')
    cli.add_argument('--ids', nargs='+', help='Signal IDs, default all available')
    args = cli.parse_args()
    rows, lines = [], []
    for path in sorted(OUT.glob('*/results.json')):
        if args.ids and path.parent.name not in args.ids:
            continue
        data = json.loads(path.read_text(encoding='utf-8'))
        a = reference(data)
        for mode in data['results']:
            key = mode['id']
            if args.modes and key not in args.modes:
                continue
            b = wav(path.parent/(key+'.wav'))/data['gain']
            if len(b) != len(a):
                raise ValueError(f'Duration mismatch for {path.parent.name}/{key}')
            fs = mode.get('sourceRate') or SR/mode.get('step', 1)
            for region, start, end in regions(data):
                r, peaks, images = measure(a[start:end], b[start:end], fs, region=='sustain')
                rows.append(dict(clip=data['id'], mode=key, region=region, startFrame=start,
                                 endFrame=end, gain=data['gain'], sourceRate=mode.get('sourceRate'),
                                 analysisRate=fs, writesSec=round(mode['writesSec'], 3),
                                 vgzBytes=mode['vgz'], **r))
                if peaks:
                    lines.append(dict(clip=data['id'], mode=key, region=region,
                                      peaks=peaks, imageCandidates=images))
    for requested, field in ((args.ids, 'clip'), (args.modes, 'mode')):
        missing = set(requested or []) - {r[field] for r in rows}
        if missing:
            cli.error(f'Unknown {field} IDs: {sorted(missing)}')
    if not rows:
        cli.error('No measurements found. Run build.py first.')
    (OUT/'treble.json').write_text(json.dumps(dict(method=METHOD, rows=rows, lines=lines),
                                   indent=2, ensure_ascii=False, allow_nan=False), encoding='utf-8')
    with (OUT/'treble.csv').open('w', encoding='utf-8', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=rows[0])
        writer.writeheader()
        writer.writerows(rows)
    print(len(rows), 'measurements,', len(lines), 'guitar line spectra')
    for r in rows:
        if r['clip']=='sgm-guitar' and r['region']=='sustain':
            print(f"{r['mode']:<16} HF {r['hfDb']:6.2f} dBr  residual {r['hfErrorDb']:6.2f} dBr  "
                  f"common SNR {r['commonSnrDb']:5.2f} dB  level {r['commonDeltaDb']:+5.2f} dB")


if __name__=='__main__':
    main()
