# `cli/tools/` —— 一次性工具与探针

这些不是主线程序，是**量测/转换的辅助工具**。产物落到 `out/`。

## 播放器：`vgm2wav_ymfm`（主线，`cli/build/`）

源码在 `cli/src/cli/vgm2wav_ymfm.cpp`，不是脚本。存在理由：**很多播放器不支持
OPL 的 CSM**（libvgm 系的 `fmopl.c` 不跑 OPL 定时器 ⇒ YM3812 回放恒 −180 dBFS）。

```bash
cli/build/vgm2wav_ymfm.exe in.vgm [out.wav] [采样率]   # YM2151 / YM2203 / YM3812 通用
cli/build/vgm2wav_ymfm.exe --info in.vgm               # 只打印芯片与时长
```

## `wav2vgm` —— WAV 直接转 VGM，三颗芯片

```bash
bash cli/tools/build_wav2vgm.sh     # 需要 refs/wavemml，出一个 exe

cli/tools/wav2vgm.exe in.wav out.vgm                          # OPL3 2ch（默认）
cli/tools/wav2vgm.exe in.wav out.vgm --chip opm                # YM2151 2ch
cli/tools/wav2vgm.exe in.wav out.vgm --chip opn --groups 12    # YM2203 3ch
cli/tools/wav2vgm.exe in.wav out.vgm --chip opl3 --groups 18   # OPL3 9ch
```

| 芯片 | 加法模式 | 每通道算子 | 通道 | 最大组数 | 默认组数 |
|---|---|---|---|---|---|
| YMF262 (OPL3) | CNT `0xC0` bit0 | 2 | 9 | 18 | 4（2ch） |
| YM2151 (OPM) | CON `0x20` = 7 | 4 | 8 | 32 | 8（2ch） |
| YM2203 (OPN) | ALG `0xB0` = 7 | 4 | 3 | 12 | 8（2ch） |

**一套分析，三个后端。** `wavesyn88` 每帧拟合 N 条正弦并把它们吸附到
同一条基频的整数倍，结果是一个谐波列（一个音色）。三颗芯片都有
"不加调制、直接求和"的模式，正好是这件事的硬件对应，所以 B 层算法
（谐波判据、TL 曲线、防咔、折叠、死区、pmax）全部共用。

源码按芯片拆开：

```
cli/tools/wav2vgm/
  main.c            参数与芯片选择
  analysis.c        A 层：调 wavesyn88 四份之一，读回 .dat
  core.c            帧循环（与芯片无关）
  vgm.c             VGM 容器
  chips/opl3.c      YMF262
  chips/opm.c       YM2151（含 opm_phaseinc.h：相位增量 ROM）
  chips/opn.c       YM2203（含 opn_pitch.h：fnum 系数推导）
```

### 通道/组数怎么选

**形态度**（逐帧幅度谱归一后 `Σ min(A,B)`，1.0 = 完全一致）：

| 素材 | opl3_4g | opl3_18g | opm_4g | opm_8g | opm_18g | opn_4g | opn_8g | opn_12g |
|---|---|---|---|---|---|---|---|---|
| HAL 9000 语音 | 0.619 | 0.653 | 0.638 | 0.651 | **0.669** | 0.639 | 0.653 | 0.666 |
| JFK 演讲 | 0.606 | 0.665 | 0.627 | 0.665 | **0.679** | 0.627 | 0.666 | 0.676 |
| Wilhelm 尖叫 | 0.560 | 0.584 | 0.578 | 0.576 | 0.582 | **0.581** | 0.581 | 0.566 |
| Grand Piano | 0.712 | 0.611 | **0.781** | 0.756 | 0.745 | 0.782 | 0.755 | 0.749 |
| Ghouls 复音 | 0.565 | 0.549 | 0.589 | **0.595** | 0.571 | 0.587 | 0.594 | 0.582 |
| **五段平均** | 0.612 | 0.612 | **0.643** | 0.629 | 0.629 | 0.643 | 0.630 | 0.628 |

`*_4g` 在 OPM/OPN 上就是**单个通道**（4 个算子全用）：五段平均最高的一档，
独奏钢琴 0.781/0.782 是全场最好；但语音上比 18 组低 5 个点，因为一帧的有效
谐波多于 4 个时装不下。

- **独奏/打击类用少组**（OPL3 2ch 钢琴 0.712 最高），**语音/演讲用多组**。
- **OPM 与 OPN 在相同组数下互相等价**（差 0.002–0.012）；OPN 只有 3 个
  通道，12 组就是天花板。
- **同组数下 OPM/OPN 优于 OPL3**，优势在多谐波素材（JFK +5.7、HAL +2.2），
  少谐波的独奏反而 OPL3 更好。
- **OPL3 的 4 通道（8 组）两头不讨好**，上一版已定稿放弃，见
  `docs/WAV-TO-OPL.md` §6.0。

### 默认值

- `--groups` 不给：OPL3 → 4，OPM/OPN → 8。
- `-v` 不给：OPL3 → 100%，OPM/OPN → 30%（4 算子求和比 2 算子响约 10 dB，
  不降会削顶）。

### 防噪补丁（全部默认开）

- 防咔声：TL 用 smoothstep 斜坡、MULT 与 fnum 在帧内错开。
  帧边界 HF 能量比 1.64 → 0.86（源素材 0.98）。
- 防水流声：`--fold 1` 每谐波只驱动一个算子（同谐波的两个 group 幅度
  逐位相同，一起驱动是电平翻倍再塌回来的 6 dB 台阶）；
  `--tldead 6` 目标与当前差 ≤6 单位就保持（消除 60 Hz 纹波）。
