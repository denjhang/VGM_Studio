# `cli/tools/` —— 一次性工具与探针

这些不是主线程序，是**量测/转换的辅助工具**。产物落到 `out/`。

## `wav2vgm` —— WAV 直接转 OPL3 VGM

```bash
bash cli/tools/build_wav2vgm.sh          # 需要 refs/wavemml，出 3 个 exe

cli/tools/wav2vgm.exe   in.wav out.vgm [prec] [-j n] [-v vol%] [--norm peak|p99|p95|p90] [--smooth k] [--hyst r]
cli/tools/wav2vgm8.exe  in.wav out.vgm ...    # 8 组 → 4 通道（推荐）
cli/tools/wav2vgm18.exe in.wav out.vgm ...    # 18 组 → 9 通道（实测回退）
```

**2 个 OPL3 通道（4 个算子）就能还原语音**，这是 wavemml 的 M88 线：
`wavesyn88` 每帧提取 4 条正弦（每 group 一条），它们被吸附到同一基频的
整数倍上，所以 4 条正弦本身就是一个谐波列。落到 OPL3 就是 2 个通道
additive 模式，谐波号进 MULT、音量进 TL。

**通道数怎么选：不要用 4 通道。** 实测（形态度 / 爆音 rise）：

| 素材 | 2 ch | 4 ch | 9 ch | 推荐 |
|---|---|---|---|---|
| HAL 9000 语音 | 0.613 / 34 | 0.658 / 90 | **0.666 / 159** | 2 或 9 |
| JFK 演讲 | 0.612 / 38 | 0.667 / 148 | **0.687 / 285** | 9 |
| Wilhelm 尖叫 | 0.418 / 17 | **0.453 / 48** | 0.441 / 75 | 2 |
| Ghouls 58s 复音 | 0.635 / 273 | 0.670 / 1632 | 0.627 / 2821 | 2 或 9 |
| Grand Piano 独奏 | **0.418 / 0** | 0.398 / 5 | 0.389 / 4 | **2** |

（形态度：逐帧把两边幅度谱归一后取 `Σ min(A,B)`，1.0 为完全一致。
爆音用 `python cli/tools/pops2.py` 数。）

- **独奏/打击类用 2 通道**：钢琴形态度最高且爆音 0 次。
- **复音/语音可用 9 通道**：形态度更高，单个爆音被 18 个算子摊薄到听不出。
- **4 通道两头不讨好**：形态度既不最好，爆音又是 2 通道的 5–6 倍
  （钢琴 `11_4ch` 仍有"气泡声"，试听确认）。

防咔声（默认开）：TL 用 smoothstep 斜坡、MULT 与 fnum 在帧内错开。
帧边界 HF 能量比值从 1.64 降到 0.86（源素材 0.98）。

防水流声（默认开）：`--fold 1` 每个谐波只驱动一个算子（wavesyn88 会让同谐波
的两个 group 拿到逐位相同的幅度，一起驱动就是电平翻倍再塌回来的 6 dB 台阶）；
`--tldead 6` 目标 TL 与当前相差 ≤6 单位就保持不动（消除 60 Hz 幅度纹波）。
钢琴 9ch 的 60 Hz 调制 37.3 → 12.4 dB。详见 `docs/WAV-TO-OPL.md` 第 6.1b 节。

防"吹泡泡"（默认开）：`--pmax 8` 限制算子**从静音回来**的上升速率（8 TL
单位/帧 = 6 dB/帧），下降不限。4 通道钢琴上一堆 group 只活 1–2 帧，
16–33 ms 内 40 dB 上下一次就是一记爆音；钢琴 4ch 的帧间 ≥19 dB 跳变
16 → 5 次，形态度 0.399 → 0.398。详见第 6.1c 节。

9 通道回退的原因：谐波号只有 15 个值，18 组必然撞号，实测 100% 的帧有
重复谐波，1476 个算子槽白放，还把基频搜索拉偏。

三个可执行文件共用一份 `wav2vgm.c`，`.dat` 的组数在运行时按自描述字段
自动识别（4 组 = 原版 16 int，N 组 = `2N+6` int）。

产物与详细说明：`out/chanprobe/wavemml/`（原版）与 `.../opt/`（2/4/9ch 对比）。
详细分析与"哪些优化试过没用"：`docs/WAV-TO-OPL.md`。

依赖 `refs/wavemml`（`git clone https://github.com/denjhang/wavemml.git refs/wavemml`），
只用到它 `work/emu_c/wavesyn88.c` 一个文件。

## 配套脚本

| 文件 | 作用 |
|---|---|
| `patch_wavesyn_hires.py` | 放开 `prec_div`，允许 prec > 60（窗口 = rate/prec） |
| `patch_wavesyn_groups.py` | `NGROUP` 4→N，单元改成自描述的 `2N+6` 个 int32 |
| `patch_wavesyn_window.py` | 窗口 = W 个 hop（实测变差，留作实验） |
| `bench_coverage.c` | 形态度 / 电平差 / 咔声尖峰三项一次量完，无第三方依赖 |
| `frame_probe.c` | 帧边界 HF 能量 / 帧内子步 = 有没有在 1/60 s 处留不连续 |
| `click_probe.c` | 孤立电平跳变 + 孤立斜率突变（区分咔声与本来就亮的高频） |
| `wobble_probe.c` | 60 Hz 幅度调制深度 = "水流声"的量（包络 FFT） |
| `shimmer_probe.c` | 离开谐波网格的幅度占比 |
| `pops2.py` | 从 VGM 直接数"静音→可闻 / 可闻→静音"的 ≥19 dB 跳变 |

## 其它

| 工具 | 作用 |
|---|---|
| `probe_volume.py` | 扫两颗芯片的音量台阶，输出 dB/单位表 |
| `probe_channels.py` | 逐通道抽成独立 VGM 渲染，比 RMS |
| `batch_convert.sh` | 全 41 首批量转换 |
| `index_patch_corpus.py` | 给 `ins/` 的双帧语料建索引 |
| `msxrom/` | MSX ROM 抓取与分析 |
