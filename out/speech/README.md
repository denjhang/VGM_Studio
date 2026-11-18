# `out/speech/` —— espeak-ng 驱动 CSM 的三语语音（两种辅音模式）

**这里是所有语音 VGM 的唯一位置。** 按辅音激励方式分两个目录，**同一句文本两边同名**，
直接 A/B 对比即可：

```
out/speech/
├── noise/     有噪音版 —— ch7 的 LFSR 噪声发生器（--cons noise，YM2151 独有）
└── csm/       没噪音版 —— 复用 ch0..ch3 四路 CSM 载波（--cons csm，CX5M ROM 的做法）
```

每个名字都有三件套：`.vgm`（寄存器流）、`.wav`（libvgm 渲染，直接听）、
`.csv`（每条 CSM 记录的应然寄存器值）。

## 文件清单（两个目录内容相同，只有激励方式不同）

| 名字 | 语言 | 内容 | 时长 |
|---|---|---|---|
| `zh_nihaoshijie` | 中文 | 你好世界（二声 + 四声 + 四声） | 0.90 s |
| `zh_hecheng` | 中文 | 中文语音合成（含 /tsʰ/ /ɕ/ 等擦音） | 1.36 s |
| `en_hello` | 英文 | hello world | 0.61 s |
| `en_sentence` | 英文 | synthetic speech from a chip（17 段） | 1.81 s |
| `ja_konnichiwa` | 日文 | こんにちは | 0.71 s |
| `ja_sentence` | 日文 | これはテストです | 1.10 s |
| `mixed` | 中英日 | 混写在同一个文件（三段各用自己的声库） | 2.21 s |
| `intro_zh` | 中文 | 这个项目让 CSM 真正说出话来。我们接入开源音素合成器来驱动它。 | 6.25 s |
| `intro_en` | 英文 | This project makes the CSM speak. An open source phoneme synthesizer drives it. | 5.30 s |
| `intro_ja` | 日文 | このぷろじぇくとは、えふえむちっぷの CSM を うごかします。…（假名写法） | 7.25 s |

**两种模式全部 `wavcheck` ALL CHECKS PASS**（10 条 × 2 = 20 个用例）。
整段 RMS 对齐，33 个辅音段的中位差 **−0.46 dB**，所以可以直接听辅音音色差别。

★ **2026-11-18 起时长按 espeak 自己的 `CalcLengths` 重算**（见
[`docs/ESPEAK-INTONATION-PORT.md`](../../docs/ESPEAK-INTONATION-PORT.md)），
整句说话区间从"比 espeak 长 50%"收到"差 5~15%"：

| 示例 | espeak | 现在 |
|---|---|---|
| 你好世界 | 0.96 s | 0.85 s |
| hello world | 0.70 s | 0.57 s |
| こんにちは | 0.71 s | 0.66 s |
| これはテストです | 1.13 s | 1.05 s |
| intro_en（全句） | 5.01 s | 5.30 s |

## 先听哪几个

- 想听清辅音差别：`zh_hecheng`（有 /tsʰ/、/ɕ/）、`en_sentence`（摩擦音最多）、`ja_sentence`（/t/ /s/ /k/ 都有）
- 想听连续长句：`intro_zh` / `intro_en` / `intro_ja`

## 两种模式的差别

| | `noise/` | `csm/` |
|---|---|---|
| 激励源 | ch7 的 LFSR 噪声发生器 | 复用 ch0..ch3 的四路 CSM 载波 |
| 用到的寄存器 | `0x0F` bit7 + `0x7F` 的 TL | 只有 `0x28..0x2B` + `0x60..0x63` |
| /s/ 听感 | 真宽带噪声，最像 | "嘶声的谐波版"，比真 /s/ 沙 |
| 能用在哪些芯片 | 只有 YM2151 | 任何有 CSM 的（OPL/OPN 也行） |
| 依据 | `CX5M-CSM-ENGINE-CHOICE.md` §1.5 | `CX5M-CONSONANT-RECIPE.md`（ROM 的真实做法）|

**中文推荐 `noise/`**（用户早期实测这条更适合）；`csm/` 是为"目标芯片没有噪声通道"准备的。

## 听感记录

| 日期 | 版本 | 结论 |
|---|---|---|
| 2026-11-16 | `--cons fb`（四路自反馈混沌） | ❌ **否掉**："只是凭空增加了一些叽叽叫的声音，还不如噪音方案"。代码与参数已删除 |
| 2026-11-18 | `noise/` 与 `csm/` 两版并排 | ✅ **两版都可用**，保留双路输出，不再继续调 |
| 2026-11-18 | 语调与时长按 espeak 端口重算 | 待听 —— 时长已对齐（§上表），音高改用 espeak 的 pitch 单位与包络 |

`csm/` 的已知听感差距（不是 bug，是芯片与 ROM 的共同限制）：`/s/` 是"嘶声的谐波版"，
比真宽带噪声沙一点，因为 ROM 本身就只用四路正弦载波，KC 上限 4.19 kHz。
若要真正的宽带 `/s/`，用 `noise/`。

## 复现

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
bash cli/tools/say3.sh              # 两种模式各 10 条（含三语自我介绍）
bash cli/tools/say3.sh noise        # 只生成 out/speech/noise/
bash cli/tools/say3.sh csm          # 只生成 out/speech/csm/
bash cli/tools/say3.sh cmn "今天天气很好" tianqi csm   # 单条：语言 文本 名字 模式
bash cli/tools/say3.sh intro csm    # 只重做三语自我介绍
```

需要 `refs/espeak-ng/build/{src/espeak-ng.exe,espeak-ng-data/}`（编译见
[`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md) §10）。

## 原理与实测

- [`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md) —— 整条流水线（共振峰映射、声调、包络、停顿、两种辅音模式）
- [`docs/ESPEAK-INTONATION-PORT.md`](../../docs/ESPEAK-INTONATION-PORT.md) —— 语调与时长怎么从 espeak 的 `CalcPitches` / `CalcLengths` 端口过来
- [`docs/CX5M-CONSONANT-RECIPE.md`](../../docs/CX5M-CONSONANT-RECIPE.md) —— ROM 的辅音配方（为什么 `csm/` 这样做）

## 历史位置

2026-11-18 之前这些产物分散在 `out/espeak/`（7 条，`_csm` 后缀区分）和 `out/intro/`
（3 条自我介绍）。现在统一收进 `out/speech/{noise,csm}/`，文件名不再带模式后缀。
`out/espeak/` 只剩 `*_frames.csv`（espeak-ng 的完整音素帧表）与临时文件。
