# Spindizzy II 的 OPLL 移植候选

Before tuning a track, check the [project log](PROJECT-LOG.md) and the [85 hand-picked FUI files](opll-patch-corpus.json) alongside both Furnace projects.

`31 Grass Maze` v18 是听感参照，`33 Oily Way` v11 提供了另一组手工标签、宏和鼓音色。这两首直接读原有 Furnace 工程。另 39 首各生成一份可撤销的移植候选。没有把自动结果写回原曲、手调工程、旧批次或用户的编辑记录。

## 怎么听

本机 39 首非参照曲的工作版本已载入候选。选择 A、B、初版可对比原版、编辑版和旧移植版。可以单独试听声部，修改音色，或撤销这次应用。独立文件按曲号存放，例如 [01 的候选 VGM](../out/studio/01/candidate.vgm)。每个目录中的 `candidate.json.gz` 包含源文件标识、完整的目标音色覆盖、九路增益和本次评估。生成物已从 Git 排除，可按下方命令重建。

候选优先解决重复搜音色和响度相差较大的问题。**音色接近程度、配器、鼓点辨识和声部间平衡仍需试听判断**。合成出的试听样本和指标比较均在本机完成。这里没有把自动评分当成人工验收，也没有训练模型。

## 自动处理

1. 调用同一套 C++ 转换器取得全部槽位和音符。按每首曲子原来的方式载入 `.fur` 或 `instrument-library.json`，保留标签、预设和宏。
2. 用 ymfm 在相同键位试听源 OPM 音色。取起音、主体、尾段的频带能量分布和相对衰减，结合 FM 参数、常用音区、时长和声部位置查找两首参考曲的候选。分数是排序距离，越小越相似，不代表概率。
3. 移植参考音色时重新绑定本曲槽位。固定音高的鼓组要求短促、重复、音域窄、算子结构和同组声部相符。只在证据较强时采用 FM9 联动。若不确定，保留原有匹配，或移除误套在旋律上的固定音高与鼓宏。短音符和极低音域会避开不合适的静音起音或降八度宏。
4. 用 libvgm 渲染源曲、旧批次和新候选的完整一遍。以 Grass Maze 的整体 RMS 差值为校准依据，按 YM2413 音量步长调整声部。候选比较同时参考 100 ms 窗口的相对能量变化和满幅采样计数。生成前检查主要八路起音位置、总时长和循环位置。
5. 工作台应用候选时会保留已有的同槽位音色修改。候选增益作为整组混音配置应用，可整体撤销。

## 本地验证

验证基于当前仓库 41 首输入和已构建的引擎。旧批次指原项目的音色库自动匹配。两首参考曲排除在统计之外。差值按每首曲子的整曲 RMS 与该曲自身原版 RMS 相减再取绝对值计算，每首权重相同，单位 dB。它只描述能量，不能代表感知响度或还原度。

| 39 首曲目的 RMS 绝对差 | 旧批次 | 新候选 |
| --- | ---: | ---: |
| 均值 | 3.162 | 0.290 |
| 中位数 | 3.005 | 0.263 |
| 最大值 | 8.577 | 1.163 |

- 38 首的差值缩小，`39 Spindizzy!` 从 0.177 增至 0.358 dB。新候选中差值最大的是 `37 Obelisk Run`，从 4.790 降至 1.163 dB。这两首建议优先对比试听。
- 39 首都通过工作台候选重放校验，独立 VGM 逐字节一致。整曲渲染均与原曲采样数相同，未检出满幅采样，峰值最高为满幅的 0.99338。
- 773 个曲内槽位中，382 个采用 31 的模板、291 个采用 33 的模板。这 673 个槽位覆盖 91,679 / 104,795 个源音符块。余下 97 个槽位未达到替换条件，3 个只移除不合适的固定音高与鼓宏。5 首增加了 FM9 鼓层。
- 音符块包含连奏时的音高变化，数量不等于实际触键次数。槽位按曲目和声部统计，同一 FM 音色可能对应多个槽位。

## 复现

在仓库根目录用 PowerShell 执行。前提是已按仓库说明准备好 libvgm、CMake、Ninja 和 CLI 依赖，Python 已安装 NumPy。运行网页本身不依赖这里的离线分析脚本。

```powershell
$env:Path = "D:\msys64\mingw64\bin;" + $env:Path
cmake --build cli/build --target studio vgm2json macro_test -j 4
cli/build/macro_test.exe
C:\Python315\python.exe cli/tests/studio_test.py
C:\Python315\python.exe web/tune.py
C:\Python315\python.exe web/tune.py --verify
```

- Existing candidates are skipped by default. `python web/tune.py 01 32 --force` rebuilds only the selected candidates, skipping both reference tracks. Local histories in `edits.sqlite3` or legacy `edits.json.gz` are preserved.
- `--verify` 使用初始工作副本重新应用每份候选，比较工作台输出、独立 VGM 和保存的 SHA-256 校验值，并确认采样总长与满幅计数。缓存按素材内容保存在 `.work/studio/tuning/`，相同音色与音频无需重复渲染。
- 桥接测试重新导入两首手调曲，对照原有 VGM 的每个字节。另测替换音符、删除联动、移调、两倍速、循环起点、全静音、乐器往返及单键试听。
- 当前移植目标固定为 YM2413。OPLL 0 号自定义音色是整颗芯片共享的资源。工作台仍沿用原项目的试听 VGM 写出路径。
