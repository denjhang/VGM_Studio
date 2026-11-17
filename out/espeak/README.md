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
bash cli/tools/say3.sh                       # 全部 6 条
bash cli/tools/say3.sh cmn "今天天气很好"      # 单条
```

需要 `refs/espeak-ng/build/{src/espeak-ng.exe,espeak-ng-data/}`（编译见文档 §8）。
