"""Estimate a constant musical grid in the source VGM sample clock."""
from bisect import bisect_left
from collections import Counter, defaultdict
from itertools import chain
from math import exp, log
from statistics import median


def _attacks(doc):
    """OPM register 08 gates operators. KC/KF and repeated gates are not attacks."""
    lanes = []
    for channel in doc.get("channels", []):
        writes = []
        segments = (s for n in channel["notes"] for s in n["segments"])
        for segment in chain(channel.get("orphans", []), segments):
            for r in segment["regs"]:
                if r["reg"] == 8 and r["val"] & 7 == channel["index"]:
                    writes.append((segment["atSample"], r["val"] & 0x78))
        gate = 0
        lane = []
        # Stable order keeps an off/on retrigger at a single timestamp intact.
        for at, mask in sorted(writes, key=lambda pair: pair[0]):
            if mask and not gate:
                lane.append(at)
            gate = mask
        lanes.append(lane)
    return lanes


def _periods(lanes, rate):
    """Vote for beat lengths including half/double time and triplet aliases."""
    histogram = Counter()
    unit = rate / 1000
    for lane in lanes:
        for lag in (1, 2, 3, 4, 6, 8):
            for a, b in zip(lane, lane[lag:]):
                histogram[round((b - a) / unit)] += 1 / lag
    votes = defaultdict(float)
    centers = defaultdict(float)
    for ms, count in histogram.items():
        for factor in (1, 2, 3, 4, 6, 8, 1/2, 1/3, 1/4, 2/3, 4/3):
            beat = ms * factor
            if 290 < beat < 1010:  # ~60-200 BPM, allowing jitter at the limits
                index = round(log(beat) * 100)
                weight = count * (1 if factor == 1 else .6)
                votes[index] += weight
                centers[index] += beat * unit * weight
    # Pool neighboring bins so tiny capture jitter cannot split a strong peak.
    peaks = []
    for i in sorted(votes):
        bins = range(i - 1, i + 2)
        mass = sum(votes.get(k, 0) for k in bins)
        period = sum(centers.get(k, 0) for k in bins) / mass
        peaks.append((mass, period))
    selected = []
    for _, period in sorted(peaks, reverse=True):
        if all(abs(period / p - 1) > .018 for p in selected):
            selected.append(period)
            if len(selected) >= 16:
                break
    return selected


def _origin(sample, period):
    sample %= period
    return 0 if period - sample < period * .005 else round(sample)


def _fit(times, period):
    """Refine from short to long spans. A one-frame IOI error drifts over a song."""
    for beats in (4, 16, 64, 256):
        if times[-1] - times[0] < beats * period * .95:
            break
        lengths = []
        for start in times:
            target = start + beats * period
            end = bisect_left(times, target)
            if end == len(times) or target - times[end - 1] < times[end] - target:
                end -= 1
            if abs(times[end] - target) < period * .075:
                lengths.append((times[end] - start) / beats)
        if len(lengths) >= 4:
            period = median(lengths)

    # Densest circular neighborhood locates the beat, including silent lead-ins.
    phases = sorted(t % period for t in times)
    circle = phases + [t + period for t in phases]
    index = max(range(len(phases)), key=lambda i:
                bisect_left(circle, phases[i] + period * .05) - i)
    limit = bisect_left(circle, phases[index] + period * .05)
    origin = median(circle[index:limit]) % period
    width = period * .035
    for _ in range(4):
        observations = []
        for t in times:
            i = round((t - origin) / period)
            if abs(t - origin - i * period) <= width:
                observations.append((i, t))
        if not observations:
            break
        mid = sum(i for i, t in observations) / len(observations)
        variance = sum((i - mid) ** 2 for i, t in observations)
        if variance:
            period = sum((i - mid) * t for i, t in observations) / variance
        intercepts = [t - i * period for i, t in observations]
        origin = median(intercepts)
        # The initial group often starts during chip setup, before steady playback.
        width = min(width, max(period * .004, 2.8 * median(abs(v - origin) for v in intercepts)))
    return period, _origin(origin, period)


def _fraction(values, divisions, tolerance=.02):
    return sum(abs(t * divisions - round(t * divisions)) < tolerance * divisions
               for t in values) / max(len(values), 1)


def _short_clock(lanes, times, period, origin, fine):
    """On short cues, cancel the chip's channel-to-channel write delays."""
    span = (times[-1] - times[0]) * .35
    lengths = []
    for lane in lanes:
        for start in lane:
            end = bisect_left(lane, start + span)
            if end < len(lane):
                dt = lane[end] - start
                beats = round(dt / period * fine) / fine
                if beats >= 1 and abs(dt - beats * period) < .015 * period:
                    lengths.append(dt / beats)
    if len(lengths) < 10:
        return period, origin
    refined = median(lengths)
    ticks = [round((t - origin) / period * fine) for t in times]
    offset = median(t - i * refined / fine for i, t in zip(ticks, times))
    return round(refined, 6), _origin(offset, refined)


