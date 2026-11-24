# RELEASE —— CSM 语音三芯片发布包（v4）

> 2026-11-24。一条命令打出一个**离线可听**的包：`bash cli/tools/make_release.sh`
> → `out/release/CSM-speech-v4/`（15 MB）。

## 1. 为什么需要这个包

**很多播放器不支持 OPL 的 CSM。** 这不是"兼容性差一点"，是整段静音：

| 核 | OPL CSM | 依据 |
|---|---|---|
| **ymfm**（BSD-3） | ✅ | `ymfm_fm.ipp:1549-1556` Timer A 溢出 → `keyonoff(0xf, KEYON_CSM)`；`ymfm_opl.h:132` `CSM_TRIGGER_MASK = ALL_CHANNELS` |
| Nuked-OPL2-Lite（GPL-2.0） | ✅ | `opl2.c:800-810` `csm_kon` + `opl2.c:1099-1100` `0x08` bit7 |
| YM3812-LLE（GPL-2.0，Furnace 用） | ✅ | `fmopl2.c:438-439` `csm_kon = reg_csm && t1_load` |
| Nuked OPL3（LGPL-2.1） | ✅（OPL2 兼容模式） | `refs/furnace/extern/opl/opl3.c` |
| **libvgm / fmopl**（BSD-2） | ❌ | `fmopl.c:1449` 只给 `T[0]` 赋值，全文无递减；`timer_handler` 调用全被注释（`//if (...)`） |

`refs/libvgm/build/bin/vgm2wav.exe` 是 libvgm 系，所以**OPL 的 VGM 用它回放
恒为 −180 dBFS**（精确零）。基于 libvgm 的播放器（很多）都是一个症状。
YM2151 / YM2203 不受影响。

因此包里同时放 `.vgm`（原谱）和 `.wav`（已渲染），并附带本仓库的渲染器
`bin/vgm2wav_ymfm.exe`。**OPL 那条只能听 WAV，或自己用这个 exe 渲。**

## 2. 包内容

```
out/release/CSM-speech-v4/
├── README.md            包内说明（怎么听、每个文件是什么、跨芯片差异）
├── LICENSE-NOTES.md     许可边界
├── bin/
│   ├── vgm2wav_ymfm.exe   任意 VGM → WAV（三芯片），纯 BSD，无外部依赖
│   ├── txt2vgm.exe        文本 → VGM（GPL-3.0，需 espeak-ng-data）
│   ├── csm2203.exe        元音 → VGM（GPL-3.0）
│   └── *.dll              运行时（libstdc++ / libgcc / libwinpthread / libz / libiconv）
├── speech/
│   ├── opm/   6 × (.vgm + .csv + .wav)   YM2151
│   ├── opn/   6 × (.vgm + .csv + .wav)   YM2203（只占 ch3）
│   └── opl/   6 × (.vgm + .csv + .wav)   YM3812（播放器支持最差）
└── scripts/    say5.sh / csm-opn-check.sh（两份回归，指向仓库路径）
```

三组同名同句，可直接 A/B：`zh_nihaoshijie_你好世界`、`zh_hecheng_中文语音合成`、
`en_hello_hello_world`、`en_sentence_synthetic_speech_from_a_chip`、
`ja_konnichiwa_こんにちは`、`ja_sentence_これはテストです`。

## 3. 脚本做了什么

`cli/tools/make_release.sh`：

1. 校验 `txt2vgm.exe` / `vgm2wav_ymfm.exe` / `csm2203.exe` 与 `out/speech/v4/` 存在；
2. 清空并重建 `out/release/CSM-speech-v4/`；
3. 拷三个 exe，再用 `ldd` 只拷**真正用到**的 mingw64 DLL（不整包复制）；
4. 三芯片 × 6 句：拷 `.vgm` / `.csv`，用 `vgm2wav_ymfm` 渲 `.wav`；
5. **逐条量 WAV 峰值，任何一条 ≤ −60 dBFS 就报错退出**；
6. 写包内 `README.md` / `LICENSE-NOTES.md`。

那一步静音自检是必须的 —— 它存在的唯一理由就是"OPL 在 libvgm 里是静音的"，
不能假定渲染对了。实测 18 条峰值：opm −9.6…−13.2、opn −14.6…−15.7、opl −17.5…−19.6 dBFS。

`--no-wav` 只拷 VGM/CSV，用于快速迭代（不打 WAV 也就不跑静音自检）。

## 4. 渲染器细节（写新播放器的人会踩）

`cli/src/cli/vgm2wav_ymfm.cpp` + `cli/src/cli/YmfmRender.cpp`：

* **认芯片靠 VGM 头部时钟字段**：0x30 = YM2151、0x44 = YM2203、0x50 = YM3812。
  VGM 用"时钟为 0 = 没有这颗芯片"，三者互斥，所以不需要读命令字。
* **两个单位陷阱**：`generate(1)` 前进的是芯片原生采样（OPM clock/64、OPL2 clock/72、
  YM2203 @ MAX clock/4），不是 44100；`ymfm_set_timer()` 的单位是主时钟周期。
* **YM2151 有 2 路输出**（`0xC0` 的 PAN 位）。我们的语音补丁全通道 `0xC0 = 0x00`，
  只走 out0 ⇒ 折叠时必须把两路**相加**，取平均会掉 6 dB。
* `utf8::Args()`：Windows 的 `argv` 是 ANSI 代码页，从 bash 传 UTF-8 的中文/日文
  路径会坏掉，必须用 `GetCommandLineW` 重取（这个坑在 `txt2vgm` 里踩过一次）。

## 5. 验证结果

| 项 | 结果 |
|---|---|
| YM2203 的 WAV vs `txt2vgm --wav` | **md5 相同**（同一份 YmfmRender 代码） |
| YM3812 的 WAV vs `txt2vgm --wav` | **md5 相同** |
| YM2151 的 WAV vs libvgm 的 WAV | 不逐字节（两套独立实现），但逐段最强谐波一致、电平 −9.6 vs −9.7 dBFS |
| 发布包 18 条 WAV 峰值 | 全部 > −20 dBFS，无静音 |

## 6. 许可

`vgm2wav_ymfm.exe` 只含 BSD 代码（本仓库 + libvgm BSD-2 + ymfm BSD-3），
可自由分发；`txt2vgm.exe` / `csm2203.exe` 静态链接了 espeak-ng（GPL-3.0）与
Furnace 的 `instrument.cpp`（GPL-2.0+），整体 GPL-3.0，分发时须一并提供源码。
espeak-ng 的语音数据（约 30 MB）没有打进包里。
