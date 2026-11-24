# CSM 在 OPN / OPL 系上的可行性（YM2203、YM3812）

> 2026-11-24。前一篇 `CHIP-OPL-CSM.md` 是从"寄存器到底什么语义"的角度写的源码/资料考证；本篇是**实测**：
> 真的把 CSM VGM 造出来、跑过两个独立模拟器核、量了谐波。
> 结论先行：
> 1. **YM2203 的 CSM 完全可用**，而且是本系列里最适合"语音 + 音乐共存"的形态（只有 ch3 被占）。
> 2. **YM3812 的 CSM 在真实硬件上可用，但两条主流软件路径都走不通**：libvgm 的 fmopl 不给 OPL
>    定时器计时（CSM 永远不触发），ymfm 能触发但需要 `KSR=1` 这个隐藏条件。
> 3. OPL2 换来的好处是 **9 条正弦**（比 YM2151 的 8 条、YM2203 的 4 条都多），代价是**整颗芯片**。
> 4. 两个芯片都已接进 `txt2vgm`（`--chip opn|opl`），**整句中/英/日语音**可出，见 §3.6；
>    产物在 `out/speech/v4/`，OPM 那组与 v3 定稿逐字节相同（回归锚点）。
> 5. **OPL 的 CSM 大部分播放器放不出来**（libvgm 系的 OPL 定时器不跑），
>    所以自带播放器 `vgm2wav_ymfm`（三芯片通用）与发布包脚本，见 §3.7-§3.9。
> 6. **OPL1（YM3526）与 OPL2 在 CSM 上完全一致**（都是整片 9 通道）；差别只在
>    OPL3 —— 它的 CSM 被 Yamaha 删掉了。所以"语音 + BGM 共存"在 OPL 系里只有
>    一条出路：**OPL3 + 软件逐通道重触发**，已实现为 `txt2vgm --chip opl3`，
>    产物 `out/speech/v5/opl3/`。详见 [`CHIP-OPL-CSM.md`](CHIP-OPL-CSM.md) §9。

---

## 0. 工具与产物

`cli/src/cli/csm2203.cpp`（`cli/build/csm2203.exe`）是完整实现，不只是探针：

```bash
# YM2203：4 条正弦当 4 个共振峰，ch3 被占，ch1/ch2 还能放音乐
csm2203 --chip opn --say a,i,u,e,o --f0 110 --check -o out/csm-opn/opn_vowels.vgm
csm2203 --chip opn --say a --music --check           -o out/csm-opn/opn_vowel_music.vgm

# YM3812：9 条正弦，但整片芯片只能服务语音
csm2203 --chip opl --say a,i,u --check               -o out/csm-opn/opl_vowels.vgm
```

每份产物是 `.vgm` + `.csv`（应然寄存器值）+ `.wav`（ymfm 渲染）。参数一览：

| 参数 | 作用 |
|---|---|
| `--chip opn\|opl` | YM2203 / YM3812 |
| `--say a,i,u,e,o,n` | 元音序列（a e i o u + 鼻音 n） |
| `--f0 N` | Timer A 重触发率 = 声带基频，默认 110 Hz |
| `--sec S` | 每个元音的时长（秒），默认 0.40 |
| `--rr 0..15` | RR（0 = 不衰减，共振峰撑满 F0 周期） |
| `--tl N` / `--tl-step N` | F1 的 TL 与逐级增量；默认 opn=6 / opl=2（实测峰值定，见 §3.4） |
| `--no-snap` | 不把共振峰吸附到 F0 谐波（对照） |
| `--music` | 仅 opn：ch1 叠 440 Hz 长音 |
| `--wav` | ymfm 渲染 .wav |
| `--check` | 渲染后跑 `SpeechCheck`（与 `txt2vgm --check` 同一份判据） |
| `--render ymfm\|libvgm` | 用哪套核渲染 |
| `--crosscheck` | 两套核各渲一份并比对（见 §1.6） |

**工具链全部在仓库内**：`cli/third_party/ymfm`（BSD-3，从 Furnace 原样复制）+
`cli/src/cli/YmfmRender.cpp`（进程内 VGM→PCM）`+ SpeechCheck`。
回归：`bash cli/tools/csm-opn-check.sh`（生成、自检、双核比对一次跑完）。

---

## 1. YM2203（OPN）：ch3 特殊模式 + CSM

### 1.1 CSM 的开启条件（三层，缺一不可）

