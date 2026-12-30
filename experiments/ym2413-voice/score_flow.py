"""Articulate breaths and pauses in a three-lane YM2413 formant score.

Start from the same score and vowel targets as formants.speech. This path
does not analyze a WAV. Each output row is one complete interrupt.
"""
import numpy as np

import formants
import levels
import replay


def _schedule(hz, language, variant):
    hz = replay.check_hz(hz)
    if variant not in ('lines', 'reed'):
        raise ValueError('Expected lines or reed')
    score, marks = formants.speech(hz, language, variant)
    reed = variant == 'reed'
    noise = 0 if reed else 2
    end = len(score) - hz//10
    # Inverse of floor(i * 44100 / hz) on the IRQ grid.
    cuts = [(m['start']*hz + replay.RATE-1)//replay.RATE for m in marks]+[end]
    warm = max(1, round(hz/60))
    # Park the phase counters at F-number 0 in the prelude. The envelopes
    # still run. Attenuation 15 alone would leave a quiet pitched signal.
    park = [(5,0.,15,c!=noise) for c in range(3)]
    for i in range(cuts[0]):
        for c in range(3):
            if not (reed and c == 0) and not (c==noise and marks[0]['kind']=='gap'):
                score[i][c] = (4 if i < warm else 7, 0., 15, True)
            else:
                score[i][c] = park[c]
    for k, m in enumerate(marks):
        a, b = cuts[k:k+2]
        if m['kind']=='gap':
            for i in range(a,b):
                score[i]=park.copy()
                # A pause between vowels in the English score has no
                # frication. Keep F3 primed through that pause as well.
                if not reed and k+1 < len(marks) and marks[k+1]['kind']=='vowel':
                    score[i][noise]=(5,0.,15,True)
        elif m['kind']=='breath':
            # Each breath follows a gap. Prepare Oboe on its final tick(s).
            # Use one smoothly inflected Flute gesture, not independent
            # random frequencies on every IRQ. The three Mandarin breath
            # gestures are /x/, /sh/ and the final affricate in that order.
            # The English example has only the initial /h/.
            if not k or marks[k-1]['kind']!='gap':
                raise ValueError('Breath needs a preceding key-off interval')
            start = max(cuts[k-1]+int(k>1), a-warm)
            for i in range(start,a):
                score[i][noise]=(6,0.,15,True)
            breath_id = sum(v['kind']=='breath' for v in marks[:k])
            f, att = ([(2450,9),(3280,7),(3970,7)][breath_id]
                      if language=='zh' else (2200,9))
            for i in range(a,b):
                y=(i-a+.5)/(b-a)
                # Gentle rise and fall in both level and pitch. Keep the
                # other lanes parked without interrupting the held key.
                pitch=f*(.97+.06*np.sin(np.pi*y)-.018*y)
                level=att+round(3*(1-np.sin(np.pi*y)))
                score[i]=park.copy()
                score[i][noise]=(4,float(pitch),level,True)
            score[b-1][noise]=(4,0.,15,False)
        elif m['kind']=='vowel':
            # Only the frication lane needs a restart. A zero-frequency
            # 04 after a previous note leaves excess FM in 05. Use a low
            # real pitch for 04 and let 07 enter at the target F3.
            if not reed and k and marks[k-1]['kind']=='breath':
                for i in range(a,min(a+warm,b)):
                    score[i][noise]=(4,130.,15,True)
                for i in range(a+warm,min(a+3*warm,b)):
                    _,freq,level,gate=score[i][noise]
                    score[i][noise]=(7,freq,min(15,level+1),gate)
            # Taper only the first and last ~15 ms of each voiced region.
            for i in range(a,b):
                edge = min(i-a,b-1-i)
                if edge < warm:
                    lift=round(2*(1-edge/warm))
                    score[i]=[(p,f,min(15,v+lift),g) for p,f,v,g in score[i]]
    for i in range(end,len(score)):
        score[i]=[(5,0.,15,False)]*3
    return score,marks,cuts


def generate(hz,language,variant):
    """Return register decisions and segment marks, with no edits to PCM."""
    score, marks, cuts = _schedule(hz,language,variant)
    # Three possible attenuations per lane, hence only 27 joint states.
    # Every path preserves the chosen timbres, F-numbers and key gates.
    solver=levels.alternatives(score,hz,cuts[0],len(score)-cuts[0],delta=1)
    result,predicted=solver(320)
    if not np.array_equal(replay.render(hz,result).sum(0), predicted):
        raise ValueError('Level search did not match continuous score playback')
    # Only apply selected changes to sounding notes. A parked phase can
    # leave a small DC offset. Never use that offset as a volume source.
    for frame, original in zip(result,score):
        for c, note in enumerate(original):
            if not note[1] or not note[3]:
                frame[c] = note
    return result,marks