- 防吹泡泡：`--pmax` 限制**从静音回来**的上升速率，下降不限。默认按芯片取
  （`Chip.def_pmax`）：OPL3 8，OPM/OPN 0（4 算子通道已把单个算子的事件稀释掉，
  而 8 帧的起音延迟在语音上要付 1.5–2 个形态度点）。
- ★ OPM/OPN 独有的 TL 断层（本轮修掉）：7 位 TL 能到 95 dB，但静音曾被写到
  63 再由 `tl()` 翻成 0x7F，导致斜坡最后一格 1 单位、寄存器跳 65 单位。现在
  `Chip.silent` 把静音提前到芯片坐标系，`tl()` 恒等，单次写最大跳变 65 → 6。

### ★ 音高校准的两个坑

1. `vgm2wav` 输出立体声，测量前必须去交织，否则测得频率**恰好**是真值
   的一半，会误判成公式差八度。
2. OPN 必须先写 `0xA4`（含 block）再写 `0xA0`：libvgm 的 `0xA0` 分支从
   `ST.fn_h` 锁存器拼高位，而那只有 `0xA4` 会更新。顺序反了第一帧对、
   之后每帧音高飘。

单音 440 Hz 端到端三颗芯片都是 441.00 Hz（源本身 441.00）。

## 配套脚本



| 文件 | 作用 |
|---|---|
| `patch_wavesyn_hires.py` | 放开 `prec_div`，允许 prec > 60（窗口 = rate/prec） |
| `patch_wavesyn_groups.py` | `NGROUP` 4→N，单元改成自描述的 `2N+6` 个 int32 |
| `patch_wavesyn_window.py` | 窗口 = W 个 hop（实测变差，留作实验） |
| `bench_coverage.c` | 形态度 / 电平差 / 咔声尖峰三项一次量完，无第三方依赖；任一边静音的帧跳过并分别计数 |
| `frame_probe.c` | 帧边界 HF 能量 / 帧内子步 = 有没有在 1/60 s 处留不连续 |
| `click_probe.c` | 孤立电平跳变 + 孤立斜率突变（区分咔声与本来就亮的高频） |
| `wobble_probe.c` | 60 Hz 幅度调制深度 = "水流声"的量（包络 FFT） |
| `shimmer_probe.c` | 离开谐波网格的幅度占比 |
| `pops2.py` | 从 VGM 直接数"静音→可闻 / 可闻→静音"的 ≥19 dB 跳变；三颗芯片都认（0x5E/0x54/0x55），7 位 TL 的不可闻区间不计数 |

## 语音回归脚本

| 文件 | 作用 |
|---|---|
| `say4.sh` | OPM（YM2151）v3 演示全集：noise/csm/voices/speed/wordgap/channels/syllable，58 条，产物 `out/speech/v3/` |
| `say5.sh` | **三芯片句子级回归**：同一批中/英/日 6 句 × `opm`/`opn`/`opl`，18 条全部 `--check`；并 `cmp` OPM 那组与 `out/speech/v3/recommended/ch8/`（锚点，逐字节） |
| `csm-opn-check.sh` | `csm2203` 的单元音回归：YM2203/YM3812 生成 + ymfm 渲染 + `SpeechCheck` + `--crosscheck` 双核比对（含"OPL2 在 libvgm 下必须静音"的反向断言） |
| `make_release.sh` | **打发布包** → `out/release/CSM-speech-v4/`：三个 exe + 运行时 DLL + 三芯片 × 6 句 VGM/CSV/**WAV** + 回归脚本 + 包内 README/LICENSE。★ 逐条量 WAV 峰值，任一条 ≤ −60 dBFS 就失败（因为 OPL 的 CSM 在 libvgm 里是静音的，不能假定渲染对了） |
| `ab_speech.sh` | 历史版本（v1/v2/v3）A/B 对照表 |
| `say3.sh` | 复现 v1/v2（`build_v1.sh` / `build_v2.sh` 编历史版本） |

## CSM 芯片能力探针

| 目录/文件 | 作用 |
|---|---|
| `opl3csm/build.sh` + `probe_opl3_csm.cpp` | **OPL3 有没有 CSM / 占几个通道 / 能否只占少数通道**（`docs/CHIP-OPL-CSM.md` §8 的全部数据）。三组实验：① 同一段"9 通道不按键只开 Timer A"喂 YM3812 与 YMF262；② CSM 开时已松键的通道会不会被复活；③ OPL3 上软件逐通道重触发（4 通道语音 + 4 通道音乐）的谐波栅格增益与互扰。只用仓库内 ymfm，不依赖 libvgm；**第 0 组**：YM3526（OPL1）的 CSM 实测（−12.1 dBFS，与 OPL2 完全一致）；**第 4 组**：软件重触发的最小间隔（gap=1 采样就差 55 dB，同采样内 off→on 等于没同步） |
| `opl3csm/opl3check.py` | OPL3 软件 CSM 产物的三条硬指标（`out/speech/v5/opl3/`）：① 硬同步的 F0 栅格优势（+7.3…+11.3 dB）；② 纯语音停顿段是数字静音（−240 dBFS）；③ 加 BGM 后语音共振峰只动 +0.2…+1.2 dB、停顿段里音乐 −47.3…−27.7 dBFS。纯标准库（自己解 WAV + Goertzel），无 numpy |

## 其它

| 工具 | 作用 |
|---|---|
| `probe_volume.py` | 扫两颗芯片的音量台阶，输出 dB/单位表 |
| `probe_channels.py` | 逐通道抽成独立 VGM 渲染，比 RMS |
| `batch_convert.sh` | 全 41 首批量转换 |
| `index_patch_corpus.py` | 给 `ins/` 的双帧语料建索引 |
| `msxrom/` | MSX ROM 抓取与分析 |
