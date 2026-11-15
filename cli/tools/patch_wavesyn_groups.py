#!/usr/bin/env python3
"""Widen wavesyn88's .dat from 4 groups to N groups.

The original writes 4 (amp, freq) pairs plus the fundamental into a 64-byte
unit of 16 int32. This patch makes the unit self-describing so the reader can
tell the layouts apart without guessing:

    pairs        [0 .. 2N-1]
    pad          [2N]
    fundamental  [2N+1]                  (0.1 Hz units, as before)
    zeros        [2N+2 .. stride-5]
    scale        [stride-4]              65536 on the last unit, as before
    pad          [stride-3]
    NGROUP       [stride-2]              the group count, so the reader knows
    prec         [stride-1]              as before

    stride = 2*N + 6   (22 ints = 88 bytes for N=8)

Nothing else in the algorithm changes: same coarse scan, same 6-level refine,
same amplitude-weighted fundamental search (now over N groups, which is a
stronger constraint on the shared fundamental), same truncating metrics.

Measured group energies fall off monotonically (HAL 9000 medians, 8 groups:
559k / 428k / 288k / 219k / 197k / 185k / 167k / 154k), so the extra groups
carry progressively less of the signal -- which is what the channel-count
experiment needs to quantify.

usage: patch_wavesyn_groups.py <wavesyn88.c> <out.c> <NGROUP>
"""
import sys

if len(sys.argv) != 4:
    sys.exit("usage: patch_wavesyn_groups.py <in.c> <out.c> <NGROUP>")
src, dst, NG = sys.argv[1], sys.argv[2], int(sys.argv[3])
if NG < 5 or NG > 30:
    sys.exit("NGROUP must be 5..30 (4 stays untouched)")

stride = 2 * NG + 6
fund_i = 2 * NG + 1
scale_i = stride - 4
ng_i = stride - 2
prec_i = stride - 1

s = open(src, encoding="utf-8", errors="surrogateescape").read()

edits = [
    # group count
    ("#define NGROUP  4", "#define NGROUP  %d" % NG),

    # the per-frame value buffer
    ("    int32_t *v = jb->vals + (size_t)fi * 16;",
     "    int32_t *v = jb->vals + (size_t)fi * UNIT_INTS;"),

    # clearing the non-pair fields
    ("    v[8] = 0;\n    v[9] = fund_best;\n    v[10] = v[11] = v[12] = 0;\n"
     "    v[13] = v[14] = v[15] = 0;",
     "    v[2 * NGROUP] = 0;\n"
     "    v[%d] = fund_best;\n"
     "    for (int k = %d; k < %d; k++) v[k] = 0;\n"
     "    v[%d] = 0;\n    v[%d] = NGROUP;\n    v[%d] = 0;"
     % (fund_i, fund_i + 1, scale_i, scale_i + 1, ng_i, prec_i)),

    # trailer
    ("        v[13] = (int32_t)q_trunc(1.0 * 65536.0);       /* 0x4034a7, scale=1 */\n"
     "        v[15] = jb->prec;",
     "        v[%d] = (int32_t)q_trunc(1.0 * 65536.0);       /* 0x4034a7, scale=1 */\n"
     "        v[%d] = jb->prec;" % (scale_i, prec_i)),

    # the allocation and the write size
    ("    int32_t *vals = calloc((size_t)(nf ? nf : 1) * 16, sizeof(int32_t));",
     "    int32_t *vals = calloc((size_t)(nf ? nf : 1) * UNIT_INTS, sizeof(int32_t));"),

    ("    size_t bytes = (size_t)nf * 64;",
     "    size_t bytes = (size_t)nf * UNIT_INTS * 4;"),

    ("    part *tab = calloc((size_t)(nf ? nf : 1) * NGROUP, sizeof(part));",
     "    part *tab = calloc((size_t)(nf ? nf : 1) * NGROUP, sizeof(part));"),

    # UNIT_INTS constant
    ("#define NPASS   4",
     "#define NPASS   4\n#define UNIT_INTS %d" % stride),

    # the referential check also assumes 64-byte units
    ("        long units = rb / 64;", "        long units = rb / (UNIT_INTS * 4);"),
    ("        for (long u = 0; u < units; u++) {\n"
     "            if (!memcmp(img + u * 64, ref + u * 64, 64)) same++;",
     "        for (long u = 0; u < units; u++) {\n"
     "            if (!memcmp(img + u * UNIT_INTS * 4, ref + u * UNIT_INTS * 4,\n"
     "                        (size_t)UNIT_INTS * 4)) same++;"),
]

for old, new in edits:
    n = s.count(old)
    if n != 1:
        sys.exit("pattern appears %d times (want 1): %r" % (n, old[:70]))
    s = s.replace(old, new)

open(dst, "w", encoding="utf-8", errors="surrogateescape").write(s)
print("patched %s: NGROUP %d, unit %d ints (%d bytes)" % (dst, NG, stride, stride * 4))
