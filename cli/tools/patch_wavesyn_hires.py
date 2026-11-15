#!/usr/bin/env python3
"""Patch wavesyn88.c so it accepts frame rates above 60.

The original only knows 15/20/30/60 (a 2003 concession to retro hardware).
Two edits:
  * prec_div() gets a `prec > 60` branch instead of exiting
  * the frame width becomes rate/prec when prec > 60, keeping the
    rate/60 * divisor form for the four factory values so those stay
    byte-identical.

usage: patch_wavesyn_hires.py <wavesyn88.c> <out.c>
"""
import sys

src, dst = sys.argv[1], sys.argv[2]
s = open(src, encoding="utf-8", errors="surrogateescape").read()

old_div = (
    "    case 60: return 1;\n"
    "    }\n"
    '    fprintf(stderr, "precision must be 15/20/30/60\\n");\n'
    "    exit(1);\n"
)
new_div = (
    "    case 60: return 1;\n"
    "    }\n"
    "    if (prec > 60) return 1;          /* hires: width set by the caller */\n"
    '    fprintf(stderr, "precision must be >= 15\\n");\n'
    "    exit(1);\n"
)
if old_div not in s:
    sys.exit("prec_div body not found -- upstream changed?")
s = s.replace(old_div, new_div)

old_w = "double w = (double)(rate / 60) * (double)prec_div(prec);   /* 735 etc. */"
new_w = (
    "double w = (prec > 60) ? (double)rate / (double)prec\n"
    "                          : (double)(rate / 60) * (double)prec_div(prec);"
)
if old_w not in s:
    sys.exit("frame-width line not found -- upstream changed?")
s = s.replace(old_w, new_w)

open(dst, "w", encoding="utf-8", errors="surrogateescape").write(s)
print("patched", dst)
