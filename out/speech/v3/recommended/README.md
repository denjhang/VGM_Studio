# `out/speech/v3/recommended/` —— 当前推荐参数的成品 VGM

用当前默认值 + 中文推荐参数直接生成的 7 条成品，每句的名字里就带朗读文本：

| 文件 | 语言 | 参数 |
|---|---|---|
| `zh_nihaoshijie_你好世界.vgm` | 中文 | `--voice cmn --syllable-gap 90` |
| `zh_zhongwen_中文语音合成.vgm` | 中文 | 同上 |
| `zh_tiananmen_天安门.vgm` | 中文 | 同上 |
| `zh_intro_这个项目让_CSM_真正说出话来。我们.vgm` | 中文 | 同上（29 音节长句，11.83 s） |
| `en_hello_hello_world.vgm` | 英文 | `--voice en`（syllable-gap 只对声调语言生效） |
| `en_sentence_synthetic_speech_from_a_chip.vgm` | 英文 | 同上 |
| `ja_konnichiwa_こんにちは.vgm` | 日文 | `--voice ja` |

**除这些参数外全部是默认值**：120 wpm、噪声 −17 dB（比元音低 17 dB）、
`--cons noise`、4 通道 F1..F4、ALG=7 四算子并联、文件名带朗读文本。

7 条全部 `RESULT: ALL CHECKS PASS`（F0 周期相关性、每路共振峰被激发、
段间差异、电平与余量、VGM/CSV/WAV 三重时间轴一致）。

## 重生成

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
ninja -C cli/build txt2vgm
D=out/speech/v3/recommended

./cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --voice cmn --syllable-gap 90 --text "你好世界" -o $D/zh_nihaoshijie.vgm --wav --check
# 其余同理，见上表
```

## 几点说明

- **中文必须给 `--syllable-gap`**：`--wordgap` 只认 espeak 的 `_|`（词边界），
  而 `你好` 的两个字之间根本没有 `_|`，所以字与字的断开只能靠音节参数。
  90 ms 是实测的推荐值（字间静音 85~135 ms，听得出断但不算拖沓）。
- **英文/日文不需要它**：音节划分规则不同（英文是 stress-timed，日文是 mora），
  参数只对声调语言（cmn/yue/vi）生效，给了也会被忽略。
- **8 通道版本**在 `../ch8/`：多拿 F5/F6 两条谐波，更亮；代价是必须关噪声
  （YM2151 的噪声占 ch7 的 C2 输出），辅音改走 CSM 载波。
- 需要 .wav 直接听时去掉 `--wav` 的对应文件即可 —— 生成时一起产出，
  但 `.wav` 与 `.csv` 不入库（`.gitignore` 只保留 `.vgm`）。
