"""Speech score diagnostics. Run this module from the voice experiment.

These tests use the parameter CSV score, independent of the WAV encoder.
The same 60 Hz schedule is duplicated onto a 120 Hz grid. For each optional
intermediate level, score the exact rendered waveform at the two affected
boundaries. Every candidate keeps the original note, instrument and gate.
"""
from itertools import product
import json

import numpy as np

import continuity
import formants
import replay
import wavefit

AUDIO = replay.HERE / 'audio'
SR = replay.RATE


def _expand(score, midpoint=False):
    expanded = []
    for frame, nxt in zip(score, score[1:] + score[-1:]):
        half = []
        for lane, end in zip(frame, nxt):
            p, f, a, on = lane
            if midpoint and on and end[3]:
                a = round((a + end[2]) / 2)
            half.append((p, f, a, on))
        expanded.extend([frame, half])
    return expanded


def _refine(score):
    hold, step = _expand(score), _expand(score, True)
    baseline = replay.render(120, hold).astype(float)
    ramp = replay.render(120, step).astype(float)
    refined = hold.copy()
    # A carrier's output level has no feedback into its two operator phases
    # or envelopes. A short interpolation tail can cross into the next tick.
    # Select independently for disjoint pairs, then verify the final replay.
    simulated = baseline.copy()
    for tick in range(1, len(hold)-1, 2):
        if hold[tick] == step[tick]:
            continue
        t0, t1 = tick*SR//120, (tick+1)*SR//120
        ix = np.array([t0,t1])[:,None] + np.arange(-2,4)
        options = np.stack((baseline[:,ix], ramp[:,ix]))
        varying = [a != b for a,b in zip(hold[tick],step[tick])]
        masks = np.array(list(product(*(range(2 if v else 1) for v in varying))))
        x = options[masks, np.arange(len(varying))].sum(axis=1)
        # Minimize the step around the junction and discourage extra writes.
        # The small regularizer favors the held value on a near tie.
        curvature = np.diff(x, n=2, axis=2)
        costs = (curvature**2).sum(axis=(1,2)) + 1e-7*masks.sum(axis=1)
        choice = masks[np.argmin(costs)]
        refined[tick] = [step[tick][c] if s else hold[tick][c] for c,s in enumerate(choice)]
        for c, s in enumerate(choice):
            if s:
                simulated[c,t0:t1+6] = ramp[c,t0:t1+6]
    if not np.array_equal(simulated, replay.render(120, refined)):
        raise ValueError('The simulated carrier levels differed from continuous replay')
    return refined


def improved(hz, language, variant='lines'):
    """Return the unchanged 60 Hz plan or its phase-aware 120 Hz extension."""
    if hz not in (60, 120) or variant not in ('lines','reed'):
        raise ValueError('Use 60/120 Hz and lines/reed')
    frames, marks = formants.speech(60, language, variant)
    return (_refine(frames) if hz == 120 else frames), marks


