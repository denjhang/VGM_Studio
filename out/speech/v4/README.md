# `out/speech/v4/` —— 同一批句子 × 三种 CSM 芯片

`v3` 定稿的是「YM2151（OPM）怎么念得最好听」；`v4` 是把**同一批中/英/日句子**
换到另外两个能用 CSM 的芯片上，用来验证 `txt2vgm --chip` 的三芯片分派。

```
out/speech/v4/
  opm/    YM2151（对照片，与 v3/recommended/ch8 逐字节相同）
  opn/    YM2203（OPN）：只占 ch3 的 4 个算子，ch1/ch2 还能放 BGM
  opl/    YM3812（OPL2）：全片 9 通道，只能服务语音
```

每个目录 6 条，同名、同文本、同参数：

| 文件 | 语言 | 文本 | 时长 |
|---|---|---|---|
| `zh_nihaoshijie_你好世界` | 中文 | 你好世界 | 1.59 s |
| `zh_hecheng_中文语音合成` | 中文 | 中文语音合成 | 2.42 s |
| `en_hello_hello_world` | 英文 | hello world | 0.87 s |
| `en_sentence_synthetic_speech_from_a_chip` | 英文 | synthetic speech from a chip | 2.51 s |
| `ja_konnichiwa_こんにちは` | 日文 | こんにちは | 0.99 s |
| `ja_sentence_これはテストです` | 日文 | これはテストです | 1.66 s |

参数：120 wpm；中文两句加 `--syllable-gap 90`（v3 听感定稿）；
OPM 那组额外 `--channels 8`（定稿档），OPN/OPL 自动降到各自的物理上限。
每条 `.vgm` + `.csv`（寄存器表）+ `.wav`（渲染结果）+ `.log`（自检全文），
**全部 `RESULT: ALL CHECKS PASS`**。

## 为什么 OPM 那组是"对照"

OPM 路径在 v3 已经是定稿，v4 里再出一遍是为了给重构上锁：

* `--chip opm --channels 8` 的 6 条必须与 `out/speech/v3/recommended/ch8/` 里
  同名文件**逐字节相同**；
* `--chip opm --channels 4 --cons noise|csm` 各 6 条必须与
  `out/speech/v3/{noise,csm}/` 逐字节相同。

两条都由 `bash cli/tools/say5.sh opm` 做 `cmp`。只要分派层的改动碰到 YM2151 的
寄存器写出，这里立刻红 —— 重构过程中已经因此抓到三次回归（静音段漏 `0x14=0x9F`、
停顿漏 `0x7F 0x7F`、把 `0x7F 0x7F` 错收进 `EmitNoiseOff()`）。

## 跨芯片差异（都是芯片结构决定的，不是参数没调好）

| | OPM | OPN | OPL |
|---|---|---|---|
| 芯片 | YM2151 | YM2203 | YM3812 |
| 正弦条数 | 8 | **4**（只有 ch3） | 9 |
| 占用范围 | 整片 8 通道 | **只 ch3**，ch1/ch2 空着 | 整片 9 通道 |
| 噪声通道 | ch7 的 C2（与第 8 路载波冲突） | 无（SSG 噪声与 FM 不同步） | 无 |
| 辅音激励 | 噪声或 CSM 载波 | **只能 CSM 载波** | **只能 CSM 载波** |
| Timer A | `0x14` bit7，整片触发 | `0x27`=`1x`+bit0，只 ch3 | `0x08` bit7，整片触发 |
| 回放 | libvgm 正常 | libvgm 正常 | **libvgm 静音**（定时器不跑），要 ymfm |

所以三组听起来会明显不同：OPN 只有 4 条正弦、最"薄"；OPL 有 9 条但 TL 只有
6 位（约 47 dB 动态），动态被压扁；OPM 8 条 + 7 位 TL 是三者中最宽的。

## ★ OPL 那组要听 .wav，别指望播放器

libvgm（含它自己的 `vgm2wav`）的 `fmopl.c` 不驱动 OPL 定时器，YM3812 的 CSM
回放恒为 −180 dBFS。能正确播放的是 ymfm / Nuked-OPL2-Lite / YM3812-LLE 这一档。
本仓库自带 `cli/build/vgm2wav_ymfm.exe`（三芯片通用）：

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
cli/build/vgm2wav_ymfm.exe out/speech/v4/opl/zh_nihaoshijie_你好世界.vgm out.wav
```

## 复现

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
ninja -C cli/build txt2vgm vgm2wav_ymfm
bash cli/tools/say5.sh              # 三芯片全量 18 条 + OPM 锚点比对
bash cli/tools/say5.sh opn          # 只重出 YM2203 那 6 条
bash cli/tools/make_release.sh      # 打发布包（含 WAV）到 out/release/
```

原理、寄存器细节、两个单位陷阱见 [`docs/CSM-OPN-OPL.md`](../../../docs/CSM-OPN-OPL.md)；
发布包与"哪些核支持 OPL CSM"见 [`docs/RELEASE.md`](../../../docs/RELEASE.md)。