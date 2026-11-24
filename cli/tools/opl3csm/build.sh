#!/usr/bin/env bash
# build.sh —— 编 OPL3 / CSM 的探针（不进主构建，只在需要复现 docs/CHIP-OPL-CSM.md §8 时用）。
#
#   bash cli/tools/opl3csm/build.sh          # 编译 + 跑
#
# 依赖：只用仓库内的 ymfm（cli/third_party/ymfm，BSD-3），不需要 libvgm。
set -u

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
cd "$ROOT" || exit 1
export PATH="/d/msys64/mingw64/bin:$PATH"

YMFM=cli/third_party/ymfm
SRCS=(
    "$YMFM/ymfm_opl.cpp"
    "$YMFM/ymfm_misc.cpp"
    "$YMFM/ymfm_adpcm.cpp"
    "$YMFM/ymfm_pcm.cpp"
    "$YMFM/ymfm_ssg.cpp"
)
OUT=out/opl3csm
mkdir -p "$OUT"

g++ -O2 -std=c++17 -w -I"$YMFM" \
    cli/tools/opl3csm/probe_opl3_csm.cpp "${SRCS[@]}" \
    -o "$OUT/probe_opl3_csm.exe" || exit 1

"$OUT/probe_opl3_csm.exe"
