# out/speech/v5 —— OPL3（YMF262）软件 CSM 语音

> 2026-11-24。这一版只做一件事：**把 OPL3 的"软件 CSM"做成能直接听的成品**。
>
> 背景：OPL3 没有硬件 CSM（`0x08` bit7 是死位，实测 YM3812 −12.1 dBFS vs YMF262
> −240 dBFS）。OPL1/OPL2 的硬件 CSM 又只能**整片 9 通道**触发，做不到"语音 + BGM
> 共存"。于是改用软件：**每 1/F0 秒 key-off → key-on 一次**，靠 `start_attack()`
> 里的 `m_phase = 0` 得到同样的硬同步，而触发范围精确到通道。

## 目录

```
out/speech/v5/opl3/            纯语音（语音占 ch0..3）
out/speech/v5/opl3/music/      语音 + BGM（音乐在 bank-1 的 ch9）
```

两种模式各 6 句：中文 2、英文 2、日文 2。每句一套 `.vgm` / `.csv` / `.wav` / `.log`。

生成与验收：

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
bash cli/tools/say6.sh                        # 12 条，逐条 --check
C:/Python315/python.exe cli/tools/opl3csm/opl3check.py   # 另外三条硬指标
```

## 六句

| 名字 | 语言 | 文本 | 参数 |
|---|---|---|---|
| zh_nihaoshijie | cmn | 你好世界 | `--syllable-gap 90` |
| zh_hecheng | cmn | 中文语音合成 | `--syllable-gap 90` |
| en_hello | en | hello world | — |
| en_sentence | en | synthetic speech from a chip | — |
| ja_konnichiwa | ja | こんにちは | — |
| ja_sentence | ja | これはテストです | — |

## 为什么 OPL3 值得单独做一版

| | OPM (YM2151) | OPN (YM2203) | OPL2 (YM3812) | **OPL3 (YMF262)** |
|---|---|---|---|---|
| CSM 机制 | 硬件 Timer A | 硬件 Timer A | 硬件 Timer A | **软件逐通道重触发** |
| 触发范围 | 全部 8 通道 | 只 ch3 | 全部 9 通道 | **任意选择** |
| 共振峰路数 | 4 / 8 | 4 | 9 | 4（可扩到 9） |
| 能否语音 + BGM | 不能 | 能（ch3 让出） | **不能** | **能（14 个通道空着）** |
| 回放要求 | libvgm 即可 | ymfm | ymfm（libvgm 的 fmopl 不给定时器计时） | ymfm |

所以 OPL3 这条路线在 OPL 系里是**唯一**能做到"语音 + 音乐共存"的形态。

## "共存"是怎么量的（`opl3check.py`）

量测窗口**互不重叠**：语音只在发声段内测，音乐只在停顿段内测。

| 指标 | 六份的范围 | 判据 |
|---|---|---|
| 硬同步：F0 谐波栅格 / 原共振峰 | +7.3 … +11.3 dB | > +6 dB |
| 纯语音的停顿段电平 | −240.0 dBFS | < −70 dB（数字静音） |
| 加 BGM 后语音共振峰偏移 | +0.2 … +1.2 dB | < 3 dB |
| 加 BGM 后停顿段里的音乐 | −47.3 … −27.7 dBFS | 每个 > −55 |

写成本约 2000~2400 寄存器写/秒（4 路 × F0 × 2 + 每周期 4 条频率/TL/输出门），
VGM 体积 6~19 KB。

## 这条路径的三个坑（都写进代码注释了，详见 `docs/CHIP-OPL-CSM.md` §9）

1. **`0x105`（NEW 模式）必须最先写。** `ymf262::write_address_hi()` 在兼容模式下
   把 `0x100` 位屏蔽掉，所以 NEW 模式没打开之前，bank 1 的写全落到 bank 0 的
   同名寄存器上 —— 症状是"BGM 轨静默，语音听起来还正常"，极难从波形看出来。
2. **重触发必须跨过一个生成采样。** ymfm 的 `keyonoff()` 只置 `m_keyon_live`，
   真正的相位清零在下一个原生采样的 `prepare()` 里。同一采样内 off→on 是净 ON
   ⇒ 完全没有同步（实测栅格比原频 **低** 23.8 dB）。gap=1 采样就够（+31.7 dB）。
3. **静音不能靠 TL。** OPL 的 `0x3F` 仍有 −47 dBFS，而 CSM 要 `RR=0`
   （key-off 后包络永不衰减），两者叠加让停顿段停在 −43.5 dBFS。
   真正的数字静音是清 `0xC0` 的 bit4（通道不进混音），实测 −240.0 dBFS。

## 听什么

* **纯语音那 6 份**：确认咬字、F0 走向与 v4 的 OPM/OPN 同类产品一致。
  OPL3 的 4 路载波与 YM3812 那 9 路相比少了高频空气感，这是通道预算的取舍。
* **music/ 那 6 份**：背景的五声音阶（220/262/294/330/392 Hz，0.28 s 一个音）
  应当**一直存在**，包括说话停顿的时候；语音的四条共振峰不应因此变糊。
