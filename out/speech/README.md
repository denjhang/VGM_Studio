# `out/speech/` —— espeak-ng 驱动 CSM 的三语语音（三代 × 两种辅音模式）

**这里是所有语音 VGM 的唯一位置。** v1/v2 按 **版本 / 辅音模式** 两级分；
v3 起是完整的进程内合成器，另按**专项演示**分目录：

```
out/speech/
├── v1/                 第一版（43e3221 之前）：音高按五度名画半音折线、时长取帧长之和
│   ├── noise/          有噪音版 —— ch7 的 LFSR 噪声发生器（--cons noise，YM2151 独有）
│   └── csm/            没噪音版 —— 复用 ch0..ch3 四路 CSM 载波（--cons csm，CX5M ROM 的做法）
├── v2/                 第二版：音高与时长按 espeak 的 CalcPitches / CalcLengths 端口重算
│   ├── noise/
│   └── csm/
└── v3/                 ★ 第三版：完整的进程内合成器 txt2vgm（文本→VGM→WAV→自检）
    ├── noise/          与 v2/noise 同名同文本（可直接对比"进程内重写"有没有改坏）
    ├── csm/            与 v2/csm 同名同文本
    ├── voices/         声音角色演示：zh_default/m1/m3/f1/f3/anika、en_default/m1/f2
    ├── speed/          语速演示：zh_120 / 175 / 250 / 350 wpm
    ├── wordgap/        词/字间隔演示（1 单位 = 30 ms）：zh_gap0/1/2/5、en_gap0/2/4
    ├── syllable/       ★ 音节间隔演示（--syllable-gap，单位 ms）：0 / 90 / 180
    ├── ch4/            4 通道（F1..F4 + ch7 噪声辅音）
    ├── ch8/            8 通道（F1..F7；噪声自动关闭，辅音改用 CSM 载波）
    └── recommended/    ★ 听感定稿的成品：7 条，含 ch8/ 子目录（8 通道同名 7 条）
```

每个名字都有三件套：`.vgm`（寄存器流）、`.wav`（libvgm 渲染，直接听）、
`.csv`（每条 CSM 记录的应然寄存器值）。

★ **v3 的文件名自带朗读文本**（`zh_nihaoshijie_你好世界.vgm`），听的时候不用查表。
v1/v2 是旧产物、文件名只有 `zh_nihaoshijie` 这样的短名。

## 三代的差别（听的时候对照看）

| | v1（第一版） | v2（第二版） | v3（第三版） |
|---|---|---|---|
| 音高刻度 | 自己拟的半音，`--f0 120` 为基准 | espeak 的 0..255 pitch 单位（71…199 Hz） | 同 v2，另加 voice 的 `pitch a b` 与 `--pitch`/`--range` |
| 普通话调型 | 赵元任五度名 → 半音折线（跨约 10 半音） | `Tone()` 的 min/max + 128 点包络（**只占 4.6 半音**） | 同 v2 |
| 普通话变调 | 无 | 三声连读 `214+214→35`、双四声 `51+51→53`、轻声跟随前字 | 同 v2 |
| 英语/日语语调 | 全局 −1 半音/秒 + 句末 −3 半音 | `intonations` 表的 prehead → body → **nucleus** → tail 四段 | 同 v2，但停顿/语调类型直接取 espeak 的 terminator 位域 |
| 元音时长 | 帧长之和 | `CalcLengths` 四层乘法 | 同 v2，另加 `DoSpect2` 的 `samplerate/70` 下限 |
| 擦音/塞音时长 | 写死 90 / 50 ms | WAV 块长度 × 0.824 | 同 v2 |
| 停顿 | 一律 ×0.77 | wav_factor / pause_factor / clause_pause_factor 分档 | 同上，三个系数随 `--speed` 变 |
| 音素化 | 外部 `espeak-ng.exe` + 临时 .bat | 同 v1 | **进程内链 `libespeak-ng.a`** |
| 声音角色 | 只有默认男声 | 只有默认男声 | **105 个变体**（`--voice cmn+f3`，pitch+formant 全生效） |
| 语速/词间隔 | 固定 175 wpm | 固定 175 wpm | `--speed 80..450`（默认 **120**）、`--wordgap`（10 ms/单位）、`--pitch`、`--range` |
| 通道数 | 固定 4（F1..F4） | 固定 4 | **`--channels 4\|8`**（8 = F1..F7，噪声自动关） |
| 噪音电平 | 比元音低 11 dB | 同 v1 | **比元音低 17 dB**（听感要求"整体减半"） |
| 试听 WAV | 外部 `vgm2wav.exe` | 同 v1 | 进程内 libvgm 渲染（`--wav`） |
| 自检 | 外部 `wavcheck.exe` | 同 v1 | `--check` 一次跑完（同一份 `SpeechCheck.cpp`） |