def _kinds(score, marks, hz):
    k = 0
    kinds = []
    for i in range(len(score)):
        sample = i*SR//hz
        if k < len(marks) and sample >= marks[k]['start']:
            k += 1
        kinds.append('pre' if not k else
                     'release' if i >= len(score)-hz//10 else marks[k-1]['kind'])
    return kinds


def _same_breath(score, marks):
    # Preserve all original 120 Hz region boundaries, seed and consonant
    # onset. Hold every other draw within a run. Keep reed patch 06 at its
    # original duration by skipping that lane on the first repeated draw.
    result = score.copy()
    run = 0
    for i, kind in enumerate(_kinds(score,marks,120)):
        if kind != 'breath':
            run = 0
            continue
        if run % 2:
            result[i] = [prev if prev[0]==cur[0] else cur for prev,cur in zip(score[i-1],score[i])]
        run += 1
    return result


def _analyze(hz, score, marks, ref, original=None):
    events, lanes = replay._score(hz, score)
    audio = replay.render(hz,score)
    if original:
        imported = replay._trace(AUDIO/(original+'.vgz'))
        assert imported == replay._trace(AUDIO/(original+'.vgm')) == replay._words(hz,events)
        assert np.array_equal(audio,replay._play(imported,lanes))
    y = audio.sum(axis=0,dtype=float)
    tags = _kinds(score, marks, hz)
    movements = {}
    for region in ('vowel', 'breath'):
        indices = [i for i,k in enumerate(tags) if k==region]
        jumps = [abs(current[1]-last[1]) for i in indices if tags[i-1] == region
                 for current,last in zip(score[i],score[i-1])]
        movements[region] = dict(ticks=len(indices),writes=sum(len(events[i]) for i in indices),
                                 jumps_over_70_hz=sum(d>70 for d in jumps))
    odd = [a for frame in events[1::2] for a,v in frame] if hz==120 else []
    x = ref[:len(y)]
    similarity = wavefit.metrics(x,y)
    return dict(samples=len(y),writes=sum(map(len,events)),
                odd_writes=len(odd), odd_non_level_registers=sum(a<0x30 for a in odd),
                regions=movements, same_samples_as_60=np.array_equal(y,ref),
                rms_dbfs_at_normalized_peak=round(float(20*np.log10(y.std()*.9/max(abs(y)))),3),
                corr_to_60=round(float(np.corrcoef(x,y[:len(x)])[0,1]),6),
                spectrum_to_60=similarity['spectrum'], envelope_to_60=similarity['envelope'],
                own_grid=continuity.evaluate(y,y,hz)['output'],
                common_grid=continuity.evaluate(y,y,120)['output'])


def test(language, variant):
    normal, marks = formants.speech(60,language,variant)
    native, marks120 = formants.speech(120,language,variant)
    slow = _expand(normal)
    ref = replay.render(60,normal).sum(axis=0,dtype=float)
    prep = 120//6
    items = dict(
        original60 = _analyze(60,normal,marks,ref,f'{language}-{variant}-60'),
        original120 = _analyze(120,native,marks120,ref,f'{language}-{variant}-120'),
        held120 = _analyze(120,slow,marks,ref),
        native_prep_only = _analyze(120,native[:prep]+slow[prep:],marks,ref),
        native_with_half_breath_redraws = _analyze(120,_same_breath(native,marks120),marks120,ref),
        midpoint_all = _analyze(120,_expand(normal,True),marks,ref),
        midpoint_selected = _analyze(120,_refine(normal),marks,ref))
    assert items['held120']['same_samples_as_60']
    assert items['midpoint_selected']['odd_non_level_registers']==0
    return items


if __name__ == '__main__':
    report = dict(
        method='Original scores checked against VGM and VGZ. Counterfactuals rendered with the same Studio core. The original 60 Hz plan is the reference for correlation, spectrum and envelope. They use the common clip length, including the prelude. Phase can dominate sample correlation. Wavefit.metrics uses 40 ms Hann windows for the magnitude and envelope cosines.',
        common_grid='All tick boundaries on the 120 Hz grid, including positions without writes. Units follow continuity.evaluate. Excess curvature can be signed and can include legitimate transients. No recognition or listening score.',
        regions='Pitch jumps above 70 Hz count lane input changes within continuous vowel or breath regions. The threshold is descriptive. The reed oscillator uses an instrument-specific multiplier.',
        conditions='held120 repeats every original 60 Hz frame. native_prep_only uses only the native 120 Hz lead-in. native_with_half_breath_redraws keeps native 120 Hz timing while holding alternate random breath draws. midpoint_all tries every half-level. midpoint_selected chooses a subset using the rendered phase. All intermediate writes use the 120 Hz grid.',
        scores={})
    for language, variant in product(('zh','en'), ('lines','reed')):
        name = f'{language}-{variant}'
        report['scores'][name] = test(language,variant)
        for key, r in report['scores'][name].items():
            print(name, key, r['odd_writes'], r['corr_to_60'], r['common_grid']['excess_ppm'],flush=True)
    (AUDIO/'score-rate.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
