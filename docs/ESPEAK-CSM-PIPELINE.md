# espeak-ng → YM2151 CSM：中文 / 英文 / 日文语音流水线

本篇记录"接一个真正的音素引擎来驱动 CSM"这一步的实际实现与实测结果。
上一份评估见 [`CX5M-CSM-ENGINE-CHOICE.md`](CX5M-CSM-ENGINE-CHOICE.md)（芯片预算、引擎选型、
诚实结论）；本篇是**把它做出来**的记录。

一句话：**现在可以直接说中文、英文、日文句子了，六个示例全部通过 `wavcheck` 的程序化判据。**
中英文调准确、元音可辨、擦音能听出区别；但仍受芯片限制（共振峰只有半音网格、鼻音无零点、
爆破音靠噪声近似），所以是"1980 年代 CSM 设备在说话"，不是现代 TTS。

---

## 1. 流水线

```
文本（UTF-8）
   │
   ├─[外部进程] espeak-ng -q -x ──→ 音素串（如 "ni35X'Au214_|"）
   │      GB2312/UTF-8 → 音素 + 声调数字 + 重音标记
   │
   ├─[本仓库 C++] espk 命名空间读 espeak-ng-data ──→ 每个音素的共振峰帧
   │      phontab / phonindex / phondata（二进制，不是 phsource 脚本）
   │
   ▼
phoneme2csm（cli/src/cli/phoneme2csm.cpp）
   │  每条 CSM 记录 = 一个 F0 周期：
   │    ch0..ch3 的 KC  = F1..F4 最近的合法 KC（半音网格）
   │    ch0..ch3 的 TL  = fheight(0..255) → dB → TL（0.7526 dB/单位）
   │    Timer A index   = 1024 − 3579545/(64·F0)
   │    ch7 噪声 + 0x0F = 擦音/塞音（周期档按音素选）
   ▼
  VGM ──→ vgm2wav ──→ wavcheck（全部 PASS）
```

| 程序 | 位置 | 作用 |
|---|---|---|
| `espk_dump` | `cli/src/cli/espk_dump.cpp` | 把 espeak-ng 的**已编译**语音数据读成音素表 + 帧序列（CSV / 文本） |
| `phoneme2csm` | `cli/src/cli/phoneme2csm.cpp` | 音素串 + 帧 → YM2151 CSM VGM + 应然值 CSV |
| `espeak_data.h` | `cli/src/cli/espeak_data.h` | 上面两个共用的只读解析器（纯头文件） |
| `say3.sh` | `cli/tools/say3.sh` | 一条命令跑完 生成 → 渲染 → 自检 |

`csm2vgm`（ROM 表路线）与 `phoneme2csm`（引擎路线）**共用同一个 VGM 写出层与 CSV 格式**，
所以 `wavcheck` 一个工具能验两条路线。

---

## 2. 为什么要读"已编译数据"而不是 phsource

`refs/espeak-ng/phsource/` 里是**脚本**（`phoneme`、`FMT`、`Tone`…），而 `FMT(vowel/a)`
指向的 `phsource/vowel/a` 是 **SPECTSEQ 二进制帧序列**（含 IEEE 80 位 double、
9 个峰的 freq/height/width/right）。要自己解析就得写两套解析器（脚本 + 二进制）。

改成直接读 espeak-ng **自己编译出来的**三个文件，只要一套：

| 文件 | 内容 |
|---|---|
| `phontab` | `u32 表数`；每表 `[u8 n][u8 includes][2 pad][32 name][n × PHONEME_TAB(16B)]` |
| `phonindex` | `u16` 数组，`PHONEME_TAB.program` 是它的下标（微程序） |
| `phondata` | 前 8 字节 = 版本 + 采样率；其余按 FMT/WAV 地址索引 |

这样得到的帧与引擎实际发声**逐字节一致**，也不会随上游脚本语法变动而失效。

### 2.1 三个必须踩过的坑