实测整句说话区间（2% 能量开口）：

| 示例 | espeak | v1 | v2 |
|---|---|---|---|
| 你好世界 (cmn) | 0.96 s | 1.21 s | **0.84 s** |
| hello world (en) | 0.70 s | 0.80 s | **0.50 s** |
| こんにちは (ja) | 0.71 s | 1.06 s | **0.57 s** |
| synthetic speech from a chip (en) | 1.51 s | 2.09 s | **1.53 s** |
| これはテストです (ja) | 1.13 s | 2.00 s | **0.96 s** |

## 文件清单（四个目录内容相同，只有版本与激励方式不同）

| 名字 | 语言 | 内容 | v1 时长 | v2 时长 |
|---|---|---|---|---|
| `zh_nihaoshijie` | 中文 | 你好世界（二声 + 四声 + 四声） | 1.28 s | 0.90 s |
| `zh_hecheng` | 中文 | 中文语音合成（含 /tsʰ/ /ɕ/ 等擦音） | 1.84 s | 1.36 s |
| `en_hello` | 英文 | hello world | 0.95 s | 0.61 s |
| `en_sentence` | 英文 | synthetic speech from a chip（17 段） | 2.33 s | 1.81 s |
| `ja_konnichiwa` | 日文 | こんにちは | 1.19 s | 0.71 s |
| `ja_sentence` | 日文 | これはテストです | 2.13 s | 1.10 s |
| `mixed` | 中英日 | 混写在同一个文件（三段各用自己的声库） | 3.25 s | 2.21 s |
| `intro_zh` | 中文 | 这个项目让 CSM 真正说出话来。我们接入开源音素合成器来驱动它。 | 8.91 s | 6.25 s |
| `intro_en` | 英文 | This project makes the CSM speak. An open source phoneme synthesizer drives it. | 7.06 s | 5.30 s |
| `intro_ja` | 日文 | このぷろじぇくとは、えふえむちっぷの CSM を うごかします。…（假名写法） | 11.54 s | 7.25 s |

**四个目录共 40 个用例，全部 `wavcheck` ALL CHECKS PASS**。

## 先听哪几个

- 想听音高/语调的差别（v1 vs v2 最明显）：`zh_nihaoshijie`（声调）、`en_sentence`（陈述句降调）、`ja_sentence`
- 想听时长的差别：`intro_zh` / `intro_en` / `intro_ja`（v1 比 espeak 长 10~50%）
- 想听辅音差别（同版本内 noise vs csm）：`zh_hecheng`（/tsʰ/、/ɕ/）、`en_sentence`（摩擦音最多）

## 两种辅音模式的差别（版本内对比）

| | `noise/` | `csm/` |
|---|---|---|
| 激励源 | ch7 的 LFSR 噪声发生器 | 复用 ch0..ch3 的四路 CSM 载波 |
| 用到的寄存器 | `0x0F` bit7 + `0x7F` 的 TL | 只有 `0x28..0x2B` + `0x60..0x63` |
| /s/ 听感 | 真宽带噪声，最像 | "嘶声的谐波版"，比真 /s/ 沙 |
| 能用在哪些芯片 | 只有 YM2151 | 任何有 CSM 的（OPL/OPN 也行） |
| 依据 | `CX5M-CSM-ENGINE-CHOICE.md` §1.5 | `CX5M-CONSONANT-RECIPE.md`（ROM 的真实做法）|

**中文推荐 `noise/`**；`csm/` 是为"目标芯片没有噪声通道"准备的。

## 听感记录

