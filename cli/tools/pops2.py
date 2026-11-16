#!/usr/bin/env python3
"""Count audible on/off pops straight out of a VGM, for any of the three chips.

    python cli/tools/pops2.py out.vgm [out2.vgm ...]

Tracks every operator's TL once per 1/60 s frame and counts frame-to-frame
changes of >= 19 dB (25 TL units), split by direction:

    rise   silence -> audible   this is the "pop" / "bubble"
    fall   audible -> silence   a note ending; fast is correct there

Works on the VGM rather than on rendered audio, so it isolates the register
stream from everything downstream. On the piano the 4-channel OPL3 build scored
16 rises against 1 on the 2-channel build, and that is what --pmax removes.

Chip is detected from the register-write command in the stream:
    0x5E / 0x5F  YMF262   TL at 0x40+op, 6-bit (63 = silent)
    0x54         YM2151   TL at 0x60+op*8+ch, 7-bit (127 = silent)
    0x55         YM2203   TL at 0x40+op*4+ch, 7-bit (127 = silent)
"""
import struct
import sys

# (first reg, last reg, "off" value). Everything at or below the AUDIBLE floor
# counts as silence: on OPM/OPN the field reaches 95 dB but the last 48 dB of it
# is inaudible, and a partial crossing that zone is not a pop. The floor is
# 47 dB below the field's top, the same depth OPL3 has in total.
CFG = {
    0x5E: (0x40, 0x55, 63),
    0x5F: (0x40, 0x55, 63),
    0x54: (0x60, 0x7F, 127),
    0x55: (0x40, 0x7F, 127),
}

for p in sys.argv[1:]:
    d = open(p, 'rb').read()
    off = struct.unpack('<I', d[0x34:0x38])[0] + 0x34
    i = off
    smp = 0
    frames = {}
    cmd = None
    while i < len(d):
        b = d[i]
        if b == 0x66:
            break
        if b == 0x61:
            smp += struct.unpack('<H', d[i + 1:i + 3])[0]
            i += 3
        elif b in CFG:
            cmd = b
            lo, hi, _ = CFG[b]
            r, v = d[i + 1], d[i + 2]
            if lo <= r <= hi:
                frames.setdefault(smp * 60 // 44100, {})[r] = v
            i += 3
        else:
            i += 1
    if cmd is None:
        print('%-28s no chip register writes' % p.split('/')[-1])
        continue
    silent = CFG[cmd][2]
    # TL is 0.75 dB per unit on every target, so "47 dB down" -- OPL3's entire
    # range, and the point past which nothing is audible -- is TL 63 everywhere.
    # On OPM/OPN the field continues to 127 (95 dB); a partial moving around
    # down there is not a pop, so the whole zone counts as silence.
    inaudible = 63

    frs = sorted(frames)
    ops = sorted({r for f in frames.values() for r in f})
    rise = fall = 0
    for r in ops:
        cur = silent
        seq = []
        for f in frs:
            v = frames[f].get(r)
            if v is not None:
                cur = v if v < inaudible else silent
            seq.append(cur)
        for a, b in zip(seq, seq[1:]):
            if a - b >= 25:
                rise += 1
            if b - a >= 25:
                fall += 1
    tag = {0x5E: 'opl3', 0x5F: 'opl3', 0x54: 'opm', 0x55: 'opn'}[cmd]
    print('%-28s %-4s jumps >=19 dB: rise %3d  fall %3d' %
          (p.split('/')[-1], tag, rise, fall))
