"""Tick-accurate ROM-only OPLL scores, VGM/VGZ round trips and live-core playback.

Use an integer 45..400 Hz IRQ rate and frames with the same 1..9 lanes. Each lane is a tuple
(ROM patch, base Hz before multipliers, attenuation, key on). Leave the gate
high for a legato patch change. A retrigger needs a low gate on a prior tick.
Include any desired release frames in the score.
"""
from __future__ import annotations

from collections import Counter
import gzip
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

import numpy as np

HERE = Path(__file__).resolve().parent
BIN = HERE.parents[1] / 'cli' / 'build'
CLOCK = 3_579_545
RATE = 44_100
UNIT = CLOCK / (72 * 2**19)
GAIN = 1024  # live_trace volume for one YM2413 in a default-gain VGM
HEADER = 0x100
MIN_HZ, MAX_HZ = 45, 400


def check_hz(hz):
    if not isinstance(hz, (int, np.integer)) or not MIN_HZ <= hz <= MAX_HZ:
        raise ValueError('Expected an integer IRQ rate from 45 to 400 Hz')
    return int(hz)


def pitch(freq):
    """Nearest F-number and block packed into 12 bits, saturating at block 7."""
    freq = float(freq)
    if not math.isfinite(freq) or freq < 0:
        raise ValueError('Expected a finite, nonnegative base frequency')
    raw = min(freq / UNIT, 511 * 128)
    block = 0
    while raw >= 511.5:
        block += 1
        raw *= .5
    return (block << 9) | math.floor(raw + .5)


def _score(hz, frames):
    check_hz(hz)
    if not len(frames) or not 1 <= len(frames[0]) <= 9:
        raise ValueError('Expected a nonempty score of 1..9 lanes')
    lanes = len(frames[0])
    state = {}
    events = []
    for i, frame in enumerate(frames):
        if len(frame) != lanes:
            raise ValueError('Lane count changed')
        changes = []
        for ch, (patch, freq, level, gate) in enumerate(frame):
            if not (1 <= patch <= 15 and patch == int(patch) and
                    0 <= level <= 15 and level == int(level) and gate in (0, 1)):
                raise ValueError(f'Bad patch, attenuation or gate at tick {i}, lane {ch}')
            note = pitch(freq)
            for reg, value in ((0x30 + ch, int(patch) * 16 + int(level)),
                               (0x10 + ch, note & 255),
                               (0x20 + ch, (note >> 8) | (int(gate) << 4))):
                if state.get(reg) != value:
                    changes.append((reg, value))
                    state[reg] = value
        events.append(changes)
    return events, lanes


