#!/usr/bin/env bash
# 中/英/日三语 → CSM VGM → WAV → 自检 的一键流程。
#
# 前置：
#   export PATH="/d/msys64/mingw64/bin:$PATH"   # 否则 cc1plus 找不到 libz-1.dll
#   refs/espeak-ng/build/src/espeak-ng.exe 已编译（见 docs/ESPEAK-CSM-PIPELINE.md）
#   refs/libvgm/build/bin/vgm2wav.exe 已存在
#   bash cli/tools/build_v1.sh                  # 只在要出 v1 时才需要
#   bash cli/tools/build_v2.sh                  # 只在要出 v2 时才需要（v3 改写后 v2 要按 commit 取）
#
# 用法：
#   bash cli/tools/say3.sh                       # 两版 × 两种辅音模式，全部重做
#   bash cli/tools/say3.sh v2                    # 只做新版（两版并排对比时常用）
#   bash cli/tools/say3.sh v1                    # 只做旧版
#   bash cli/tools/say3.sh noise                 # 只做 noise 模式（两版）
#   bash cli/tools/say3.sh csm v2                # 只做新版的无噪声模式
#   bash cli/tools/say3.sh en "hello" 名字 csm v2   # 单条
#   bash cli/tools/say3.sh mix out/mix.txt 名字 cmn noise v2
#   bash cli/tools/say3.sh intro csm v2          # 三语自我介绍
#
# 产物位置（★ 全部集中在 out/speech/，先按**版本**再按**辅音模式**分目录）：
#   out/speech/v1/noise/   旧版：五度折线音高 + 帧长之和时长
#   out/speech/v1/csm/
#   out/speech/v2/noise/   新版：espeak 的 CalcPitches/CalcLengths 端口
#   out/speech/v2/csm/
# 两版两模式**文件名完全相同**（如 zh_nihaoshijie.vgm），所以能直接 A/B。
# 每个文件都有 .vgm / .wav / .csv 三件套，索引见 out/speech/README.md。
#
# 版本（新旧对比用的那一维）：
#   v1 = 43e3221 之前的 phoneme2csm（音高按赵元任五度名画半音折线、
#        元音时长取帧长之和、擦音写死 90 ms、停顿系数一律 0.77）
#   v2 = 现在这版（音高 0..255 pitch 单位 + 128 点包络、CalcLengths 四层乘法、
#        擦音时长取 WAV 块长度、三档停顿系数）
#   源码不复制：build_v1.sh 用 `git show 43e3221:...` 取出来单独编。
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
V1BIN=out/tmpbuild/v1/phoneme2csm_v1.exe
V2BIN=out/tmpbuild/v2/phoneme2csm_v2.exe
ALL_VERS="v1 v2"

bin_for() {
    case "$1" in
        v1) echo "$V1BIN" ;;
        v2) echo "$V2BIN" ;;
    esac
}

# ★ 目录 = 版本/模式，文件名不带任何后缀。
outdir_for() {
    echo "$SPEECH/$1/$2"
}

need_bin() {
    local b; b=$(bin_for "$1")
    if [ ! -x "$b" ]; then
        local hint=build_v1.sh
        [ "$1" != "v1" ] && hint=build_v2.sh
        printf 'error: %s 不存在。先跑 bash cli/tools/%s\n' "$b" "$hint" >&2
        return 1
    fi
    return 0
}

run_one() {
    local lang="$1" text="$2" name="$3" cons="${4:-noise}" ver="${5:-v2}"
    need_bin "$ver" || return 1
    local dir; dir=$(outdir_for "$ver" "$cons")
    mkdir -p "$dir"
    local base="$dir/$name"
    printf '\n=== %s [%s / %s / %s] %s\n' "$name" "$ver" "$lang" "$cons" "$text"
    "$(bin_for "$ver")" --data "$DATA" --lang "$lang" --text "$text" --cons "$cons" \
        -o "$base.vgm" >/dev/null || return 1
    ./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 "$base.vgm" "$base.wav" >/dev/null 2>&1
    "$BUILD/wavcheck.exe" "$base.wav" "$base.csv" | grep -E '^(FAIL|RESULT|level)'
}

