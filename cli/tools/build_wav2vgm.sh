#!/usr/bin/env bash
# Build wav2vgm: WAV -> VGM for OPL3 (YMF262), OPM (YM2151), OPN (YM2203).
#
#   bash cli/tools/build_wav2vgm.sh
#
# One executable, four analysis builds. The A layer
# (refs/wavemml/work/emu_c/wavesyn88.c) fits N sinusoids per frame, and N is a
# compile-time constant, so we compile it four times with different NGROUP and
# different entry symbols. The B layer picks one at run time from --groups.
#
#   NGROUP  4   unit 16 int32    (the original exe, byte-identical)
#   NGROUP  8   unit 22 int32    patch_wavesyn_groups.py
#   NGROUP 12   unit 30 int32
#   NGROUP 18   unit 42 int32
#
# -ffp-contract=off is mandatory: FMA contraction changes rounding and the
# analysis stops being byte-identical to the original exe.
#
# Source layout (one backend per chip, nothing chip-specific in the shared
# files):
#   cli/tools/wav2vgm/main.c        arguments, chip selection
#   cli/tools/wav2vgm/analysis.c    A layer: WAV -> groups per frame
#   cli/tools/wav2vgm/core.c        frame loop: which harmonic, how loud, ramps
#   cli/tools/wav2vgm/vgm.c         VGM container bytes
#   cli/tools/wav2vgm/chips/opl3.c  YMF262: additive 2-op, MULT, fnum/block
#   cli/tools/wav2vgm/chips/opm.c   YM2151: CON=7, MUL, KC/KF
#   cli/tools/wav2vgm/chips/opn.c   YM2203: ALG=7, MUL, fnum/block
set -e
cd "$(dirname "$0")/../.."
export PATH="/d/msys64/mingw64/bin:$PATH"

SRC=refs/wavemml/work/emu_c/wavesyn88.c
OUT=refs/wavemml/work/emu_c/.build
BIN=cli/tools/wav2vgm.exe
mkdir -p "$OUT"

for ng in 4 8 12 18; do
    python cli/tools/patch_wavesyn_hires.py "$SRC" "$OUT/hi_$ng.c" >/dev/null
    if [ "$ng" = "4" ]; then
        cp "$OUT/hi_$ng.c" "$OUT/ng_$ng.c"
    else
        python cli/tools/patch_wavesyn_groups.py "$OUT/hi_$ng.c" "$OUT/ng_$ng.c" "$ng" >/dev/null
    fi
    gcc -O2 -ffp-contract=off -c "$OUT/ng_$ng.c" -Dmain=wavesyn88_$ng \
        -o "$OUT/ng_$ng.o"
done

gcc -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-parameter \
    -o "$BIN" \
    cli/tools/wav2vgm/main.c \
    cli/tools/wav2vgm/analysis.c \
    cli/tools/wav2vgm/core.c \
    cli/tools/wav2vgm/vgm.c \
    cli/tools/wav2vgm/chips/opl3.c \
    cli/tools/wav2vgm/chips/opm.c \
    cli/tools/wav2vgm/chips/opn.c \
    "$OUT/ng_4.o" "$OUT/ng_8.o" "$OUT/ng_12.o" "$OUT/ng_18.o" \
    -lm -lpthread

echo "built $BIN"
echo
echo "usage: $BIN in.wav out.vgm [--chip opl3|opm|opn] [--groups 4|8|12|18] [prec] ..."