| 日期 | 版本 | 结论 |
|---|---|---|
| 2026-11-16 | `--cons fb`（四路自反馈混沌） | ❌ **否掉**："只是凭空增加了一些叽叽叫的声音，还不如噪音方案"。代码与参数已删除 |
| 2026-11-18 | `v1` 的 noise 与 csm 并排 | ✅ **两版都可用**（当时没有版本目录，就是现在的 `v1/`） |
| 2026-11-18 | `v2`（语调与时长按 espeak 端口重算） | ⏳ **待听** —— 时长已对齐 espeak（见上表），音高改用 pitch 单位与包络 |
| 2026-11-19 | `v3`（进程内重写 + 声音角色/语速/词间隔） | ⏳ **待听** —— `noise`/`csm` 与 v2 是同文本同参数，可先听 `voices/` 那 9 条挑角色 |
| 2026-11-19 晚 | `v3` 再一版（120 wpm / 噪声减半 / wordgap 加粗 / 文件名带文本 / 4-8 通道） | 🔊 **部分通过**：`noise/` 比上一版"好一点了，语速也还可以"（120 wpm + 噪声 −17 dB 都确认）；❌ **`wordgap/` 失败**："这个间隔听起来全部都一样" —— 见下 |
| 2026-11-19 晚 | `wordgap` 三档（gap0/2/5，10 ms/单位） | ❌ **失败**："这个间隔听起来全部都一样" —— 总长 1.324/1.395/1.480 s 只差 5~6%，已定为 **30 ms/单位**重做（见下） |
| 2026-11-19 晚 | `wordgap` 重做（**30 ms/单位**，zh gap0/1/2/5 + en gap0/2/4） | ⏳ **待听** —— 总长 1.324 / 1.432 / 1.518 / **1.789** s，静音段 35→200 ms，台阶已足够大 |
| 2026-11-19 晚 | 用户澄清：要的是"**每一个字**加间隔"，不是词 | ➜ 新增 **`--syllable-gap MS`**（按音节插停顿）。`--wordgap` 保持原语义不动。见 §"音节间隔" |
| 2026-11-19 晚 | **最终听感定稿** | ✅ **`ch8` 质量最好**（"ch8 依旧是质量最好，其他功能还算有效"）→ 推荐 `--channels 8` + 中文 `--syllable-gap 90`，成品在 `v3/recommended/{,ch8}/` |

## 音节间隔 `--syllable-gap`（v6，2026-11-19）

用户："其实我的意思就是每一个字加间隔，这实际上会让中文的音节变得更清晰。"

`--wordgap` 做不到这件事，因为中文的"词"常是两三个字，espeak 只在**词**边界插 `_|`：

```
你好   →  ni214X'Au214              ← 两个字之间根本没有 `_|`
中国人 →  ts.'ong55_| k'uo35_| …    ← 有 `_|` 但只有 5 ms，被"<15ms 丢弃"删掉
```

所以按音节插，并且**两种情况都要处理**：

* 前面没有停顿（`你好`）→ **新插**一段；
* 前面已有 `_|` / 标点（`中国人`、`天安门`）→ 把那段**抬到**设定值（只抬不压）。

`你好世界`（4 音节）实测静音段：

| `--syllable-gap` | 第 1 处 | 第 2 处 | 第 3 处 | 整句 |
|---|---|---|---|---|
| 0 | 15 ms | 45 ms | 35 ms | 1.32 s |
| **90** | **85 ms** | **100 ms** | **135 ms** | 1.64 s |
| **180** | **185 ms** | **200 ms** | **229 ms** | 1.95 s |

只对声调语言（cmn/yue/vi）生效；英文/日文不套用。

```bash
bash cli/tools/say4.sh syllable    # 10 条：你好世界/天安门 ×0/90/180 + 长句/中文语音合成 ×0/180
```

**推荐：中文用 `--syllable-gap 90`。** 想在词/短语之间拉长句读时才用 `--wordgap`，两者可叠加。

## ★ 当前推荐（2026-11-19 听感定稿）

```bash
# 中文
txt2vgm --voice cmn --channels 8 --syllable-gap 90 --text "…" -o out.vgm --check
# 英文 / 日文
txt2vgm --voice en  --channels 8 --text "…" -o out.vgm --check
```

| 项 | 值 | 依据 |
|---|---|---|
| 通道数 | **8** | "ch8 依旧是质量最好" —— 多拿 F5/F6 两条真实谐波，高频空气感更足 |
| 音色 | `cmn` / `en` / `ja`（默认） | — |
| 语速 | 120 wpm（默认） | "语速太快了" |
| 噪声电平 | −17 dB（默认，8 通道自动关） | "噪音音量太大，应该整体减半" |
| 中文音节间隔 | `--syllable-gap 90` | "每一个字加间隔…会让中文的音节变得更清晰" |

