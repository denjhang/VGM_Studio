# espeak-ng → YM2151 CSM：中文 / 英文 / 日文语音流水线

本篇记录"接一个真正的音素引擎来驱动 CSM"这一步的实际实现与实测结果。
上一份评估见 [`CX5M-CSM-ENGINE-CHOICE.md`](CX5M-CSM-ENGINE-CHOICE.md)（芯片预算、引擎选型、
诚实结论）；本篇是**把它做出来**的记录。

一句话：**现在可以直接说中文、英文、日文句子了，七个示例全部通过 `wavcheck` 的程序化判据。**
中英文调准确、元音可辨、擦音能听出区别；但仍受芯片限制（共振峰只有半音网格、鼻音无零点、
爆破音靠噪声近似），所以是"1980 年代 CSM 设备在说话"，不是现代 TTS。

**辅音有两条路，可逐曲切换**（`--cons`）：

| 模式 | 激励源 | 用到的寄存器 | 适用芯片 |
|---|---|---|---|
| `noise`（默认，中文效果好） | ch7 的 LFSR 噪声发生器 | `0x0F` bit7 + `0x7F` 的 TL | 只有 YM2151 有 |
| `csm` | **复用 ch0..ch3 的同一组 CSM 载波**（CX5M ROM 的做法） | 只有 `0x28..0x2B` + `0x60..0x63` | 任何 CSM（OPL/OPN 也行） |

两条路都逐音素通过同一套 `wavcheck` 判据、整段 RMS 对齐（中位差 −0.5 dB），
细节见 §6、§6.8。

> ⚠️ 曾经实现过第三种 `--cons fb`（ch4..ch7 四路算子自反馈混沌）。**已被听感否掉，
> 参数与代码全部删除** —— 它多出了一个 ROM 里不存在的激励源，听感是"叽叽叫"。
> 原因与证据见 §6 开头和 [`CX5M-CONSONANT-RECIPE.md`](CX5M-CONSONANT-RECIPE.md)。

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
| `TL` 的**包络** | `frame.rms` | 见 §3.3：按本音素自己的 rms 峰值归一化后加到 TL 上 |
| Timer A（F0） | 音素串里的声调数字 / 重音标记 | 见 §4 |
| ch7 噪声 + `0x0F` | 音素名（`s`/`S;`/`f`/`h`…） | 周期档按音素选（§5）；**幅度是线性刻度不是 dB**，见 §5.1 |
| 一条记录 = 一个 F0 周期 | `frame.length`（mS）→ 记录数 | `n_rec = round(dur_s × F0)` |
| 静音记录（4×TL=127） | pause 音素 + prepause 表 | 见 §5.2 |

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

### 3.3 ★ 每个字的 ADSR：`frame.rms` 就是包络

**症状**：整句电平几乎是平的（实测 1.29 s 的 `zh_nihaoshijie.wav` 全程 −20…−23 dBFS，
没有任何"起音→峰→衰减"，字与字之间也没有间隙）。听感就是"所有字连读"。

**根因**：我们只搬了 `fheight`，而 `fheight` 的落差很小：
```
cmn a 的 4 帧   rms = 50 / 104 / 80 / 30   → −6.4 / −0.6 / −2.3 / −11.2 dB re 峰值
同一批帧 h1..h4     = 30/44/45/37 …        → 只有 −3.5 dB 落差
```
真正决定响度的是 `rms`。espeak-ng 自己的注释写得很直白
（`synthesize.c:397` `set_frame_rms`）：

> Each frame includes its RMS amplitude value, so to set a new RMS just adjust
> the formant amplitudes by the appropriate ratio

实现就是 `x = sqrt_tab[(new_rms*64)/fr->rms]`，即按 **能量比** 缩放全部 8 个
`fheight`（`spect.c:217 GetFrameRms` 说明 rms 是 9 个峰合成谐波谱后的平方和开方）。

**修法**（`phoneme2csm.cpp` 的 `SampleFrames` + `RmsToTlOffset`）：

1. 帧间**线性插值**而不是取最近帧 —— espeak 的 `wavegen.c:753 AdvanceParameters`
   每 64 个样本把参数往下一帧推进一次，本来就是斜坡。
2. `TL_offset = round(−20·log10(rms / rms_peak) / 0.7526)`，其中 `rms_peak` 是
   **本音素自己**的最大 rms。压到 −24 dB 封底（`ratio < 0.06`）。

★ `rms_peak` 必须取本音素的，不能取全局参考值。第一版用全局参考（112）试过，
结果 en 的暗 `l`（`fheight=45`、`rms=17`）被重复折算两遍，实测只有 −46.9 dBFS。
`fheight` 已经携带绝对响度，`rms` 只该负责**段内形状**。

改完之后 `zh_nihaoshijie.wav` 的包络从"平"，变成
`−26 → −20(峰) → −31(降) / −23 → −19(峰) → −32(收)`，每个字有自己的起落。

### 3.4 ★ 清擦音与塞音在 espeak 里**只播 WAV**，不要拿它们的 FMT