`refs/libvgm/emu/cores/fmopn.c`：

| 层 | 位 | 代码位置 | 说明 |
|---|---|---|---|
| CSM 使能 | `0x27` bit6-7 == `10` | `fmopn.c:1022` `if(((ST)->mode & 0xC0) == 0x80)` | 只有 `10` 是 CSM，`11` 不是（与 Nemesis 实机结论一致） |
| Timer A 运行 | `0x27` bit0（load） | `fmopn.c:945` `if ((v&1) && !(ST->mode&1))` | bit0 从 0 变 1 时才装载并启动；必须单独置位 |
| 内建定时器 | 编译期 `FM_INTERNAL_TIMER` | `fmopn.h:38 = 1` | libvgm 里恒为 1，所以 Timer A 由芯片核自己递减 |

而且 **CSM 必然伴随特殊模式**：`0x27` 的 bit6 一旦置位，ch3 就进入 3-slot 模式，
四个算子各自拿独立频率。这意味着"用 CSM 做语音"和"ch3 当普通旋律通道"是互斥的。

### 1.2 触发范围：只有 ch3

`fmopn.c:2453`（YM2203）：

```
INTERNAL_TIMER_A( &OPN->ST , cch[2] )    // 只有 ch3
...
if (OPN->SL3.key_csm & 2) { FM_KEYOFF_CSM(cch[2], SLOT1..4); }
```

`FM_KEYON`/`FM_KEYOFF`（`fmopn.c:777,812`）里有门控：
`!OPN->SL3.key_csm || CH != &OPN->P_CH[2]` —— CSM 期间别的通道的 key 操作不受影响。

**这就是 YM2203 相对 YM2151 的最大优势**：语音占 ch3，ch1/ch2 照常放 BGM。
`out/csm-opn/opn_vowel_music.wav` 实测（libvgm 渲染）：

```
只有语音：440 Hz = −59.2 dB（谐波间的本底）
叠了 440Hz 长音：440 Hz = −19.3 dB，而语音的 770/1100 Hz 峰位完全不动（−16.7 / −19.8 dB）
```

### 1.3 ★ 算子 ↔ 共振峰的映射不是 0,1,2,3

`fmopn.c:2387-2390`（YM2203 的 update 循环）：

```c
refresh_fc_eg_slot(SLOT[SLOT1], SL3.fc[1], SL3.kcode[1]);
refresh_fc_eg_slot(SLOT[SLOT2], SL3.fc[2], SL3.kcode[2]);
refresh_fc_eg_slot(SLOT[SLOT3], SL3.fc[0], SL3.kcode[0]);
refresh_fc_eg_slot(SLOT[SLOT4], ch->fc,     ch->kcode);
```

而 `SLOT1..4` 的**索引**是 `0,2,1,3`（`fmopn.c:544-547`）。其余要倒两次，实际是：

| 共振峰 | 频率寄存器（高/低） | slot 索引 | 参数寄存器基址（ch3） |
|---|---|---|---|
| F1 = `SL3.fc[0]` | `0xAC` / `0xA8` | 1 | `0x36` `0x46` `0x56` … |
| F2 = `SL3.fc[1]` | `0xAD` / `0xA9` | 0 | `0x32` `0x42` `0x52` … |
| F3 = `SL3.fc[2]` | `0xAE` / `0xAA` | 2 | `0x3A` `0x4A` `0x5A` … |
| F4 = ch3 自己的 fn | `0xA6` / `0xA2` | 3 | `0x3E` `0x4E` `0x5E` … |

第一版没注意这个排列，结果四个共振峰被写到了错位的算子上（声学上"音高对、共振峰乱"）。
修正前后的实测对照见 §1.6。

另外 `SL3.fn_h` 是**一个共享变量**：写 `0xAC` 存 block，写 `0xA8` 才把 block+fnum 拼起来用。
所以必须"高字节紧接低字节"，中间不能插别的通道的频率写。

### 1.4 Timer A 周期

`fmopn.c:995-997`：

```c
ST->TAC = (1024-ST->TA);
ST->TAC *= 4096;                       // 单位 = freqbase*4096
```

配合 `OPNSetPres(OPN, opn_pres[sel]*1, ...)`（`fmopn.c:2267`，YM2203 复位时 `prescaler_sel = 2`
⇒ `opn_pres[2] = 6*12 = 72`），且 `freqbase = clock/rate/72`：

