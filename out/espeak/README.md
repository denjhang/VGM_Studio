# `out/espeak/` —— espeak-ng 驱动 CSM 的语音生成物

原理与实测见 [`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md)。
每个 `.vgm` 配同名 `.csv`（每条 CSM 记录的应然寄存器值）与 `.wav`（libvgm 渲染）。

生成：`bash cli/tools/say3.sh`

| 文件 | 内容 | 结果 |
|---|---|---|
| `zh_nihaoshijie.*` | 中文「你好世界」（二声 + 四声 + 四声） | ALL CHECKS PASS |
| `zh_hecheng.*` | 中文「中文语音合成」（含 /tsʰ/ /ɕ/ 等擦音） | ALL CHECKS PASS |
| `en_hello.*` | 英文 "hello world" | ALL CHECKS PASS |
| `en_sentence.*` | 英文 "synthetic speech from a chip"（17 段） | ALL CHECKS PASS |
| `ja_konnichiwa.*` | 日文「こんにちは」 | ALL CHECKS PASS |
| `ja_sentence.*` | 日文「これはテストです」 | ALL CHECKS PASS |
| `mixed.*` | 中英日**混写**在同一文件（三段各用自己的声库） | ALL CHECKS PASS |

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

## CSV 的 24 列

前 23 列与 `out/cx5m/` 的 `csm2vgm` 输出完全一致，第 24 列是本路线新增：

| 列 | 含义 |
|---|---|
| `record` … `end_flag` | 同 `csm2vgm`（record / phoneme / char / block / attr / frame / tl0..3 / kc0..3 / index / f0 / f1..f4 / start / period / end） |
| `noise` | **24 列**：`0` = 本段无噪声；`n>0` = ch7 噪声发生器的周期档是 `n−1` |

`csm2vgm` 的 CSV 没有这第 24 列，`wavcheck` 读到 23 列时把 `noise` 当 0（纯 CSM），
所以两条路线共用一个检查器。

## 未入库的中间文件

`_tmp_in.txt` / `_tmp_out.txt` / `_run_espeak.bat` 是 `phoneme2csm` 调外部
`espeak-ng.exe` 时用的临时文件（见 `.gitignore` 的 `out/espeak/_*`）。
`*_frames.csv`（`cmn`/`en`/`ja` 三张完整音素帧表）由 `espk_dump csv` 生成，
体积不大但属于可再生产物，按需生成。

## 复现

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
bash cli/tools/say3.sh                       # 全部 7 条（含混写）
bash cli/tools/say3.sh cmn "今天天气很好"      # 单条
bash cli/tools/say3.sh mix out/mix.txt mixed # 文本文件（可混写）
```

需要 `refs/espeak-ng/build/{src/espeak-ng.exe,espeak-ng-data/}`（编译见文档 §8）。