def _evaluate(times, intervals, rate, guess):
    period, origin = _fit(times, guess)
    bpm = rate * 60 / period
    phases = [(t - origin) / period for t in times]
    gaps = [dt / period for dt in intervals]
    beat = _fraction(phases, 1)
    half = _fraction(phases, 2)
    regular = max(_fraction(phases, 3), _fraction(phases, 4))
    ticks = _fraction(phases, 24, .009)
    repeating = sum(abs(g - 1) < .03 for g in gaps) / max(1, len(gaps))
    pulse = max(_fraction(gaps, d) for d in (2, 3, 4))
    # Prior is deliberately weak: when two pulses fit, prefer ordinary tempi.
    prior = exp(-5 * log(bpm / 120) ** 2)
    score = (.24 * beat + .10 * half + .20 * regular + .12 * repeating
             + .10 * pulse + .04 * ticks + .20 * prior)
    return dict(bpm=round(bpm, 5), beatSamples=round(period, 6), origin=origin,
                score=round(score, 5))


def detect_tempo(doc):
    """Report a reversible grid estimate. Confidence is a heuristic, not a probability."""
    rate = doc.get("timeBase", {}).get("sampleRate") or 44100
    lanes = _attacks(doc)
    times = sorted(t for lane in lanes for t in lane)
    # Collapse chord spreads for the supplementary inter-channel beat vote only.
    distinct = []
    for t in times:
        if not distinct or t - distinct[-1] > rate * .010:
            distinct.append(t)
    intervals = [b - a for lane in lanes for a, b in zip(lane, lane[1:]) if b > a]
    evidence = dict(channelKeyOns=list(map(len, lanes)), attackGroups=len(distinct),
                    noteBlocks=sum(len(c["notes"]) for c in doc.get("channels", [])))
    estimates = []
    if len(distinct) >= 4 and distinct[-1] - distinct[0] >= rate * .75:
        for period in _periods([*lanes, distinct], rate):
            estimates.append(_evaluate(times, intervals, rate, period))
    if not estimates:
        return dict(bpm=120, beatSamples=rate / 2, origin=0, confidence=0, score=0,
                    subdivision=4, fineSubdivision=4, keyOns=len(times),
                    evidence=evidence, alternatives=[], estimated=False)

    estimates.sort(key=lambda x: x["score"], reverse=True)
    best = estimates[0]
    period = best["beatSamples"]
    alternatives = []
    for e in estimates[1:]:
        if all(abs(e["beatSamples"] / x["beatSamples"] - 1) > .02 for x in [best, *alternatives]):
            alternatives.append(e)
            if len(alternatives) == 3:
                break
    phases = [(t - best["origin"]) / period for t in times]
    gaps = [dt / period for dt in intervals]
    # Same-channel spacing identifies the musical pulse even with delayed echoes.
    subdivision = next((d for d in (1, 2, 3, 4, 6, 8)
                        if _fraction(gaps, d) >= .90), 4)
    fine = next((d for d in (1, 2, 3, 4, 6, 8, 12, 16, 24)
                 if d % subdivision == 0 and _fraction(phases, d, .012) >= .94), subdivision)
    if times[-1] - times[0] < 16 * period and _fraction(phases, fine, .012) >= .94:
        period, origin = _short_clock(lanes, times, period, best["origin"], fine)
        best.update(beatSamples=period, bpm=round(rate * 60 / period, 5), origin=origin)
        phases = [(t - origin) / period for t in times]
    errors = sorted(abs(t - round(t * fine) / fine) * period for t in phases)
    aligned = _fraction(phases, fine, .012)
    evidence.update(onBeat=round(_fraction(phases, 1), 4), aligned=round(aligned, 4),
                    medianErrorSamples=round(median(errors), 2),
                    p95ErrorSamples=round(errors[int((len(errors) - 1) * .95)], 2))
    margin = best["score"] - alternatives[0]["score"] if alternatives else 0
    support = min(1, (len(distinct) - 2) / 12, (times[-1] - times[0]) / period / 6)
    confidence = support * aligned * (.65 + .35 * min(1, margin / .15))
    return dict(**best, confidence=round(confidence, 3), keyOns=len(times),
                subdivision=subdivision, fineSubdivision=fine,
                evidence=evidence, alternatives=alternatives, estimated=True)