```
周期（秒） = 72 * (1024 - TA) / clock
```

实测（clock = 3 993 600 Hz，目标 F0 = 110 Hz）：

```
TA = 520   → 72*504/3993600 = 9086.5 µs → 110.05 Hz   （目标 110，误差 0.05%）
```

### 1.5 与 Nemesis 那份 YM2612 CSM 规格的对照

| Nemesis 的 YM2612 结论 | YM2203 上实测 |
|---|---|
| `$27` 必须是 `10` + Timer A load | ✅ 一致（`0x81` = CSM + load） |
| AR 必须是 `$1F`（否则瞬时起音不成立） | ✅ 必须，`0x51..0x5E` 全写 `0x1F` |
| CSM 不碰被手动 key-on 的算子 | ✅ `fmopn.c:777` 的门控就是这条 |
| 只有 ch3，ch6 没有 | YM2203 只有 3 通道，天然只有 ch3 |
| 每通道 4 算子同刻 on/off | ✅ `CSMKeyControl` 一次 key 全部 4 个 |

### 1.6 实测：元音确实在换，且两套独立实现给出同一组谱峰

`out/csm-opn/opn_vowels`（`a,i,u,e,o`，每元音 400 ms，F0 = 110 Hz）。
`csm2203 --crosscheck` 会两套核各渲一份并逐段机械比对（Goertzel 在 F0 的 1..40 次谐波上
取每段最强的 3 个）：

```
  ymfm rms =  -17.0 dBFS   libvgm rms =   -11.0 dBFS
  seg0  ymfm=[7,10,22]  libvgm=[7,10,22]  OK     → 770 / 1100 / 2420 Hz  = a
  seg1  ymfm=[2,21,27]  libvgm=[2,21,27]  OK     → 220 / 2310 / 2970 Hz  = i
  seg2  ymfm=[3,8,20]   libvgm=[3,8,20]   OK     → 330 / 880 / 2200 Hz   = u
  seg3  ymfm=[5,17,23]  libvgm=[5,17,23]  OK     → 550 / 1870 / 2530 Hz  = e
  seg4  ymfm=[5,8,22]   libvgm=[5,8,22]   OK     → 550 / 880 / 2420 Hz   = o
  OK: 两套独立实现逐段一致
```

（段号 = 谐波序号，`[7,10,22]` 就是 7×110=770 Hz、10×110=1100 Hz、22×110=2420 Hz。）
两套核（libvgm 的 `fmopn.c`、ymfm 的 `ymfm_opn.cpp`）逐段最强谐波**完全相同**，
说明这不是某个模拟器的实现怪癖。这条比对现在是回归的一部分：
`bash cli/tools/csm-opn-check.sh`。

两套核的电平差 6 dB 是归一化口径不同（ymfm 的 YM2203 走 14 bit 满幅 + 盒式降采样，
libvgm 走 16 bit 直接输出），不影响谱形与判断。

---

## 2. ★ 共振峰被 F0 的谐波网格量化（这条对两条路径都成立）

CSM 的物理本质是"每 1/F0 秒把相位清零"。这个硬同步把整个波形变成**以 F0 为周期**的信号，
于是**任何**能量都只能落在 F0 的整数倍上。共振峰如果不是 F0 的整数倍，就会漏到两侧谐波。

实测（F0 = 110 Hz，元音 `a`，F1 = 730 Hz）：

| | 730 附近谐波 | 能量 |
|---|---|---|
| 不吸附（F1 = 730） | 660 / 770 / 880 | −22.3 / **−19.5** / −32.4 dB |
| 吸附到 770 | 660 / 770 / 880 | −49.3 / **−16.8** / −55.3 dB |

对照 `snap` 前后：峰值本身只差 2.7 dB，但**旁瓣从 −22 dB 掉到 −49 dB**（27 dB）。
也就是说吸附不只是"更响"，而是把 4 条正弦从"糊成一片"变成"4 个干净谱峰"。

所以 `csm2203` 默认把每个共振峰吸附到最近的 F0 整数倍（`--no-snap` 可关，用于对照）。
**这条对 YM2151 的 CSM 语音同样成立**（CX5M 的 ROM 表其实也是"KC 网格 = 半音网格"，
而半音网格在 110 Hz 附近是 6.5% 步进，远大于谐波间隔 —— 这是 CX5M 音色"含糊"的一个物理下限）。

---

## 3. YM3812（OPL2）：真机能用，但两条软件路径各缺一块