成品在 `v3/recommended/`（4 通道）与 `v3/recommended/ch8/`（8 通道），
两个目录 7 条同名，直接 A/B 就能听出 ch8 的差别。

## v3 最新一版（120 wpm 起）的听点

| 想听什么 | 听哪条 |
|---|---|
| **整体质量最好的一档** | `recommended/ch8/zh_nihaoshijie_你好世界` ← 先听这条 |
| 语速是否合适（默认 120 wpm） | `noise/zh_nihaoshijie_你好世界` |
| 噪声是否还盖住字（已减半） | `noise/en_sentence_synthetic_speech_from_a_chip` |
| 字间停顿是否听得出 | `wordgap/zh_gap0` vs `zh_gap1` vs `zh_gap2` vs `zh_gap5`（1.32 / 1.43 / 1.52 / **1.79** s） |
| **每个字之间断开** | `syllable/zh_nihaoshijie_g0/g90/g180` |
| 4 通道 vs 8 通道 | `ch4/zh_hecheng` vs `ch8/zh_hecheng`（8 通道更亮，且辅音改走 CSM 载波） |
| 声音角色 | `voices/zh_m1` / `zh_f3` / `zh_anika` |

## wordgap 的修复（2026-11-19）

用户："`out/speech/v3/wordgap/`，这个间隔听起来全部都一样，问题应该在这里。"

**根因（两个量化事实，不是猜的）**：

1. `--wordgap` 只加在 `code == 23`（`phonPAUSE_VSHORT` = `_|`）上。
   `你好世界` 在 120 wpm 下只有 **2 处**这样的边界（「好」后、「世」后），
   第三处落在句末、本来就有终止停顿。所以 10 ms/单位时每处只加 20/50 ms。
2. 生成侧有"相邻静音合并 + 短于 15 ms 丢弃"，
   这点增量被并进前后已有停顿，边界感没有变化；
   整句只差 71/85 ms（5~6%），听感是"稍慢"而不是"断开"。

**修法**：单位 10 ms → **30 ms**（不改语义，只放大刻度），并把演示的档位拉开
（中文 0/1/2/5、英文 0/2/4）。实测静音段（WAV 上 < −55 dBFS）：

| | 第 1 处 | 第 2 处 | 第 3 处 | 整句 |
|---|---|---|---|---|
| gap0 | 15 ms | 45 ms | 35 ms | 1.324 s |
| gap1 | 45 ms | 80 ms | 80 ms | 1.432 s |
| gap2 | 80 ms | 110 ms | 105 ms | 1.518 s |
| gap5 | **165 ms** | **200 ms** | **195 ms** | **1.789 s** |

门限在 100 ms 量级，所以 30 ms 是这一版的实际下限。比 espeak 手册的 10 ms
大 3 倍是刻意偏离 —— 与噪声减半同性质，以听感为准。

`csm/` 的已知听感差距（不是 bug，是芯片与 ROM 的共同限制）：`/s/` 是"嘶声的谐波版"，
比真宽带噪声沙一点，因为 ROM 本身就只用四路正弦载波，KC 上限 4.19 kHz。
若要真正的宽带 `/s/`，用 `noise/`。

## 复现

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"

# ── v3（当前主线）：一个进程跑完，不需要任何前置步骤 ──────────────────
ninja -C cli/build txt2vgm wavcheck
bash cli/tools/say4.sh              # noise+csm+voices+speed+wordgap+channels，46 条
bash cli/tools/say4.sh voices       # 只做声音角色演示
bash cli/tools/say4.sh speed        # 只做语速演示
bash cli/tools/say4.sh wordgap      # 只做词/字间隔演示（--wordgap，30 ms/单位）
bash cli/tools/say4.sh syllable     # 只做音节间隔演示（--syllable-gap，中文咬字）
bash cli/tools/say4.sh channels     # 只做 4 通道 vs 8 通道
cli/build/txt2vgm.exe --list-voices # 列出全部 105 个声音角色

