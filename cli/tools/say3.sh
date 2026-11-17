#!/usr/bin/env bash
# 中/英/日三语 → CSM VGM → WAV → 自检 的一键流程。
#
# 前置：
#   export PATH="/d/msys64/mingw64/bin:$PATH"   # 否则 cc1plus 找不到 libz-1.dll
#   refs/espeak-ng/build/src/espeak-ng.exe 已编译（见 docs/ESPEAK-CSM-PIPELINE.md）
#   refs/libvgm/build/bin/vgm2wav.exe 已存在
#
# 用法：bash cli/tools/say3.sh            # 跑默认 5 条
#       bash cli/tools/say3.sh en "hello" # 单条

set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 1

DATA=refs/espeak-ng/build/espeak-ng-data
BUILD=./cli/build
OUT=out/espeak
mkdir -p "$OUT"

run_one() {
    local lang="$1" text="$2" name="$3"
    printf '\n=== %s [%s] %s\n' "$name" "$lang" "$text"
    "$BUILD/phoneme2csm.exe" --data "$DATA" --lang "$lang" --text "$text" \
        -o "$OUT/$name.vgm" || return 1
    ./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 \
        "$OUT/$name.vgm" "$OUT/$name.wav" >/dev/null 2>&1
    "$BUILD/wavcheck.exe" "$OUT/$name.wav" "$OUT/$name.csv" | grep -E '^(FAIL|RESULT)'
}

if [ $# -ge 2 ]; then
    run_one "$1" "$2" "${3:-adhoc}"
    exit $?
fi

run_one cmn "你好世界"     zh_nihaoshijie
run_one cmn "中文语音合成" zh_hecheng
run_one en  "hello world"  en_hello
run_one en  "synthetic speech from a chip" en_sentence
run_one ja  "こんにちは"    ja_konnichiwa
run_one ja  "これはテストです" ja_sentence
