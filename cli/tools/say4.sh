#!/usr/bin/env bash
# 语音三语一键流程（v3 起全部在 txt2vgm.exe 内部完成）。
#
# 前置：
#   export PATH="/d/msys64/mingw64/bin:$PATH"   # libz-1.dll
#   refs/espeak-ng/build/src/libespeak-ng/libespeak-ng.a 已编译
#     （见 docs/ESPEAK-CSM-PIPELINE.md §10；BUILD_SHARED_LIBS=OFF）
#   ninja -C cli/build txt2vgm
#
# 用法：
#   bash cli/tools/say4.sh                    # v3 全部（noise + csm 两种辅音模式）
#   bash cli/tools/say4.sh noise              # 只做 noise 模式
#   bash cli/tools/say4.sh csm                # 只做无噪声模式
#   bash cli/tools/say4.sh voices             # 声音角色演示（默认男声/女声/更低沉…）
#   bash cli/tools/say4.sh speed              # 语速演示（120/175/250/350 wpm）
#   bash cli/tools/say4.sh wordgap            # 词/字间隔演示（0/2/5）
#   bash cli/tools/say4.sh one cmn "你好" 名字 noise [额外参数…]
#
# 产物位置：out/speech/v3/{noise,csm}/ 与 out/speech/v3/{voices,speed,wordgap}/
# 每条都是 .vgm + .wav + .csv 三件套，自检不过会直接报 FAIL。
#
# ★ 相比 say3.sh：不再 fork espeak-ng.exe、不再写临时 .bat、不再调 vgm2wav.exe。
#   文本 → VGM → WAV → 自检全在 txt2vgm 一个进程里跑完。
#
# ★ v1/v2 的历史产物仍在 out/speech/{v1,v2}/，由 say3.sh 与 build_v1.sh 复现。

set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 1

DATA=refs/espeak-ng/build/espeak-ng-data
BIN=cli/build/txt2vgm.exe
OUT=out/speech/v3

if [ ! -x "$BIN" ]; then
    printf 'error: %s 不存在。先跑：\n  export PATH="/d/msys64/mingw64/bin:$PATH"\n  ninja -C cli/build txt2vgm\n' "$BIN" >&2
    exit 1
fi

# run <目录> <名字> <参数…>
run() {
    local dir="$1" name="$2"; shift 2
    mkdir -p "$dir"
    local base="$dir/$name"
    printf '\n=== %s\n' "$base"
    "$BIN" --data "$DATA" "$@" -o "$base.vgm" --wav --check 2>&1 |
        grep -E '^(voice=|speed=|phonemes |phonemes=|wav =|FAIL|RESULT)'
    return "${PIPESTATUS[0]}"
}

demo_cons() {
    local cons="$1"
    local d="$OUT/$cons"
    echo "──────── 辅音模式 $cons ────────"
    run "$d" zh_nihaoshijie  --voice cmn --text "你好世界" --cons "$cons"
    run "$d" zh_hecheng      --voice cmn --text "中文语音合成" --cons "$cons"
    run "$d" en_hello        --voice en  --text "hello world" --cons "$cons"
    run "$d" en_sentence     --voice en  --text "synthetic speech from a chip" --cons "$cons"
    run "$d" ja_konnichiwa   --voice ja  --text "こんにちは" --cons "$cons"
    run "$d" ja_sentence     --voice ja  --text "これはテストです" --cons "$cons"

    # 三语自我介绍（日文用假名写法：espeak 的 ja 读片假名外来词会走错音）
    run "$d" intro_zh --voice cmn --cons "$cons" \
        --text "这个项目让 CSM 真正说出话来。我们接入开源音素合成器来驱动它。"
    run "$d" intro_en --voice en --cons "$cons" \
        --text "This project makes the CSM speak. An open source phoneme synthesizer drives it."
    run "$d" intro_ja --voice ja --cons "$cons" \
        --text "このぷろじぇくとは、えふえむちっぷの CSM を うごかします。おーぷんそーすの おんそがっせいきで、こえを だします。"

    # 中英日混写在一个文件里（按书写系统自动切声库）
    mkdir -p out/tmp
    printf '你好世界\nhello world\nこんにちは\n' > out/tmp/_mix.txt
    run "$d" mixed --voice cmn --txt out/tmp/_mix.txt --cons "$cons"
}