# 单条（★ 语速/词间隔/声音角色/通道数都是命令行参数）
cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data     --voice cmn+f3 --speed 220 --wordgap 2 --text "你好世界"     -o out/speech/v3/voices/x.vgm --check
cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data     --voice cmn --channels 8 --text "你好世界"     -o out/speech/v3/ch8/x.vgm --check

# ── v1/v2（历史版）：源码已随 v3 重写而分叉，必须从 git 历史取出来单独编 ──
bash cli/tools/build_v1.sh          # v1 = 43e3221 之前
bash cli/tools/build_v2.sh          # v2 = a61eda9（v3 重写之前的那一版）

bash cli/tools/say3.sh              # v1/v2 × noise/csm，全部重做
bash cli/tools/say3.sh v2           # 只做新版（两版并排对比时常用）
bash cli/tools/say3.sh v1           # 只做旧版
bash cli/tools/say3.sh noise v2     # 只做新版的 noise
bash cli/tools/say3.sh cmn "今天天气很好" tianqi csm v2   # 单条：语言 文本 名字 模式 版本
bash cli/tools/say3.sh intro csm v2 # 只重做三语自我介绍

# 新旧并排对照表（时长 / RMS / 自检结果，只读产物不重新合成）
bash cli/tools/ab_speech.sh
bash cli/tools/ab_speech.sh zh_nihaoshijie    # 只看一条
```

需要 `refs/espeak-ng/build/{src/espeak-ng.exe,espeak-ng-data/}`（编译见
[`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md) §10）。

★ **v1/v2 的源码都不复制进仓库**：它们和 `43e3221` / `a61eda9` 那两版逐字节相同，
`build_v1.sh` / `build_v2.sh` 用 `git show <commit>:cli/src/cli/phoneme2csm.cpp`
取出来编译到 `out/tmpbuild/{v1,v2}/`（不入库）。这样仓库里只有一份源码，
历史版本也不会漂移。`cli/build/phoneme2csm.exe` 仍然存在，但它是 `txt2vgm.cpp`
编出来的兼容名字（`--lang` 当 `--voice` 用），**不是** v2 的行为。

## 怎么听（建议顺序）

1. **先定版本**：`v1/noise` 与 `v2/noise` 各听 `zh_nihaoshijie` —— v2 的字更短、声调
   起伏小但清晰（4.6 个半音 vs 10 半音），语速接近 espeak。
2. **再定模式**：选定的版本里，`noise` 与 `csm` 各听 `zh_hecheng` / `en_sentence` ——
   差别在擦音（`noise` 是真宽带，`csm` 是"嘶声的谐波版"）。
3. **最后听长句**：`intro_*` 三条，v1 与 v2 的时长差最明显（v1 长 30~100%）。

`bash cli/tools/ab_speech.sh` 会打出四个组合的时长 / RMS / 自检结果，便于对照定位。

## 原理与实测

- [`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md) —— 整条流水线（共振峰映射、声调、包络、停顿、两种辅音模式）
- [`docs/ESPEAK-INTONATION-PORT.md`](../../docs/ESPEAK-INTONATION-PORT.md) —— v2 改的那部分：语调与时长怎么从 espeak 的 `CalcPitches` / `CalcLengths` 端口过来
- [`docs/CX5M-CONSONANT-RECIPE.md`](../../docs/CX5M-CONSONANT-RECIPE.md) —— ROM 的辅音配方（为什么 `csm/` 这样做）
- [`docs/TXT2VGM.md`](../../docs/TXT2VGM.md) —— v3 的完整合成器：命令行、声音角色怎么解析、语速/词间隔、进程内渲染与自检、许可证口径变化

## 历史位置

| 时间 | 位置 |
|---|---|
| 2026-11-17 | `out/espeak/`（7 条，`_csm` 后缀区分模式）+ `out/intro/`（3 条自我介绍） |
| 2026-11-18 | `out/speech/{noise,csm}/`（按模式分目录，文件名不带后缀） |
| 2026-11-18 晚 | `out/speech/{v1,v2}/{noise,csm}/`（加版本这一维，旧版改名成 `v1`） |
| 2026-11-19 | `out/speech/v3/{noise,csm,voices,speed,wordgap}/`（完整进程内合成器 `txt2vgm`，新增声音角色/语速/词间隔三组专项演示） |

`out/espeak/` 现在只剩 `*_frames.csv`（espeak-ng 的完整音素帧表）与临时文件。
