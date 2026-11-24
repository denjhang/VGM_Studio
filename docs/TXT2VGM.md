# TXT2VGM —— 完整的文本 → CSM 语音 VGM 合成器

> 2026-11-19（v4 更新）。`cli/src/cli/txt2vgm.cpp` 把原来"三步外部命令"的流程收成一个进程：
> 文本进、VGM 出，中途不 fork 任何外部程序，也不需要临时 `.bat` / 临时 txt。
> 同时补上了**声音角色**（espeak 的 voice 变体）与**语速 / 词间隔 / 通道数**这几个一直缺的参数。
>
> **v4 相对 v3 的改动**（全部来自试听反馈）：
> 默认语速 175 → **120 wpm**；ch7 噪声整体**减半**（−11 → −17 dB，与 CSM 辅音电平解耦）；
> `--wordgap` 改 **10 ms/单位**且不再乘 `wav_factor`；输出**文件名带朗读文本**；
> 新增 **`--channels 4|8`**（8 通道会强制关噪声 —— 噪声占 ch7 的 C2）。
>
> **v5（2026-11-19 晚）**：`--wordgap` 的 v4 版本实测"三档听起来全都一样"
> （10 ms/单位只让整句差 5~6%），定为 **30 ms/单位**；但用户澄清真正想要的是
> "**每一个字**加间隔"，于是新增 **`--syllable-gap MS`**（按音节插停顿，
> 只对声调语言生效，见 §5.2.1）。`--wordgap` 保持原语义（只认 espeak 的词边界）。
> `noise/` 与语速 ✅ 已通过试听。
>
> **v6 听感定稿（2026-11-19）**：用户听完全部演示后确认
> **"ch8 依旧是质量最好，其他功能还算有效"**。所以当前推荐参数是
> **`--channels 8`（中文再加 `--syllable-gap 90`）**，见 §5.2.2；
> 成品在 `out/speech/v3/recommended/{,ch8}/`。
>
> **v7 三芯片（2026-11-24）**：新增 **`--chip opm|opn|opl`**，同一句文本可分别出
> YM2151 / YM2203 / YM3812 的 VGM（见 §5.5）。YM2151 路径**逐字节不变**（v3 定稿
> 当锚点，`cli/tools/say5.sh` 守着）；YM2203/3812 用内置 ymfm 渲染 + 同一份
> `SpeechCheck`。产物 `out/speech/v4/{opm,opn,opl}/` 各 6 条全 PASS。
>
> **v8 OPL3 软件 CSM（2026-11-24）**：新增 **`--chip opl3`（YMF262）**。OPL3 的
> `0x08` bit7 是死位（OPL1/OPL2 有效，实测见 `docs/CHIP-OPL-CSM.md` §9.1），
> 所以这条路径改成**软件逐通道重触发**（每 1/F0 秒 key-off→key-on）。
> 好处是**语音只占 ch0..3，其余 14 个通道放 BGM** —— 实测语音共振峰只动 ±1.2 dB，
> 音乐在停顿段内清晰可闻。附带 `--music` 开关在 ch9 叠一条五声音阶做对照，
> 产物 `out/speech/v5/opl3/`（`cli/tools/say6.sh` 出 12 条全 PASS，
> `python cli/tools/opl3csm/opl3check.py` 量三条硬指标）。

## 1. 为什么改

v2 之前的流程是这样的（`say3.sh`）：

```
写 out/espeak/_tmp_in.txt
写 out/espeak/_run_espeak.bat
system("call _run_espeak.bat")        ← cmd.exe 再拉起 espeak-ng.exe
读回 out/espeak/_tmp_out.txt           ← 只有音素串，停顿/语调要回原文猜
写 .vgm
refs/libvgm/build/bin/vgm2wav.exe      ← 再 fork 一次
cli/build/wavcheck.exe                 ← 再 fork 一次
```

四个问题：

1. **脆**。路径要反斜杠、整条命令不能以引号开头（`cmd /c "prog" args > out` 会吃掉首尾引号），
   这两个坑都得靠"写 .bat 再 call"绕过去。
2. **丢信息**。`-x` 的输出只有音素串，**每个从句停多久、是陈述还是疑问**都拿不到，
   只能回原文按标点猜（`ClausePauses()` 就是这么来的，遇到 `。` 之外的终止符就猜错）。
3. **不能换声音**。espeak 的"声音角色"是 **voice 文件**（`lang/*` + `voices/!v/*`），
   里面是 pitch / formant / stressAmp / intonation / tunes。原来只传语言名，
   等于永远用默认的"低沉男声"。
4. **改不了语速**。三个停顿系数（`pause_factor` / `wav_factor` / `clause_pause_factor`）
   和 `len_speeds` 都是按 175 wpm 写死的常量。

现在：`txt2vgm` 直链 `libespeak-ng.a`（静态库，`BUILD_SHARED_LIBS=OFF` 编出来的）
+ `libvgm` 的内存渲染，一次调用跑完全部。