**(a) includes 是 1-based，不是表号。**
`phontab` 每表第 2 字节存的是"再包含第几号表 **+1**"（`synthdata.c:363` 的
`SetUpPhonemeTable(includes - 1)`）。`en`/`cmn`/`ja` 的 includes 都是 `2`，意思是
"再并 base1(#1)"；base1 的 includes 是 `1` ⇒ 再并 base(#0)。`h`/`w`/`j`/`r`/`l`
全在 base1 里，不跟链就会漏掉一大半辅音（表现为 `unmatched=13`、`h@l'oU` 里的 `h` 丢了）。

**(b) 音素程序里有 `call`，FMT 可能在它调用的过程里。**
`en` 表的 `l` 自己的程序只有条件与一条 `call`，真正的 `FMT(vowel/l2)` 在被调过程里
（`synthdata.c:946-955`）。不跟进 `call` 就会把 `l` 判成"无发声数据"。

**(c) FMT 是共振峰帧，WAV 是录好的采样 —— 两者地址编码相同、内容完全不同。**
指令高 4 位 `11` = FMT，`12` = WAV（`synthdata.c:981`）。清擦音 `s / S / f` 与
塞音 `t / k / p` 在 espeak-ng 里**全是 WAV**。把 WAV 块按 SPECT_SEQ 读会得到
`n_frames=27/30` 这种越界值，以及 `7195 Hz` 这种假共振峰（真实 F1/F2 不可能到 7 kHz）。
本工具的处置：**WAV-only 的非元音段改用 ch7 噪声发生器近似**。

**(d) 帧的两种步长。**
`SPECT_SEQ` 里的 frame 由**首帧 frflags 的 FRFLAG_KLATT(0x01)** 决定是 44 字节
（`frame_t2`）还是 64 字节（`frame_t`，带 Klatt 参数）。前 44 字节布局相同。
按固定 44 字节走会把第 2 帧之后全读错（`ffreq` 出现 `−32186`）。

---

## 3. 映射规则（每条都有依据）

| CSM 侧 | espeak-ng 侧 | 规则与依据 |
|---|---|---|
| `KC`（共振峰频率） | `frame.ffreq[0..3]` = F1..F4 | 取最近的合法 KC。**KC 只有半音网格**（步长 2.8%、误差 ±24 音分，见引擎评估 §1.2） |
| `TL`（共振峰幅度） | `frame.fheight[0..3]`（0..255） | `TL = gain + round(−20·log10(h/255) / 0.7526)`，`gain` 默认 8 |
| Timer A（F0） | 音素串里的声调数字 / 重音标记 | 见 §4 |
| ch7 噪声 + `0x0F` | 音素名（`s`/`S;`/`f`/`h`…） | 周期档按音素选（§5） |
| 一条记录 = 一个 F0 周期 | `frame.length`（mS）→ 记录数 | `n_rec = round(dur_s × F0)` |

### 3.1 ★ 低于 F0 的共振峰必须抬高

espeak-ng 的某些辅音（如 en 的 `/t/`）F1 只有 116 Hz，**比 F0 还低**。
CSM 的谱只有 F0 的谐波，F0 以下没有任何能量 —— 直接映射过去整段几乎无声
（实测 `/t/` 单独合成只有 −39 dBFS）。

修法：把 `hz < 1.25·F0` 的共振峰抬到 `1.25·F0`。这是共振峰合成器的常规做法
（Klatt 里也这么做），修完 `/t/` 从 −39 dBFS 升到 −22.5 dBFS，进句子后不再被判"无能量"。

### 3.2 ★ 幅度基准：为什么 TL 基数从 24 降到 8

第一版用 `gain=24`，结果整句 RMS −32.7 dBFS、峰值只有 0.087（−21 dBFS）。
原因是 `fheight` 的典型值是 30~60（不是 255），`−20·log10(40/255) = −16 dB`，
再叠上 `gain=24` 就等于 TL 40 以上，而 CSM 的 4 路正弦叠加本身也比单音弱。
改成 `gain=8` 后六条示例的峰值落在 0.16~0.30，RMS −22…−26 dBFS，留有足够余量。

---

## 4. 音高轮廓

### 4.1 普通话：为什么不能用编译后的 `start_type/end_type`

`ph_cmn` 里写的是 `Tone(55, 50, envelope/p_level, NULL)`，但 `CompileToneSpec`
（`compiledata.c:1384-1390`）**只存 min/max**：

```c
if (pitch1 < pitch2) { start_type = pitch1; end_type = pitch2; }
else                 { start_type = pitch2; end_type = pitch1; }
```

**升降方向丢了**，方向靠 `envelope/p_fall` 这类包络数据决定；而包络在
`phondata` 里是另一套编码，本工具不解。所以改成**直接解析声调名**：名字就是
espeak-ng `-x` 输出的赵元任五度标记。

五度 → 半音：`(d − 3) × 2.5`，即 1→−5、3→0、5→+5（整句跨度约 10 半音）。

| 名字 | 声调 | 轮廓（半音，相对基准） |
|---|---|---|
| `55` / `1` | 一声（阴平） | +5 → +5（高平） |
| `35` / `2` | 二声（阳平） | 0 → +2.5 → +5（中升，两点折线） |
| `214` / `3` | 三声（上声） | −5 → ... 低降再升，**三点折线** |
| `51` / `4` | 四声（去声） | +5 → −3（高降） |
| `5` / `33` | 轻声 | 0 → 0 |

三声需要"先降后升"，所以 `Seg` 里带一个可选的 `f0_mid`，记录循环按三段折线取 F0。

### 4.2 英语 / 日语：没有音素级声调

espeak-ng 对这两种语言走 `CalcPitches()`（不是 `CalcPitches_Tone()`），音高在
**音节层**由重音与句法决定，没有落到音素上。本工具用简化模型：

- 重音元音：起点 +2.5 半音，落到句内基准；
- 非重音元音：平；
- 全句按时长缓慢降调（1 半音/秒 ≈ 7% 的句长跨度）；
- 最后一个元音再降 3 半音（陈述句收尾）。

听感上"像在念句子"，但达不到 espeak-ng 自己的语调质量 —— 这是有意的取舍：
`-x` 的输出不含 F0 曲线，要拿到它得用 `-X` 解析调试轨迹或链接它的库（GPL 边界问题）。

---

## 5. 擦音与塞音 → 噪声发生器

espeak-ng 的擦音/塞音都是 WAV 采样，本工具拿不到，改用 ch7 的 LFSR 噪声发生器
（`0x0F` bit7 + 低 5 位周期，幅度由 `0x7F` 的 TL 门控）。周期档按音素选：

| 音素 | 周期档 | 实测质心 |
|---|---|---|
| `s` `s.` `s\` | `0x1E` | 9.2 kHz |
| `S;` `S` `C` `tS;` `t_s\` | `0x1C` | 6.9 kHz |
| `f` `ph` `p\` | `0x18` | 4.2 kHz |
| `z` `z.` `v` `d_z\` | `0x14` | ~3 kHz |
| `h` `X` | `0x08` | 1.7 kHz |

实测（`out/tmpbuild/probe_noise2.cpp`，CSM 开）噪声不受 CSM 影响、RMS −18~−20 dBFS。

---

## 6. 实测结果

```
$ bash cli/tools/say3.sh
=== zh_nihaoshijie [cmn] 你好世界                 RESULT: ALL CHECKS PASS
=== zh_hecheng     [cmn] 中文语音合成              RESULT: ALL CHECKS PASS
=== en_hello       [en]  hello world              RESULT: ALL CHECKS PASS
=== en_sentence    [en]  synthetic speech from a chip  RESULT: ALL CHECKS PASS
=== ja_konnichiwa  [ja]  こんにちは                 RESULT: ALL CHECKS PASS
=== ja_sentence    [ja]  これはテストです           RESULT: ALL CHECKS PASS
```

| 示例 | 时长 | 峰值 | RMS | 音素序列 |
|---|---|---|---|---|
| 你好世界 | 1.29 s | −12.1 dBFS | −22.4 dBFS | `ni35 X'Au21 s.'i.51 tS;'iE51` |
| 中文语音合成 | 1.80 s | −12.1 | −22.8 | `ts.'ong55 w'u@35n j'y21 j'i55n X'o-35 ts.h'@35N` |
| hello world | 0.87 s | −10.5 | −22.8 | `h@l'oU w'3:ld` |
| synthetic speech from a chip | 2.03 s | −11.2 | −23.0 | 17 段 |
| こんにちは | 1.01 s | −14.8 | −23.7 | `k,onnit_s\'iha` |
| これはテストです | 1.41 s | −16.1 | −26.4 | 15 段 |

`wavcheck` 逐项验的是：不是静音、不削波、每段有能量、CSM 周期与期望吻合、每段
4 个共振峰在线、噪声段确实是宽带、相邻不同音素之间确实不同。

### 6.1 回归：ROM 路线没被破坏

五组 `csm_say_*` / `csm_p*` 仍然全部 PASS，`csm_say_d1l0f`（RR=0x0F 的对照）仍然按设计报 FAIL。
两条路线共用 `wavcheck`，所以这一段改动必须两边都不破 —— 已验证。

---

## 7. `wavcheck` 为这条路线的三处扩展

CSM 从 ROM 表换成引擎驱动后，判决逻辑要跟上：

| 扩展 | 原因 |
|---|---|
| **CSV 第 24 列 `noise`** | 表示"本段含 ch7 噪声"（`0 = 无`，`n>0 = 周期档 n−1`）。`csm2vgm` 的 23 列 CSV 缺这一列时默认 0，向后兼容 |
| **噪声段不判周期性、不判共振峰** | 噪声是 LFSR 宽带，与 Timer A 的 F0 无关，谱本来就是平的 |
| **FFT 窗长按段长自适应** | 固定 4096 点在短段（不足 1000 样本）上一个窗都放不下，`AvgSpectrum` 返回全 0，于是"共振峰无对比度"的假失败 |
| **自相关窗 8→4→2.5 个周期递降** | 四声/三声整段跨 5 个半音，4 周期内周期已变 9%，相关掉到 0.35；退到 2.5 周期能保住 0.9 |
| **同音素相邻不判"必须不同"** | こんにちは 的 `n-n` 两次出现，本来就该一样 |

---

## 8. 命令速查

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"     # 否则 cc1plus 找不到 libz-1.dll

# 一次性：编译 espeak-ng（只需一次）
cd refs/espeak-ng
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DUSE_MBROLA=OFF -DUSE_LIBPCAUDIO=OFF -DUSE_ASYNC=OFF -DUSE_SPEECHPLAYER=OFF
ninja -C build espeak-ng          # 只编主程序，tests 有 rmdir 的 Windows 编译错误
cd ../..

# 一条命令：三语 6 条示例
bash cli/tools/say3.sh

# 单条
bash cli/tools/say3.sh cmn "今天天气很好"
bash cli/tools/say3.sh en  "the quick brown fox"

# 只看音素串（不合成）
refs/espeak-ng/build/src/espeak-ng.exe --path=refs/espeak-ng/build -v cmn -q -x -f 文件.txt

# 看某个音素的共振峰帧
./cli/build/espk_dump.exe refs/espeak-ng/build/espeak-ng-data frames cmn a

# 导出整表帧数据
./cli/build/espk_dump.exe refs/espeak-ng/build/espeak-ng-data csv en out/espeak/en_frames.csv
```

**`espeak-ng.exe` 必须带 `--path`**：它编出来的默认路径是
`C:/Program Files (x86)/espeak-ng/share/espeak-ng-data`，不传 `--path` 会找不到数据。
本工具传的是 `<data-dir>/..`。

---

## 9. 还差什么（诚实清单）

1. **英语/日语的语调只是近似**。真值在 espeak-ng 的音节层 `CalcPitches()` 与
   `intonation` 数据里，本工具没解（那需要 `-X` 的调试轨迹或链接它的库）。
2. **爆破音只有噪声 burst**，没有真实的闭塞-破裂时序（espeak 的 WAV 里本来有）。
3. **鼻音没有反共振零点** —— 芯片限制，`m/n/ŋ` 只能近似成低 F1 元音。
4. **共振峰只有半音网格**（±24 音分），`/u/→/i/` 这类细滑音做不了。
5. **只用了 4 路共振峰 + 1 路噪声**。引擎评估 §1.1 已证明 CSM 能键控 8 个通道，
   扩到 7 路共振峰 + 1 路噪声是明确的下一步。
6. **GB2312 之外的生僻字**依赖 espeak-ng 自己的分词，本工具不介入。

---

## 10. 许可证边界

本仓库是 MIT。espeak-ng 是 **GPL-3.0**，所以这里只做两件事：

- **当外部命令行工具调用**（`espeak-ng.exe ... -x`，读它的**文本输出**）；
- **只读它编译出来的数据文件**（`phontab/phonindex/phondata`），布局来自源码但代码全部自写。

`refs/espeak-ng/` 是独立的上游仓库（自带 `.git`，`.gitignore` 整体排除），
与本仓库不构成链接关系。`espk_dump` / `phoneme2csm` 一行 espeak-ng 代码都没链。
