#!/usr/bin/env bash
# make_release.sh —— 打一个可离线试听的发布包到 out/release/。
#
# 为什么要自带 WAV：**很多播放器不支持 OPL 的 CSM**。
#   libvgm（以及所有基于 libvgm 的播放器，包括它自己的 vgm2wav）里 `fmopl.c`
#   的 OPL Timer A 从不递减（`T[0]` 只被赋值，`timer_handler` 调用被注释成
#   `//if (...)`），所以 YM3812 的 CSM 永远不触发、回放恒为 −180 dBFS。
#   换句话说：OPL 的 VGM 交出去，别人双击播放就是"没声音"。
#   本脚本用自带的 vgm2wav_ymfm 把三颗芯片的 VGM 都渲染成 WAV，直接能听。
#
# 用法：
#   bash cli/tools/make_release.sh            # 打完整包
#   bash cli/tools/make_release.sh --no-wav   # 只拷 VGM/CSV，不渲染（快）
#
# 产物：
#   out/release/CSM-speech-v4/
#     README.md            包内说明（怎么听、哪个文件是什么）
#     LICENSE-NOTES.md     许可边界（txt2vgm 是 GPL-3.0，vgm2wav_ymfm 是 BSD）
#     bin/                 可执行文件 + 运行时 DLL
#     speech/opm|opn|opl/  每芯片 6 条：.vgm / .csv / .wav
set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 1

export PATH="/d/msys64/mingw64/bin:$PATH"      # libz-1.dll 等运行时

REL="$ROOT/out/release/CSM-speech-v4"
SRC="$ROOT/out/speech/v4"
RENDER=1
[ "${1:-}" = "--no-wav" ] && RENDER=0

need=(cli/build/txt2vgm.exe cli/build/vgm2wav_ymfm.exe cli/build/csm2203.exe)
for b in "${need[@]}"; do
    if [ ! -x "$b" ]; then
        printf 'error: %s 不存在。先跑：\n  ninja -C cli/build txt2vgm vgm2wav_ymfm csm2203\n' "$b" >&2
        exit 1
    fi
done
if [ ! -d "$SRC/opm" ]; then
    printf 'error: %s 不存在。先跑 bash cli/tools/say5.sh\n' "$SRC" >&2
    exit 1
fi

rm -rf "$REL"
mkdir -p "$REL/bin" "$REL/speech/opm" "$REL/speech/opn" "$REL/speech/opl"

# ── 可执行文件 + 运行时 DLL ───────────────────────────────────────────────
for b in txt2vgm vgm2wav_ymfm csm2203; do
    cp "cli/build/$b.exe" "$REL/bin/"
done
# 只拷真正需要的 DLL（ldd 里出现、且在 mingw64/bin 下的）
for dll in $(ldd cli/build/txt2vgm.exe cli/build/vgm2wav_ymfm.exe 2>/dev/null |
             awk '/mingw64\/bin\// {print $3}' | sort -u); do
    [ -f "$dll" ] && cp "$dll" "$REL/bin/"
done