`synthesize.c:1276-1281`：
```c
case phFRICATIVE:
    InterpretPhoneme(NULL, 0, p, phoneme_list, &phdata, &worddata);
    DoSample3(&phdata, p->length, 0);      // 只有 DoSample3，没有 DoSpect2
    break;
```
塞音（`:1246-1275`）同理。它们程序码里虽然也有 FMT 指令，但那是"前浊/浊化"分支用的，
正常发声路径不走。第一版照着 `FmtAddr` 无条件取帧，于是 `/ts/` 被读成一串嗡嗡的
共振峰（`zh_hecheng` 开头那段"噪声 + 共振峰"）。

现在按类型分派：`phSTOP(4)` / `phFRICATIVE(6)` → 只有噪声；
`phVSTOP(5)` / `phVFRICATIVE(7)` → FMT + 噪声混音（这才是 espeak 的 `addWav` 行为）。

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
**音节层**由重音与句法决定。第一版这里是简化模型（重音 +2.5 半音、全句 −1 半音/秒、
句末再降 3 半音），**现在已换成 espeak 自己的算法端口**：

| 环节 | 数据来源 |
|---|---|
| 语调骨架 | `espeak-ng-data/intonations` 的 68 字节 TUNE 记录（s1/c1/q1/e1…），逐字段读出 |
| 音高单位 | `SetPitch2()` 的 `(290816 + 2052·p)/4096` ⇒ 0..255 对应 71…199 Hz |
| 段结构 | prehead → body → nucleus → tail（`calc_pitches2`，`intonation.c:660`） |
| 音高包络 | `envelope_data[]` 的 128 点曲线（fall/rise/frise…，逐字节照抄） |

完整推导、字段表、以及"为什么 `pitch1/pitch2` 只有 min/max、方向在包络里"
见 **[`ESPEAK-INTONATION-PORT.md`](ESPEAK-INTONATION-PORT.md)**。同一篇文档还端口了
`CalcLengths()`（元音时长的四层乘法），这一步把整句时长从"比 espeak 长 50%"
压到"差 5~15%"。

听感上"像在念句子"已经不只靠猜：`/3:/` 在 `world` 里是 103→75 Hz 的调核大降，
`/oU/` 在 `hello` 里是 111→96 Hz 的重音峰，与 espeak 一致。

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

### 5.1 ★ 噪声 TL 是**线性**刻度，不是 dB 刻度

这一条是按 libvgm 的 YM2151 核心核对出来的，也是"噪声盖住共振峰"的真正原因。

```c
/* ym2151.c:1143 */
case 0x60:  /* TL */
    op->tl = (v&0x7f)<<(ENV_BITS-7);   /* 7bit TL，ENV_BITS=10 ⇒ 步长 8 */

/* ym2151.c:1465 */
noiseout = (env ^ 0x3ff) * 2;          /* 幅度 = (1023 − env)·2，线性 */
```

所以噪声通道的幅度是 `(1023 − 8·TL)/1023`，**线性**，不是普通算子的
0.7526 dB/单位。实测（周期 0x1E，CSM 开关两种状态数值完全相同）：

| TL | 实测 | 线性律预测 | 按 0.7526 dB/单位预测 |
|---|---|---|---|
| 0 | −18.3 dBFS | −18.3 | −18.3 |
| 32 | −21.2 | −21.0 | −42.4（差 21 dB） |
| 64 | −24.3 | −24.3 | −66.5（差 42 dB） |
| 96 | −30.3 | −30.5 | −90（早已超出量程） |
| 114 | −37.6 | −37.6 | — |
| 120 | −42.5 | −42.6 | — |
| 127 | −62.9 | −62.9 | — |

**整个 127 档只有 ~44 dB 动态范围**（对比 TL 在普通算子上的 95 dB）。

原来的代码按 0.7526 dB/单位换算，想让噪声落在 −19 dBFS 只算出 TL≈4，
那等于满幅噪声 —— 用户听到的"噪声都快盖住共振峰"就是这一行。
改成线性反解 `TL = 1023·(1 − 10^((dB+18.3)/20)) / 8`。

### 5.2 ★ 噪声的绝对电平与"比值"标定

espeak 自己：元音 RMS ≈ −13 dBFS，擦音 WAV 乘完增益链（×1.348）后 RMS ≈ −27…−33 dBFS，
**差 14…20 dB**。我们的元音只有 −22…−29 dBFS（CSM 只搬 F1..F4 四路载波，
拿不到 espeak 那 8 个峰的完整谐波和），所以擦音的绝对电平也要一起下移 11 dB，
保住的是**比值**。`kConsonantTrimDb = -11.0`。

改完 `你好世界` 的实测：`s.`（世界 的 sh）−47.2 dBFS，元音 −22…−25 dBFS，
相差 22 dB —— 与 espeak 的比值一致，噪声不再盖住共振峰。

### 5.3 ★ 停顿：原来全被扔掉了

`synthesize.c:1224` 在处理每个音素前先 `DoPause(p->prepause, 1)`，
`setlengths.c:420-520` 给出 prepause 表。第一版代码 `if (t.type == 0) continue;`
把这些全丢了 —— 这就是"字与字之间根本没有停顿"。

现在按源码重建三件事：

