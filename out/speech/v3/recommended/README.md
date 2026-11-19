# `out/speech/v3/recommended/` —— 听感定稿的成品 VGM

2026-11-19 用户听完全部演示后的结论：

> **"ch8 依旧是质量最好，其他功能还算有效。"**

所以这里放两套同名成品，**`ch8/` 是推荐的那一套**，`recommended/` 根目录是
4 通道版，留着做 A/B。

## ch8/（★ 推荐）

| 文件 | 语言 | 时长 |
|---|---|---|
| `zh_nihaoshijie_你好世界.vgm` | 中文 | 1.59 s |
| `zh_zhongwen_中文语音合成.vgm` | 中文 | 2.42 s |
| `zh_tiananmen_天安门.vgm` | 中文 | 1.26 s |
| `zh_intro_这个项目让_CSM_真正说出话来。我们.vgm` | 中文 | 11.83 s |
| `en_hello_hello_world.vgm` | 英文 | 0.87 s |
| `en_sentence_synthetic_speech_from_a_chip.vgm` | 英文 | 2.51 s |
| `ja_konnichiwa_こんにちは.vgm` | 日文 | 0.99 s |

参数：`--channels 8`，中文再加 `--syllable-gap 90`；其余全默认
（120 wpm、`--cons noise` → 8 通道自动转为 CSM 载波辅音、ALG=7、文件名带文本）。

## 根目录（4 通道，对照用）

同样 7 条、同样文件名、同样文本与时长。参数唯一差别是 `--channels 4`，
因此辅音走 ch7 噪声。

## 为什么 8 通道更好

| | 4 通道 | 8 通道 |
|---|---|---|
| 搬的峰 | F1..F4 | F1..F6（F7=7200 与 7800/9000 都在 KC 天花板 4190 Hz 之上） |
| 辅音激励 | ch7 LFSR 噪声（真宽带 /s/） | 复用 CSM 载波（ROM 的做法，谐波版 /s/） |
| 主观 | 略闷 | **更亮、细节更足**（F5/F6 带来空气感与齿音） |

F5/F6 的 `fheight` 只有 20~45（F2 是 90+），TL 落在 50~70，贡献的是明亮度
而不是响度 —— 所以在总电平几乎不变的前提下听感明显更"清楚、不闷"。

代价是同一次生成里**不能用噪声**：YM2151 的噪声在 `chan7_calc()` 里直接加进
ch7 的 C2 输出（`refs/libvgm/emu/cores/ym2151.c:1416/1459-1466`），
ch7 不可能同时当第 8 路载波和噪声源。8 通道时程序自动切到 `--cons csm`
并打印一行 note。

## 校验

14 条（7 + 7）全部 `RESULT: ALL CHECKS PASS`：F0 周期相关性、每路共振峰被激发、
段间差异、电平与余量、VGM/CSV/WAV 三重时间轴一致。

## 重生成

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
ninja -C cli/build txt2vgm
D=out/speech/v3/recommended

# 4 通道版
./cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --voice cmn --syllable-gap 90 --text "你好世界" -o $D/zh_nihaoshijie.vgm --check

# 8 通道版（推荐）
./cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --voice cmn --syllable-gap 90 --channels 8 --text "你好世界" \
    -o $D/ch8/zh_nihaoshijie.vgm --check
```

`--wav` 会同时产出同名 `.wav` 便于直接听（不入库，`.gitignore` 只保留 `.vgm`）。