run_txt() {
    local file="$1" name="$2" lang="${3:-cmn}" cons="${4:-noise}" ver="${5:-v2}"
    need_bin "$ver" || return 1
    local dir; dir=$(outdir_for "$ver" "$cons")
    mkdir -p "$dir"
    local base="$dir/$name"
    printf '\n=== %s [%s / txt / %s] %s\n' "$name" "$ver" "$cons" "$file"
    "$(bin_for "$ver")" --data "$DATA" --lang "$lang" --txt "$file" --cons "$cons" \
        -o "$base.vgm" >/dev/null || return 1
    ./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 "$base.vgm" "$base.wav" >/dev/null 2>&1
    "$BUILD/wavcheck.exe" "$base.wav" "$base.csv" | grep -E '^(FAIL|RESULT|level)'
}

run_intro() {
    local cons="${1:-noise}" ver="${2:-v2}"
    need_bin "$ver" || return 1
    local dir; dir=$(outdir_for "$ver" "$cons")
    mkdir -p "$dir"
    # 日文用假名写法：espeak 的 -v ja 读片假名外来词会走错音
    local zh="这个项目让 CSM 真正说出话来。我们接入开源音素合成器来驱动它。"
    local en="This project makes the CSM speak. An open source phoneme synthesizer drives it."
    local ja="このぷろじぇくとは、えふえむちっぷの CSM を うごかします。おーぷんそーすの おんそがっせいきで、こえを だします。"
    local pair
    for pair in "cmn|$zh|intro_zh" "en|$en|intro_en" "ja|$ja|intro_ja"; do
        IFS='|' read -r lang text name <<< "$pair"
        printf '\n=== %s [%s / %s / %s]\n' "$name" "$ver" "$lang" "$cons"
        "$(bin_for "$ver")" --data "$DATA" --lang "$lang" --text "$text" --cons "$cons" \
            -o "$dir/$name.vgm" >/dev/null || return 1
        ./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 \
            "$dir/$name.vgm" "$dir/$name.wav" >/dev/null 2>&1
        "$BUILD/wavcheck.exe" "$dir/$name.wav" "$dir/$name.csv" |
            grep -E '^(FAIL|RESULT|level)'
    done
}

# run_modes <版本> <模式…>
run_modes() {
    local ver="$1"; shift
    local cons
    for cons in "$@"; do
        run_one cmn "你好世界"     zh_nihaoshijie "$cons" "$ver"
        run_one cmn "中文语音合成" zh_hecheng     "$cons" "$ver"
        run_one en  "hello world"  en_hello      "$cons" "$ver"
        run_one en  "synthetic speech from a chip" en_sentence "$cons" "$ver"
        run_one ja  "こんにちは"    ja_konnichiwa "$cons" "$ver"
        run_one ja  "これはテストです" ja_sentence "$cons" "$ver"
        run_intro "$cons" "$ver"

        # 中英日混写在同一个文件里（每段用自己的声库）
        mkdir -p out/espeak
        printf '你好世界\nhello world\nこんにちは\n' > out/espeak/_mix.txt
        run_txt out/espeak/_mix.txt mixed cmn "$cons" "$ver"
    done
}

is_version() { case "$1" in v1|v2|all) return 0 ;; *) return 1 ;; esac; }
is_mode()    { case "$1" in noise|csm|off) return 0 ;; *) return 1 ;; esac; }

# 版本列表：all / 空 → 两版都做
versions_from() {
    case "${1:-all}" in
        all) echo "$ALL_VERS" ;;
        v1)  echo v1 ;;
        v2)  echo v2 ;;
        *)   echo v2 ;;
    esac
}

case "${1:-}" in
    "")
        for v in $ALL_VERS; do run_modes "$v" noise csm; done
        ;;
    v1|v2|all)
        for v in $(versions_from "$1"); do run_modes "$v" noise csm; done
        ;;
    noise|csm|off)
        mode="$1"; ver="${2:-all}"
        for v in $(versions_from "$ver"); do run_modes "$v" "$mode"; done
        ;;
    mix)
        run_txt "${2:-out/mix.txt}" "${3:-mixed}" "${4:-cmn}" "${5:-noise}" "${6:-v2}"
        ;;
    intro)
        run_intro "${2:-noise}" "${3:-v2}"
        ;;
    *)
        # 单条：语言 文本 名字 模式 版本
        run_one "$1" "$2" "${3:-adhoc}" "${4:-noise}" "${5:-v2}"
        ;;
esac
