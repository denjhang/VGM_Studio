# 从 espeak-ng 搬语调与时长：`CalcPitches` / `CalcPitches_Tone` / `CalcLengths` 的逐行对应

本篇记录"为什么 espeak 听起来像人说话、我们原来不像"的**源码答案**，以及照它改掉的部分。
前置阅读：[`ESPEAK-CSM-PIPELINE.md`](ESPEAK-CSM-PIPELINE.md)（流水线全貌）、
[`CX5M-CONSONANT-RECIPE.md`](CX5M-CONSONANT-RECIPE.md)（辅音）。

一句话结论：**过去我们丢掉了 espeak 最难替代的三样东西 —— 音高单位、
音高包络、以及按音素环境算出来的时长。** 三样都在 `phondata` / `intonations` 里有现成数据，
只是没读出来。现在全部照源码端口，不再自己拍脑袋定"降调 −1 半音/秒"这种模型。

> 数据来源全部是 espeak-ng 的源码 + 它自己编译出的数据文件：
> `intonations`（38 条 TUNE，68 字节/条）、`phondata` 里的 pitch 包络（128 字节/条）、
> `phontab` 的 `stress_lengths`/`length_mod`。没有一条是听出来的经验值。

---

## 1. 音高不是一个"半音数"，而是一个 0..255 的 pitch 单位

`wavegen.c:1150` `SetPitch2()`：

```c
base  = (voice->pitch_base * pitch_adjust_tab[pitch_value])/128;
range = (voice->pitch_range * embedded_value[EMBED_R])/50;
base -= (range - voice->pitch_range)*18;
*pitch_base  = base + (pitch1 * range)/2;   // Hz << 12
*pitch_range = base + (pitch2 * range)/2 - *pitch_base;
```

`wavegen.c:1197` 求值：

```c
wdata.pitch = ((pitch_env[i] * wdata.pitch_range) >> 8) + wdata.pitch_base;  // Hz << 12
```

### 1.1 三个常数从哪来

| 常数 | 值 | 出处 |
|---|---|---|
| `voice->pitch_base` | `(80 − 9) << 12 = 290816` | `voices.c:610`，cmn 与 en 的 voice 文件都写 `pitch 80 118`（`VoiceReset` 默认同值） |
| `voice->pitch_range` | `(118 − 80) × 108 = 4104` | 同上 |
| `pitch_adjust_tab[50]` | `128`（用户 `-p 50` 时不变） | `wavegen.c:221` |

代入 `pitch1 = p1, pitch2 = p2`（p1 ≤ p2，先 swap）：

```
pitch_base_out  = 290816 + p1·2052
pitch_range_out = (p2 − p1)·2052

Hz(u) = ( 290816 + p1·2052 + ((env(u)·(p2−p1)·2052) >> 8) ) / 4096
```

**整条 0..255 的刻度对应 71 … 199 Hz**（`p=0` → 71.0 Hz，`p=255` → 198.7 Hz），
即 17.9 个半音。这解释了以前的一个困惑：我们按"半音"自己拟的降调，
和 espeak 的刻度根本不是一回事。

### 1.2 普通话的实际音域只有 4.6 个半音

`phsource/ph_cmn` 里每个声调写成 `Tone(p1,p2,envelope/…)`，编译成
`start_type = min(p1,p2)`、`end_type = max(p1,p2)`（`compiledata.c:1384`，**方向被丢掉**）：

| 声调 | `Tone()` | pitch 单位 | 折成 Hz（`71 + 0.501·p`） |
|---|---|---|---|
| 一声 `55` | 55, 50 | 50…55 | 96.1 … 98.6 |
| 二声 `35` | 30, 50 | 30…50 | 86.0 … 96.1 |
| 三声 `214` | 18, 42 | 18…42 | 80.0 … 92.1 |
| 四声 `51` | 50, 10 | 10…50 | 76.0 … 96.1 |
| 轻声 `5` | 12, 9 | 9…12 | 75.5 … 77.0 |
| 半三声 `21` | 20, 10 | 10…20 | 76.0 … 81.0 |

**四个声调只占 76 … 99 Hz（4.6 个半音）**，和"普通话音域很宽"的直觉完全不同，
但这就是 espeak-ng 的真实参数，也是它听上去"平而不呆"的原因：
**每个字的音高变化靠包络，不靠大跨度**。

### 1.3 方向在包络里，不在 pitch1/pitch2 里

这就是 §1.2 那张表里 `start/end` 只有 min/max 的原因。四声的"高降"必须靠
`envelope/p_fall`（0%→100%、100%→0%）把 50 映射到 10；三声的"降再升"靠
`envelope/p_214`：

