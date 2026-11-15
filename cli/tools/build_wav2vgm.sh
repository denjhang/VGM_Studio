#!/usr/bin/env bash
# 构建 wav2vgm 家族：M88 的 A 层（wavesyn88）+ OPL3 寄存器写出（wav2vgm.c）
#
# 依赖 refs/wavemml（git clone https://github.com/denjhang/wavemml.git refs/wavemml）
#
# 一个源码 wav2vgm.c，三个可执行文件（.dat 布局运行时自动识别）：
#   wav2vgm.exe    4 组正弦 → 2 个 OPL3 通道     （原版 M88 的通道数）
#   wav2vgm8.exe   8 组正弦 → 4 个 OPL3 通道
#   wav2vgm18.exe 18 组正弦 → 9 个 OPL3 通道     （整颗 OPL3 全用上）
#
# 三处 patch，refs/wavemml 里的原文件都不动：
#   patch_wavesyn_hires.py   让 prec_div 接受 prec > 60（窗口 = rate/prec）
#   patch_wavesyn_groups.py  NGROUP 4→N，单元自描述（2N+6 个 int32）
#   patch_wavesyn_window.py  窗口 = W 个 hop（默认不启用）
# 4 组 + prec<=60 的输出仍与原 exe 逐字节相同。
#
# -ffp-contract=off 必须加：默认会合成 FMA 改变舍入，wavesyn88 就不再逐字节
# 等价于原 exe（见 refs/wavemml/work/handoff/P1-wavesyn-progress.md 第四节）。
set -e
cd "$(dirname "$0")/../.."
export PATH="/d/msys64/mingw64/bin:$PATH"

SRC=refs/wavemml/work/emu_c/wavesyn88.c
OUT=refs/wavemml/work/emu_c/.build
mkdir -p "$OUT"

build() {          # build <exe-suffix> <ngroups>
    local tag=$1 ng=$2
    python cli/tools/patch_wavesyn_hires.py "$SRC" "$OUT/hi_$tag.c" >/dev/null
    if [ "$ng" = "4" ]; then
        cp "$OUT/hi_$tag.c" "$OUT/ng_$tag.c"
    else
        python cli/tools/patch_wavesyn_groups.py "$OUT/hi_$tag.c" "$OUT/ng_$tag.c" "$ng"
    fi
    gcc -O2 -ffp-contract=off -c "$OUT/ng_$tag.c" -Dmain=wavesyn88_main \
        -o "$OUT/ng_$tag.o"
    gcc -O2 -ffp-contract=off -o "cli/tools/wav2vgm$tag.exe" cli/tools/wav2vgm.c \
        "$OUT/ng_$tag.o" -lm -lpthread
    echo "built cli/tools/wav2vgm$tag.exe ($ng groups -> $((ng / 2)) OPL3 channels)"
}

build ""   4
build 8    8
build 18  18

echo
echo "usage: cli/tools/wav2vgm.exe in.wav out.vgm [prec 15|20|30|60|120] [-j n] [-v vol%] [--norm peak|p99|p95|p90]"
