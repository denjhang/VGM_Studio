#!/usr/bin/env bash
# 从 git 历史里取出**旧版** phoneme2csm（v1：五度折线音高 + 帧长之和时长）
# 编成 out/tmpbuild/v1/phoneme2csm_v1.exe，供 say3.sh 生成 v1 产物做 A/B 对比。
#
# 为什么不把旧源码复制到 cli/src：它和 43e3221 那一版逐字节相同，
# 复制一份就等于把同一个文件维护两遍。git show 取出来编译即可。
#
# 用法：bash cli/tools/build_v1.sh
set -eu

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

COMMIT=43e3221                # 「语调与时长端口」之前的那一版
OUT=out/tmpbuild/v1
BIN="$OUT/phoneme2csm_v1.exe"

mkdir -p "$OUT"

echo "extracting sources from $COMMIT ..."
git show "$COMMIT:cli/src/cli/phoneme2csm.cpp" > "$OUT/phoneme2csm_v1.cpp"
git show "$COMMIT:cli/src/cli/espeak_data.h"   > "$OUT/espeak_data.h"

echo "compiling ..."
export PATH="/d/msys64/mingw64/bin:$PATH"
g++ -O2 -std=c++17 -o "$BIN" "$OUT/phoneme2csm_v1.cpp" -lshell32

echo "ok: $BIN"
"$BIN" --help 2>&1 | head -3
