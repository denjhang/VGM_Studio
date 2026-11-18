# `out/espeak/` —— espeak-ng 驱动 CSM 的语音生成物

原理与实测见 [`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md)。
每个 `.vgm` 配同名 `.csv`（每条 CSM 记录的应然寄存器值）与 `.wav`（libvgm 渲染）。

生成：`bash cli/tools/say3.sh`（两种辅音模式各跑一遍）

**辅音有两种激励方式（`--cons`），每个示例都出两套文件**：

| 模式 | 后缀 | 激励源 | 适用芯片 |
|---|---|---|---|
| `noise`（默认，中文效果好） | 无 | ch7 的 LFSR 噪声发生器（`0x0F` + `0x7F`） | 只有 YM2151 有 |
| `csm` | `_csm` | **复用 ch0..ch3 的同一组 CSM 载波**（CX5M ROM 的做法：`0x28..0x2B` + `0x60..0x63`，按 WAV 谱倾斜分配电平，段尾滑向元音） | 任何 CSM（OPL/OPN 也行） |

> 旧的后缀 `_fb`（四路算子自反馈混沌）**已被听感否掉并全部删除**：
> 它多出了 ROM 里不存在的激励源，听感是"叽叽叫"。原因见
> [`docs/CX5M-CONSONANT-RECIPE.md`](../../docs/CX5M-CONSONANT-RECIPE.md)。

| 文件 | 内容 | 结果 |
|---|---|---|
| `zh_nihaoshijie.*` / `_csm.*` | 中文「你好世界」（二声 + 四声 + 四声） | 两版都 ALL CHECKS PASS |
| `zh_hecheng.*` / `_csm.*` | 中文「中文语音合成」（含 /tsʰ/ /ɕ/ 等擦音） | 两版都 PASS |
| `en_hello.*` / `_csm.*` | 英文 "hello world" | 两版都 PASS |
| `en_sentence.*` / `_csm.*` | 英文 "synthetic speech from a chip"（17 段） | 两版都 PASS |
| `ja_konnichiwa.*` / `_csm.*` | 日文「こんにちは」 | 两版都 PASS |
| `ja_sentence.*` / `_csm.*` | 日文「これはテストです」 | 两版都 PASS |
| `mixed.*` / `_csm.*` | 中英日**混写**在同一文件（三段各用自己的声库） | 两版都 PASS |

两版整段 RMS 对齐（33 个辅音段的中位差 **−0.46 dB**），可以直接 A/B 听辅音音色。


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
| CSM 辅音响度 | `RMS = −7.4 + 10·log10(Σ 10^(−0.7526·TL_k/10))`（四路功率和，`−7.4` 由 178 个元音段拟合） | `out/espeak/*.wav` 反解 |
| CSM 辅音音色 | 四路 KC = WAV 谱 e10…e90 的对数四等分；TL 偏置 = 四段 1/3 倍频程能量比 | `espk::WaveBand::center/band` |

## CSV 的 25 列

前 23 列与 `out/cx5m/` 的 `csm2vgm` 输出完全一致，24/25 列是本路线新增：

| 列 | 含义 |
|---|---|
| `record` … `end_flag` | 同 `csm2vgm`（record / phoneme / char / block / attr / frame / tl0..3 / kc0..3 / index / f0 / f1..f4 / start / period / end） |
| `noise` | **第 24 列**：`0` = 本段无噪声；`n>0` = ch7 噪声发生器的周期档是 `n−1` |
| `aux` | **第 25 列**：`0` = 本段无附加激励；`n>0` = 本段辅音**复用 ch0..ch3 的 CSM 载波**（`--cons csm`），值为段内四路 TL 均值+1 |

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
bash cli/tools/say3.sh csm                    # 只跑无噪声版（4 路 CSM 载波）
bash cli/tools/say3.sh noise                  # 只跑 ch7 噪声版
bash cli/tools/say3.sh cmn "今天天气很好"       # 单条
bash cli/tools/say3.sh mix out/mix.txt mixed  # 文本文件（可混写）
bash cli/tools/say3.sh intro csm              # out/intro/ 的三语自我介绍
```

需要 `refs/espeak-ng/build/{src/espeak-ng.exe,espeak-ng-data/}`（编译见文档 §8）。