def _words(hz, events):
    result = bytearray(struct.pack('<4sIII', b'OPL1', len(events) * RATE // hz, CLOCK, GAIN))
    for i, changes in enumerate(events):
        for reg, val in changes:
            result.extend(struct.pack('<II', i * RATE // hz, (reg << 8) | val))
    return result


def _play(words, lanes):
    raw = subprocess.run(['node', HERE / 'replay.mjs', str(lanes)], input=words,
                         stdout=subprocess.PIPE, check=True).stdout
    return np.frombuffer(raw, dtype='<f4').reshape(lanes, struct.unpack_from('<I', words, 4)[0])


def render(hz, frames):
    """Render candidate frames to raw float32 [lanes, samples] without file I/O."""
    hz = check_hz(hz)
    events, lanes = _score(hz, frames)
    return _play(_words(hz, events), lanes)


def _vgm(hz, events):
    data = bytearray(HEADER)
    for i, changes in enumerate(events):
        for reg, val in changes:
            data.extend((0x51, reg, val))
        wait = (i + 1) * RATE // hz - i * RATE // hz
        data.extend(struct.pack('<BH', 0x61, wait))
    data.append(0x66)
    struct.pack_into('<4sII', data, 0, b'Vgm ', len(data) - 4, 0x171)
    for pos, value in ((0x10, CLOCK), (0x18, len(events) * RATE // hz),
                       (0x24, hz), (0x34, HEADER - 0x34)):
        struct.pack_into('<I', data, pos, value)
    return data


def _audit(data, hz, lanes, count):
    """Independently inspect serialized commands, including ticks without writes."""
    hz = check_hz(hz)
    if struct.unpack_from('<I', data, 0x24)[0] != hz:
        raise ValueError('Interrupt rate in VGM header does not match the score')
    remainder = 0
    pos = 0x34 + struct.unpack_from('<I', data, 0x34)[0]
    waits = Counter()
    state = {}
    patches = set()
    tick = samples = switches = starts = writes = max_writes = 0
    while pos < len(data) and data[pos] != 0x66:
        changed = {}
        while data[pos] == 0x51:
            reg, value = data[pos + 1:pos + 3]
            group = reg >> 4
            if group not in (1, 2, 3) or reg & 15 >= lanes or reg in changed:
                raise ValueError('Invalid or duplicate register write on one tick')
            if group == 3:
                if value < 16:
                    raise ValueError('User instrument selected')
                patches.add(value >> 4)
            if group == 2 and value > 31:
                raise ValueError('Unexpected control bits')
            changed[reg] = value
            pos += 3
        for ch in range(lanes):
            key, patch = 0x20 + ch, 0x30 + ch
            before = bool(state.get(key, 0) & 16)
            after = bool(changed.get(key, state.get(key, 0)) & 16)
            starts += after and not before
            if before and after and patch in changed and changed[patch] >> 4 != state[patch] >> 4:
                switches += 1
        state.update(changed)
        writes += len(changed)
        max_writes = max(max_writes, len(changed))
        if data[pos] != 0x61:
            raise ValueError('Unexpected VGM command')
        wait, = struct.unpack_from('<H', data, pos + 1)
        # Unlike the exporter's difference of floors, carry the fractional
        # sample remainder across ticks and check absolute position as well.
        expected, remainder = divmod(RATE + remainder, hz)
        if wait != expected or samples != tick * RATE // hz:
            raise ValueError(f'Off-grid interrupt at tick {tick}')
        waits[str(wait)] += 1
        pos += 3
        samples += wait
        tick += 1
    if data[pos:] != b'\x66' or tick != count or samples != struct.unpack_from('<I', data, 0x18)[0]:
        raise ValueError('End marker or length mismatch')
    return dict(hz=hz, lanes=lanes, frames=tick, samples=samples, writes=writes,
                max_writes=max_writes, waits=dict(waits), patches=sorted(patches),
                held_switches=switches, key_ons=starts, timing_ok=True)


def _trace(path):
    exe = BIN / ('live_trace.exe' if os.name == 'nt' else 'live_trace')
    env = dict(os.environ)
    if os.name == 'nt':
        env['PATH'] = os.pathsep.join((str(BIN), r'D:\msys64\mingw64\bin', env['PATH']))
    # Relative names avoid Windows code-page conversions in the C++ loader.
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        output = Path(tmp) / 'events.bin'
        subprocess.run([exe, path.name, output.relative_to(path.parent)],
                       cwd=path.parent, env=env, check=True)
        return output.read_bytes()


def export(base, hz, frames):
    """Write .vgm, .vgz and mono .wav, with audits from both libvgm imports."""
    hz = check_hz(hz)
    base = Path(base).resolve()
    base.parent.mkdir(exist_ok=True, parents=True)
    events, lanes = _score(hz, frames)
    vgm, vgz, wav = (Path(str(base) + ext) for ext in ('.vgm', '.vgz', '.wav'))
    data = _vgm(hz, events)
    vgm.write_bytes(data)
    vgz.write_bytes(gzip.compress(data, mtime=0))
    audit = _audit(vgm.read_bytes(), hz, lanes, len(frames))
    words = _trace(vgz)
    if words != _trace(vgm) or words != _words(hz, events):
        raise ValueError('libvgm round trip changed timing, device, gain or register data')
    mix = _play(words, lanes).sum(axis=0, dtype=np.float64)
    peak = float(np.max(np.abs(mix)))
    gain = 0.9 / peak if peak else 1.
    pcm = np.rint(mix * (32767 * gain)).astype('<i2')
    with wave.open(str(wav), 'wb') as out:
        out.setparams((1, 2, RATE, len(pcm), 'NONE', 'NONE'))
        out.writeframes(pcm.tobytes())
    return dict(audit, roundtrip_ok=True, raw_peak=peak, gain=gain)