| 停顿来源 | 值 | 出处 |
|---|---|---|
| 擦音在词首 | 15 ms | `setlengths.c:448` |
| 塞音在词首 | 48 ms（还有后续音节）/ 60 ms（句末） | `setlengths.c:425-432` |
| 塞音前一个音素是擦音 | 25 ms | `setlengths.c:424` |
| 浊塞音接元音 | 40 ms | `setlengths.c:483` |
| 流音/鼻音在词首、前接元音 | 12 ms | `setlengths.c:516` |
| 标点从句停顿 | `(terminator & CLAUSE_PAUSE) × 10` ms | `translate.h:236-243` + `translate.c:1157` |
| 停顿音素的时长 | `std_length × 2` ms | `phoneme.h:241`（std_length 单位是 mS/2） |

`pause_factor ≈ 0.77`（175 wpm 时 `196/256`，`setlengths.c:271`）。

★ 两个实测坑：
1. **`std_length == 0` 的停顿不能兜底**。`_|`（phonPAUSE_VSHORT, code 23）和 base1 里
   那个叫 `1` 的 pause 都是 0 —— 它们只表示"断开链接"、不占时长。第一版给 0 兜底
   380 ms，结果每个词边界都插进几百毫秒静音（混写英文时尤其明显）。
2. **静音空隙要单独成组**。`wavcheck` 按 CSV 的 `phoneme` 列分段；如果空隙和后面的
   音素共用同一个 `phoneme`，取中位记录的 TL（全 127）就判成"静音块"，却又量到
   后面音素的能量，报出 `−34.9 dBFS 的静音块` 这种假失败。空隙现在自带一个
   `phoneme_id++`。

---

## 6. 无噪声版本（第一版：四路算子自反馈混沌）—— ❌ 已被听感否掉

> **2026-11-16 补记：这条路作废，`--cons fb` 不再推荐。**
> 用户听完的反馈是"只是凭空增加了一些叽叽叫的声音，还不如噪音方案"。
> 复查 ROM 后确认原因：**CX5M 的语音路径里根本没有 FB，也没有噪声** ——
> 辅音是"同样的 4 路 CSM 载波整体调轻 + KC 拉开 + 逐帧滑进元音"。
> 完整证据与配方见 [`CX5M-CONSONANT-RECIPE.md`](CX5M-CONSONANT-RECIPE.md)；
> 按 ROM 做的替代方案见 §6.8 之后的 `--cons csm`。
> 下面 §6.1–§6.7 保留原样，作为"为什么这个思路看起来成立、实际却不该用"的记录。

**动机**：YM2151 有 ch7 的 LFSR 噪声发生器，但 **OPL 系列的 CSM 与 OPN 的部分实现
根本没有噪声通道**。用户提的要求是"完全用 CSM 产生 ch 之类的音"—— 也就是说辅音
不能依赖 `0x0F`。这条路也顺带试图解决"咬字不够清晰"。

**被否掉的三条理由（全部有源码依据）**：

1. **ROM 里没有 FB**。`out/cx5m/SFG05_full/*.c` 的语音路径（`sub_1e2a` /
   `sub_1e5e` / `FUN_ram_1e7a` / `sub_1efc` / `sub_1f22` / `sub_1f33` / `sub_1f5b`）
   一共只写 `0x60..0x63`、`0x28..0x2B`、`0x10..0x14`，**没有任何 `0x20+ch` 的写入**
   —— 连 ALG/FB 都没设过，用的是芯片复位默认值（ALG=0、FB=0）。
2. **CSM 每个 Timer A 周期把全部 32 个算子的相位清零**（`ym2151.c:1913-1946`），
   自反馈的混沌被每个 F0 周期重新起搏，低频侧必然带 F0 调制痕迹 ——
   听起来就是"叽叽"的有调成分，而不是噪声。
3. **多出一个 ROM 里不存在的激励源**。辅音清晰度靠的是"辅音段与元音的谱形差异
   + 连续滑音"，不是靠加一个宽带源。

### 6.1 ★ 为什么自反馈能当宽带源（芯片依据 + 实测）

```c
/* ym2151.c:1054 —— FB 只作用于通道的 M1（OP0） */
op->fb_shift = ((v>>3)&7) ? ((v>>3)&7)+6 : 0;

/* ym2151.c:1385-1395 —— M1 的输出回授进它自己的相位 */
INT32 out = op->fb_out_prev + op->fb_out_curr;
op->fb_out_prev = op->fb_out_curr;
op->fb_out_curr = op_calc1(op, env, (out<<op->fb_shift));
```

FB=7 时回授项远大于相位周期，M1 的状态进**混沌**：输出不再以任何周期重复。
实测（`out/tmpbuild/cons_op0.cpp` → `ac.exe`）：KC=0x69、MUL=1、TL=0 时
自相关峰只有 **0.06**（纯音是 0.99），谱平坦度 0.50（最高 0.55）——
这就是一个自带的高频噪源，且**完全不需要 ch7**。

KC 只决定这个噪源的谱**下沿**（实测 KC 0x4C→e10 452 Hz，0x58→794，0x72→~2.4 kHz），
上沿恒在 ~10 kHz；TL 决定电平与带宽（TL 0 → e90 10.5 kHz，TL 32 → e90 2.4 kHz）。

