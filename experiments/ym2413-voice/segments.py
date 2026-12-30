"""Probe selected vowel and fricative interiors in the two source.py utterances."""

import numpy as np


# Manual intervals in ms, chosen on the sources alone at 10 ms resolution.
# Use the high-centroid, low-level /x/, /sh/ and /h/ regions and the sustained
# voiced vowel nuclei. Exclude transitions, nasals, liquids, stops and affricates.
# The labels are phonetic cues, not a full forced alignment.
SPANS = {
    "zh": {
        "vowels": [("ni", 110, 260), ("hao", 460, 650),
                   ("shi", 850, 1040), ("jie", 1250, 1470)],
        "fricatives": [("hao /x/", 310, 410), ("shi /sh/", 710, 800)],
    },
    "en": {
        "vowels": [("he", 100, 150), ("llo", 270, 440), ("world", 650, 840)],
        "fricatives": [("hello /h/", 20, 60)],
    },
}


def evaluate(language, x, y):
    """Compare aligned 44.1 kHz mono audio, after removing the YM2413 prefix.

    Return unweighted mean 20 ms frame magnitude cosines in 100 Hz–10 kHz.
    The level error is output minus reference after one utterance-wide RMS
    match. High-band and strongest-three-bin shares use pooled in-band power.
    These scores cover the marked intervals only and do not test intelligibility.
    """
    spans = SPANS[language]
    x, y = np.asarray(x, float), np.asarray(y, float)[:len(x)]
    if x.ndim != 1 or x.shape != y.shape or not np.isfinite([x, y]).all():
        raise ValueError("Expected aligned, finite mono arrays")
    # At 44.1 kHz a 20 ms Hann window gives 50 Hz spacing, with a 10 ms hop.
    signals = np.stack([x, y])
    signals -= signals.mean(axis=1, keepdims=True)
    rms = np.sqrt(np.mean(signals**2, axis=1, keepdims=True))
    if np.min(rms) <= 0:
        raise ValueError("Cannot level-match a silent utterance")
    signals /= rms
    result = {}
    for group, intervals in spans.items():
        starts = [t * 441 for _, a, b in intervals for t in range(a // 10, b // 10 - 1)]
        if len(x) < starts[-1] + 882:
            raise ValueError("Utterance shorter than the reference intervals")
        frames = np.lib.stride_tricks.sliding_window_view(signals, 882, axis=1)[:, starts]
        magnitude = np.abs(np.fft.rfft(frames * np.hanning(882)))[:, :, 2:201]
        power = magnitude**2
        energy = power.sum(axis=2)
        cosine = (magnitude[0] * magnitude[1]).sum(axis=1) / np.maximum(
            1e-20, np.sqrt(energy[0] * energy[1]))
        total = np.maximum(1e-20, energy.sum(axis=1))
        high = power[:, :, 60 - 2:].sum(axis=(1, 2)) / total
        # A few narrow lines can give the right high-band level but poor noise texture.
        top = np.partition(power, -3, axis=2)[:, :, -3:].sum(axis=(1, 2)) / total
        result[group] = dict(
            intervals_ms=intervals, frames=len(starts),
            spectrum=round(float(cosine.mean()), 4),
            level_error_db=round(float(10 * np.log10(total[1] / total[0])), 2),
            source_high_pct=round(float(100 * high[0]), 2),
            output_high_pct=round(float(100 * high[1]), 2),
            source_top3_pct=round(float(100 * top[0]), 2),
            output_top3_pct=round(float(100 * top[1]), 2),
        )
    return result
