#!/usr/bin/env bash
# 句子级语音 × 三芯片（v4）：同一批中/英/日句子分别用 OPM / OPN / OPL 合成。
#
# 前置：
#   export PATH="/d/msys64/mingw64/bin:$PATH"   # libz-1.dll / libstdc++-6.dll
#   ninja -C cli/build txt2vgm
#
# 用法：
#   bash cli/tools/say5.sh              # 三芯片全量（18 条），逐条自检 + 两个锚点
#   bash cli/tools/say5.sh opn          # 只做 YM2203
#   bash cli/tools/say5.sh opl          # 只做 YM3812
#   bash cli/tools/say5.sh opm          # 只做 YM2151 + 两个锚点比对
#
# 产物：out/speech/v4/{opm,opn,opl}/  —— 每条 .vgm + .csv + .wav + .log
#
# ★ 与 say4.sh 的关系：
#   say4.sh 只做 OPM（v3，定稿参数 --channels 8）；本脚本做的是同一批句子的
#   跨芯片对照。OPM 那两份是**回归锚点**，都必须与 v3 定稿逐字节相同：
#     · `--chip opm --channels 8` ↔ out/speech/v3/recommended/ch8/
#     · `--chip opm --channels 4 --cons noise|csm` ↔ out/speech/v3/{noise,csm}/
#   只要分派层碰坏 YM2151 的寄存器写出，这里立刻红。
#
# ★ 非 OPM 芯片的两条硬约束（见 docs/CSM-OPN-OPL.md）：
#   · OPN（YM2203）只有 ch3 的 4 个算子 ⇒ 通道固定 4，且不能用噪声
#   · OPL（YM3812）没有可用噪声通道 ⇒ 辅音改走 CSM 载波
#   两者都由 txt2vgm 自动降级并打印 note，脚本不用额外传参。

set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 1

DATA=refs/espeak-ng/build/espeak-ng-data
BIN=cli/build/txt2vgm.exe
OUT=out/speech/v4

if [ ! -x "$BIN" ]; then
    printf 'error: %s 不存在。先跑：\n  export PATH="/d/msys64/mingw64/bin:$PATH"\n  ninja -C cli/build txt2vgm\n' "$BIN" >&2
    exit 1
fi

fail=0

# run <芯片> <名字> <参数…>
run() {
    local chip="$1" name="$2"; shift 2
    local dir="$OUT/$chip"
    mkdir -p "$dir"
    local base="$dir/$name"
    printf '\n=== %-4s %s\n' "$chip" "$name"
    "$BIN" --data "$DATA" --chip "$chip" "$@" -o "$base.vgm" --wav --check \
        > "$base.log" 2>&1
    local rc=$?
    grep -E '^(voice=|speed=|wav =|FAIL|RESULT)' "$base.log" | sed 's/^/    /'
    if (( rc )) || ! grep -q 'RESULT: ALL CHECKS PASS' "$base.log"; then
        echo "    FAIL: $name (见 $base.log)"
        fail=1
    fi
}

# 六个句子：中文两句、英文两句、日文两句。
# 中文两句带 --syllable-gap 90（2026-11-19 听感定稿），其余用默认 120 wpm。
# OPM 额外带 --channels 8：那是听感定稿档，也是与 v3/recommended/ch8 比对的前提。
sentences() {
    local chip="$1" extra=()
    [ "$chip" = opm ] && extra=(--channels 8)
    run "$chip" zh_nihaoshijie --voice cmn --syllable-gap 90 --text "你好世界" "${extra[@]}"
    run "$chip" zh_hecheng     --voice cmn --syllable-gap 90 --text "中文语音合成" "${extra[@]}"
    run "$chip" en_hello       --voice en  --text "hello world" "${extra[@]}"
    run "$chip" en_sentence    --voice en  --text "synthetic speech from a chip" "${extra[@]}"
    run "$chip" ja_konnichiwa  --voice ja  --text "こんにちは" "${extra[@]}"
    run "$chip" ja_sentence    --voice ja  --text "これはテストです" "${extra[@]}"
}

