# `out/speech/` —— espeak-ng 驱动 CSM 的三语语音（两版 × 两种辅音模式）

**这里是所有语音 VGM 的唯一位置。** 目录按 **版本 / 辅音模式** 两级分，
**同一句文本在四个目录里文件名完全相同**，直接 A/B 对比即可：

```
out/speech/
├── v1/                 旧版（43e3221 之前）：音高按五度名画半音折线、时长取帧长之和
│   ├── noise/          有噪音版 —— ch7 的 LFSR 噪声发生器（--cons noise，YM2151 独有）
│   └── csm/            没噪音版 —— 复用 ch0..ch3 四路 CSM 载波（--cons csm，CX5M ROM 的做法）
└── v2/                 新版：音高与时长按 espeak 的 CalcPitches / CalcLengths 端口重算
    ├── noise/
    └── csm/
```

每个名字都有三件套：`.vgm`（寄存器流）、`.wav`（libvgm 渲染，直接听）、
`.csv`（每条 CSM 记录的应然寄存器值）。

## 两版的差别（听的时候对照看）

| | v1（旧） | v2（新） |
|---|---|---|
| 音高刻度 | 自己拟的半音，`--f0 120` 为基准 | espeak 的 0..255 pitch 单位（71…199 Hz） |
| 普通话调型 | 赵元任五度名 → 半音折线（跨约 10 半音） | `Tone()` 的 min/max + 128 点包络（**只占 4.6 半音**） |
| 普通话变调 | 无 | 三声连读 `214+214→35`、双四声 `51+51→53`、轻声跟随前字 |
| 英语/日语语调 | 全局 −1 半音/秒 + 句末 −3 半音 | `intonations` 表的 prehead → body → **nucleus** → tail 四段 |
| 元音时长 | 帧长之和 | `CalcLengths` 四层乘法（length_mods × len_speeds × stress_lengths × 从句末延长） |
| 擦音/塞音时长 | 写死 90 / 50 ms | WAV 块长度 × 0.824（实测 /s/ ≈ 160 ms） |
| 停顿 | 一律 ×0.77 | wav_factor / pause_factor / clause_pause_factor 分档 |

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

`csm/` 的已知听感差距（不是 bug，是芯片与 ROM 的共同限制）：`/s/` 是"嘶声的谐波版"，
比真宽带噪声沙一点，因为 ROM 本身就只用四路正弦载波，KC 上限 4.19 kHz。
若要真正的宽带 `/s/`，用 `noise/`。

## 复现

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"

# 一次性：把旧版（43e3221 之前）的 phoneme2csm 从 git 历史里取出来单独编译
bash cli/tools/build_v1.sh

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

★ **v1 的源码不复制进仓库**：它和 `43e3221` 那一版逐字节相同，
`build_v1.sh` 用 `git show 43e3221:cli/src/cli/phoneme2csm.cpp` 取出来编译到
`out/tmpbuild/v1/`（不入库）。这样仓库里只有一份源码，历史版本也不会漂移。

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

## 历史位置

| 时间 | 位置 |
|---|---|
| 2026-11-17 | `out/espeak/`（7 条，`_csm` 后缀区分模式）+ `out/intro/`（3 条自我介绍） |
| 2026-11-18 | `out/speech/{noise,csm}/`（按模式分目录，文件名不带后缀） |
| 2026-11-18 晚 | `out/speech/{v1,v2}/{noise,csm}/`（加版本这一维，旧版改名成 `v1`） |

`out/espeak/` 现在只剩 `*_frames.csv`（espeak-ng 的完整音素帧表）与临时文件。
