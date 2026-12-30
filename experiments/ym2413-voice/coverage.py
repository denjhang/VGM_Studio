"""Windowed peak coverage of a mono source by aligned OPLL replay lanes.

A resolved peak is a local spectral maximum, not a formant or an independent
oscillator. A 50 ms window spans 3 or 6 IRQs. Moving tones, changes of patch,
leakage and modulation can all create extra peaks within that time. Overlapping
windows are correlated observations. The periodicity gate favors sustained
voicing and deliberately excludes many transients. It does not classify speech.

Lane hits count matches in isolation. A lane and the mix hitting the same target
does not establish attribution. Phases can reinforce or cancel in the sum. A
mix hit need not be present in any isolated lane. Peak F1 is the harmonic mean
of precision and recall, unrelated to the first formant or intelligibility.
"""
import numpy as np
from scipy.signal import find_peaks

RATE, WINDOW, HOP, NFFT = 44100, 2205, 735, 8192
LOW, HIGH, LIMIT = 80, 6000, 15
DEPTH, PROMINENCE, SPACING = 25, 3, 60
TOL_HZ, TOL_DB, MASK_HZ = 25, 9, 40
MIN_DENSE = 6
WEIGHT = np.hanning(WINDOW)
FREQ = np.fft.rfftfreq(NFFT, 1 / RATE)
BAND = (FREQ >= LOW) & (FREQ <= HIGH)