### 6.2 ★ 为什么必须用 ALG=4 而不是 ALG=7

单靠 M1 自反馈只能给出"高频噪块"，做不出 /s/ 需要的**带通**形状（4…7 kHz 是主体，
1 kHz 以下应该很干净）。ALG=4 是 `(M1→C1) + (M2→C2)`：M1 当调制器、C1 当载波，
混沌被 FM 到 C1 的 KC 上 ⇒ **以 KC 为中心的带通噪声**。实测（`cons_band.cpp`）：

| ALG | C1 KC | M1 TL | rms | 质心 | e90 | 平坦度 |
|---|---|---|---|---|---|---|
| 7（全并联） | — | — | −3.2 | 2827 | 7101 | 0.19 |
| 4 | 0x58 | 0 | −1.9 | 5283 | 10557 | 0.47 |
| 4 | 0x58 | 0x20 | −3.4 | 1372 | 2377 | 0.000 |

也就是说 **M1 的 TL 是"带宽旋钮"**：TL=0 时是白噪声，TL 越大谱越窄。
这就给了 /s/（宽）与 /h/（窄、低频）一个可调的连续参数。

### 6.3 布点：从 espeak 那条 WAV 的谱反推四路 KC

`espk::Data::Spectrum()` 从 phondata 里把 WAV 解出来，算三个累计能量分位点
（e10/e50/e90，100…12000 Hz 内 50% 重叠 Hann 窗平均功率谱）。实测：

| 音素 | e10 | e50 | e90 | 平坦度 |
|---|---|---|---|---|
| `s`（en） | 2412 | 3811 | 6137 | 0.149 |
| `S`（en） | 2412 | 3811 | 6137 | 0.149 |
| `f`（en） | 1400 | 3639 | 8075 | 0.410 |
| `T`（en） | 2972 | 5233 | 8118 | 0.288 |
| `x`（cmn） | 431 | 1637 | 4500 | 0.039 |
| `z`（en） | 194 | 624 | 1680 | 0.077 |

四路中心 = e10…e90 之间的四个对数等分点（`FbPlanFor`）：
`lo * (hi/lo)^((k+0.5)/4)`，`k = 0..3`。跨度不到一个八度时强制拉到 2 倍
（否则四路挤在同一个半音上，反而做不出宽带 —— 实测 espeak 的 `/h/`
e10=e90=108 Hz 就是这种情况）。

★ **不要**用"四个谱峰"：擦音本来就没有峰，分位点才是稳健描述。

### 6.4 寄存器：哪些能逐记录写

ROM 的记录格式只写 `0x60..0x63`（通道 0-3 的 OP0 TL）与 `0x28..0x2B`（KC），
但那是 **ROM 的格式限制，不是芯片限制** —— VGM 播放器可以每条记录写任意寄存器。
所以本工具分两层：

| 层 | 寄存器 | 含义 | 更新频率 |
|---|---|---|---|
| 音色 | `0x50..0x53`（C1 的 MUL） | 四路去相关 | 每段一次 |
| 音色 | `0x60+ch`（M1 的 TL） | 带宽/亮度 | 每段一次 |
| 音高 | `0x28+ch`（KC） | 谱中心 | 每段一次 |
| 响度 | `0x70+ch`（C1 的 TL） | 包络 | **每条记录** |

「响度只放 C1」是刻意的：M1 的 TL 一动，带宽和电平会同时变（实测 TL 34→44
电平不变，但 39 那次整段冲到 −18 dBFS），响度必须交给 C1 才可控。
这正是噪声版踩过的坑的翻版。

### 6.5 电平标定

实测四路 C1 TL=44 时段内 RMS = **−39.6 dBFS**（语句内实测；探针里单段是 −37.8）。
TL 每单位 0.7526 dB，所以：

```
c1_tl = 44 − (target_dbfs − (−39.6)) / 0.7526
```

`target_dbfs` 就是噪声版用的同一个值（`s.wav_dbfs + kConsonantTrimDb`，−11 dB
整体平移），好处是两种模式的**擦音/元音比值完全一致**，可以直接 A/B。

★ 符号方向：TL 越大越轻。想比参考**低** n dB 时 TL 要**变大**，
所以是减号。写成加号会把最轻的擦音（`/f/`、`/θ/`，WAV rms −45）算成
TL 20 = 比参考还响 18 dB —— 实测 `intro_en_fb` 峰值因此冲到 −5.9 dBFS。

### 6.6 静音：必须显式关掉四路混沌

ch4..ch7 是**常开**的混沌源：C1 的 TL 一旦不是 127，它就一直响。
所以每个静音块（标点停顿、prepause、以及所有非擦音段）都要显式把
M1/C1 的 TL 写成 127（`MuteFeedback`）。不加这一步的后果很具体：
`中文语音合成` 的标点停顿测得 **−31 dBFS** 而不是静音 —— 上一个擦音的尾巴
一直在响，全被 `wavcheck` 的"静音块"判据抓到。

### 6.7 结果：两种模式并排

```bash
bash cli/tools/say3.sh            # noise + csm 各 10 条
bash cli/tools/say3.sh csm        # 只跑无噪声版（复用 ch0..ch3 的 CSM 载波）
bash cli/tools/say3.sh intro csm  # 三语自我介绍
```