# OPM 回归锚点：--channels 8 的输出必须与 v3 定稿逐字节相同。
# 名字对不上是历史原因（v3 的 ch8 集里没 "hecheng" 这个名字，也没有 ja_sentence），
# 所以这里显式列表；缺锚点的条目只提示 skip，不算失败。
opm_anchor() {
    echo "──────── OPM 锚点：与 out/speech/v3/recommended/ch8 逐字节比对 ────────"
    local d3=out/speech/v3/recommended/ch8
    if [ ! -d "$d3" ]; then
        echo "    skip（$d3 不存在）"
        return
    fi
    # v4 名  <->  v3 名
    local pairs=(
        "zh_nihaoshijie:zh_nihaoshijie_你好世界"
        "zh_hecheng:zh_zhongwen_中文语音合成"
        "en_hello:en_hello_hello_world"
        "en_sentence:en_sentence_synthetic_speech_from_a_chip"
        "ja_konnichiwa:ja_konnichiwa_こんにちは"
        "ja_sentence:"
    )
    local p v4 v3 a b
    for p in "${pairs[@]}"; do
        v4="${p%%:*}"; v3="${p##*:}"
        a=$(ls "$OUT/opm/${v4}"*.vgm 2>/dev/null | head -1)
        if [ -z "$v3" ] || [ ! -f "$d3/${v3}.vgm" ]; then
            echo "    skip $v4（v3 定稿集里没有同名文件）"
            continue
        fi
        b="$d3/${v3}.vgm"
        if [ -n "$a" ] && cmp -s "$a" "$b"; then
            echo "    OK   $v4"
        else
            echo "    FAIL: $v4 与 v3 定稿不同"
            fail=1
        fi
    done
}

# 第二个锚点：4 通道的两种辅音模式也必须与 v3 的 noise/csm 两套逐字节相同。
# 这两套是 v3 最早定稿的产物（--channels 4），覆盖了 ch7 噪声与 CSM 载波两条
# 辅音路径 —— 也就是 EmitNoiseOff 那对 `0x7F 0x7F` 哑写的唯一守护。
v3_anchor() {
    echo "──────── 4 通道锚点：与 out/speech/v3/{noise,csm} 逐字节比对 ────────"
    local tmp="$OUT/.anchor"
    mkdir -p "$tmp"
    local set name txt lang
    for set in noise csm; do
        for spec in \
            "zh_nihaoshijie|你好世界|cmn" \
            "zh_hecheng|中文语音合成|cmn" \
            "en_hello|hello world|en" \
            "en_sentence|synthetic speech from a chip|en" \
            "ja_konnichiwa|こんにちは|ja" \
            "ja_sentence|これはテストです|ja"; do
            name="${spec%%|*}"; txt="${spec#*|}"; lang="${txt##*|}"; txt="${txt%|*}"
            local out="$tmp/${set}_${name}.vgm"
            "$BIN" --data "$DATA" --voice "$lang" --cons "$set" --no-tag \
                --text "$txt" -o "$out" > /dev/null 2>&1
            local ref
            ref=$(ls "out/speech/v3/$set/${name}"*.vgm 2>/dev/null | head -1)
            if [ -n "$ref" ] && cmp -s "$out" "$ref"; then
                echo "    OK   $set/$name"
            else
                echo "    FAIL: $set/$name 与 v3 定稿不同"
                fail=1
            fi
        done
    done
    rm -rf "$tmp"
}

case "${1:-all}" in
    opm)  sentences opm; opm_anchor; v3_anchor ;;
    opn)  sentences opn ;;
    opl)  sentences opl ;;
    all)  sentences opm; sentences opn; sentences opl; opm_anchor; v3_anchor ;;
    *)    echo "用法: bash cli/tools/say5.sh [all|opm|opn|opl]" >&2; exit 2 ;;
esac

printf '\n'
if (( fail )); then
    echo "RESULT: FAILURES PRESENT"
    exit 1
fi
echo "RESULT: ALL PASS  (产物在 $OUT)"