## 2. 命令行

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"      # libz-1.dll

# 最基本
cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --voice cmn --text "你好世界" -o out/a.vgm

# 女声 + 快一点 + 字间留空 + 顺手出 WAV 并自检
cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --voice cmn+f3 --text "你好世界" --speed 220 --wordgap 2 \
    -o out/b.vgm --check

# 8 通道（拿到 F5/F6 两条额外谐波；噪声自动关闭，辅音改用 CSM 载波）
cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data \
    --voice cmn --text "你好世界" --channels 8 -o out/c.vgm --check

# 看有哪些声音角色
cli/build/txt2vgm.exe --list-voices
```

输出文件名默认带朗读文本：上面第一条实际写出 `out/a_你好世界.vgm`
（同名 `.csv`；加 `--wav` 时 `.wav` 也同名）。`--no-tag` 可关掉。

| 参数 | 含义 | 默认 |
|---|---|---|
| `--data DIR` | espeak-ng-data 目录 | `refs/espeak-ng/build/espeak-ng-data` |
| `--chip NAME` | **目标芯片**：`opm`（`ym2151`）/ `opn`（`ym2203`）/ `opl`（`ym3812`）/ `opl3`（`ymf262`），见 §5.5 | `opm` |
| `--music` | 只在 `--chip opl3` 有效：在 bank-1 的 ch9 叠一条五声音阶，用来证明语音只占 ch0..3 | 关 |
| `--chip-clock HZ` | 覆盖芯片主时钟 | 随 `--chip` |
| `--voice NAME` | **声音角色**：语言或「语言+变体」（`cmn` / `en+f3` / `ja+anika`） | `cmn` |
| `--list-voices` | 列出 `voices/!v/*` 里全部变体 | — |
| `--text "…"` | 命令行文本（UTF-8） | — |
| `--txt FILE`, `-f` | 文本文件，可中英日混写 | — |
| `--phonemes "…"` | 直接给音素串（调试用，跳过文本前端） | — |
| `--speed WPM`, `-s` | 语速，每分钟词数 | **120** |
| `--wordgap N`, `-g` | 词/字之间额外停顿，**1 单位 = 30 ms**（见 §5.2） | 0 |
| `--syllable-gap MS` | **音节**之间插静音，单位毫秒，只对声调语言生效（见 §5.2.1） | 0 |
| `--pitch P`, `-p` | 音高 0..99（50 = 原音高） | 50 |
| `--range R`, `-R` | 音域 0..99（50 = 原音域） | 50 |
| `--cons noise\|csm\|off` | 辅音激励方式 | noise |
| `--channels 4\|8`, `-c` | 共振峰通道数（8 时自动关噪声，见 §5.3）；非 OPM 芯片自动改 | 4 |
| `--formant-gain N` | 共振峰 → TL 整体偏置 | 8 |
| `--f0 HZ` | 拿不到音高包络时的兜底基频 | 120 |
| `-o FILE` | 输出 VGM（同时写同名 `.csv`） | — |
| `--no-tag` | 输出文件名**不**拼朗读文本（默认拼，见 §5.4） | 关 |
| `--wav` | 再用 libvgm 渲染一份 `.wav` | 关 |
| `--check` | 渲染后跑自检（隐含 `--wav`），失败退出码 1 | 关 |
| `--verbose`, `-V` | 打印每个音素段 | 关 |

`--lang` / `-v` 是 `--voice` 的别名，旧脚本不用改。

## 3. 声音角色怎么来的

espeak 的 voice 是**两层文件**（`voices.c:414-720`）：

```
espeak-ng-data/lang/<语系>/<语言>        base voice：phonemes / dictionary / pitch / tunes / intonation
espeak-ng-data/voices/!v/<变体名>        变体：pitch / formant / stressAmp / stressLength / flutter …
```

`--voice cmn+f3` 就是"读 `lang/sit/cmn`，再读 `voices/!v/f3` 覆盖 `voice_t`"。
`espeak_voice.h` 逐条照搬解析：

| voice 行 | 作用 | 源码 |
|---|---|---|
| `pitch a b` | `pitch_base=(a−9)<<12`、`pitch_range=(b−a)*108` | `voices.c:604-614` |
| `formant n f h w [add]` | `freq=f*2.56`、`height=h*2.56`、`width=w*2.56` | `voices.c:329-357` |
| `stressAmp / stressLength / stressAdd` | 换掉 `stress_amps[]` / `stress_lengths[]` | `langopts.c:106-145` |
| `intonation N` | `punct_to_tone[N]` 那一行（N 的 bit0-7） | `langopts.c:67-74` |
| `tunes s1 c1 q1 e1` | 按**名字**去 `intonations` 文件里查记录号 | `langopts.c:153-170` |
| `speed N` | 语速百分比 | `voices.c:670-673` |
| `consonants a b` | 辅音整体幅度 | `voices.c:680-682` |

数字写法也认：`+1..+5` = `m1..m5`（男），`+11..+15` = `f1..f5`（女，`voices.c:807-812`）。

**共振峰缩放**（`wavegen.c:1261-1274`）：
```
freq   = ffreq  * freq_x256/256 + freqadd
height = fheight * height_x256/256
```
`height` 的默认值不是统一 256，而是 `default_heights[]*2 = {260,256,240,232,200,200,256,256}`
（`voices.c:261` + `301-303`）—— 所以 100% 是相对这张表算的。

**音高**（`wavegen.c:1150-1177`，`SetPitch2`）：
```
base  = pitch_base * pitch_adjust_tab[p]/128        ← -p 参数
range = pitch_range * R/50                          ← --range 参数
base -= (range - pitch_range)*18
Hz = (env·(p1 + (p2−p1)·v/256)·range/2 + base) / 4096
```
默认（`pitch 80 118`、`-p 50 -R 50`）给出 **71…199 Hz**；`f3` 的 `pitch 140 240`
给出 **131…467 Hz**。

实测同一句 `你好世界`：

| voice | pitch 范围 | 音高 | 自检 |
|---|---|---|---|
| `cmn` | 80..118 | 71..199 Hz | PASS |
| `cmn+m1` | 75..109 | 56..190 Hz | PASS |
| `cmn+f1` | 140..200 | 111..361 Hz | PASS |
| `cmn+f3` | 140..240 | 131..467 Hz | PASS |
| `cmn+anika` | 200..300 | 191..527 Hz | PASS |

> ⚠ 第一次实现时只搬了 pitch、没搬 formant，结果六个变体的音高不同但**音色一样**
> —— 用户要听的是"不同的人"，不是"同一个人升降调"。补上 `formant` 缩放才对。

## 4. 文本前端（进程内）

`espeak_phonemize.h` 里包了三个 API：

```cpp
espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 0, <espeak-ng-data 的父目录>, espeakINITIALIZE_DONT_EXIT);
espeak_SetVoiceByName("cmn+f3");
espeak_SetParameter(espeakRATE|PITCH|RANGE|WORDGAP, …);
espeak_TextToPhonemesWithTerminator(&p, espeakCHARS_UTF8, espeakPHONEMES_SHOW, &term);
```

第三个是**关键**：它一次翻一个从句，`term` 是 `translate.h:211-243` 的位域——

```
bits 0-11  pause（×10 ms；CLAUSE_PAUSE_LONG 位 0x00800000 时再 ×32）
bits 12-14 intonation（0 陈述 / 1 逗号 / 2 疑问 / 3 感叹 / 4 无）
bits 16-19 type（0 none / 4 clause / 8 sentence）
```

于是**停顿时长和语调类型不用再猜**。原来 `ClausePauses()` 是回原文找标点、
按 `CLAUSE_*` 的常量硬算，遇到 `…` `——` 或者分句方式不同就错；现在直接用 espeak 给的。

混写（`--txt`）仍然按书写系统切段（假名→ja、汉字→cmn、拉丁→主声库），
但变体后缀会跟着传到每一段（`cmn+f3` → `ja+f3`），否则切段之后女声就没了。

## 5. 语速与词间隔

### 5.1 `--speed`

`espeak_voice.h` 把 `SetSpeed()`（`setlengths.c:140-280`）整个端口过来：

```
x = speed_lookup[wpm−80]                       ← 80..359
len_speeds[k] = x * {256,238,232}[k] / 256     ← 词末/词中/其它音节
wav_factor        = 110 + 150*s1/128           ← wpm >= 170
pause_factor      = 256*s1/115
clause_pause_factor = max(pause_factor, 16)
```

实测 `你好世界`：

| wpm | len_speeds | wav | pause | 时长 |
|---|---|---|---|---|
| **120（默认）** | 158/146/143 | 1.105 | 1.371 | 1.32 s |
| 175 | 87/80/78 | 0.824 | 0.754 | 0.90 s |
| 250 | 41/38/37 | 0.617 | 0.355 | 0.61 s |
| 350 | 10/9/9 | 0.473 | 0.086 | 0.48 s |

> ⚠ `speed_lookup` 的注释是"**每行第一个 wpm**"（`87,86,85,84,83, // 175`），
> 175 wpm 取到的是这一行的**第一格** 87，不是 218。读错会让整句长 2.5 倍。

**默认值是 120**：175 那一版试听反馈是"语速太快了"，120 wpm 下每个字的
元音长度系数从 87 抬到 158（≈1.8 倍），词末停顿也从 0.75 抬到 1.37，
听感接近正常语速的朗读。

### 5.2 `--wordgap`

espeak 的 `-g` 只在 `option_wordgap > 0` 时生效，做法是
`phlist.length = option_wordgap*14`（`phonemelist.c:476`，单位是 mS/2 ⇒ 7 ms/单位），
而它自己的手册写的是 "units of 10mS"。

★ **v5 定为 30 ms/单位**，且不乘 `wav_factor`。这个数是量出来的，不是拍的：

| 版本 | 单位 | `你好世界` gap0/1/2/5 | 听感 |
|---|---|---|---|
| v3 | 7 ms × wav_factor（175wpm 下 0.824） | — / — / — | ❌ "几乎听不出区别" |
| v4 | 10 ms | 1.324 / — / 1.395 / 1.480 s | ❌ "这个间隔听起来全部都一样" |
| **v5** | **30 ms** | **1.324 / 1.432 / 1.518 / 1.789 s** | 待听 |

为什么 v4 失败 —— 两个量化事实：

1. **词边界极少**。`你好世界` 在 120 wpm 下只有 **2 处**可听的 `_|`
   （「好」后、「世」后），第三处落在句末、本来就有终止停顿。
   所以 10 ms/单位时每处只加 20/50 ms，整句只差 71/85 ms（5~6%）。
2. **静音段被合并**。生成侧"相邻静音合并 + 短于 15 ms 丢弃"会把这点增量
   并进前后已有的停顿里，边界感完全没变。

30 ms/单位之后，实测静音段（WAV 上 < −55 dBFS 的连续区间）：

| | 第 1 处 | 第 2 处 | 第 3 处 |
|---|---|---|---|
| gap0 | 15 ms | 45 ms | 35 ms |
| gap1 | 45 ms | 80 ms | 80 ms |
| gap2 | 80 ms | 110 ms | 105 ms |
| gap5 | **165 ms** | **200 ms** | **195 ms** |

「能听出断开」的门槛在 100 ms 量级，所以 30 ms/单位是这一版的实际下限；
比 espeak 手册的 10 ms 大 3 倍是**刻意偏离**，与噪声减半同性质：以听感为准。

```bash
bash cli/tools/say4.sh wordgap     # zh gap0/1/2/5（1.32/1.43/1.52/1.79 s）
                                   # en gap0/2/4（0.87/0.93/1.00 s）
```

> ⚠ 英文的 `hello world` 只有 1 处词边界，比中文更少，所以台阶更小
> （gap4 才 +129 ms）。要更明显的效果请直接给更大的数（`--wordgap 8`）。

### 5.2.1 `--syllable-gap MS`：每个字之间都断开（中文咬字清晰度）

用户的真实需求是"**每一个字加间隔**，这实际上会让中文的音节变得更清晰"。
`--wordgap` 做不到这件事，原因是数据本身：

```
你好   →  ni214X'Au214              ← 两个字之间**没有** `_|`
中国人 →  ts.'ong55_| k'uo35_| …    ← 有 `_|`，但只有 5 ms，被"<15ms 丢弃"删掉
```

中文的"词"常是两三个字，espeak 只在**词**边界插 `_|`，所以按词加停顿
永远落不到"字与字之间"。为此新增一个独立参数，**不改 `--wordgap` 的含义**：

```bash
--syllable-gap 90     # 每个音节前面插 90 ms 静音（0 = 关，单位是毫秒）
```

生效范围与判定：

* 只在**声调语言**（cmn / yue / vi）上生效。音节 = 一个带声调的 `type==2` 韵母；
  它的起点是前面的声母串（`ts.'ong`、`th'iE`、`j'y`），向前走到元音或停顿为止。
* 两种情况都处理，而且必须区别对待：
  * 前面**没有**停顿（`你好` 这类连写词）→ **新插**一段；
  * 前面**已有** `_|` 或标点（`中国人`、`天安门`）→ 把那段**抬到**设定值
    （只抬不压，标点停顿不该被缩短）。
  只做"新插"的话第二类词完全没效果 —— 实测 `中国人 --syllable-gap 80` 会插 0 处。
* 必须在"相邻静音合并 / 短于 15 ms 丢弃"**之前**插入。否则合并会把 `_|` 吞掉，
  向前回退时就会跨过它，把前一个字的韵尾 `n` 当成下一个字的声母。

实测 `你好世界`（4 个音节，WAV 上 < −55 dBFS 的静音段）：

| | 第 1 处 | 第 2 处 | 第 3 处 | 第 4 处 | 整句 |
|---|---|---|---|---|---|
| `-g 0` | 15 ms | 45 ms | 35 ms | — | 1.32 s |
| `-g 90` | **85 ms** | **100 ms** | **135 ms** | 40 ms | 1.64 s |
| `-g 180` | **185 ms** | **200 ms** | **229 ms** | 40 ms | 1.95 s |

最后一个 40 ms 是句末的自然收尾，不参与放大。

```bash
bash cli/tools/say4.sh syllable    # 10 条：你好世界/天安门 0/90/180、
                                   # 长句与「中文语音合成」0/180
```

两个参数的推荐组合：**中文用 `--syllable-gap 90`**（字间清晰），
**只有想在词/短语之间拉长句读时才用 `--wordgap`**；两者可以叠加。

### 5.2.2 当前推荐参数（2026-11-19 听感定稿）

```bash
txt2vgm --data <espeak-ng-data> --voice cmn \
        --channels 8 --syllable-gap 90 --text "你好世界" -o out.vgm --wav --check
```

四轮试听下来确认的四条，都已进默认值或推荐值：

| 项 | 值 | 依据 |
|---|---|---|
| 语速 | **120 wpm**（默认） | "语速太快了" → 175 降到 120 |
| 噪声电平 | **−17 dB**（默认） | "噪音音量太大，应该整体减半" |
| 中文音节间隔 | **`--syllable-gap 90`** | "每一个字加间隔…会让中文的音节变得更清晰" |
| 通道数 | **`--channels 8`** | "ch8 依旧是质量最好" |

成品（4 通道与 8 通道各 7 条，同名可直接 A/B）：
`out/speech/v3/recommended/` 与 `out/speech/v3/recommended/ch8/`。

### 5.3 `--channels 4|8`：能不能拿到 espeak 的完整谐波

espeak 的 `DoSpect2` 一共合成 **9 个峰**（`wavegen.c:1256-1265`）：
`peaks[0..6]` 来自帧数据的 F1..F7，`peaks[7]` 和 `peaks[8]` 是**固定频率**
`7800·freq[7]` 与 `9000·freq[8]`（"空气感"预留峰，帧里没有对应字段）。

KC 的合法频率上限是 oct 7 的 B ≈ **4190 Hz**（`KcToHz(0x7E)`）。由此：

| `--channels` | 搬的峰 | 实际有效的路数 |
|---|---|---|
| 4（默认，ROM 形态） | F1..F4 | 4 |
| 8 | F1..F7 + 7800 | F1..F6（F7=7200、7800 都在天花板之上） |

所以答案是：**8 通道能多拿到 F5、F6 两条真实谐波**，再加两路注定落空的
7200/7800 Hz —— 拿不到"完整 9 个峰"，因为后三个峰物理上超出了 YM2151 的
KC 范围。实测 F5/F6 的 `fheight` 只有 20~45（F2 是 90+），TL 落在 50~70，
贡献的是**明亮度/空气感**而不是响度；主观上比 4 通道更"清楚、不闷"。

两个实现要点（都是踩过的坑）：

1. **超过 4190 Hz 的峰丢掉，不夹到上限**。夹上去会把 F6/F7/7800 三段能量
   全堆在 4.19 kHz 上，几个"一模一样的高音"互相拍频，整段周期性被破坏
   （实测 `/s./` 的周期相关性 0.9 → 0.5）。
2. **CSM 辅音的功率求解要排除"死带"**。`Spectrum()` 对完全没能量的一段写
   −120 dB，`CsmPlanFor()` 见 `band < −45 dB` 就关掉那一路、且不参与功率分摊；
   否则它白分走一份目标功率，其余活路被一起压轻。

8 通道的通道分配是 ch0..ch7，CSV 也随之变成 `tl0..tl7 / kc0..kc7 / f1..f8`
外加一列 `nch`（自检据此决定判几路）。

> ★★ **听感结论（2026-11-19）：8 通道是当前质量最好的一档。**
> 用户原话"ch8 依旧是质量最好，其他功能还算有效"。原因是它多了 F5/F6 两条
> 真实谐波（4 通道只有 F1..F4），高频的空气感和齿音细节明显更足；
> 而中文的辅音本来就靠 CSM 载波（8 通道自动切到 `--cons csm`），
> 所以"不能同时用噪声"在中文字幕上几乎没有代价 —— 反而是 4 通道 + ch7 噪声
> 那档显得闷。
>
> **因此推荐组合是 `--channels 8` + `--syllable-gap 90`（中文）。**
> 成品见 `out/speech/v3/recommended/ch8/`（7 条，与 4 通道版同名）。

### 5.3.1 ★ 8 通道**不能**用噪声

用户的印象是对的，而且是芯片结构决定的：YM2151 的噪声发生器没有独立输出，
它在 `chan7_calc()` 里把噪声直接加到 **ch7** 的输出上：

```c
// refs/libvgm/emu/cores/ym2151.c:1416  chan7_calc()
env = volume_calc(op+3);   /* C2 */
...
// 1459-1466
if (PSG->noise & 0x80) {
    ...
    PSG->chanout[7] += ((PSG->noise_rng & 0x10000) ? noiseout : -noiseout);
}
```

ch7 又是最后一个 FM 通道。也就是说 **ch7 要么当第 8 路载波、要么当噪声源，
不可能同时**。所以 `--channels 8` 会强制 `--cons csm` 并打印一行说明：

```
note: --channels 8 -> noise off (noise shares ch7's C2 output), consonants use CSM carriers
```

（`--cons noise` 与 `--channels 8` 同时给时，后者说了算。）

### 5.4 输出文件名带朗读文本

听感反馈："下次输出的时候，要把这个文本带到文件名上，否则我都不知道他在念什么"。
现在是默认行为：`-o out/a.vgm --text "你好世界"` → `out/a_你好世界.vgm`
（`--no-tag` 关掉）。规则：

* 只保留完整 UTF-8 字符（不切半个汉字），最多 48 字节；
* 换行、空格与 Windows 非法字符（`\/:*?"<>|`）折成单个 `_`；
* 拼在扩展名之前，`.vgm` / `.csv` / `.wav` 三件套同名。

★ 这一步顺带逼出一个真 bug：Windows 的 `fopen` 把路径当 **ANSI 代码页**（中文
系统是 GBK），UTF-8 的中文文件名会被存成 `浣犲ソ涓栫晫.vgm`（文件名本身坏掉）。
所有文件现在都走 `cli/src/cli/Utf8Path.h` 的 `utf8::Fopen`（
`MultiByteToWideChar(CP_UTF8)` + `_wfopen`）。

### 5.5 `--chip opm|opn|opl|opl3`：同一句话换芯片

默认仍是 YM2151（v3 的定稿路径），另外两个芯片接在同一个 `txt2vgm` 里，
用的是同一套 espeak 前端与同一份 `SpeechCheck` 判据：

```bash
# YM2203：4 条正弦，但只占 ch3，ch1/ch2 还能放 BGM
txt2vgm --data $DATA --chip opn --voice cmn --syllable-gap 90 --text "你好世界" -o out/a.vgm --check

# YM3812：9 条正弦，但整片芯片让出来，且回放端必须有 ymfm
txt2vgm --data $DATA --chip opl --voice en --text "hello world" -o out/b.vgm --check
```

| | OPM | OPN | OPL |
|---|---|---|---|
| 时钟 | 3579545 | 3993600 | 3579545 |
| 共振峰路数 | `--channels 4\|8` | **固定 4** | 9 |
| 辅音 | 噪声 / CSM 载波 | 只能 CSM 载波 | 只能 CSM 载波 |
| 渲染核 | libvgm | **ymfm** | **ymfm**（libvgm 的 fmopl 不给 OPL 定时器计时） |
| 产物 | `out/speech/v3/`（定稿） | `out/speech/v4/opn/` | `out/speech/v4/opl/` |

**第四个芯片 `opl3`（YMF262）走的是完全不同的机制**，所以单独列：

| | OPL3 (YMF262) |
|---|---|
| 时钟 | 14318180（= OPL2 的 4 倍） |
| CSM | **没有硬件 CSM**（`0x08` bit7 死位）⇒ 软件每 1/F0 秒 key-off→key-on |
| 共振峰路数 | 4（可扩到 9，用 bank 0 的 ch0..ch8） |
| BGM | **可以**：bank 1 的 ch9 起是独立的普通通道（`--music` 就是这样叠的） |
| 渲染核 | ymfm（`0x5E`/`0x5F` 两个地址口） |
| 产物 | `out/speech/v5/opl3/`（`cli/tools/say6.sh`） |

```bash
# 纯语音
txt2vgm --data $DATA --chip opl3 --voice cmn --syllable-gap 90 --text "你好世界" -o out/a.vgm --check
# 语音 + BGM 共存（语音 ch0..3，音乐 ch9）
txt2vgm --data $DATA --chip opl3 --voice en --text "hello world" --music -o out/b.vgm --check
```

★ 两个必须记住的坑（都在 `docs/CHIP-OPL-CSM.md` §9.2 有实测）：
`0x105`（NEW 模式）**必须最先写**，否则 bank 1 的写全被屏蔽到 bank 0（BGM 静默）；
静音**不能靠 TL**（`0x3F` 还有 −47 dBFS 且 `RR=0` 时包络不衰减），必须清 `0xC0`
的 bit4 让通道不进混音。

非 OPM 芯片会自动做两条降级并打印 `note:`：噪声关闭（两片都没有可用噪声通道）、
YM2203 的通道数钉在 4（ch3 只有 4 个算子）。
**OPM 路径保证逐字节不变**，由 `cli/tools/say5.sh opm` 逐条 `cmp` 两道锚点：
`--channels 8` ↔ `out/speech/v3/recommended/ch8/`，
`--channels 4 --cons noise|csm` ↔ `out/speech/v3/{noise,csm}/`。

寄存器层原理、OPL 的 Timer A 重装陷阱（`NA+1`）、6 位 TL 的比例压缩，
以及三芯片的听感对比，见 [`CSM-OPN-OPL.md`](CSM-OPN-OPL.md) §3.6。

## 6. 进程内渲染与自检

* **渲染**：`VgmRender.cpp` 用 `MemoryLoader_Init` 把内存里的 VGM 喂给 `PlayerA`，
  循环 `player.Render(frames*4, buf)` 拿 16bit 立体声 PCM。
  ★ 输出位深是 16bit，所以 `Render` 写的是**紧密排列的 int16**，不是 int32 —
  第一版按 int32 读，把左右声道各半个样本拆成一条，电平虚高 ~20 dB、时长翻倍。
* **自检**：判据全部在 `SpeechCheck.cpp`（从 `wavcheck` 的 `main` 里抽出来的库），
  `wavcheck.exe` 和 `txt2vgm --check` 调同一份代码。

## 7. 自检判据这一轮的修正

这几处都是"量测极限 / 设计选择"而不是生成错误，但原来的判据会把正确波形判死：

1. **峰值挑选改为"最接近期望周期的强峰"**。
   周期信号在 T、2T、T/2 处都有峰：直接取 max 会锁到 2T（en 的 `3:` 在 lag 505 与 644
   的相关 0.59/0.58）；取"最短的强峰"会锁到 2 倍频（`intro_zh` 的 `/s./`
   lag 302 是 0.538、T=505 是 0.549）。我们**知道**期望周期，所以两个都不用猜。
2. **`n_rec <= 3` 的段只查能量**。3 条记录 = 最多 2 个完整周期，自相关窗（2.5 周期）
   都放不下。典型：25 ms 的浊塞音 `/d/`、`--speed 350` 的 30 ms 元音。
3. **周期容差按段分档**：`n_rec<=3` → ±15%、`--cons csm` 辅音段 → ±15%
   （段尾故意把 KC 滑向后接元音，波形本就逐周期变形）、F0 跨度 > 15% → ±12%。
   搜索区间也要跟着放宽，否则"容差 ±15%"而"搜索 ±8%"时永远找不到范围内的峰。
4. **噪声段的能量门槛从 −60 放到 −66 dBFS**。噪音整体减半之后（见 §7.1），
   最轻的清辅音（`/h/`、`/T/`）落在 −62 dBFS 附近 —— 这是**设计选择**不是
   生成错误，所以判据跟着设计走。`--cons csm` 的辅音段没有这条修正，仍是 −60。
5. **8 通道的第 5..8 路单独判**（`k >= 4`）：espeak 的 `fheight` 在这些峰上只有
   20~45（F2 是 90+），本来就比 F1/F2 低 25~40 dB。对数谱的中位数被 F1/F2 的
   谐波抬得很高，用"高于中位数"去卡必然失败，改成"绝对电平不能沉到 −48 dB re peak"；
   `TL == 127`（这一路在帧里本来就没振幅）与辅音段直接跳过。
6. **段首整段在起振瞬态里时，改从段尾取谱**。CSM 要等 Timer A 第一次溢出才 key-on，
   实测 WAV 的第 0 个非零采样在 **809 样本**（≈18 ms）处。所以"段长 < 18 ms 的第一段"
   整段静音，按段首对齐的 FFT 窗全是 0 → 4 路共振峰全报 `contrast +0.0`。
   典型：`语音合成` 的起首 `/j/`（2 条记录 = 21 ms）。修法是**从段尾取窗**，不放宽判据。

另外补了一条生成侧的下限：`DoSpect2`（`synthesize.c:864-866`）要求帧序列总长
≥ `samplerate/70` ≈ 14.3 ms，长元音（`std_length >= 95`）再 ×2。
没有它，`anika` 变体的 `stressLength` 会把元音压到 **2 ms**（不到一个 F0 周期），
波形上只剩一条脉冲。

### 7.1 噪音整体减半，且与 CSM 辅音电平解耦

两档修正量原来是同一个常量（`kConsonantTrimDb = −11`），现在拆成两个：

| 用途 | 常量 | 理由 |
|---|---|---|
| `--cons noise`（ch7 噪声） | `kNoiseTrimDb = −17.0` | −11 再减半 6 dB（听感反馈） |
| `--cons csm`（载波辅音） | `kCsmTrimDb = −11.0` | 保持"比元音低 11 dB"的原始比值 |

测不到 WAV 时的兜底值也一起下移：噪声 −48 dBFS（原 −42），CSM −42（不变）。

为什么要解耦：噪声是**宽带能量**，主观响度远高于同 dBFS 的几路纯音；把两者绑在一起，
要么噪声盖住共振峰，要么 CSM 辅音轻到听不见。拆开之后两条路各自可调，
不再互相牵制 —— 这也是 8 通道能用 CSM 辅音、4 通道保持噪声辅音的前提。

## 8. 产物与演示脚本

`cli/tools/say4.sh`：

```bash
bash cli/tools/say4.sh            # v3 全部（noise + csm + voices + speed + wordgap + channels + syllable）
bash cli/tools/say4.sh noise      # 只做 noise 模式
bash cli/tools/say4.sh csm        # 只做无噪声模式
bash cli/tools/say4.sh voices     # 声音角色演示（默认/m1/m3/f1/f3/anika）
bash cli/tools/say4.sh speed      # 语速演示（120/175/250/350 wpm）
bash cli/tools/say4.sh wordgap    # 词/字间隔演示（1 单位 = 30 ms）
bash cli/tools/say4.sh channels   # 4 通道 vs 8 通道
bash cli/tools/say4.sh syllable   # 音节间隔（--syllable-gap，中文咬字清晰度）
bash cli/tools/say4.sh one cmn "你好" 名字 noise
```

产物落 `out/speech/v3/`，每条都是 `.vgm` + `.wav` + `.csv` 三件套。
**文件名自带朗读文本**（如 `zh_nihaoshijie_你好世界.vgm`），听的时候不用查表：

```
out/speech/v3/
├── noise/    10 条（与 v1/v2 的 noise 同名同句，可直接 A/B）
├── csm/      10 条（同上）
├── voices/   9 条（zh_default/m1/m3/f1/f3/anika、en_default/m1/f2）
├── speed/    4 条（zh_120/175/250/350wpm）
├── wordgap/  7 条（zh_gap0/1/2/5、en_gap0/2/4；1 单位 = 30 ms）
├── syllable/ 10 条（--syllable-gap 0/90/180；中文咬字清晰度）
├── ch4/      4 条（--channels 4，F1..F4 + 噪声辅音）
└── ch8/      4 条（--channels 8，F1..F7，自动改用 CSM 辅音）
```

58 条全部 `RESULT: ALL CHECKS PASS`。

### 8.1 跨芯片句子（v4）

`cli/tools/say5.sh` 出**同一批 6 句话 × 三个芯片**（OPM / OPN / OPL），
并把 OPM 那组与 v3 定稿逐字节比对：

```bash
bash cli/tools/say5.sh            # 三芯片 18 条 + 两道 OPM 锚点 cmp
bash cli/tools/say5.sh opm        # 只做 YM2151（含两道锚点比对）
bash cli/tools/say5.sh opn|opl    # 只做单个芯片
```

产物落 `out/speech/v4/{opm,opn,opl}/`，三个目录同名同句：

```
out/speech/v4/
├── opm/  6 条（--channels 8，与 v3/recommended/ch8 逐字节相同）
├── opn/  6 条（YM2203，4 个算子，只占 ch3）
└── opl/  6 条（YM3812，9 条正弦，需 ymfm 回放）
```

18 条全部 `RESULT: ALL CHECKS PASS`。OPM 那组是**回归锚点**：除了 ch8 那 6 条，
脚本还会用 `--channels 4 --cons noise|csm` 各重出一遍，与
`out/speech/v3/{noise,csm}/` 比对 —— 那两套覆盖 ch7 噪声与 CSM 载波两条辅音路径，
也是静音段那对 `0x7F 0x7F` 哑写的唯一守护。

## 9. 历史版本的复现

`v3` 改了源码结构，所以 `v1` / `v2` 都不能再"用当前源码直接编"：

| 版本 | 二进制 | 怎么得到 | 产物 |
|---|---|---|---|
| v1 | `out/tmpbuild/v1/phoneme2csm_v1.exe` | `cli/tools/build_v1.sh`（`git show 43e3221`） | `out/speech/v1/{noise,csm}/` |
| v2 | `out/tmpbuild/v2/phoneme2csm_v2.exe` | `cli/tools/build_v2.sh`（`git show a61eda9`） | `out/speech/v2/{noise,csm}/` |
| v3 | `cli/build/txt2vgm.exe` | `ninja -C cli/build txt2vgm` | `out/speech/v3/…` |

`bash cli/tools/say3.sh v1|v2` 复现前两版，`cli/tools/ab_speech.sh` 出四组合对照表。
`cli/build/phoneme2csm.exe` 仍然存在（同一个 `txt2vgm.cpp` 编出来的兼容名字），
旧脚本里的 `--lang` 会被当成 `--voice`。

## 10. 许可证边界的变化

★★ **这一版把 espeak-ng 从"外部进程"变成了"静态链接"**。

- 之前（v1/v2）：只 `system()` 调 `espeak-ng.exe` + 只读它的数据文件，一行代码没链。
- 现在（v3）：`libespeak-ng.a` 链进了可执行文件 ⇒ **`txt2vgm.exe` 整体落在 GPL-3.0 下**。
  仓库本来就已经链了 Furnace 的 `instrument.cpp`（GPL-2.0+），整体口径没变；
  但分发 `txt2vgm.exe` 时要一并给源码，这一点和之前不同，记在这里。
- 不想链的话：`--phonemes` 仍然可以直接吃 `espeak-ng.exe -q -x` 的输出，
  只是会丢掉停顿/语调信息（退回 v2 的 `ClausePauses()` 推断路径）。

`libvgm` 是 BSD-2-Clause，`SpeechCheck` / `VgmRender` 是本仓库自己的代码，这个边界没变。
