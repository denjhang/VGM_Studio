"""Measure curvature concentrated at YM2413 interrupt boundaries.

Use aligned mono 44100 Hz arrays after removing the replay prelude. A step
can smear across two output samples on Studio's linear resampler. Probe the
second difference at centers t-1, t and t+1 against nearby off-grid centers.
These are diagnostics for short transients, not scores of audible clicks or
intelligibility. Legitimate high-frequency changes can also raise them.
"""
import numpy as np


def evaluate(x, y, hz, *, prefix_samples=0):
    """Report power in parts per million of each trace's own AC energy.

    irq_ppm sums squared second differences over all probed centers, so it
    accounts for interrupt density. nearby_ppm estimates the expected power
    in the same number of samples from centers 5 to 44 samples away on each
    side. excess_ppm is their signed difference. p95_step is the 95th
    percentile across boundaries of maximum absolute curvature / AC RMS.
    Pass the original prefix length to preserve fractional-sample IRQ phase.
    """
    x, y = np.asarray(x, float), np.asarray(y, float)[:len(x)]
    if not isinstance(hz, (int, np.integer)) or not 45 <= hz <= 400 or x.ndim != 1 or x.shape != y.shape:
        raise ValueError('Expected aligned mono signals at an integer rate of 45..400 Hz')
    hz = int(hz)
    tick = (prefix_samples * hz + 44099) // 44100
    if prefix_samples < 0 or tick * 44100 // hz != prefix_samples:
        raise ValueError('Prefix must end on an interrupt')
    # Omit the onset, the padded last interval and the release.
    n = len(x) * hz // 44100
    t = (tick + np.arange(1, n+1)) * 44100 // hz - prefix_samples
    t = t[t+45 < len(x)]
    if not len(t):
        return dict(boundaries=0, source=None, output=None)
    edges = t[:, None] + np.arange(-1, 2)
    side = t[:, None] + np.r_[-44:-4, 5:45]

    def measure(z):
        level = z.std()
        if not np.isfinite(level) or level == 0:
            return None
        curvature = np.diff(z, 2) / level
        central = curvature[edges-1]
        scale = central.size / len(z) * 1e6
        power = np.mean(central**2) * scale
        nearby = np.mean(curvature[side-1]**2) * scale
        p95 = np.percentile(np.max(abs(central), axis=1), 95)
        return dict(irq_ppm=round(float(power), 2),
                    nearby_ppm=round(float(nearby), 2),
                    excess_ppm=round(float(power-nearby), 2),
                    p95_step=round(float(p95), 4))

    return dict(boundaries=len(t), source=measure(x), output=measure(y))


if __name__ == '__main__':
    import json
    from pathlib import Path
    from wavefit import load

    here = Path(__file__).resolve().parent
    items = json.loads((here/'results.json').read_text(encoding='utf-8'))['items']
    source = load(here/'audio/zh-source.wav')
    for name, item in items.items():
        if item['language'] == 'zh' and item['kind'] == 'wave':
            pre = item['prefix']
            signal = load(here/f'audio/{name}.wav')[pre:]
            print(name, json.dumps(evaluate(source, signal, item['hz'], prefix_samples=pre)))
