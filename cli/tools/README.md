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

| 素材 | 2 ch | 4 ch | 9 ch |
|---|---|---|---|
| HAL 9000 | 0.626 | **0.665** | 0.657 |
| JFK | 0.625 | **0.673** | 0.679 |
| Wilhelm | 0.428 | **0.453** | 0.450 |
| Ghouls 58s | 0.646 | **0.677** | 0.623 |
| Piano | **0.415** | 0.334 | 0.312 |

（形态度：逐帧把两边幅度谱归一后取 `Σ min(A,B)`，1.0 为完全一致。）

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

## 其它

| 工具 | 作用 |
|---|---|
| `probe_volume.py` | 扫两颗芯片的音量台阶，输出 dB/单位表 |
| `probe_channels.py` | 逐通道抽成独立 VGM 渲染，比 RMS |
| `batch_convert.sh` | 全 41 首批量转换 |
| `index_patch_corpus.py` | 给 `ins/` 的双帧语料建索引 |
| `msxrom/` | MSX ROM 抓取与分析 |
