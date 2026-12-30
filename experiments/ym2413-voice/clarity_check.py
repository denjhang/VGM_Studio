"""Check detector timing, untouched PCM, and reproducible exports from a WAV."""
import argparse
import gzip
import json
from pathlib import Path
import tempfile

import numpy as np
import clarity
import replay
import wavefit

HERE = Path(__file__).resolve().parent
AUDIO = HERE / 'audio'
SR = replay.RATE


def check_detector():
    """Move the same short burst over a narrow high tone on a fractional grid."""
    hz, first = 97, 6
    edges = np.arange(first, first + hz + 1) * SR // hz - first * SR // hz
    tone = .1 * np.sin(2 * np.pi * 3200 * (np.arange(SR) / SR))
    noise = np.random.default_rng(17).normal(0, .08, edges[5])
    np.testing.assert_array_equal(clarity.detect(tone, edges)[0], np.zeros(hz, bool))
    for tick in (14, 59):
        signal = tone.copy()
        start = edges[tick]
        signal[start:start + len(noise)] = noise
        marked = np.flatnonzero(clarity.detect(signal, edges)[0])
        np.testing.assert_array_equal(marked, np.arange(tick, tick + 5))
    print('97 Hz: tone rejected, burst tracked at ticks [14,19) and [59,64)', flush=True)


def play(name, meta, tmp):
    # The trace utility creates scratch files next to its input.
    path = tmp / (name + '.vgz')
    path.write_bytes((AUDIO / path.name).read_bytes())
    vgm = gzip.decompress(path.read_bytes())
    if vgm != (AUDIO / (name + '.vgm')).read_bytes():
        raise AssertionError(f'{name}: VGM and VGZ differ')
    replay._audit(vgm, meta['hz'], meta['lanes'], meta['frames'])
    pcm = replay._play(replay._trace(path), meta['lanes'])
    if pcm.shape != (meta['lanes'], meta['samples']):
        raise AssertionError(f'{name}: unexpected replay dimensions')
    return pcm


def check_pair(name, meta, parent, x, tmp):
    for field in ('prefix', 'hz', 'frames', 'lanes', 'samples', 'language'):
        if meta[field] != parent[field]:
            raise AssertionError(f'{name}: parent differs in {field}')
    hz, prefix = meta['hz'], meta['prefix']
    first = (prefix * hz + SR - 1) // SR
    count = meta['frames'] - first - hz // 10
    # Compute absolute tick times before subtracting the warmup. Rounding
    # relative to the first audible tick can be off by one sample at 97 Hz.
    edges = np.arange(first, first + count + 1) * SR // hz
    if edges[0] != prefix:
        raise AssertionError(f'{name}: prefix is off the tick grid')
    mask = np.zeros(count, bool)
    allowed = np.zeros(meta['samples'], bool)
    for a, b in meta['runs']:
        if not 0 <= a < b <= count or mask[a:b].any():
            raise AssertionError(f'{name}: invalid run [{a},{b})')
        mask[a:b] = True
        allowed[edges[a]:edges[b] + 3] = True
    np.testing.assert_array_equal(mask, clarity.detect(x, edges - prefix)[0], err_msg=name)
    old = play(meta['parent'], parent, tmp)
    new = play(name, meta, tmp)
    # Keep lane identities and raw float32 bit patterns, including the
    # entire prefix and key-off tail. WAV peak normalization is irrelevant.
    changed = old.view('<u4') != new.view('<u4')
    outside = changed & ~allowed
    if outside.any():
        lane, sample = np.argwhere(outside)[0]
        raise AssertionError(f'{name}: lane {lane + 1} changed at sample {sample}')
    print(f'{name}: {changed.sum()} changed lane samples, 0 outside runs + 3', flush=True)


def validate():
    check_detector()
    items = json.loads((AUDIO / 'clarity.json').read_text(encoding='utf-8'))['items']
    parents = json.loads((AUDIO / 'flow.json').read_text(encoding='utf-8'))['items']
    sources = {m['language'] for m in items.values()}
    waves = {lang: wavefit.load(AUDIO / f'{lang}-source.wav') for lang in sources}
    scratch = HERE / '.temp'
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as folder:
        tmp = Path(folder)
        for name, meta in items.items():
            check_pair(name, meta, parents[meta['parent']], waves[meta['language']], tmp)
        for name, hz, lanes in (('zh-two-clear-60', 60, 2), ('zh-fit-clear-90', 90, 3)):
            if name not in items:
                raise AssertionError(f'{name} missing from clarity.json')
            clarity.encode(AUDIO / 'zh-source.wav', tmp / name, hz, lanes)
            for ext in ('.vgm', '.wav'):
                file = name + ext
                if (tmp / file).read_bytes() != (AUDIO / file).read_bytes():
                    raise AssertionError(f'{file}: fresh WAV conversion differs')
            print(f'{name}: byte-identical VGM and WAV from source', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--synthetic-only', action='store_true',
                        help='run the detector check without a published catalog')
    if parser.parse_args().synthetic_only:
        check_detector()
    else:
        validate()
