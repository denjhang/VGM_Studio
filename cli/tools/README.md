# `cli/tools/` —— 一次性工具与探针

这些不是主线程序，是**量测/转换的辅助工具**。产物落到 `out/`。

## `wav2vgm` —— WAV 直接转 OPL3 VGM（2 个通道）

```bash
bash cli/tools/build_wav2vgm.sh          # 需要 refs/wavemml
cli/tools/wav2vgm.exe in.wav out.vgm [prec 15|20|30|60] [-j n] [-v vol%] [--keep]
```

**2 个 OPL3 通道（4 个算子）就能还原语音**，这是 wavemml 的 M88 线：
`wavesyn88` 每帧提取 4 条正弦（每 group 一条），它们被吸附到同一基频的
整数倍上，所以 4 条正弦本身就是一个谐波列。落到 OPL3 就是 2 个通道
additive 模式，谐波号进 MULT、音量进 TL。

实测谱幅度覆盖率（mean）：语音 46.0%（WAV2VGM 18 通道是 47.1%）、
钢琴 79.4%（对 74.7%）、复音游戏音乐 52.9%（对 59.6%）。

产物与详细说明：`out/chanprobe/wavemml/`。

依赖 `refs/wavemml`（`git clone https://github.com/denjhang/wavemml.git refs/wavemml`），
只用到它 `work/emu_c/wavesyn88.c` 一个文件。

## 其它

| 工具 | 作用 |
|---|---|
| `probe_volume.py` | 扫两颗芯片的音量台阶，输出 dB/单位表 |
| `probe_channels.py` | 逐通道抽成独立 VGM 渲染，比 RMS |
| `batch_convert.sh` | 全 41 首批量转换 |
| `index_patch_corpus.py` | 给 `ins/` 的双帧语料建索引 |
| `msxrom/` | MSX ROM 抓取与分析 |