★ **产物统一在 `out/speech/{v1,v2}/{noise,csm}/`**（版本 / 模式两级目录），
四个目录里文件名完全相同，所以新旧与噪音/无噪音都能直接 A/B，
索引见 [`out/speech/README.md`](../out/speech/README.md)。

（下面是 fb 时代的旧表，保留作历史对照；`_fb` 产物已删除。）

| 示例 | 噪声版 RMS | 反馈版 RMS | 自检 |
|---|---|---|---|
| 你好世界 | −24.9 | −24.9 | 两版都 PASS |
| 中文语音合成 | −25.6 | −25.6 | 两版都 PASS |
| hello world | −25.8 | −25.8 | 两版都 PASS |
| synthetic speech from a chip | −25.9 | −25.9 | 两版都 PASS |
| こんにちは | −25.9 | −25.9 | 两版都 PASS |
| これはテストです | −25.5 | −25.5 | 两版都 PASS |
| 中英日混写 | −25.6 | −25.6 | 两版都 PASS |
| intro_zh | −26.0 | −26.0 | 两版都 PASS |
| intro_en | −25.9 | −25.9 | 两版都 PASS |
| intro_ja | −25.6 | −25.6 | 两版都 PASS |

---

### 6.8 ✅ 替代方案：`--cons csm` 复用同一组四路 CSM 载波

这是**按 ROM 配方重做**的无噪声辅音，替代上面的 fb 方案。

**做法**（细节与依据见 [`CX5M-CONSONANT-RECIPE.md`](CX5M-CONSONANT-RECIPE.md)）：

| 要素 | ROM 的做法 | 本工具的对应实现 |
|---|---|---|
| 激励源 | 只有 ch0..ch3 的四路 CSM 载波 | 同样是 ch0..ch3，**不加任何东西** |
| 频段布点 | 辅音段的 4 路 KC 是一条"语音轨迹"（F1 抬高、F2/F3 拉开） | 取 espeak 那条 WAV 谱的 e10…e90 对数四等分中心（`WaveBand::center`） |
| 谱倾斜 | 低频通道更轻、高频通道更亮（如 `/chi/` 的 `69/75/58/55`） | 四段 1/3 倍频程能量比（`WaveBand::band`）→ 每路 TL 偏置 |
| 响度 | 整段比元音轻 ~35 dB 的同一档 | 功率和 = espeak 擦音 WAV 的电平 − 11 dB |
| 滑音 | 段内 KC 逐帧从辅音轨迹滑进元音（`/sa/` 10 帧、`/chi/` 4 帧） | 尾 40% 线性插值到下一段第一帧的共振峰 |

**为什么要靠滑音**：这是 ROM 咬字清楚的真正来源 —— 辅音不是"先放一段效果音再开始
元音"，是同一组载波在 40~100 ms 内从"辅音轨迹"连续滑到"元音轨迹"。
`--cons noise` 做不到这一点（噪声是独立通道，和共振峰之间没有参数可插值）。

**电平标定**：四路等幅时的功率和公式

```
常幅 TL ⇒ 段 RMS(dBFS) = kCsmLevelRef + 10·log10(Σ 10^(−0.7526·TL_k/10))
```

`kCsmLevelRef` 由已有成品（`out/speech/v1/noise/*.wav` 的 178 个元音段，固定斜率 1 拟合）
反解为 −7.4 dB。它只决定绝对电平，不影响四路之间的比例 —— 所以谱倾斜是真的、
响度是可控的。

实测两种模式在同一批辅音段上的电平差（33 段，`zh_nihaoshijie` / `zh_hecheng` /
`en_hello` / `en_sentence` / `ja_konnichiwa` / `ja_sentence` / `mixed`）：

| 统计 | 值 |
|---|---|
| 中位差（csm − noise） | **−0.46 dB** |
| 最大偏差 | +6.0 / −2.6 dB（句末弱读段，包络不同所致） |

谱质心也按预期分开了：`/s` `S` 类 3.7~4.0 kHz、`/f` `/h/` 类 2.3 kHz、
`/x/`（cmn）1.4 kHz —— 与 espeak 那几条 WAV 的 e50 同量级。

**结论**：7 条示例 × 两个模式全部 `wavcheck` PASS；ROM 路线（5 个用例）不受影响。

### 6.9 听感验收（2026-11-18）

用户听过两版后确认：**`noise/` 与 `csm/` 都可用，保留双路输出，不再继续调**。

| 版本 | 日期 | 结论 |
|---|---|---|
| `--cons fb`（四路自反馈混沌） | 2026-11-16 | ❌ 否掉："只是凭空增加了一些叽叽叫的声音，还不如噪音方案" → 代码删除 |
| `--cons noise`（ch7 LFSR） | 2026-11-18 | ✅ 可用（中文更自然） |
| `--cons csm`（复用四路载波） | 2026-11-18 | ✅ 可用（用于没有噪声通道的目标芯片） |

所以 `out/speech/v1/{noise,csm}/` 两套产物都保留（现在是 `v1/` 里的两份）。
`csm/` 的 `/s/` 偏"沙"是已知限制
（见 §11 第 9–11 条），不是待修的 bug。