def _periodicity(y):
    """Energy-normalized autocorrelation over lags for 75 to 450 Hz."""
    lags = np.arange(RATE // 450, RATE // 75 + 1)
    ac = np.fft.irfft(abs(np.fft.rfft(y, 2 * WINDOW)) ** 2)
    energy = np.r_[0., np.cumsum(y * y)]
    denom = energy[-lags - 1] + energy[-1] - energy[lags]
    return float(np.max(2 * ac[lags] / np.maximum(denom, 1e-30)))


def _peaks(mag):
    """Frequency and level by log-parabolic interpolation, strongest first."""
    floor = mag.max() * 10 ** (-DEPTH / 20)
    idx, _ = find_peaks(mag, height=floor, prominence=mag * (1 - 10 ** (-PROMINENCE / 20)))
    if not len(idx):
        return []
    a, b, c = 20 * np.log10(np.maximum(mag[np.stack([idx - 1, idx, idx + 1])], 1e-30))
    offset = .5 * (c - a) / np.maximum(2 * b - a - c, 1e-12)
    frequencies = (idx + offset) * RATE / NFFT
    db = b + .25 * (c - a) * offset
    result = []
    for i in np.argsort(-db, kind='stable'):
        f = float(frequencies[i])
        if LOW <= f <= HIGH and all(abs(f - prev) >= SPACING for prev, _ in result):
            result.append((f, float(db[i])))
            if len(result) == LIMIT:
                break
    return result


def _matches(source, output):
    # The 60 Hz minimum separation exceeds twice the 25 Hz tolerance in
    # both lists. Each peak can therefore participate in at most one pair.
    return {i: (f, db - level) for i, (target, level) in enumerate(source)
            for f, db in output if abs(f - target) <= TOL_HZ and abs(db - level) <= TOL_DB}


def _window(start, y):
    mag = abs(np.fft.rfft(y * WEIGHT, NFFT, axis=1))
    source, mix, *lanes = map(_peaks, mag)
    if not source:
        return None
    # Half-width of the first Hann null. Off-target includes genuine weak
    # source components omitted by the threshold or the top-15 cap.
    outside = BAND.copy()
    for f, _ in source:
        outside &= abs(FREQ - f) > MASK_HZ
    power = mag[1] ** 2
    hits = _matches(source, mix)
    individual = [_matches(source, lane) for lane in lanes]
    return dict(start=start, source=source, mix=mix, hits=hits, lanes=individual,
                union=set().union(*individual), off=float(power[outside].sum()),
                energy=float(power[BAND].sum()))


def _summary(rows, n_lanes):
    n = len(rows)
    source = sum(len(r['source']) for r in rows)
    mix = sum(len(r['mix']) for r in rows)
    hits = sum(len(r['hits']) for r in rows)
    power = sum(r['energy'] for r in rows)
    counts = [[len(row['lanes'][i]) for row in rows] for i in range(n_lanes)]
    kept = [[len(row['hits'].keys() & row['lanes'][i].keys()) for row in rows]
            for i in range(n_lanes)]

    def ratio(a, b=n):
        return round(a / b, 5) if b else None

    return dict(
        windows=n, source_mean=ratio(source), output_mean=ratio(mix),
        lane_means=[ratio(sum(c)) for c in counts],
        lane_max=[max(c, default=0) for c in counts],
        lane_survivor_max=[max(c, default=0) for c in kept],
        any_lane_5_fraction=ratio(sum(max(v) >= 5 for v in zip(*counts))),
        surviving_5_fraction=ratio(sum(max(v) >= 5 for v in zip(*kept))),
        union_mean=ratio(sum(len(r['union']) for r in rows)),
        supported_mean=ratio(sum(len(r['union'] & r['hits'].keys()) for r in rows)),
        mix_mean=ratio(hits), mix_max=max((len(r['hits']) for r in rows), default=0),
        over3_fraction=ratio(sum(len(r['hits']) > 3 for r in rows)),
        recall=ratio(hits, source), precision=ratio(hits, mix),
        f1=ratio(2 * hits, source + mix), off_target_power=ratio(sum(r['off'] for r in rows), power))


def _example(row, kind):
    source, hits, lanes = row['source'], row['hits'], row['lanes']

    def targets(indices):
        return sorted(round(source[i][0], 1) for i in indices)

    def pairs(d):
        return [dict(target_hz=round(source[i][0], 1), actual_hz=round(f, 1), delta_db=round(db, 2))
                for i, (f, db) in sorted(d.items(), key=lambda item: source[item[0]][0])]

    return dict(kind=kind, time_s=round((row['start'] + WINDOW / 2) / RATE, 6),
                start_sample=row['start'], source_hz=targets(range(len(source))),
                mix_hz=sorted(round(f, 1) for f, _ in row['mix']),
                lane_hits_hz=[targets(lane) for lane in lanes],
                lane_survivors_hz=[targets(lane.keys() & hits.keys()) for lane in lanes],
                mix_hits_hz=targets(hits), pairs=pairs(hits), lane_pairs=[pairs(lane) for lane in lanes])


def evaluate(x, lanes, hz):
    """Analyze actual replay after pre-roll removal. Return JSON-safe values.

    Clip RMS gives a single gain shared by all windows and lanes. No time shift
    or separate normalization of lanes is allowed. The 25 dB peak threshold
    is relative to each trace's own strongest FFT bin in each window. Level
    matching additionally compares actual heights after the shared calibration.
    Power uses the 80–6000 Hz mix only. Counts are averaged per window, while
    precision, recall, F1 and power fractions pool totals. A missing denominator
    yields null. Examples are selected extrema, not random listening tests.
    """
    x, lanes = np.asarray(x, float), np.asarray(lanes, float)
    if (hz not in (60, 120) or x.ndim != 1 or not x.size or lanes.ndim != 2 or
            not 1 <= len(lanes) <= 9 or lanes.shape[1] < len(x)):
        raise ValueError('Expected 60 or 120 Hz and aligned mono source and replay lanes.')
    lanes = lanes[:, :len(x)]
    if not np.isfinite(x).all() or not np.isfinite(lanes).all():
        raise ValueError('Expected finite audio.')
    x = x - x.mean()
    lanes = lanes - lanes.mean(axis=1, keepdims=True)
    mix = lanes.sum(axis=0)
    sx, sy = np.sqrt(np.mean(x * x)), np.sqrt(np.mean(mix * mix))
    gain = float(sx / sy) if sy and sx else 1.
    data = np.vstack((x, mix * gain, lanes * gain))
    starts = range(0, len(x) - WINDOW + 1, HOP)
    energy = [np.var(x[a:a + WINDOW]) for a in starts]
    floor = max(energy, default=0) * .001
    rows = []
    for start, e in zip(starts, energy):
        if e <= floor:
            continue
        segment = data[:, start:start + WINDOW]
        segment = segment - segment.mean(axis=1, keepdims=True)
        if _periodicity(segment[0]) < .45:
            continue
        result = _window(start, segment)
        if result:
            rows.append(result)
    dense = [r for r in rows if len(r['source']) >= MIN_DENSE]
    examples = []
    if rows:
        def lane_score(r):
            return max((len(lane), len(lane.keys() & r['hits'].keys()), len(r['hits']))
                       for lane in r['lanes'])

        def mix_score(r):
            return len(r['hits']), -len(r['mix']), len(r['hits'].keys() & r['union'])

        examples.append(_example(max(rows, key=lane_score), 'lane_max'))
        examples.append(_example(max(rows, key=mix_score), 'mix_max'))
    if dense:
        typical = sorted(dense, key=mix_score)[(len(dense) - 1) // 2]
        examples.append(_example(typical, 'dense_median'))
    return dict(settings=dict(hz=int(hz), sample_rate=RATE, window_ms=50, hop_samples=HOP,
                              ticks_per_window=int(hz // 20), fft_size=NFFT, band_hz=[LOW, HIGH],
                              cap=LIMIT, depth_db=DEPTH, prominence_db=PROMINENCE,
                              spacing_hz=SPACING, tolerance_hz=TOL_HZ, tolerance_db=TOL_DB,
                              mask_hz=MASK_HZ, min_dense=MIN_DENSE, rms_gate_db=-30,
                              periodicity_min=.45, gain=gain, candidate_windows=len(starts)),
                all=_summary(rows, len(lanes)), dense=_summary(dense, len(lanes)), examples=examples)