demo_voices() {
    local d="$OUT/voices"
    echo "──────── 声音角色演示 ────────"
    local v
    for v in cmn cmn+m1 cmn+m3 cmn+f1 cmn+f3 cmn+anika; do
        local tag=${v#cmn}
        tag=${tag#+}
        [ -z "$tag" ] && tag=default
        run "$d" "zh_$tag" --voice "$v" --text "你好世界，中文语音合成。"
    done
    for v in en en+m1 en+f2; do
        local tag=${v#en}
        tag=${tag#+}
        [ -z "$tag" ] && tag=default
        run "$d" "en_$tag" --voice "$v" --text "the quick brown fox jumps over the lazy dog"
    done
}

demo_speed() {
    local d="$OUT/speed"
    echo "──────── 语速演示 ────────"
    local s
    for s in 120 175 250 350; do
        run "$d" "zh_${s}wpm" --voice cmn --speed "$s" --text "今天天气很好，我们出去走走吧。"
    done
}

demo_wordgap() {
    local d="$OUT/wordgap"
    echo "──────── 词/字间隔演示（1 单位 = 30 ms）────────"
    # ★ 三档必须拉开：120 wpm 下 `你好世界` 只有 2 处可听的词边界，
    #   10 ms/单位时 gap2/gap5 总长只差 71/85 ms，听感"全部都一样"。
    #   30 ms/单位后：gap1 = 1.43 s（30 ms/处）、gap2 = 1.52 s（60 ms/处）、
    #   gap5 = 1.79 s（150 ms/处），台阶足够大，A/B 能听出来。
    local g
    for g in 0 1 2 5; do
        run "$d" "zh_gap$g" --voice cmn --wordgap "$g" --text "你好世界"
    done
    for g in 0 2 4; do
        run "$d" "en_gap$g" --voice en --wordgap "$g" --text "hello world"
    done
}

# 音节间停顿（--syllable-gap，单位是毫秒）：中文咬字清晰度的主开关。
# ★ 与 wordgap 的区别：wordgap 只认 espeak 的 `_|`（词边界），而 `你好` 的
#   音素串是 `ni214X'Au214` —— 两个字之间没有 `_|`，所以字与字断开只能靠这个。
#   三档：0（原样）/ 80 ms / 150 ms，台阶足够 A/B。
demo_syllable() {
    local d="$OUT/syllable"
    echo "──────── 音节间隔演示（--syllable-gap，单位 ms）────────"
    local g
    for g in 0 90 180; do
        run "$d" "zh_nihaoshijie_g$g" --voice cmn --syllable-gap "$g" --text "你好世界"
    done
    for g in 0 90 180; do
        run "$d" "zh_tiananmen_g$g" --voice cmn --syllable-gap "$g" --text "天安门"
    done
    for g in 0 180; do
        run "$d" "zh_intro_g$g" --voice cmn --syllable-gap "$g" \
            --text "这个项目让 CSM 真正说出话来。我们接入开源音素合成器来驱动它。"
    done
    for g in 0 180; do
        run "$d" "zh_hecheng_g$g" --voice cmn --syllable-gap "$g" --text "中文语音合成"
    done
}

# 4 通道 vs 8 通道：同一句话、同一音色，只有共振峰路数不同。
# ★ 8 通道必须关噪声（噪声占 ch7 的 C2），所以 8 通道那一组会自动降级为
#   --cons csm；目录名直接写清楚，听的时候不用记参数。
demo_channels() {
    local d4="$OUT/ch4" d8="$OUT/ch8"
    echo "──────── 通道数演示：4 路 F1-F4 vs 8 路 F1-F7 ────────"
    run "$d4" zh_nihaoshijie --voice cmn --text "你好世界" --cons noise --channels 4
    run "$d8" zh_nihaoshijie --voice cmn --text "你好世界" --channels 8
    run "$d4" zh_hecheng     --voice cmn --text "中文语音合成" --cons noise --channels 4
    run "$d8" zh_hecheng     --voice cmn --text "中文语音合成" --channels 8
    run "$d4" en_hello       --voice en  --text "hello world" --cons noise --channels 4
    run "$d8" en_hello       --voice en  --text "hello world" --channels 8
    run "$d4" ja_konnichiwa  --voice ja  --text "こんにちは" --cons noise --channels 4
    run "$d8" ja_konnichiwa  --voice ja  --text "こんにちは" --channels 8
}

case "${1:-all}" in
    all)
        demo_cons noise; demo_cons csm; demo_voices; demo_speed; demo_wordgap
        demo_channels; demo_syllable
        ;;
    noise)    demo_cons noise ;;
    csm)      demo_cons csm ;;
    voices)   demo_voices ;;
    speed)    demo_speed ;;
    wordgap)  demo_wordgap ;;
    channels) demo_channels ;;
    syllable) demo_syllable ;;
    one)
        shift
        lang="$1"; text="$2"; name="$3"; cons="${4:-noise}"; shift 4
        run "$OUT/$cons" "$name" --voice "$lang" --text "$text" --cons "$cons" "$@"
        ;;
    *)
        echo "usage: $0 [all|noise|csm|voices|speed|wordgap|channels|one <lang> <text> <name> <cons>]" >&2
        exit 1
        ;;
esac