---

## 7. 实测结果

```
$ bash cli/tools/say3.sh
=== zh_nihaoshijie [cmn] 你好世界                          RESULT: ALL CHECKS PASS
=== zh_hecheng     [cmn] 中文语音合成                       RESULT: ALL CHECKS PASS
=== en_hello       [en]  hello world                       RESULT: ALL CHECKS PASS
=== en_sentence    [en]  synthetic speech from a chip      RESULT: ALL CHECKS PASS
=== ja_konnichiwa  [ja]  こんにちは                         RESULT: ALL CHECKS PASS
=== ja_sentence    [ja]  これはテストです                    RESULT: ALL CHECKS PASS
=== mixed          [txt] 你好世界/hello world/こんにちは（同一文件）  RESULT: ALL CHECKS PASS
```

| 示例 | 时长 | 峰值 | RMS | 音素序列 |
|---|---|---|---|---|
| 你好世界 | 1.28 s | −11.8 dBFS | −24.9 dBFS | `ni35 X'Au21 s.'i.51 tS;'iE51` |
| 中文语音合成 | 1.84 s | −12.1 | −25.6 | `ts.'ong55 w'u@35n j'y21 j'i55n X'o-35 ts.h'@35N` |
| hello world | 0.95 s | −10.5 | −25.8 | `h@l'oU w'3:ld` |
| synthetic speech from a chip | 2.33 s | −11.7 | −25.9 | 17 段 |
| こんにちは | 1.19 s | −14.1 | −25.9 | `k,onnit_s\'iha` |
| これはテストです | 2.13 s | −13.7 | −25.5 | 15 段 |
| 中英日混写 | 3.25 s | −10.6 | −25.6 | 46 个音素，三段各用自己声库 |

`wavcheck` 逐项验的是：不是静音、不削波、每段有能量、CSM 周期与期望吻合、每段
4 个共振峰在线、噪声段确实是宽带、相邻不同音素之间确实不同。

### 7.1 回归：ROM 路线没被破坏

`csm2vgm` 的 `csm_say_aiueo` 仍然 ALL CHECKS PASS。两条路线共用 `wavcheck`，
所以这一段改动必须两边都不破 —— 已验证。

---

## 8. `wavcheck` 为这条路线的扩展

CSM 从 ROM 表换成引擎驱动后，判决逻辑要跟上：

| 扩展 | 原因 |
|---|---|
| **CSV 第 24 列 `noise`** | 表示"本段含 ch7 噪声"（`0 = 无`，`n>0 = 周期档 n−1`）。`csm2vgm` 的 23 列 CSV 缺这一列时默认 0，向后兼容 |
| **噪声段不判周期性、不判共振峰** | 噪声是 LFSR 宽带，与 Timer A 的 F0 无关，谱本来就是平的 |
| **FFT 窗长按段长自适应** | 固定 4096 点在短段（不足 1000 样本）上一个窗都放不下，`AvgSpectrum` 返回全 0，于是"共振峰无对比度"的假失败 |
| **自相关窗 8→4→2.5 个周期递降** | 四声/三声整段跨 5 个半音，4 周期内周期已变 9%，相关掉到 0.35；退到 2.5 周期能保住 0.9 |
| **同音素相邻不判"必须不同"** | こんにちは 的 `n-n` 两次出现，本来就该一样 |
| **能量下限按段分档** | 纯噪声段（4×TL=127 + 噪声）按设计就比元音低 15…20 dB，用元音的 −45 dBFS 门槛会判成"没声音"；噪声段用 −60 dBFS |
| **有噪声的段分两类判** | 纯噪声段查 HF 占比（>0.010）；**浊擦音**（有共振峰帧 + 噪声混音，HF 只有 0.02）不查，只查有能量 |
| **静音块要有自己的 `phoneme_id`** | 否则"空隙 + 后一个音素"被当成同一段，量到的是后者的能量却按前者的 TL 判静音 |
| **CSV 第 25 列 `aux`** | `0 = 无附加激励`，`n>0 = 本段辅音**复用 ch0..ch3 的 CSM 载波**（`--cons csm`）`，值为段内四路 TL 均值+1 |
| **`aux>0` 的段照常判周期与共振峰** | 它的激励方式与元音**完全相同**（CSM 键控的正弦），只是 KC 换成 WAV 谱的四路中心、TL 带谱倾斜 |
| **`aux>0` 时跳过被压得太深的通道** | 谱倾斜会把某一路压到比最响的通道低 40 dB 以上（实测 `/θ/` 的 F1 到 TL 104），那一路在整段里就是噪声底，带内对比度没有意义 |
| **`aux>0` 的段用 −60 dBFS 能量下限** | 按 WAV 谱标定的辅音比元音低 ~11 dB，落在 −34…−40 是设计值 |
| **尾部可选列要先数逗号** | 23 列（`csm2vgm` 的 ROM 版）时 `end_flag` 就是最后一列；从后往前取两级会把 `end_flag(1)` 当 `noise=1`，把 ROM 的 `/a/` 误判成噪声段（`csm_say_ka_a` 就这么挂了） |

---

## 9. 中英日混写（`--txt`）

