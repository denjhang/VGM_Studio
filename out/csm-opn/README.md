# out/csm-opn —— CSM 在 YM2203 / YM3812 上的实测产物

工具：`cli/build/csm2203.exe`（源码 `cli/src/cli/csm2203.cpp`）。
原理、寄存器细节、实测数据全部在 `docs/CSM-OPN-OPL.md`。

## 文件

| 文件 | 芯片 | 内容 | 回放用什么 |
|---|---|---|---|
| `opn_vowels.vgm` | YM2203 | `a i u e o`，F0 = 110 Hz，每元音 400 ms，4 条正弦 = 4 个共振峰（已吸附到 F0 谐波） | libvgm / ymfm 都行 |
| `opn_vowels.wav` | — | 上面那份用 libvgm 的 `vgm2wav` 渲染 | — |
| `opn_vowels_ymfm.wav` | — | 同一份用 ymfm 的 ym2203 渲染（交叉验证用；1 MHz 原生输出降采样到 44.1 kHz） | — |
| `opn_vowel_music.vgm` | YM2203 | 元音 `a` + ch1 上叠 440 Hz 长音，验证 CSM 只占 ch3 | libvgm / ymfm |
| `opn_vowel_music.wav` | — | libvgm 渲染 | — |
| `opn_a.vgm` | YM2203 | 单个元音 `a`，共振峰已吸附（F1 730→770、F2 1090→1100） | libvgm / ymfm |
| `opn_a_nosnap.vgm` | YM2203 | 同上但 `--no-snap`，共振峰留在 730/1090 —— 用来对比"吸附 / 不吸附"的谱峰锐度（旁瓣 −22 dB vs −49 dB） | libvgm / ymfm |
| `opl_vowels.vgm` | YM3812 | `a i u`，9 条正弦（只用到 4 条），全片 CSM | **只有 ymfm 能出声** |
| `opl_vowels.wav` | — | libvgm 渲染结果：−180 dBFS（静音，见文档 §3.2） | — |
| `opl_vowels_ymfm.wav` | — | ymfm 渲染，正常出声（49.7 kHz 原生，未降采样） | — |

## 两条路径的关键差别

- **YM2203**：CSM 只占 ch3，ch1/ch2 还能放音乐 —— 唯一能"语音 + BGM 共存"的方案。4 条正弦。
- **YM3812**：CSM 触发全片 9 通道，换来 9 条正弦，但整颗芯片只能服务语音。
  且必须 `0x20` 的 bit4（KSR=1）才在 ymfm / 真机上出声；libvgm 的 fmopl 根本不驱动 OPL 定时器。

## 重新生成

```bash
ninja -C cli/build csm2203
./cli/build/csm2203.exe --chip opn --say a,i,u,e,o --f0 110 -o out/csm-opn/opn_vowels.vgm
./cli/build/csm2203.exe --chip opn --say a --music        -o out/csm-opn/opn_vowel_music.vgm
./cli/build/csm2203.exe --chip opl --say a,i,u             -o out/csm-opn/opl_vowels.vgm
```

`--chip opn` 的 VGM 用 `refs/libvgm/build/bin/vgm2wav.exe` 直接转 WAV；
`--chip opl` 的 VGM 需要 ymfm 路径（本次用 `.work/csmopn/vgm2ymfm.cpp` 临时渲染，
`out/` 里已存好结果）。