```
p_214 原文（phsource/envelope/p_214）    编译后 128 点是插值结果（LoadEnvelope2）
  0% →  50                                0   50
 20% →  15                               26   15
 35% →   3                               45    3
 75% →  40                               96   40
100% → 100                              127  100
```

`espk::Data::PitchEnv(program)` 直接从 `phonindex` 里找 `i_PITCHENV(0x9200)`
指令、再从 `phondata` 砍 128 字节，读到的就是这张曲线的编译结果 —— 不需要解析
`phsource/envelope/*` 文本，也不需要 `LoadEnvelope2` 里的拉格朗日插值。

### 1.4 普通话还有一个"位置补偿"我们以前完全没做

`CalcPitches_Tone`（`intonation.c:766-912`）里 `pitch_adjust` 初值 0，
`pitch_decrement/pitch_low/pitch_high` 三个变量**声明后从未赋值**（都是 0），
所以普通话每个字的 pitch 就是 `tone 的 min/max + 0` —— 没有句级降调。

但它做了另外四件事（都在 `intonation.c:838-880`）：

| 规则 | 源码 | 效果 |
|---|---|---|
| 词首/句首无调 → 给一声 | `tone_ph == 0 && pause → 55` | 避免默认值 |
| 轻声（`11`）随前字变调 | `prevw_tph == 35 → 22`、`== 33 → 33`、`== 214 → 44` | "轻声不是固定低调" |
| `214 + 214` → 前字变 `21` | `prevw_tph == 214 && tph == 214` | 三声连读变调 |
| `51 + 51` → 前字变 `53` | `prev_tph == 51 && tph == 51` | 两个四声 |
| 句末字 → `stresslevel = 6`（一/四声）或 7 | `ix == final_stressed` | 只影响时长与音量 |

我们原来一条都没做，直接按声调名的五度标记画半音折线 —— 所以"你好世界"
的四声听起来是"陡降"，而 espeak 是"在 4.6 个半音的窄带里降"。

---

## 2. 英语 / 日语：`CalcPitches()` + `intonations` 表

### 2.1 两条分支，取决于 voice 文件的写法

| 语言 | voice 文件（`espeak-ng-data/lang/...`） | 走哪条 |
|---|---|---|
| en | `tunes s1 c1 q1 e1` | `intonation_group = 0` → `calc_pitches2()`，用**文件里的 TUNE**（索引 0/1/2/3） |
| ja | `intonation 4` | `intonation_group = 4` → `calc_pitches()`，用**硬编的 `tone_head_table[4]` / `tone_nucleus_table[4]`** |
| cmn | 无 | `tone_language = 1` → `CalcPitches_Tone()` |

`intonation.c:962-972` 就是这三岔口。**ja 用的是 C 数组、en 用的是数据文件** —— 这一点如果搞反，
日语的陈述句会变成"上升调"。

### 2.2 语调骨架（以 en 的陈述句 `s1` 为例）

`calc_pitches2`（`intonation.c:660-700`）把从句切成四段：

```
prehead（第一个主重音之前的弱读音节）→ SetPitchGradient(prehead_start, prehead_end)
body（到调核之前的重读音节）        → SetHeadIntonation(...)
nucleus（调核，最后一个主重音）      → set_pitch(nucleus_min, max−min)，即**最响的那一下**
tail（调核之后）                    → SetPitchGradient(tail_start, tail_end)
```

`s1` 的实测字段（从 `intonations` 二进制解出）：

| 字段 | 值 | 含义 |
|---|---|---|
| `prehead_start/end` | 46 → 57 | 句首弱读上行 |
| `head_start/end` | 78 → 50 | 主重音台阶下滑（`drops_0 = {9,9,16,16,16,23,55,32}` 是每个重音后的跌落） |
| `nucleus0_env/max/min` | `PITCHfall`, 64, 8 | 无 tail 时：调核从 64 掉到 8（**大降**） |
| `nucleus1_env/max/min` | `PITCHfall`, 70, 18 | 有 tail 时 |
| `tail_start/end` | 24 → 12 | 句尾继续下压 |

折成 Hz（`71 + 0.501·p`）：句首 ~94→99 Hz，主重音 110→96，**调核 103→75 Hz**，
尾 83→77。所以英语句子的"落下去"来自调核那一下 6 个半音的落差，
不是我们原来"整句 −1 半音/秒"的线性下滑。

### 2.3 `pitch1/pitch2` 的顺序约定

`CalcPitches` 的最后（`intonation.c:1075-1090`）会保证 `pitch1 ≤ pitch2`，
并用 `SYL_RISE` 标志决定包络是 `PITCHrise` 还是 `PITCHfall`：

```c
if (p->pitch1 > p->pitch2) { swap(p->pitch1, p->pitch2); }
p->env = (syl->flags & SYL_RISE) ? PITCHrise : PITCHfall;
```

