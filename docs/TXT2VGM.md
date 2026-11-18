# TXT2VGM —— 完整的文本 → CSM 语音 VGM 合成器

> 2026-11-19。`cli/src/cli/txt2vgm.cpp` 把原来"三步外部命令"的流程收成一个进程：
> 文本进、VGM 出，中途不 fork 任何外部程序，也不需要临时 `.bat` / 临时 txt。
> 同时补上了**声音角色**（espeak 的 voice 变体）与**语速 / 词间隔**这几个一直缺的参数。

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

# 看有哪些声音角色
cli/build/txt2vgm.exe --list-voices
```

| 参数 | 含义 | 默认 |
|---|---|---|
| `--data DIR` | espeak-ng-data 目录 | `refs/espeak-ng/build/espeak-ng-data` |
| `--voice NAME` | **声音角色**：语言或「语言+变体」（`cmn` / `en+f3` / `ja+anika`） | `cmn` |
| `--list-voices` | 列出 `voices/!v/*` 里全部变体 | — |
| `--text "…"` | 命令行文本（UTF-8） | — |
| `--txt FILE`, `-f` | 文本文件，可中英日混写 | — |
| `--phonemes "…"` | 直接给音素串（调试用，跳过文本前端） | — |
| `--speed WPM`, `-s` | 语速，每分钟词数 | 175 |
| `--wordgap N`, `-g` | 词/字之间额外停顿，1 单位 ≈ 7 ms（见 §5.2） | 0 |
| `--pitch P`, `-p` | 音高 0..99（50 = 原音高） | 50 |
| `--range R`, `-R` | 音域 0..99（50 = 原音域） | 50 |
| `--cons noise\|csm\|off` | 辅音激励方式 | noise |
| `--formant-gain N` | 共振峰 → TL 整体偏置 | 8 |
| `--f0 HZ` | 拿不到音高包络时的兜底基频 | 120 |
| `-o FILE` | 输出 VGM（同时写同名 `.csv`） | — |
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
| 120 | 158/146/143 | 1.105 | 1.371 | 1.32 s |
| 175 | 87/80/78 | 0.824 | 0.754 | 0.90 s |
| 250 | 41/38/37 | 0.617 | 0.355 | 0.60 s |
| 350 | 10/9/9 | 0.473 | 0.086 | 0.40 s |

> ⚠ `speed_lookup` 的注释是"**每行第一个 wpm**"（`87,86,85,84,83, // 175`），
> 175 wpm 取到的是这一行的**第一格** 87，不是 218。读错会让整句长 2.5 倍。

### 5.2 `--wordgap`

espeak 的 `-g` 只在 `option_wordgap > 0` 时生效，做法是
`phlist.length = option_wordgap*14`（`phonemelist.c:476`，单位是 mS/2 ⇒ **1 单位 = 7 ms**），
这里按源码取 7 ms 并乘 `wav_factor`（`DoPause` 的 `control=1` 路径）。

实测 `你好世界`（两个词边界）：`--wordgap 0` = 0.90 s、`2` = 0.95 s、`5` = 1.01 s。

## 6. 进程内渲染与自检

* **渲染**：`VgmRender.cpp` 用 `MemoryLoader_Init` 把内存里的 VGM 喂给 `PlayerA`，
  循环 `player.Render(frames*4, buf)` 拿 16bit 立体声 PCM。
  ★ 输出位深是 16bit，所以 `Render` 写的是**紧密排列的 int16**，不是 int32 —
  第一版按 int32 读，把左右声道各半个样本拆成一条，电平虚高 ~20 dB、时长翻倍。
* **自检**：判据全部在 `SpeechCheck.cpp`（从 `wavcheck` 的 `main` 里抽出来的库），
  `wavcheck.exe` 和 `txt2vgm --check` 调同一份代码。

## 7. 自检判据这一轮的三处修正

这三处都是"量测极限"而不是生成错误，但原来的判据会把正确波形判死：

1. **峰值挑选改为"最接近期望周期的强峰"**。
   周期信号在 T、2T、T/2 处都有峰：直接取 max 会锁到 2T（en 的 `3:` 在 lag 505 与 644
   的相关 0.59/0.58）；取"最短的强峰"会锁到 2 倍频（`intro_zh` 的 `/s./`
   lag 302 是 0.538、T=505 是 0.549）。我们**知道**期望周期，所以两个都不用猜。
2. **`n_rec <= 3` 的段只查能量**。3 条记录 = 最多 2 个完整周期，自相关窗（2.5 周期）
   都放不下。典型：25 ms 的浊塞音 `/d/`、`--speed 350` 的 30 ms 元音。
3. **周期容差按段分档**：`n_rec<=3` → ±15%、`--cons csm` 辅音段 → ±15%
   （段尾故意把 KC 滑向后接元音，波形本就逐周期变形）、F0 跨度 > 15% → ±12%。
   搜索区间也要跟着放宽，否则"容差 ±15%"而"搜索 ±8%"时永远找不到范围内的峰。

另外补了一条生成侧的下限：`DoSpect2`（`synthesize.c:864-866`）要求帧序列总长
≥ `samplerate/70` ≈ 14.3 ms，长元音（`std_length >= 95`）再 ×2。
没有它，`anika` 变体的 `stressLength` 会把元音压到 **2 ms**（不到一个 F0 周期），
波形上只剩一条脉冲。

## 8. 产物与演示脚本

`cli/tools/say4.sh`：

```bash
bash cli/tools/say4.sh            # v3 全部（noise + csm + voices + speed + wordgap）
bash cli/tools/say4.sh noise      # 只做 noise 模式
bash cli/tools/say4.sh csm        # 只做无噪声模式
bash cli/tools/say4.sh voices     # 声音角色演示（默认/m1/m3/f1/f3/anika）
bash cli/tools/say4.sh speed      # 语速演示（120/175/250/350 wpm）
bash cli/tools/say4.sh wordgap    # 词/字间隔演示
bash cli/tools/say4.sh one cmn "你好" 名字 noise
```

产物落 `out/speech/v3/`，每条都是 `.vgm` + `.wav` + `.csv` 三件套：

```
out/speech/v3/
├── noise/    10 条（与 v1/v2 的 noise 同名，可直接 A/B）
├── csm/      10 条（同上）
├── voices/   9 条（zh_default/m1/m3/f1/f3/anika、en_default/m1/f2）
├── speed/    4 条（zh_120/175/250/350wpm）
└── wordgap/  5 条（zh_gap0/2/5、en_gap0/3）
```

38 条全部 `RESULT: ALL CHECKS PASS`。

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
