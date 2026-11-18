#!/usr/bin/env bash
# 从 git 历史里取出 **v2** 的 phoneme2csm（CalcPitches/CalcLengths 端口那一版）
# 编成 out/tmpbuild/v2/phoneme2csm_v2.exe，供 say3.sh 复现 v2 产物。
#
# 为什么需要它：v3（txt2vgm）已经改成进程内链 libespeak-ng，源码与 v2 不同，
# 所以 v2 不能再"直接用当前源码编"。这里把 v2 定格在 a61eda9 那一版
# （= 「语调与时长端口」+ 「新旧两版分目录」两次提交之后，v3 重写之前）。
#
# 前置：export PATH="/d/msys64/mingw64/bin:$PATH"
# 用法：bash cli/tools/build_v2.sh
set -eu

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

COMMIT=a61eda9                # v3 重写之前的最后一版 phoneme2csm
OUT=out/tmpbuild/v2
BIN="$OUT/phoneme2csm_v2.exe"

mkdir -p "$OUT"

echo "extracting sources from $COMMIT ..."
git show "$COMMIT:cli/src/cli/phoneme2csm.cpp" > "$OUT/phoneme2csm_v2.cpp"
git show "$COMMIT:cli/src/cli/espeak_data.h"   > "$OUT/espeak_data.h"

echo "compiling ..."
export PATH="/d/msys64/mingw64/bin:$PATH"
g++ -O2 -std=c++17 -o "$BIN" "$OUT/phoneme2csm_v2.cpp" -lshell32

echo "ok: $BIN"
"$BIN" --help 2>&1 | head -3
