#!/usr/bin/env python3
"""Decouple the analysis window length from the frame hop in wavesyn88.

Stock: hop == window == rate/prec, so at 60 fps the window is 735 samples
(16.7 ms, ~60 Hz resolution). That is why raising prec past 120 makes things
*worse*: the window shrinks with the hop and the matching pursuit loses its
frequency estimate.

This patch keeps the hop (the output rate) and stretches only the window, so
you can analyse with 1470 or 2205 samples while still emitting an update every
1/60 s. Frames then overlap by (W-1)/W.

usage: patch_wavesyn_window.py <wavesyn88.c> <out.c> <W>   (W >= 1, integer)
"""
import sys

if len(sys.argv) != 4:
    sys.exit("usage: patch_wavesyn_window.py <in.c> <out.c> <W>")

src, dst, W = sys.argv[1], sys.argv[2], int(sys.argv[3])
if W < 1:
    sys.exit("W must be >= 1")

s = open(src, encoding="utf-8", errors="surrogateescape").read()

# The frame table: off[f] advances by one hop, len[f] becomes W hops.
old = """    double b0 = 0.0;
    for (long f = 0; f < nf; f++) {
        off[f] = (int)q_trunc(b0);
        b0 += w;
        off[f + 1] = (int)q_trunc(b0);
        len[f] = off[f + 1] - off[f];
    }"""
new = """    double b0 = 0.0;
    for (long f = 0; f < nf; f++) {
        off[f] = (int)q_trunc(b0);
        b0 += w;
        off[f + 1] = (int)q_trunc(b0);
        len[f] = off[f + 1] - off[f];
    }
    /* window stretches over W hops; hop is unchanged */
    if (W_WINV > 1) {
        for (long f = 0; f < nf; f++)
            len[f] = (int)q_trunc(w * (double)W_WINV);
    }"""
if s.count(old) != 1:
    sys.exit("frame-table block not found -- upstream changed?")
s = s.replace(old, new)

# nf must be counted in hops, plus the extra headroom the longer window needs.
old_nf = "    long nf = (long)q_trunc(((double)ns + 2.0 * w - 1.0) / w);   /* 0x402243 */"
new_nf = ("    long nf = (long)q_trunc(((double)ns + 2.0 * w - 1.0) / w);   /* 0x402243 */\n"
          "    if (W_WINV > 1)  /* keep enough frames for the widened tail */\n"
          "        nf = (long)q_trunc(((double)ns - 1.0) / w) + 1;")
if s.count(old_nf) != 1:
    sys.exit("nf line not found -- upstream changed?")
s = s.replace(old_nf, new_nf)

# Define W_WINV once, above main.
old_base = "static double BASE;                                  /* pow(128, 1/1024) */"
new_base = old_base + "\n#define W_WINV %d" % W
if s.count(old_base) != 1:
    sys.exit("BASE declaration not found -- upstream changed?")
s = s.replace(old_base, new_base)

open(dst, "w", encoding="utf-8", errors="surrogateescape").write(s)
print("patched %s: window = %d x hop" % (dst, W))
