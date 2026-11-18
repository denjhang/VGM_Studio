# `out/espeak/` —— espeak-ng 的数据表与临时文件

> **语音 VGM 已经不在这个目录了。** 全部产物（含 `noise` / `csm` 两种模式）都在
> [`out/speech/`](../speech/README.md)。本目录只放 espeak-ng 侧的**数据**与**中间件**。

| 文件 | 内容 |
|---|---|
| `cmn_frames.csv` / `en_frames.csv` / `ja_frames.csv` | `espk_dump csv` 导出的完整音素帧表（每音素的关键帧：F1…F7 频率、fheight、rms、帧长）。用来核对 `phoneme2csm` 读到的数据对不对 |
| `_mix.txt` | 中英日混写的测试输入（`say3.sh` 每次重写） |
| `_tmp_in.txt` / `_tmp_out.txt` / `_run_espeak.bat` | `phoneme2csm` 调外部 `espeak-ng.exe` 时的临时文件（`.gitignore` 的 `out/espeak/_*` 排除） |

## 重新导出帧表

```bash
./cli/build/espk_dump.exe refs/espeak-ng/build/espeak-ng-data csv cmn out/espeak/cmn_frames.csv
./cli/build/espk_dump.exe refs/espeak-ng/build/espeak-ng-data csv en  out/espeak/en_frames.csv
./cli/build/espk_dump.exe refs/espeak-ng/build/espeak-ng-data csv ja  out/espeak/ja_frames.csv
# 看单个音素的共振峰帧
./cli/build/espk_dump.exe refs/espeak-ng/build/espeak-ng-data frames cmn a
```

派生产物、CSV 列含义、电平标定公式、两种辅音模式的原理与实测，
全部移到 [`out/speech/README.md`](../speech/README.md) 与
[`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md)。