### 3.1 寄存器规格（`refs/libvgm/emu/cores/fmopl.c`）

| 项 | 值 | 代码 |
|---|---|---|
| CSM 使能 | `0x08` bit7 | `fmopl.c:1499` 整字节存 `OPL->mode` |
| 触发范围 | **全片 9 通道 × 2 算子** | `fmopl.c:1941-1945` `for(ch=0;ch<9;ch++) CSMKeyControll(&OPL->P_CH[ch]);` |
| key 位掩码 | bit2（`FM_KEYON(slot, 4)`） | 与普通 keyon bit0、节奏 bit1 **互不覆盖** |
| Timer A | `0x02` → `T[0] = (256-v)*4` | `fmopl.c:1449` |
| 启动 | `0x04` bit0；**bit7=1 只是清 IRQ** | `fmopl.c:1455-1487` |
| 周期 | `288*(256-NA)/clock` 秒 | 标准公式；实测 NA=143 @3 579 545 Hz → 9091.7 µs → 110.0 Hz ✅ |

注意 `0x08` 在 OPL2 **不是**死位（那是 OPL3/YMF262 的情况，见 `CHIP-OPL-CSM.md` §1）。

### 3.2 路径 A：libvgm —— 定时器根本不跑

`fmopl.c` 里 `T[0]` 只在写 `0x02` 时被赋值，**全文没有递减、没有溢出判断**：

```c
case 0x02:  /* Timer 1 */
    OPL->T[0] = (256-v)*4;
    break;
...
/* 0x04 里的 timer_handler 调用全部被注释掉 */
//if (OPL->timer_handler) (OPL->timer_handler)(...);
```

`oplintf.c:299/371/402` 的 `set_timer_handler` 也全被注释；
`refs/libvgm/player/` 里没有任何 `timer_over` 调用点。
**所以用 `vgm2wav` 回放 OPL2 的 CSM VGM 永远是静音。**

实测：`out/csm-opn/opl_vowels.wav` 的 `rms = −180.00 dBFS`（精确零）。

### 3.3 路径 B：ymfm —— 能触发，但要 `KSR=1`

ymfm 有完整链路（`ymfm_fm.ipp:1549-1555`）：

```cpp
if (tnum == 0 && m_regs.csm())
    for (chnum...) if (bitfield(CSM_TRIGGER_MASK, chnum))
        m_channel[chnum]->keyonoff(0xf, KEYON_CSM, chnum);
```

`CSM_TRIGGER_MASK = ALL_CHANNELS`（`ymfm_opl.h:132`）—— 与 fmopl 一致。

**但第一次跑全是零**。逐层挖下去，原因是 OPL 的"瞬时起音"判据：

```cpp
// ymfm_fm.ipp, fm_operator::start_attack
if (m_cache.eg_rate[EG_ATTACK] >= 62)
    m_env_attenuation = 0;
```

而 `eg_rate` 由 `effective_rate(op_attack_rate*4, ksrval)` 算（`ymfm_opl.cpp:336`），
`ksrval = keycode >> (2 * (op_ksr(opoffs) ^ 1))` —— **`KSR=0` 时 keycode 不移位，ksrval 很大，
AR=15 只能到 60 < 62**，于是起音不是瞬时；CSM 的 key-off 在 key-on 之后 1 个采样就到，
包络停在起音途中 ⇒ 输出恒零。

实测（`probe2`/`dbg5`）：

| `0x20` bit4 (KSR) | rateA | 输出 |
|---|---|---|
| 0 | 61 | `rms = −180 dB`（零） |
| 1 | 63 | `rms = −3.1 dB`（正常） |

**结论：OPL2 的 CSM 必须同时写 `0x20` 的 bit4（KSR=1）。**
这条在任何文档里都没有，是靠逐层读 `ymfm_fm.ipp` 的判据 + 二分实验得到的。

同名机制在 libvgm 的 `fmopl.c` 里写法不同但方向一致：`set_mul`（`fmopl.c:1367`）
把 `SLOT->KSR` 设成 `(v&0x10) ? 0 : 2`，`CALC_FCSLOT` 再算 `ksr = kcode >> SLOT->KSR`
（`fmopl.c:1336`）—— **KSR=1 时不移位，`ksr` 更大**，`ar + ksr` 更容易越过
`16+62` 这个"瞬时起音"阈值（`fmopl.c:1342`）。方向与 ymfm 相同。