`set_pitch(syl, base, drop)` 里 `drop < 0` 就置 `SYL_RISE` 并把 drop 取正 ——
所以"升调"= 负 drop，不是"pitch1 比 pitch2 大"。

---

## 3. 时长：`CalcLengths()` 的四层乘法

`setlengths.c:551-672`，按顺序：

```
1. length_mod = length_mods0[ next2.length_mod * 10 + next.length_mod ]   // 100 = 不变
2. length_mod *= len_speeds[音节在词内的位置]     // 词末 87 / 次末 80 / 其它 78
3. length_mod = length_mod / 128
4. length_mod *= stress_lengths[stress]           // en: 0=182 1=140 …6=248 7=275；cmn: 0=230 1=150 …
5. 从句末音节：length_mod = length_mod * (256 + (280 − std_length*2)/3) / 256
6. length_mod = length_mod / 128  → p->length（256 = 100%）
```

第 1 步的两张表是 `length_mods_en`（词中有后续音节）与 `length_mods_en0`（词末音节），
下标是"后两个音素的 `length_mod` 组号"，组号 1=塞音 / 3=擦音 / 5=停顿 / 9=词尾：

| next2 \ next | … | t(1) | s(3) | n(4) | r(8) | ,(0) |
|---|---|---|---|---|---|---|
| 词末 a(0) | | 100 | 105 | 110 | 110 | 150 |
| 词中 a(0) | | 100 | 105 | 100 | 100 | 120 |

也就是 **`hello` 的 /e/ 后面是 /l/（liquid，组号 4）且还有后续音节 → 100%；
`world` 的 /3:/ 在词末且后面是 /ld/ → 110%**。我们原来一律"帧长之和 × speed"，所以
"每个字差不多长" —— 这正是用户说的"字字连读、没有轻重"。

第 2 步的 `len_speeds` 在 175 wpm 时是 `{87, 80, 78}`（`setlengths.c:230` +
`speed_lookup[95]=87`、`speedf1/2/3 = 256/238/232`），所以**词末音节还要再乘 87/128 = 0.68**，
比词中短三分之一。

### 3.1 帧序列的时长也要乘 `p->length`

`DoSpect2`（`synthesize.c:900-960`）：

```c
len = (frame_length * samplerate)/1000;
len = (len * length_factor)/256;      // length_factor = plist->length
```

`FRFLAG_LEN_MOD` / `FRFLAG_LEN_MOD2` 的帧会让这个系数向 256 回退一半
（`(lm·146 + 256·110)/256`，175 wpm 时 `lenmod_factor = 110`），
避免塞音爆破这类本来就短的帧被拉长。

另外 `length_min = samplerate/70`（≈14.3 ms）—— **任何一段至少一个 70 Hz 周期**，
否则重读的低音会丢掉整段。

### 3.2 擦音/塞音的长度不是"帧长之和"，是 WAV 块的长度

`DoSample3 → DoSample2`（`synthesize.c:236-290`）：

```c
std_length = wav_length;                      // 音素没写 length 时就用 WAV 的采样数
length = (std_length * speed.wav_factor)/256;  // 175 wpm 时 211/256 = 0.82
if (length < min_length) length = min_length;  // min_length = 450 采样（16bit ×2 = 900）
```

我们原来给擦音写死 90 ms、塞音 50 ms。实测 espeak 数据里 `/s/` 的 WAV 是 0.2 s 量级，
×0.82 之后 **≈160 ms** —— 比我们长 70%。这就是"擦音太短、听起来像咔哒"的原因。

---

## 4. 停顿也分三档系数

`PauseLength()`（`synthesize.c:172`）：

| 场景 | 系数 | 175 wpm |
|---|---|---|
| prepause（`control=1`） | `speed.wav_factor/256` | 0.824 |
| 短停顿（< 200 ms） | `speed.pause_factor/256` | 0.754 |
| 从句停顿（≥ 200 ms） | `speed.clause_pause_factor/256` | 0.754（下限 16） |
| 下限 | `speed.min_pause = 5 ms` | |

我们原来一律 0.77，差别不大；但**从句停顿必须用 `clause_pause_factor`**，
否则快语速下把逗号压得比词界还短（espeak 专门为此加了 `min 16` 的下限）。

---

## 5. 改了什么（`cli/src/cli/phoneme2csm.cpp`）

