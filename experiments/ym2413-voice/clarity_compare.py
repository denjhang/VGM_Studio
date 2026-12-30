"""Export three chip fits and a level-matched listening reel from one WAV."""
import argparse
import json
from pathlib import Path

import numpy as np
from scipy.io import wavfile

import clarity
import continuity
import flow
import flow_metrics
import replay
import wavefit


def reel(target, x, entries):
    """Source, joint fit, tracking, recovery. Preserve complete chip playbacks."""
    clips = [x]
    levels = [x.std()]
    for path, prefix in entries:
        sr, y = wavfile.read(path)
        if sr != replay.RATE or y.ndim != 1 or len(y) < prefix + len(x):
            raise ValueError(f'Unexpected chip recording in {path}')
        y = y.astype(float) / 32768
        clips.append(y)
        levels.append(y[prefix:prefix + len(x)].std())
    if min(levels) <= 0:
        raise ValueError('One of the recordings is silent')
    matched = [y / rms for y, rms in zip(clips, levels)]
    scale = .9 * 32767 / max(np.max(abs(y)) for y in matched)
    gap = np.zeros(round(.35 * replay.RATE))
    samples = np.concatenate([matched[0], *(part for y in matched[1:] for part in (gap, y))])
    with target.open('xb') as f:
        wavfile.write(f, replay.RATE, np.rint(scale * samples).astype('<i2'))


def compare(path, output, hz, lanes):
    x = wavefit.load(path)
    output.mkdir(exist_ok=False, parents=True)
    tracked = flow.fit(x, hz, lanes)
    recovered = clarity.restore(x, hz, *tracked)
    versions = [('refine', clarity.refine(x, hz, lanes)), ('flow', tracked), ('clear', recovered)]
    entries = []
    results = {}
    for mode, (frames, info) in versions:
        base = output / mode
        audit = replay.export(base, hz, frames)
        wav = base.with_suffix('.wav')
        prefix = info['prefix']
        entries.append((wav, prefix))
        _, pcm = wavfile.read(wav)
        y = pcm[prefix:prefix+len(x)].astype(float) / 32768
        edges = continuity.evaluate(x, y, hz, prefix_samples=prefix)['output']
        results[mode] = dict(**audit, **info, **wavefit.metrics(x, y),
                             **flow_metrics.measure(x, y), excess_ppm=edges['excess_ppm'])
    reel(output / 'comparison.wav', x, entries)
    (output / 'metrics.json').write_text(json.dumps(results, indent=2, allow_nan=False) + '\n',
                                        encoding='utf-8')
    return results


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('wav', type=Path)
    ap.add_argument('output', type=Path, help='New output directory')
    ap.add_argument('--hz', type=int, default=60)
    ap.add_argument('--lanes', type=int, choices=(1, 2, 3), default=2)
    args = ap.parse_args()
    if args.output.exists():
        ap.error('Choose a new output directory')
    for name, data in compare(args.wav, args.output, args.hz, args.lanes).items():
        print(name, {k: data[k] for k in ('flutter', 'leak', 'excess_ppm', 'spectrum')})