但 fmopl 的 OPL 定时器根本不跑（§3.2），**这条无法在 libvgm 上验证**；
按 ymfm 的实测结论，跨模拟器稳妥的写法就是**始终置 `0x20` bit4（KSR=1）**。

### 3.4 实测：ymfm 下 OPL2 的 CSM 输出正确

修好 KSR 之后，用 `csm2203 --chip opl --wav`（内部就是 `YmfmRender` 喂 ymfm 的
`ym3812`）重放 `out/csm-opn/opl_vowels`：

| 窗口 | 最强 3 个谐波 | 对应元音 |
|---|---|---|
| 104–312 ms | 770 (−27.6) / 1100 (−33.0) / 2420 (−49.6) dB | `a` |
| 519–727 ms | 220 (−25.7) / 2970 (−44.8) / 2310 (−49.7) dB | `i` |
| 935–1142 ms | 330 (−25.9) / 880 (−31.2) / 3300 (−48.8) dB | `u` |

与 YM2203 的结果**逐个谐波序号对应**（7/10/22、2/21/27、3/8/20，
只是第 2/3 强在 OPL 上会互换顺序 —— OPL 的高次谐波衰减更快，属于正常差异）。
谐波间距 = 110 Hz = Timer A 频率，说明全片 CSM 的重触发率正确。

`--check` 的 21 项全部 PASS（峰值 −11.5 dBFS，各段周期相关系数 1.00，
4 路共振峰的带内对比度 32…47 dB）。

### 3.4.1 两芯片的 TL 基准为什么不同（opn=6 / opl=2）

同一条正弦在 OPL 上比 OPN 轻约 3 dB，因为 **ymfm 的 `ym3812::generate` 末尾要过
`output->roundtrip_fp()`**（`ymfm_opl.cpp` 的 generate）：它模拟 YM3014 DAC 的
mantissa/exponent 格式，把 16 bit 输出压到 10.3 定点再回来，小幅度信号被量化掉一部分。
所以 OPL 的 TL 基准要更低（更响）才能到达同样的峰值。实测：

| 芯片 | `--tl` | 峰值 |
|---|---|---|
| YM2203 | 6 | −8.7 dBFS |
| YM2203 | 4（叠 `--music`） | −3.3 dBFS（仍不削顶） |
| YM3812 | 2 | −11.5 dBFS |

这两个默认值是按"峰值留 4~6 dB 余量"选的，写进 `Options` 的注释里。

### 3.5 OPL2 vs OPN vs OPM：做语音到底选哪个

| | YM2151 (OPM) | YM2203 (OPN) | YM3812 (OPL2) |
|---|---|---|---|
| 正弦条数 | 8（全片 8 通道） | 4（ch3 的 4 算子） | **9**（全片 9 通道，每通道 1 载波） |
| 占用 | **整颗芯片** | 只占 ch3（ch1/ch2 可放 BGM） | **整颗芯片** |
| 频率精度 | KC 半音网格 + KF 微调 | 11 位 blk/fnum（可到 1 Hz 级） | 10 位 blk/fnum（~2 Hz @300Hz） |
| 包络 | AR 必须 `0x1F`，TL/RR 有效 | AR 必须 `0x1F`，TL/RR 有效 | AR=15 **且 KSR=1**，TL/RR 有效 |
| 软件路径 | libvgm ✅ / ymfm ✅ | libvgm ✅ / ymfm ✅ | libvgm ❌ / ymfm ✅ |
| 本项目已有产品 | CX5M 语音（`txt2vgm`） | `csm2203 --chip opn` | `csm2203 --chip opl`（需 ymfm 回放） |

**要"语音 + BGM 共存"只能用 YM2203**；要"最多共振峰"用 OPL2，但整片芯片都得让出来，
且回放端必须有 ymfm 级别的实现。

### 3.6 句子级语音：`txt2vgm --chip`

上面两节验证的是**单元音**（`csm2203 --say a,i,u`）。真正的交付物是**整句语音**，
由 `txt2vgm` 出（音素来自 espeak-ng，共振峰轨迹逐帧映射到 CSM 载波）。
`--chip` 就是这一层泛化出来的开关：

```bash
txt2vgm --data refs/espeak-ng/build/espeak-ng-data --chip opn \
        --voice cmn --syllable-gap 90 --text "你好世界" -o out.vgm --wav --check
```

