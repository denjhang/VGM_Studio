# `out/espeak/` —— espeak-ng 驱动 CSM 的语音生成物

原理与实测见 [`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md)。
每个 `.vgm` 配同名 `.csv`（每条 CSM 记录的应然寄存器值）与 `.wav`（libvgm 渲染）。

生成：`bash cli/tools/say3.sh`（两种辅音模式各跑一遍）

**辅音有两种激励方式（`--cons`），每个示例都出两套文件**：

| 模式 | 后缀 | 激励源 | 适用芯片 |
|---|---|---|---|
| `noise`（默认） | 无 | ch7 的 LFSR 噪声发生器（`0x0F` + `0x7F`） | 只有 YM2151 有 |
| `fb` | `_fb` | ch4..ch7 四路**算子自反馈混沌**（`0x20` 的 FB 位 + `0x70..0x73` 的 TL） | 任何有 FB 的 CSM 实现（OPL/OPN 也行） |

| 文件 | 内容 | 结果 |
|---|---|---|
| `zh_nihaoshijie.*` / `_fb.*` | 中文「你好世界」（二声 + 四声 + 四声） | 两版都 ALL CHECKS PASS |
| `zh_hecheng.*` / `_fb.*` | 中文「中文语音合成」（含 /tsʰ/ /ɕ/ 等擦音） | 两版都 PASS |
| `en_hello.*` / `_fb.*` | 英文 "hello world" | 两版都 PASS |
| `en_sentence.*` / `_fb.*` | 英文 "synthetic speech from a chip"（17 段） | 两版都 PASS |
| `ja_konnichiwa.*` / `_fb.*` | 日文「こんにちは」 | 两版都 PASS |
| `ja_sentence.*` / `_fb.*` | 日文「これはテストです」 | 两版都 PASS |
| `mixed.*` / `_fb.*` | 中英日**混写**在同一文件（三段各用自己的声库） | 两版都 PASS |

两版的**整段 RMS 逐位对齐**（差值 ≤ 0.1 dB），所以可以直接 A/B 听辅音音色。


## 混写：`--txt`

```bash
bash cli/tools/say3.sh mix out/mix.txt mixed
# 或
./cli/build/phoneme2csm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --lang cmn --txt out/mix.txt -o out/espeak/mixed.vgm
```

文本按**书写系统**切成若干段，每段用对的声库（假名 → `ja`，汉字 → `cmn`，
拉丁 → 主声库），音素串再用 `_|` 拼起来。详细规则与坑见
[`docs/ESPEAK-CSM-PIPELINE.md` §8](../../docs/ESPEAK-CSM-PIPELINE.md)。

## 电平标定（为什么噪声不再盖住共振峰）

| 项 | 值 | 依据 |
|---|---|---|
| 噪声 TL 刻度 | **线性** `(1023 − 8·TL)/1023`，不是 0.7526 dB/单位 | `ym2151.c:1143` + `:1465`，逐点实测 |
| 噪声参考电平 | TL=0 时 −18.3 dBFS（周期 0x18） | `out/tmpbuild/probe_ne.cpp` |
| 擦音相对元音 | 下移 11 dB，保住 espeak 的 ~21 dB 比值 | espeak 元音 −13 dBFS vs 擦音 WAV −27…−33 dBFS |
| 段内包络 | `frame.rms` 相对本音素峰值换算成 TL 偏移 | `synthesize.c:397 set_frame_rms` 的注释 |
| 自反馈响度 | C1 的 TL = `44 − (target − (−39.6)) / 0.7526`，**符号是减**（TL 越大越轻） | `out/tmpbuild/cons_4ch.cpp` 实测 |
| 自反馈音色 | M1 的 TL 固定 34（带宽旋钮，动它会连带改电平） | `cons_op0.cpp` / `cons_fm.cpp` 实测 |

## CSV 的 25 列

前 23 列与 `out/cx5m/` 的 `csm2vgm` 输出完全一致，24/25 列是本路线新增：

| 列 | 含义 |
|---|---|
| `record` … `end_flag` | 同 `csm2vgm`（record / phoneme / char / block / attr / frame / tl0..3 / kc0..3 / index / f0 / f1..f4 / start / period / end） |
| `noise` | **第 24 列**：`0` = 本段无噪声；`n>0` = ch7 噪声发生器的周期档是 `n−1` |
| `fb_tl` | **第 25 列**：`0` = 本段不用自反馈；`n>0` = 自反馈模式下 C1 的 TL（`n−1`） |

`csm2vgm` 的 CSV 只有 23 列，`wavcheck` 会按**逗号个数**判断尾列是否存在
（否则 `end_flag` 会被当成 `noise`，ROM 的 /a/ 会被误判成噪声段），
所以两条路线共用一个检查器。

## 未入库的中间文件

`_tmp_in.txt` / `_tmp_out.txt` / `_run_espeak.bat` 是 `phoneme2csm` 调外部
`espeak-ng.exe` 时用的临时文件（见 `.gitignore` 的 `out/espeak/_*`）。
`*_frames.csv`（`cmn`/`en`/`ja` 三张完整音素帧表）由 `espk_dump csv` 生成，
体积不大但属于可再生产物，按需生成。

## 复现

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
bash cli/tools/say3.sh                        # 两种模式 × 7 条（含混写）
bash cli/tools/say3.sh fb                     # 只跑无噪声版（4 路自反馈）
bash cli/tools/say3.sh noise                  # 只跑 ch7 噪声版
bash cli/tools/say3.sh cmn "今天天气很好"       # 单条
bash cli/tools/say3.sh mix out/mix.txt mixed  # 文本文件（可混写）
bash cli/tools/say3.sh intro fb               # out/intro/ 的三语自我介绍
```

需要 `refs/espeak-ng/build/{src/espeak-ng.exe,espeak-ng-data/}`（编译见文档 §8）。
