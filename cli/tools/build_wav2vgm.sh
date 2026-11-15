#!/usr/bin/env bash
# 构建 wav2vgm：M88 的 A 层（wavesyn88）+ OPL3 寄存器写出（wav2vgm.c）
#
# 依赖 refs/wavemml（git clone https://github.com/denjhang/wavemml.git refs/wavemml）
#
# 原版 wavesyn88 只认 15/20/30/60 四档（2003 年给复古机的时间粒度）。
# 这里用 patch_wavesyn_hires.py 造一份副本，让它额外接受 prec > 60
# （窗口 = rate/prec）。原文件不动。60 及以下的输出仍与原版逐字节相同。
#
# -ffp-contract=off 必须加：默认会合成 FMA 改变舍入，wavesyn88 就不再逐字节
# 等价于原 exe（见 refs/wavemml/work/handoff/P1-wavesyn-progress.md 第四节）。
set -e
cd "$(dirname "$0")/../.."
export PATH="/d/msys64/mingw64/bin:$PATH"

SRC=refs/wavemml/work/emu_c/wavesyn88.c
OUT=refs/wavemml/work/emu_c/.build
mkdir -p "$OUT"

python cli/tools/patch_wavesyn_hires.py "$SRC" "$OUT/wavesyn_hires.c"

gcc -O2 -ffp-contract=off -c "$OUT/wavesyn_hires.c" -Dmain=wavesyn88_main \
    -o "$OUT/wavesyn88.o"
gcc -O2 -ffp-contract=off -o cli/tools/wav2vgm.exe cli/tools/wav2vgm.c \
    "$OUT/wavesyn88.o" -lm -lpthread

echo "built cli/tools/wav2vgm.exe"
echo "usage: cli/tools/wav2vgm.exe in.wav out.vgm [prec 15|20|30|60|120|240|...]"
