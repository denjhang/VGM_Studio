#!/usr/bin/env python3
"""Count audible on/off pops straight out of a VGM.

    python cli/tools/pops2.py out.vgm [out2.vgm ...]

Tracks every operator's TL once per 1/60 s frame and counts frame-to-frame
changes of >= 19 dB (25 TL units), split by direction:

    rise   silence -> audible   this is the "pop" / "bubble"
    fall   audible -> silence   a note ending; fast is correct there

Runs on the VGM rather than on rendered audio, so it isolates the register
stream from everything downstream. On the piano the 4-channel build scored 16
rises against 1 on the 2-channel build, and that is what the --pmax slew limit
removes (16 -> 5, shape 0.399 -> 0.398).
"""
import struct
import sys

for p in sys.argv[1:]:
    d = open(p, 'rb').read()
    off = struct.unpack('<I', d[0x34:0x38])[0] + 0x34
    i = off
    smp = 0
    frames = {}
    while i < len(d):
        b = d[i]
        if b == 0x66:
            break
        if b == 0x61:
            smp += struct.unpack('<H', d[i + 1:i + 3])[0]
            i += 3
        elif b in (0x5E, 0x5F):
            r = d[i + 1]
            v = d[i + 2]
            if 0x40 <= r <= 0x55:
                frames.setdefault(smp * 60 // 44100, {})[r] = v
            i += 3
        else:
            i += 1
    frs = sorted(frames)
    ops = sorted({r for f in frames.values() for r in f})
    rise = 0
    fall = 0
    for r in ops:
        cur = 63
        seq = []
        for f in frs:
            v = frames[f].get(r)
            if v is not None:
                cur = v
            seq.append(cur)
        for a, b in zip(seq, seq[1:]):
            if a - b >= 25:
                rise += 1
            if b - a >= 25:
                fall += 1
    print('%-28s jumps >=19 dB: rise %3d  fall %3d' % (p.split('/')[-1], rise, fall))