| `--chip` | 别名 | 时钟 | 共振峰路数 | 辅音 |
|---|---|---|---|---|
| `opm`（默认） | `ym2151` | 3579545 | `--channels 4\|8` | 噪声（4 路）或 CSM 载波（8 路） |
| `opn` | `ym2203` | 3993600 | **固定 4**（ch3 的 4 算子） | 只能 CSM 载波 |
| `opl` | `ym3812` | 3579545 | 9（全片每通道 1 载波） | 只能 CSM 载波 |

非 OPM 芯片有两条**强制降级**（`txt2vgm` 会打印一行 `note:`）：

* **噪声全部关掉**。YM2203 的噪声在 SSG 里、与 FM 的 Timer A 不同步；
  YM3812 根本没有噪声源。所以辅音一律走 CSM 载波（CX5M ROM 的做法）。
* **YM2203 的通道数钉在 4**。ch3 特殊模式只有 4 个算子，多给的通道没有寄存器可写。

#### 3.6.1 OPM 路径必须逐字节不变

`--chip` 这一层是把 `VgmWriter` / `EmitTimerA` / `EmitCarriers` / `WritePatch` 全部
按芯片分派，最容易顺手改坏 YM2151。所以给 v3 定稿上了**两道锁**，都由
`cli/tools/say5.sh` 守住：

```bash
bash cli/tools/say5.sh opm     # 18 条 cmp：ch8 锚点 6 条 + noise/csm 两套各 6 条
```

1. `--chip opm --channels 8` ↔ `out/speech/v3/recommended/ch8/`（听感定稿档）；
2. `--chip opm --channels 4 --cons noise|csm` ↔ `out/speech/v3/{noise,csm}/`
   （v3 最早定稿的两套，覆盖 ch7 噪声与 CSM 载波两条辅音路径）。

重构过程中确实踩到三次回归，全是"OPM 专用但被分派层跳过"的写入：

1. 静音段漏了 `0x14 = 0x9F`（CSM 使能 + 通道屏蔽），整段变成死音；
2. 停顿/间隙漏了 `0x7F 0x7F` 这对哑写（VGM 时间轴少两个采样）；
3. 把 `0x7F 0x7F` 收进 `EmitNoiseOff()` 之后，`--cons csm` 下就不再发它了
   —— 但 v3 的 csm 产物是带着它生成的。所以那对哑写必须留在调用点、
   用 `if (o.chip == Chip::kOpm)` 单独守卫，不能塞进噪声开关里。

三条都改回 `Chip::kOpm` 分支的**无条件写出**之后，18 条全部 `cmp` 通过。

#### 3.6.2 OPL 的 Timer A 必须每条记录重装，且周期要比记录短一点

ymfm 的 `ym3812` 只在**写 `0x04` 且 bit0=1 时**才按当时的 `0x02` 重算周期，
写 `0x08`（CSM 使能）不会重算。所以每条 VGM 记录都要重新给一遍周期。

更麻烦的是周期相等的情况：一句 110 Hz 的语音，Timer A 周期 = 447.3 个 VGM 采样，
而一条记录的间隔也可能正好落在 447 ——下一条记录的"停表"写（`0x04` bit0=0）
就会落在溢出应该发生的那一个采样上，把溢出取消掉。症状是**整句静音，`timer fired=0`**。

修法是把周期压到约 99%（`NA + 1`，443.4 采样）：

```cpp
v->Reg(0x02, na);          // 周期寄存器
v->Reg(0x04, 0x40);        // 停表，等重装
v->Reg(0x04, 0x41);        // 按新周期重装并启动
```

`0x40` 而不是 `0x80`：ymfm 里 bit7=1 只是清 IRQ，bit6=1 才是屏蔽定时器启动。

#### 3.6.3 OPL 的 6 位 TL 要按比例压，不能截断

OPM 的 TL 是 7 位（0..127，约 96 dB），OPL 只有 6 位（0..63，约 47 dB）。
`txt2vgm` 内部的 TL 计划表沿用 OPM 口径，写 OPL 时必须换算：

```cpp
tl_reg = min(63, tl * 63 / 127);   // 比例压缩
```

试过的两个错误写法：

* `tl & 0x3F`（截断）：TL 73 的载波变成 9，**反而变响**；
* `min(tl, 63)`（夹紧）：TL 57 的轻辅音（`/h/`）被压到 0x3F ⇒ **整段 `/h/` 变静音**。

