#!/usr/bin/env bash
# 中/英/日三语 → CSM VGM → WAV → 自检 的一键流程。
#
# 前置：
#   export PATH="/d/msys64/mingw64/bin:$PATH"   # 否则 cc1plus 找不到 libz-1.dll
#   refs/espeak-ng/build/src/espeak-ng.exe 已编译（见 docs/ESPEAK-CSM-PIPELINE.md）
#   refs/libvgm/build/bin/vgm2wav.exe 已存在
#
# 用法：bash cli/tools/say3.sh                  # 两种辅音模式各跑一遍
#       bash cli/tools/say3.sh csm               # 只跑无噪声模式（4 路 CSM 载波）
#       bash cli/tools/say3.sh noise             # 只跑 ch7 噪声模式
#       bash cli/tools/say3.sh en "hello"        # 单条（语言 + 文本 + 名字 + 模式）
#       bash cli/tools/say3.sh mix out/mix.txt   # 文本文件（中/英/日可混写）
#       bash cli/tools/say3.sh intro             # 三语自我介绍
#
# 产物位置（★ 全部集中在 out/speech/，按模式分目录）：
#   out/speech/noise/  有噪音版：ch7 的 LFSR 噪声发生器
#   out/speech/csm/    没噪音版：复用 ch0..ch3 四路 CSM 载波（CX5M ROM 的做法）
# 每个文件都有 .vgm / .wav / .csv 三件套，索引见 out/speech/README.md。
#
# 辅音两种激励方式（--cons）：
#   noise = ch7 的 LFSR 噪声发生器（YM2151 独有，中文效果好，默认）
#   csm   = **复用 ch0..ch3 的同一组 CSM 载波**，按 WAV 谱的倾斜分配电平 ——
#           这就是 CX5M ROM 的做法（docs/CX5M-CONSONANT-RECIPE.md），不依赖噪声通道。
#   （旧的 fb = 四路算子自反馈混沌 已被听感否掉，参数已删除。）

set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 1

DATA=refs/espeak-ng/build/espeak-ng-data
BUILD=./cli/build
SPEECH=out/speech
# ★ 两种模式各一个目录，文件名不再带后缀 —— 目录名就是模式名，找起来最省事。
outdir_for() {
    case "$1" in
        noise) echo "$SPEECH/noise" ;;
        csm)   echo "$SPEECH/csm" ;;
        *)     echo "$SPEECH/$1" ;;
    esac
}

run_one() {
    local lang="$1" text="$2" name="$3" cons="${4:-noise}"
    local dir; dir=$(outdir_for "$cons")
    mkdir -p "$dir"
    local base="$dir/$name"
    printf '\n=== %s [%s/%s] %s\n' "$name" "$lang" "$cons" "$text"
    "$BUILD/phoneme2csm.exe" --data "$DATA" --lang "$lang" --text "$text" --cons "$cons" \
        -o "$base.vgm" >/dev/null || return 1
    ./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 "$base.vgm" "$base.wav" >/dev/null 2>&1
    "$BUILD/wavcheck.exe" "$base.wav" "$base.csv" | grep -E '^(FAIL|RESULT|level)'
}

run_txt() {
    local file="$1" name="$2" lang="${3:-cmn}" cons="${4:-noise}"
    local dir; dir=$(outdir_for "$cons")
    mkdir -p "$dir"
    local base="$dir/$name"
    printf '\n=== %s [txt/%s] %s\n' "$name" "$cons" "$file"
    "$BUILD/phoneme2csm.exe" --data "$DATA" --lang "$lang" --txt "$file" --cons "$cons" \
        -o "$base.vgm" >/dev/null || return 1
    ./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 "$base.vgm" "$base.wav" >/dev/null 2>&1
    "$BUILD/wavcheck.exe" "$base.wav" "$base.csv" | grep -E '^(FAIL|RESULT|level)'
}

run_intro() {
    local cons="${1:-noise}"
    local dir; dir=$(outdir_for "$cons")
    mkdir -p "$dir"
    # 日文用假名写法：espeak 的 -v ja 读片假名外来词会走错音
    local zh="这个项目让 CSM 真正说出话来。我们接入开源音素合成器来驱动它。"
    local en="This project makes the CSM speak. An open source phoneme synthesizer drives it."
    local ja="このぷろじぇくとは、えふえむちっぷの CSM を うごかします。おーぷんそーすの おんそがっせいきで、こえを だします。"
    local pair
    for pair in "cmn|$zh|intro_zh" "en|$en|intro_en" "ja|$ja|intro_ja"; do
        IFS='|' read -r lang text name <<< "$pair"
        printf '\n=== %s [%s/%s]\n' "$name" "$lang" "$cons"
        "$BUILD/phoneme2csm.exe" --data "$DATA" --lang "$lang" --text "$text" --cons "$cons" \
            -o "$dir/$name.vgm" >/dev/null || return 1
        ./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 \
            "$dir/$name.vgm" "$dir/$name.wav" >/dev/null 2>&1
        "$BUILD/wavcheck.exe" "$dir/$name.wav" "$dir/$name.csv" |
            grep -E '^(FAIL|RESULT|level)'
    done
}

run_default() {
    local cons
    for cons in "$@"; do
        run_one cmn "你好世界"     zh_nihaoshijie "$cons"
        run_one cmn "中文语音合成" zh_hecheng     "$cons"
        run_one en  "hello world"  en_hello      "$cons"
        run_one en  "synthetic speech from a chip" en_sentence "$cons"
        run_one ja  "こんにちは"    ja_konnichiwa "$cons"
        run_one ja  "これはテストです" ja_sentence "$cons"
        run_intro "$cons"

        # 中英日混写在同一个文件里（每段用自己的声库）
        mkdir -p out/espeak
        printf '你好世界\nhello world\nこんにちは\n' > out/espeak/_mix.txt
        run_txt out/espeak/_mix.txt mixed cmn "$cons"
    done
}

case "${1:-}" in
    "")
        run_default noise csm
        ;;
    noise|csm|off)
        run_default "$1"
        ;;
    mix)
        run_txt "${2:-out/mix.txt}" "${3:-mixed}" "${4:-cmn}" "${5:-noise}"
        ;;
    intro)
        run_intro "${2:-noise}"
        ;;
    *)
        run_one "$1" "$2" "${3:-adhoc}" "${4:-noise}"
        ;;
esac
