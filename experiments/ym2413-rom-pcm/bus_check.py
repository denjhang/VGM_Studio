"""Audit the ROM PCM matrix and serialize setup/stop for the one-register profiles."""
import csv
import gzip
import json
import struct
import subprocess

from build import metrics, replay, signals
from codec import CLOCK, HERE, OUT, SR, START, readwav
import numpy as np

# Two 16-cycle bursts at half the previous F-numbers preserve the phase
# reached by the original two 8-cycle bursts. Only data register 0x30
# changes during the note. Times below are absolute VGM ticks.
ORIGINAL_SETUP = [
    (0, 48, 143), (0, 32, 16),
    (4000, 48, 95), (4000, 16, 128), (4000, 32, 31),
    (4007, 48, 111), (4007, 16, 244), (4007, 32, 30),
    (4014, 48, 143), (4014, 16, 0), (4014, 32, 16),
]
SERIAL_SETUP = [
    (0, 48, 143), (12, 32, 16), (3910, 32, 30), (3930, 48, 95),
    (3954, 16, 192), (3968, 16, 0), (3985, 48, 111),
    (4000, 16, 122), (4014, 16, 0), (4030, 48, 143), (4045, 32, 16),
]


def parse(data):
    """Read the fixed-header, single-chip subset written by this lab."""
    assert data[:4] == b'Vgm ' and struct.unpack_from('<I', data, 0x10)[0] == CLOCK
    assert struct.unpack_from('<I', data, 0x34)[0] + 0x34 == 256
    events = []
    pos, tick = 256, 0
    while pos < len(data):
        cmd = data[pos]
        pos += 1
        if cmd == 0x51:
            events.append((tick, data[pos], data[pos+1]))
            pos += 2
        elif cmd == 0x61:
            tick += struct.unpack_from('<H', data, pos)[0]
            pos += 2
        elif 0x70 <= cmd <= 0x7f:
            tick += cmd - 0x6f
        elif cmd == 0x66:
            break
        else:
            raise ValueError(f'Unknown command {cmd:#x} at {pos-1}')
    assert pos == len(data) and data[-1] == 0x66
    assert tick == struct.unpack_from('<I', data, 0x18)[0]
    return np.asarray(events, dtype=np.int64), tick


def measure(events):
    tick, reg, _ = events.T
    gaps = np.diff(tick)
    changes = reg[1:] != reg[:-1]
    required = 84 + 12*changes
    # The first address can be latched before playback. Accumulate any
    # backlog in clock*tick units and drain it during longer waits.
    work = np.r_[0, np.cumsum(required)]*SR - (tick-tick[0])*CLOCK
    delay = work - np.minimum.accumulate(work)
    return dict(
        writes=len(tick), addresses=int(changes.sum()+1), minGap=int(gaps.min()),
        sameTick=int((gaps == 0).sum()), oneTick=int((gaps == 1).sum()),
        outsideSpec=int((gaps*CLOCK < required*SR).sum()),
        peakWrites10ms=int(np.max(np.searchsorted(tick, tick+SR//100)-np.arange(len(tick)))),
        maxDelayUs=round(float(delay.max())*1e6/(CLOCK*SR), 3),
    )


def serialize(data, events, frames, hz, last):
    if not np.array_equal(events[:len(ORIGINAL_SETUP)], ORIGINAL_SETUP):
        raise ValueError('Unexpected phase setup')
    series = SERIAL_SETUP.copy()
    for tick, reg, value in events[len(ORIGINAL_SETUP):]:
        when = max(tick, series[-1][0] + SR//hz)
        if tick <= last:
            assert when == tick and reg == 0x30
        series.append((when, reg, value))

    raw = bytearray(data[:256])
    now = 0
    for tick, reg, value in [*series, (frames, 0, 0)]:
        gap = int(tick) - now
        assert gap >= 0
        while gap > 65535:
            raw.extend((0x61, 255, 255))
            gap -= 65535
        if gap > 16:
            raw.extend(struct.pack('<BH', 0x61, gap))
        elif gap:
            raw.append(0x6f+gap)
        if tick < frames:
            raw.extend((0x51, reg, value))
        now = int(tick)
    raw.append(0x66)
    struct.pack_into('<I', raw, 4, len(raw)-4)
    return bytes(raw)


def render(path, target, data, last):
    target.parent.mkdir(exist_ok=True, parents=True)
    target.with_suffix('.vgm').write_bytes(data)
    target.with_suffix('.vgz').write_bytes(gzip.compress(data, compresslevel=9, mtime=0))
    wav = target.with_suffix('.wav')
    replay(target, '.vgm', wav)
    raw = wav.read_bytes()
    replay(target, '.vgz', wav)
    assert raw == wav.read_bytes()
    original = readwav(path.with_suffix('.wav'))
    assert np.array_equal(readwav(wav)[START:last+1], original[START:last+1])
    if target.parent.name == 'fluid-piano':
        tracks, timing = signals('fluid-piano')
        for core in ('emu2413', 'nuked', 'mame'):
            other = wav
            if core != 'emu2413':
                other = target.with_name(f'{target.name}-{core}.wav')
                replay(target, '.vgm', other, core)
            stats = metrics(tracks[0], readwav(other), timing)
            print(target.name, core, round(stats['snr'], 2), round(stats['corr'], 3))


def audit(case, path, hz, mode, target=None):
    first, last = case['source']['noteOnFrame'], case['source']['lastNonzeroFrame']
    data = path.with_suffix('.vgm').read_bytes()
    events, frames = parse(data)
    if target is not None:
        data = serialize(data, events, frames, hz, last)
        events, _ = parse(data)
        assert measure(events)['outsideSpec'] == 0
        render(path, target, data, last)
    full = measure(events)
    active = events[(events[:, 0] >= first) & (events[:, 0] <= last)]
    return dict(name=case['id'], mode=mode, hz=hz, fullOutsideSpec=full['outsideSpec'],
                fullMinGap=full['minGap'], **measure(active),
                writeHz=round(len(active)*SR/(last-first+1), 2))


def main(dest=OUT/'bus-check'):
    rows, checked = [], []
    for case in json.loads((OUT/'digifm/summary.json').read_text(encoding='utf8'))['cases']:
        name = case['id']
        for hz in (6000, 8000, 11025, 16000, 22050):
            mode = 'hz22050' if hz == 22050 else f'grid{hz}'
            target = dest/name/mode
            rows.append(audit(case, OUT/name/mode, hz, mode, target))
            checked.append(target.with_suffix('.vgm'))
        for hz, table in case['rates'].items():
            for row in table['rows']:
                rows.append(audit(case, OUT/'digifm'/row['path'], int(hz), row['mode']))
    checks = json.loads(subprocess.check_output(['node', HERE/'digifm/verify.mjs', *checked]))
    assert len(checks) == len(checked)
    with (dest/'timing.csv').open('w', newline='') as file:
        writer = csv.DictWriter(file, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    print('Audited', len(rows), 'files. Split setup', len(checks),
          'WASM max diff', max(r['maxDiff'] for r in checks))


if __name__ == '__main__':
    main()