比例压缩后 `/h/` 实测 −45.3 dBFS，落在自检阈值（−60 dB）之内。

#### 3.6.4 非 OPM 芯片的辅音电平要抬 3 dB

OPM 用 `--channels 8` 时有 8 条载波分摊辅音功率，OPN/OPL 只有 4 条（OPN）或
9 条但每通道算一个载波。同一条音素串下来，最轻的辅音（`/s/`、`/h/`）在句子里
会比 OPM 低约 3 dB，`en_sentence` 一度跌到 −62 dBFS（阈值 −60）。
所以在 `Chip::kOpm` 之外加 `kWideTrimDb = +3 dB` 的固定补偿。

#### 3.6.5 产物

`out/speech/v4/{opm,opn,opl}/` 各 6 条（中/英/日各 2 句），全部 `ALL CHECKS PASS`：

```bash
bash cli/tools/say5.sh          # 三芯片 18 条 + 两道 OPM 锚点 cmp
```

OPM 那 6 条是**对照片**（`--channels 8`，与 v3 定稿同参），所以三组可以直接 A/B；
听感差异全部来自芯片结构（4 vs 8/9 条正弦、6 vs 7 位 TL、有无噪声通道），
不是参数没调好。详见 `out/speech/v4/README.md`。

### 3.7 ★ 到底哪些模拟核真的支持 OPL 的 CSM

这决定了"把 OPL 的 VGM 交出去，别人能不能听"。逐个核查过源码：

| 核 | 许可 | OPL CSM | 证据 |
|---|---|---|---|
| **ymfm** | BSD-3 | ✅ 全 9 通道 | `ymfm_fm.ipp:1549-1556`（Timer A 溢出 → `keyonoff(0xf, KEYON_CSM)`）+ `ymfm_opl.h:132` `CSM_TRIGGER_MASK = ALL_CHANNELS` |
| Nuked-OPL2-Lite | GPL-2.0 | ✅ | `opl2.c:800-810`（`csm_kon` 在 Timer 1 溢出时置位）+ `opl2.c:1099-1100`（`0x08` bit7 → `csm_enable`）+ `opl2.c:307` `key = slot->key \| chip->csm_kon` |
| YM3812-LLE（Furnace 的 LLE 核） | GPL-2.0 | ✅ | `fmopl2.c:438-439` `csm_kon = reg_csm && t1_load`，`fmopl2.c:454` 并进 `keyon_comb` |
| Nuked OPL3 | LGPL-2.1 | ✅（OPL3 无 CSM 位，OPL2 兼容模式可用） | `refs/furnace/extern/opl/opl3.c` |
| **libvgm / fmopl** | BSD-2 | ❌ 定时器不跑 | `fmopl.c:1449` 只写 `T[0]`，全文无递减；`timer_handler` 调用全被注释（§3.2） |

**结论：MAME/Furnace（ymfm 或 LLE）、DOSBox 系的 Nuked 路径能放；libvgm 系一律静音。**
所以 OPL 的产物不能指望"随便一个播放器"，必须自带渲染 —— 这就是
`cli/tools/../src/cli/vgm2wav_ymfm.cpp`（`cli/build/vgm2wav_ymfm.exe`）存在的原因。

### 3.8 `vgm2wav_ymfm`：三芯片统一的自带播放器

```bash
vgm2wav_ymfm in.vgm [out.wav] [采样率]   # 默认 44100，输出同名 .wav
vgm2wav_ymfm --info in.vgm               # 只打印芯片与时长
```

按 VGM 头部的时钟字段认芯片（0x30 = YM2151，0x44 = YM2203，0x50 = YM3812），
三颗都走 ymfm。实测：

* **YM2203 / YM3812 的 WAV 与 `txt2vgm --wav` 的产物逐字节相同**
  （同一份 ymfmrender 代码，md5 一致）；
* **YM2151** 与 libvgm 不是逐字节相同（两套独立实现），但逐段最强谐波一致，
  电平也对得上（−9.6 vs −9.7 dBFS）。差的是 33 个采样的启动延迟与核内部差异。

★ 一个容易踩的细节：ymfm 的 YM2151 有 **2 路输出**（由 `0xC0` 的 PAN 位决定），
而我们的语音补丁把所有通道的 `0xC0` 写成 `0x00`（只走 out0）。
所以折叠时要把两路**相加**而不是取平均 —— 取平均会让单侧输出掉 6 dB
（实测 −15.6 → −9.6 dBFS 的差距就是这么来的）。