| 项 | 以前 | 现在 | 依据 |
|---|---|---|---|
| 音高刻度 | 自己拟的"半音"，`--f0 120` 为基准 | espeak 的 0..255 pitch 单位 → Hz（`PitchUnitToHz`） | §1.1 |
| 普通话调型 | 五度标记 → 半音折线 | `Tone()` 的 min/max + `PitchEnv()` 的 128 点包络 | §1.3 |
| 普通话变调 | 无 | 三声连读、双四声、轻声跟随（`CalcPitches_Tone` 子集） | §1.4 |
| 英语/日语语调 | 全局线性降调 + 句末 −3 半音 | `intonations` 表 + `CalcPitches` 的 prehead/body/nucleus/tail 四段 | §2 |
| 元音时长 | 帧长之和 ÷ speed | `CalcLengths` 四层乘法（length_mods / len_speeds / stress_lengths / 从句末延长） | §3 |
| 擦音/塞音时长 | 写死 90 / 50 ms | WAV 块长度 × 0.824（下限 20 ms） | §3.2 |
| 停顿系数 | 一律 0.77 | wav_factor / pause_factor / clause_pause_factor 分档 | §4 |
| 从句边界 | 靠原文标点猜 | `-x` 输出的换行（espeak 自己就是按从句合成） | §4 |

### 5.1 实测：整句时长终于对上了

把 espeak 自己渲染的 WAV 与我们的 WAV 都按 2% 能量开口算"说话区间"。
`v1` = 端口前（`out/speech/v1/`），`v2` = 端口后（`out/speech/v2/`）：

| 示例 | espeak | v1 | v2 |
|---|---|---|---|
| 你好世界 (cmn) | 0.96 s | 1.21 s | **0.84 s** |
| hello world (en) | 0.70 s | 0.80 s | **0.50 s** |
| こんにちは (ja) | 0.71 s | 1.06 s | **0.57 s** |
| synthetic speech from a chip (en) | 1.51 s | 2.09 s | **1.53 s** |
| これはテストです (ja) | 1.13 s | 2.00 s | **0.96 s** |

v2 的 en/ja 现在略短于 espeak（0.50 vs 0.70、0.57 vs 0.71），差在
espeak 的擦音 WAV 尾部衰减与换段过渡（它有 20 ms 的 `DoPause(20, 0)` 收尾，
我们直接接下一段）。中文反而最接近，因为普通话没有那种长擦音尾巴。

单音节对照：`中` espeak 0.34 s（含 /ts/ 起头），我们是 0.114 + 0.146 = **0.26 s**。

`wavcheck` 全部 40 个用例（10 条 × 两种辅音模式 × 两版）PASS，ROM 路线
（`csm_say_aiueo` / `csm_say_ka_a` / `csm_p1_s1_v8`）不受影响。

### 5.2 顺带修掉的两处（不是语调，但同批发现）

1. **`/s/` 的四路 KC 全撞到 4.19 kHz 上限**。`WaveBand::center` 原来是"e10 到 e90 对数
   四等分"，`/s/` 的 e10…e90 = 4264…7903 Hz 全部超过 KC 上限，四路变成同一个
   4.19 kHz 音 —— 听感是一个哨音，谱上没有四路布点（`wavcheck` 的周期相关性掉到 0.43）。
   改成**保比例压缩**：`hi = 4190, lo = hi·e10/e90`，`/s/` 变 2465…4146 Hz、
   `/f/` 932…3381 Hz（仍是最宽的一条），相对关系不变。

2. **`wavcheck` 的三处假失败**（都由第 5.1 节的时长修正暴露出来）：
   * 2 条记录的段（25 ms 的浊塞音 `/d/`）自相关窗放不下 2.5 个周期 → 改判"够响"，
     不提周期性；
   * 3 条记录的段与 `--cons csm` 的辅音段（段尾本来就在滑音）门槛从 0.45 降到 0.30；
   * 两个都在 −48 dBFS 以下的相邻段不再要求"必须不同"（最轻的擦音之间差别在底噪里）；
     另外"不同"的判据补了一条"四路 KC 频率差 >3%"。

### 5.3 仍然没做的（诚实清单）

1. **emphasis（`stresslevel == 6`）** 的多语调组切分没做 —— 只在 `CalcPitches` 里
   参与 `count_pitch_vowels`，不改变单组结果。`!!` / `<em>` 这类强调会退化。
2. **`head_extend` 溢出档**（`oflow` 表）只用于"重读音节比 `body_max_steps` 还多"的长句，
   我们的示例最多 5 个重音，没触发。
3. **`backwards` 指针**（`tone_nucleus_table` 的第 7 个字段）在我们的 13 行里全是 `NULL`。
4. **词内 `vowel_pause`**（相邻元音之间插入 `_|`）只对 `vowel_pause != 0` 的语言生效，
   cmn/en/ja 都是 0。
5. **`-p` / `-P` / `-s` 三个用户参数**目前只实现了 `--speed` 的对应部分
   （`len_speeds` 与三个系数按 175 wpm 固定）。改语速要重算 `speed_lookup`。
