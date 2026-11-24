#!/usr/bin/env bash
# 句子级语音 × OPL3（v5）：YMF262 的**软件 CSM**（每 1/F0 秒 key-off→key-on）。
#
# 为什么单独一个脚本：这条路径与 v4 的 opl（YM3812）在**机制**上不同 ——
# YM3812 用硬件 Timer A 溢出触发 CSM（整片 9 通道），YMF262 的 0x08 bit7
# 是死位（实测 −240 dBFS），只能靠软件重触发，代价是逐通道可控。
#
# 前置：
#   export PATH="/d/msys64/mingw64/bin:$PATH"
#   ninja -C cli/build txt2vgm
#
# 用法：
#   bash cli/tools/say6.sh              # 六句 × 两种（纯语音 / +BGM），全部自检
#   bash cli/tools/say6.sh speech       # 只做纯语音
#   bash cli/tools/say6.sh music        # 只做「语音 + BGM 共存」
#
# 产物：out/speech/v5/opl3/{,music/}
#
# ★ --music 那批是对"OPL3 能不能像 OPN 的 ch3 那样只占少数通道"的**可听证据**：
#   语音在 ch0..3（bank 0），BGM 在 ch9（bank 1），五声音阶每 0.28 s 一个音。
#   自检按 bg_music 口径跑（静音段的门槛从 −40 放宽到 −6 dBFS）。

set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 1

DATA=refs/espeak-ng/build/espeak-ng-data
BIN=cli/build/txt2vgm.exe
OUT=out/speech/v5/opl3

if [ ! -x "$BIN" ]; then
    printf 'error: %s 不存在。先跑：\n  export PATH="/d/msys64/mingw64/bin:$PATH"\n  ninja -C cli/build txt2vgm\n' "$BIN" >&2
    exit 1
fi

fail=0

# run <子目录> <名字> <参数…>
run() {
    local sub="$1" name="$2"; shift 2
    local dir="$OUT/$sub"
    mkdir -p "$dir"
    local base="$dir/$name"
    printf '\n=== opl3/%-6s %s\n' "$sub" "$name"
    "$BIN" --data "$DATA" --chip opl3 "$@" -o "$base.vgm" --wav --check \
        > "$base.log" 2>&1
    local rc=$?
    grep -E '^(wav =|level|FAIL|RESULT)' "$base.log" | sed 's/^/    /'
    if (( rc )) || ! grep -q 'RESULT: ALL CHECKS PASS' "$base.log"; then
        echo "    FAIL: $name (见 $base.log)"
        fail=1
    fi
}

SPEECH_SET=(
    "zh_nihaoshijie|cmn|你好世界|--syllable-gap 90"
    "zh_hecheng|cmn|中文语音合成|--syllable-gap 90"
    "en_hello|en|hello world|"
    "en_sentence|en|synthetic speech from a chip|"
    "ja_konnichiwa|ja|こんにちは|"
    "ja_sentence|ja|これはテストです|"
)

do_speech() {
    echo "──────── 纯语音（ch0..3 软件 CSM）────────"
    local spec name lang txt extra
    for spec in "${SPEECH_SET[@]}"; do
        name="${spec%%|*}"; spec="${spec#*|}"
        lang="${spec%%|*}"; spec="${spec#*|}"
        txt="${spec%%|*}";  extra="${spec#*|}"
        # shellcheck disable=SC2086
        run "" "$name" --voice "$lang" $extra --text "$txt"
    done
}

do_music() {
    echo "──────── 语音 + BGM 共存（语音 ch0..3 / BGM ch9）────────"
    local spec name lang txt extra
    for spec in "${SPEECH_SET[@]}"; do
        name="${spec%%|*}"; spec="${spec#*|}"
        lang="${spec%%|*}"; spec="${spec#*|}"
        txt="${spec%%|*}";  extra="${spec#*|}"
        # shellcheck disable=SC2086
        run music "$name" --voice "$lang" $extra --text "$txt" --music
    done
}

case "${1:-all}" in
    speech) do_speech ;;
    music)  do_music ;;
    all)    do_speech; do_music ;;
    *)      echo "用法: bash cli/tools/say6.sh [all|speech|music]" >&2; exit 2 ;;
esac

printf '\n'
if (( fail )); then
    echo "RESULT: FAILURES PRESENT"
    exit 1
fi
echo "RESULT: ALL PASS  (产物在 $OUT)"