`--txt <file>` 把整份文本按**书写系统**切段，每段调一次 espeak-ng 用对的声库，
再把音素串用 `_|` 拼起来并加上 `(声库名)` 前缀（`ParsePhonemes` 见前缀就切表）：

| 段落 | 声库 | 理由 |
|---|---|---|
| 假名（U+3040…30FF） | `ja` | cmn 声库完全不认假名（会读成 `dZ'ap@ni:z` 这种拼音乱码） |
| 汉字（U+3400…9FFF） | `cmn`（`--lang ja` 时为 `ja`） | 中文要普通话读音，日文要汉字音读，靠 `--lang` 选 |
| 拉丁 | 主声库 | cmn 声库内部会自动切 `(en)` 子过程，英文读得对 |

**为什么不能只用一个声库**：`-v cmn` 读 `こんにちは` 得到
`_:(en)dZ'a55p@55ni:55z(cmn)@:22_| …`（把假名当拼音），`-v ja` 读 `你好`
得到 `_:(en)tS'aIni:z(ja)l'et@`（日语汉字音）。两者都错。

实测（`你好 hello 世界 こんにちは 你好` 同一行混写）：
```
  run [cmn ] 你好 
  run [cmn ] hello 
  run [cmn ] 世界 
  run [ja  ] こんにちは 
  run [cmn ] 你好
phonemes = (cmn)ni35X'Au214_| _| (cmn)(en)h@55l'oU55(cmn)_| _| (cmn)s.'i.51_| tS;'iE51_| _| (ja)k,onnit_s\'iha _| (cmn)ni35X'Au214_|
```
`unmatched=0`，`wavcheck` 全 PASS。

★ 一个必须记住的坑：**音素匹配要"本表优先"**。en 的 includes 链末端 base1 里有个
叫 `1` 的 **pause** 音素（code 17），而混写时 espeak 会给外文词的元音也挂上中文
声调数字（`h@44loU11`）。如果按"长名优先"平铺匹配，`11` 会被拆成两个 pause，
凭空插进几百毫秒静音。现在 `ParsePhonemes` 走四趟：
本表 → 本表 includes → 主表 → 主表 includes，`unmatched` 从 5 降到 0。

---

## 10. 命令速查

★ **v3 起主线是 `txt2vgm`**（完整的进程内合成：文本→VGM→WAV→自检），
完整说明见 [`TXT2VGM.md`](TXT2VGM.md)。下面保留 v1/v2 的复现命令。

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"     # 否则找不到 libz-1.dll

# 一次性：编译 espeak-ng（只需一次）
#   ★ 必须关掉 BUILD_SHARED_LIBS —— txt2vgm 要静态链 libespeak-ng.a
cd refs/espeak-ng
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DBUILD_SHARED_LIBS=OFF \
      -DUSE_MBROLA=OFF -DUSE_LIBPCAUDIO=OFF -DUSE_ASYNC=OFF -DUSE_SPEECHPLAYER=OFF
ninja -C build espeak-ng          # 只编主程序，tests 有 rmdir 的 Windows 编译错误
cd ../..

# 编本仓库的语音工具
ninja -C cli/build txt2vgm wavcheck

# ── v3：一个进程跑完 ────────────────────────────────────────────────
cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --voice cmn --text "你好世界" -o out/a.vgm --wav --check
cli/build/txt2vgm.exe --list-voices                       # 全部声音角色

# 声音角色 / 语速 / 词间隔
cli/build/txt2vgm.exe --data ... --voice cmn+f3 --text "你好世界" -o b.vgm
cli/build/txt2vgm.exe --data ... --voice cmn --speed 250 --text "你好世界" -o c.vgm
cli/build/txt2vgm.exe --data ... --voice cmn --wordgap 3 --text "你好世界" -o d.vgm

# 整套演示（noise+csm+voices+speed+wordgap，38 条全 PASS）
bash cli/tools/say4.sh

# ── v1/v2：从 git 历史取出来单独编（v3 改了源码，不能再直接编）──────
bash cli/tools/build_v1.sh        # v1 = 43e3221 之前（五度折线音高）
bash cli/tools/build_v2.sh        # v2 = a61eda9（espeak 语调/时长端口）

# 一条命令：两版 × 两种辅音模式 × 10 条
bash cli/tools/say3.sh

# 只跑一版
bash cli/tools/say3.sh v2           # 新版（语调/时长按 espeak 端口重算）
bash cli/tools/say3.sh v1           # 旧版（五度折线音高 + 帧长之和）

# 只跑一种辅音模式（默认两版都跑，末尾可加版本）
bash cli/tools/say3.sh noise v2     # ch7 的 LFSR 噪声（YM2151 独有，中文效果好）
bash cli/tools/say3.sh csm v2       # 复用 ch0..ch3 的 CSM 载波（ROM 做法，OPL/OPN 也能用）

# 三语自我介绍（out/speech/v2/{noise,csm}/intro_*）
bash cli/tools/say3.sh intro noise v2
bash cli/tools/say3.sh intro csm v2

# 单条：语言 文本 名字 模式 版本
bash cli/tools/say3.sh cmn "今天天气很好" tianqi noise v2
bash cli/tools/say3.sh en  "the quick brown fox" fox noise v2