# ── 每芯片 6 条：.vgm + .csv（+ .wav）────────────────────────────────────
total=0
for chip in opm opn opl; do
    for vgm in "$SRC/$chip"/*.vgm; do
        base="$(basename "$vgm" .vgm)"
        cp "$vgm" "$REL/speech/$chip/"
        [ -f "$SRC/$chip/$base.csv" ] && cp "$SRC/$chip/$base.csv" "$REL/speech/$chip/"
        total=$((total + 1))
        if (( RENDER )); then
            "$ROOT/cli/build/vgm2wav_ymfm.exe" "$vgm" "$REL/speech/$chip/$base.wav" \
                > "$REL/speech/$chip/$base.render.log" 2>&1 || {
                echo "FAIL: render $chip/$base" >&2
                cat "$REL/speech/$chip/$base.render.log" >&2
                exit 1
            }
            rm -f "$REL/speech/$chip/$base.render.log"
        fi
    done
done

scripts=(
    cli/tools/say5.sh
    cli/tools/csm-opn-check.sh
)
mkdir -p "$REL/scripts"
for s in "${scripts[@]}"; do
    cp "$s" "$REL/scripts/$(basename "$s")"
done


# ── 包内 README ───────────────────────────────────────────────────────────
cat > "$REL/README.md" <<'EOF'
# CSM 语音 VGM / WAV —— 三芯片发布包（v4）

同一批中/英/日句子的 CSM 语音，分别由 **YM2151 / YM2203 / YM3812** 合成。

```
speech/opm/   YM2151（8 条正弦）    libvgm 系播放器可以直接放
speech/opn/   YM2203（4 条正弦，只占 ch3，ch1/ch2 空着）
speech/opl/   YM3812（9 条正弦）   ★ 大部分播放器放不出来，见下
```

每目录 6 条，`.vgm`（原谱）+ `.csv`（逐周期寄存器应然值）+ `.wav`（渲染结果）。
三组同名同句，可以直接 A/B。

| 名字 | 语言 | 文本 | 时长 |
|---|---|---|---|
| `zh_nihaoshijie_你好世界` | 中文 | 你好世界 | 1.59 s |
| `zh_hecheng_中文语音合成` | 中文 | 中文语音合成 | 2.42 s |
| `en_hello_hello_world` | 英文 | hello world | 0.87 s |
| `en_sentence_synthetic_speech_from_a_chip` | 英文 | synthetic speech from a chip | 2.51 s |
| `ja_konnichiwa_こんにちは` | 日文 | こんにちは | 0.99 s |
| `ja_sentence_これはテストです` | 日文 | これはテストです | 1.66 s |

## ★ 为什么包里有 WAV

**因为很多播放器不支持 OPL 的 CSM。** 具体是 libvgm 的 `fmopl.c`：它的 OPL
Timer A 只被赋值、从不递减（`T[0]` 在 `0x02` 写入时设好，`timer_handler` 的
调用全被注释成 `//if (...)`），所以 **YM3812 的 CSM 永远不触发**，回放恒为
静音（实测 −180 dBFS）。基于 libvgm 的播放器都是一个症状。

能正确播放 OPL CSM 的核：

| 核 | 许可 | OPL CSM | 出处 |
|---|---|---|---|
| **ymfm**（本包 `bin/vgm2wav_ymfm`） | BSD-3 | ✅ 全 9 通道 | `ymfm_fm.ipp:1549-1556`，`ymfm_opl.h:132 CSM_TRIGGER_MASK = ALL_CHANNELS` |
| Nuked-OPL2-Lite | GPL-2.0 | ✅ | `opl2.c:800-810` `csm_kon`；`opl2.c:1099-1100` 0x08 bit7 |
| YM3812-LLE（Furnace 用） | GPL-2.0 | ✅ | `fmopl2.c:438-439` `csm_kon = reg_csm && t1_load` |
| libvgm / fmopl | BSD-2 | ❌ 定时器不跑 | 见上 |
| Nuked OPL3 | LGPL-2.1 | ✅（OPL3 无 CSM 位，但 OPL2 模式可用） | `extern/opl/opl3.c` |

所以：**OPL 那条一定要听 `.wav`，或者用 `bin/vgm2wav_ymfm.exe` 自己渲。**
YM2151 / YM2203 的 `.vgm` 在多数播放器上都能正常出声。

## 怎么用

```bash
# 把任意一份 VGM 渲成 WAV（三颗芯片都行）
bin/vgm2wav_ymfm.exe speech/opl/zh_nihaoshijie_你好世界.vgm out.wav
bin/vgm2wav_ymfm.exe speech/opm/en_hello_hello_world.vgm out.wav 48000
bin/vgm2wav_ymfm.exe --info speech/opn/ja_konnichiwa_こんにちは.vgm   # 只看芯片/时长

# 自己改文本重出 VGM（需要 espeak-ng 的语音数据，30 MB，不在包里）
bin/txt2vgm.exe --data <espeak-ng-data> --chip opl --voice cmn \
                --syllable-gap 90 --text "你好世界" -o a.vgm --wav --check
```

`bin/txt2vgm.exe` 要 `espeak-ng-data` 才能跑（GPL-3.0 的语音数据）；
`bin/vgm2wav_ymfm.exe` 是纯播放器，**不需要任何外部数据**。

## 参数（三组一致）

120 wpm；中文两句加 `--syllable-gap 90`（听感定稿）；OPM 额外 `--channels 8`。
OPN/OPL 会自动关噪声（两片都没有可用噪声通道，辅音改走 CSM 载波），
YM2203 的通道数钉在 4（ch3 只有 4 个算子）。详见 `scripts/say5.sh`。
EOF

# ── 许可说明 ──────────────────────────────────────────────────────────────
cat > "$REL/LICENSE-NOTES.md" <<'EOF'
# 许可边界

| 组件 | 许可 | 原因 |
|---|---|---|
| `bin/txt2vgm.exe` | **GPL-3.0** | 静态链接了 espeak-ng（GPL-3.0）与 Furnace 的 instrument.cpp（GPL-2.0+） |
| `bin/vgm2wav_ymfm.exe` | **BSD 系**（本仓库代码 + libvgm BSD-2 + ymfm BSD-3） | 不含任何 GPL 代码 |
| `bin/csm2203.exe` | **GPL-3.0** | 同上（链了 speechcheck，与 txt2vgm 同源） |
| `speech/**/*.vgm` `.csv` `.wav` | 本仓库生成物 | 可自由使用 |
| `cli/third_party/ymfm` | BSD-3-Clause | Aaron Giles，版权声明见源码头 |
| libvgm | BSD-2-Clause | — |

分发 `txt2vgm.exe` / `csm2203.exe` 时要一并提供对应源码（GPL 的要求）。
`vgm2wav_ymfm.exe` 只含 BSD 代码，没有这个约束。

espeak-ng 的语音数据（`espeak-ng-data`，约 30 MB）没有打进本包，
需要自己从 https://github.com/espeak-ng/espeak-ng 构建或安装取得。
EOF

# ── 自检：渲染出来的 WAV 不能是静音 ──────────────────────────────────────
# 这是这个包的核心诉求 —— OPL 的 CSM 在 libvgm 系列里就是静音的，
# 所以"打出来的 WAV 有声音"必须自己验，不能假定。
if (( RENDER )); then
    echo "── 静音自检（每条 WAV 峰值必须 > −60 dBFS）──"
    PY=""
    for cand in C:/Python315/python.exe python python3; do
        if command -v "$cand" >/dev/null 2>&1; then PY="$cand"; break; fi
    done
    if [ -n "$PY" ]; then
        if ! "$PY" - "$REL/speech" <<'PY'
import glob, math, os, struct, sys, wave
bad = []
for p in sorted(glob.glob(os.path.join(sys.argv[1], '*', '*.wav'))):
    try:
        w = wave.open(p); d = w.readframes(w.getnframes()); w.close()
        s = struct.unpack('<%dh' % (len(d) // 2), d)
        peak = max(abs(x) for x in s) / 32768.0
        db = 20 * math.log10(peak) if peak > 0 else -999.0
    except Exception as e:
        bad.append((p, 'unreadable: %s' % e)); continue
    if db <= -60.0:
        bad.append((p, '%.1f dBFS' % db))
    else:
        print('  OK   %-52s %6.1f dBFS' % (os.path.basename(p), db))
for p, why in bad:
    print('  FAIL %-52s %s' % (os.path.basename(p), why))
sys.exit(1 if bad else 0)
PY
        then
            echo "  FAIL: 有静音或不可读的 WAV" >&2
            exit 1
        fi
    else
        echo "  skip（找不到 python，只做文件大小检查）"
        for w in "$REL/speech"/*/*.wav; do
            if [ ! -s "$w" ] || [ "$(stat -c%s "$w")" -lt 1000 ]; then
                echo "  FAIL $(basename "$w"): 文件为空或过小" >&2
                exit 1
            fi
        done
        echo "  OK: $total 条 WAV 都非空"
    fi
fi

# ── 汇总 ──────────────────────────────────────────────────────────────────
size=$(du -sh "$REL" | cut -f1)
echo
echo "release = $REL  ($size, 3 芯片 × $((total / 3)) 条 = $total 条)"
echo "  bin/     $(ls "$REL/bin" | tr '\n' ' ')"
echo "  speech/  $(ls "$REL/speech" | tr '\n' ' ')"
(( RENDER )) && echo "  wav      $(ls "$REL/speech"/*/*.wav | wc -l) 个"