### 3.9 发布包

```bash
bash cli/tools/make_release.sh          # → out/release/CSM-speech-v4/（15 MB）
bash cli/tools/make_release.sh --no-wav # 只拷 VGM/CSV
```

包里是**三芯片 × 6 句的 .vgm + .csv + .wav**、三个可执行文件（含运行时 DLL）、
两份回归脚本，以及 README / LICENSE-NOTES。脚本会逐条量 WAV 峰值，
**任何一条低于 −60 dBFS 就报错退出** —— 这条自检存在的唯一理由就是
"OPL 在 libvgm 里是静音的"，不能假定渲染对了。

---

## 4. 复现步骤

```bash
# 构建（ymfm 已内置在 cli/third_party，不需要额外依赖）
cmake -S cli -B cli/build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C cli/build csm2203 txt2vgm vgm2wav_ymfm

# 单元音：生成 + ymfm 渲染 + 自检 + 双核比对
bash cli/tools/csm-opn-check.sh

# 整句语音：三芯片 18 条 + OPM 锚点逐字节比对
bash cli/tools/say5.sh

# 单份重出（--check 会跑 SpeechCheck）
./cli/build/csm2203.exe --chip opn --say a,i,u,e,o --f0 110 --check -o out/csm-opn/opn_vowels.vgm
./cli/build/csm2203.exe --chip opl --say a,i,u   --f0 110 --check -o out/csm-opn/opl_vowels.vgm
./cli/build/txt2vgm.exe --data refs/espeak-ng/build/espeak-ng-data --chip opl \
    --voice en --text "hello world" -o out/speech/v4/opl/en_hello.vgm --wav --check

# 想用外部播放器验证：
#   YM2203 → libvgm 的 vgm2wav 能正常出声；
#   YM3812 → 必须用 ymfm/LLE 级的核（Furnace / MAME），libvgm 会静音；
#            本仓库自带 bin：vgm2wav_ymfm（见 §3.8）
./refs/libvgm/build/bin/vgm2wav.exe --samplerate 44100 --fade 0 --loops 0 out/csm-opn/opn_vowels.vgm /tmp/opn_vowels.wav
./cli/build/vgm2wav_ymfm.exe out/csm-opn/opl_vowels.vgm /tmp/opl_vowels.wav

# 打发布包（三芯片 × 6 句的 VGM/CSV/WAV + exe + DLL，并逐条查静音）
bash cli/tools/make_release.sh
```

---

## 5. 单位陷阱（写新渲染器必踩）

这两个坑都实际踩过，症状各不相同：

1. **`generate(1)` 前进的是芯片原生采样，不是 44100。**
   `ym3812` 的采样率 = `clock/(4*18)` = clock/72 ≈ 49.7 kHz；
   `ym2203` @ `OPN_FIDELITY_MAX` = clock/4 ≈ 1 MHz。
   VGM 的等待按 44100 计，必须按 `native/44100` 换算 —— 搞错会让**整体音高偏 12.7%**
   （49.7k 直接当 44.1k 放）。

2. **`ymfm_set_timer()` 的单位是主时钟周期，不是芯片采样。**
   一次 `generate(1)` 前进 `clock_prescale * OPERATORS` 个主时钟（OPL2 = 4×18 = 72，
   YM2203 = 4）。把 44100 赫兹的采样数直接喂给它会让**定时器永不到期**，
   CSM 永不触发、输出恒零 —— 而这个症状和"KSR 没置位"完全一样，很容易误判。

这两个换算都封在 `cli/src/cli/YmfmRender.cpp` 的 `Timing` / `Decimator` 里，
`docs` 这一节只是备忘。

---

## 6. 历史：`.work/` 里的临时验证工具（不入库）

在工具链内置之前，这里是靠 `.work/csmopn/` 下的一批单文件程序反推寄存器的
（`analyze_wav.cpp` / `scan.cpp` / `segscan.cpp` / `env.cpp` / `vgm2ymfm*.cpp` /
`vgmgen*.py`）。它们的结论已经全部进了 `csm2203` 与 `csm-opn-check.sh`，
所以**不再需要**；`.work/` 本身在 `.gitignore` 里。

如果以后要再挖新的寄存器语义，照那个套路做：手写最小 VGM（python 直接拼字节，
不依赖任何库）→ 过两套核 → 用 Goertzel 扫谐波。这套流程能定位到单个 bit。