# 文本文件（中/英/日 可混写在同一个文件里，按书写系统自动切声库）
bash cli/tools/say3.sh mix out/mix.txt mixed cmn noise v2
./cli/build/phoneme2csm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --lang cmn --txt out/mix.txt -o out/speech/v2/noise/mixed.vgm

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

## 11. 还差什么（诚实清单）

1. ~~英语/日语的语调只是近似~~ —— v2 已按 `CalcPitches()` + `intonations` 数据端口
   （见 [`ESPEAK-INTONATION-PORT.md`](ESPEAK-INTONATION-PORT.md)）；v3 起停顿与语调类型
   直接从 `espeak_TextToPhonemesWithTerminator()` 的 terminator 位域读，不再靠标点猜。
   仍缺的是 `stresslevel == 6` 的多语调组切分与 `head_extend` 溢出处理（见该文 §5.3）。
2. **爆破音只有噪声 burst**，没有真实的闭塞-破裂时序（espeak 的 WAV 里本来有）。
3. **鼻音没有反共振零点** —— 芯片限制，`m/n/ŋ` 只能近似成低 F1 元音。
4. **共振峰只有半音网格**（±24 音分），`/u/→/i/` 这类细滑音做不了。
5. **只用了 4 路共振峰 + 1 路噪声**。引擎评估 §1.1 已证明 CSM 能键控 8 个通道，
   扩到 7 路共振峰 + 1 路噪声是明确的下一步。
6. **GB2312 之外的生僻字**依赖 espeak-ng 自己的分词，本工具不介入。
7. **浊擦音（`s.`）的噪声层现在是"整段"，不是 espeak 那种与嗓音实时混音**。
   espeak 用 `addWav` 把 WAV 只混 15% 进共振峰（`wavegen.c:1142`），我们只有
   一个噪声发生器，做不到逐样本混音。
8. **噪声的"比值"是 11 dB 的整体平移**，不是逐音素精算。espeak 里 `s`/`f`/`T`
   各自的绝对电平差 10 dB 以上（实测 rms 0.020/0.006/0.008），我们现在保住了
   它们相互的比值（因为都来自各自 WAV 的 rms），但整体平移量是经验值。
9. **`--cons csm` 的辅音不是真噪声**。ROM 用的是四路正弦载波（辅音轨 = 被抬高、
   被压轻的共振峰），所以 /s/ 听感是"嘶声的谐波版"，不是白噪声。这是芯片
   与 ROM 的共同限制，不是实现缺陷：`--cons noise` 才是真正的宽带 /s/。
10. **`--cons csm` 的四路布点只取 e10…e90**。`/s/` 的 e90 到 6 kHz，而 KC 上限
    4.19 kHz，所以第四路会被夹在 4.19 kHz；更高那一截做不出来。
11. **`--cons csm` 的滑音只有尾 40%**。ROM 的 `/sa/` 用了 10/17 帧、`/chi/` 用 4/13 帧
    做整段轨迹，而且 F1 走的是"抬高后回落"的折线；我们现在是从谱中心直线滑到
    下一段第一帧，没有中段拐点。
12. **`--cons csm` 的电平常数 `kCsmLevelRef = −7.4 dB` 是拟合值**。它来自已有成品的
    178 个元音段（固定斜率 1），换芯片时钟或改 formant-gain 后需要重测。
13. **`--cons csm` 没做声调下的 KC 微调**。ROM 的辅音帧 KC 与 F0 无关（KC 是谱中心），
    而我们的四路 KC 也照此处理；但 `/chi/` 那种"F1 抬到 554 Hz 再落回 277"的
    中段折线没有实现，只有终点对齐。

---

## 12. 许可证边界

本仓库是 MIT。espeak-ng 是 **GPL-3.0**。v1/v2 的边界是干净的：

- **当外部命令行工具调用**（`espeak-ng.exe ... -x`，读它的**文本输出**）；
- **只读它编译出来的数据文件**（`phontab/phonindex/phondata`），布局来自源码但代码全部自写。

`refs/espeak-ng/` 是独立的上游仓库（自带 `.git`，`.gitignore` 整体排除），
v1/v2 的 `phoneme2csm` / `espk_dump` 一行 espeak-ng 代码都没链。

★★ **v3 改变了这一点**：`txt2vgm` 直接静态链 `libespeak-ng.a` —— 为了让停顿时长
与语调类型能从 `espeak_TextToPhonemesWithTerminator()` 的 terminator 位域里读出来，
而不是回原文按标点猜。因此 **`txt2vgm.exe` 这个可执行文件整体落在 GPL-3.0 下**，
分发时要一并提供源码。仓库本来就已经链了 Furnace 的 `instrument.cpp`（GPL-2.0+），
整体口径没变，但"语音工具完全没链 GPL 代码"这句话从 v3 起不再成立。
详见 [`TXT2VGM.md`](TXT2VGM.md) §10。

不想链的话：`--phonemes` 仍然可以直接吃 `espeak-ng.exe -q -x` 的输出，
只是会丢掉 terminator 里的停顿/语调信息（退回 `ClausePauses()` 的标点推断）。
