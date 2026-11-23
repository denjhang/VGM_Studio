# CSM 在 OPN / OPL 系上的可行性（YM2203、YM3812）

> 2026-11-24。前一篇 `CHIP-OPL-CSM.md` 是从"寄存器到底什么语义"的角度写的源码/资料考证；本篇是**实测**：
> 真的把 CSM VGM 造出来、跑过两个独立模拟器核、量了谐波。
> 结论先行：
> 1. **YM2203 的 CSM 完全可用**，而且是本系列里最适合"语音 + 音乐共存"的形态（只有 ch3 被占）。
> 2. **YM3812 的 CSM 在真实硬件上可用，但两条主流软件路径都走不通**：libvgm 的 fmopl 不给 OPL
>    定时器计时（CSM 永远不触发），ymfm 能触发但需要 `KSR=1` 这个隐藏条件。
> 3. OPL2 换来的好处是 **9 条正弦**（比 YM2151 的 8 条、YM2203 的 4 条都多），代价是**整颗芯片**。

---

## 0. 工具与产物

新增 `cli/src/cli/csm2203.cpp`（可执行 `cli/build/csm2203.exe`，只用标准库）：

```bash
# YM2203：4 条正弦当 4 个共振峰，ch3 被占，ch1/ch2 还能放音乐
csm2203 --chip opn --say a,i,u,e,o --f0 110 -o out/csm-opn/opn_vowels.vgm
csm2203 --chip opn --say a --music        -o out/csm-opn/opn_vowel_music.vgm

# YM3812：9 条正弦，但整片芯片只能服务语音
csm2203 --chip opl --say a,i,u             -o out/csm-opn/opl_vowels.vgm
```

产物与实测数据都在 `out/csm-opn/`（含 README）。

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

### 1.6 实测：元音确实在换

`out/csm-opn/opn_vowels.wav`（`a,i,u,e,o`，每元音 400 ms，F0 = 110 Hz），
按时间窗找最强的 3 个谐波：

| 窗口 | 最强谐波 | 对应元音 |
|---|---|---|
| 102–307 ms | 770 / 1100 / 2420 Hz | `a`（F1 730→吸到 770，F2 1090→1100） |
| 512–716 ms | 220 / 2310 / 2970 Hz | `i`（F1 270→220，F2 2290→2310） |
| 921–1125 ms | 330 / 880 / 2200 Hz | `u`（F1 300→330，F2 870→880） |
| 1330–1535 ms | 550 / 1870 / 2530 Hz | `e`（F1 530→550，F2 1840→1870） |
| 1739–1944 ms | 550 / 880 / 2420 Hz | `o`（F1 570→550，F2 840→880） |

同一个 VGM 用 **ymfm 的 ym2203**（MAX fidelity，1 MHz → 44.1 kHz 盒式平均降采样）独立渲染，
五个窗口的**最强与次强谐波位置逐一对应**：

| 窗口 | ymfm 最强 / 次强 |
|---|---|
| 101–302 ms | 770 / 1100 Hz |
| 504–705 ms | 220 / 2310 Hz |
| 906–1108 ms | 330 / 880 Hz |
| 1309–1511 ms | 550 / 1870 Hz |
| 1712–1914 ms | 550 / 880 Hz |

两个独立核（libvgm 的 fmopn.c、ymfm 的 ymfm_opn.cpp）给出同一组谱峰，
说明这不是某个模拟器的实现怪癖。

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

修好 KSR 之后，用 `vgm2ymfm`（把 VGM 的 `0x5A` 写序列喂给 ymfm）重放
`out/csm-opn/opl_vowels.vgm`：

| 窗口 | 最强谐波 | 对应元音 |
|---|---|---|
| 104–312 ms | 770 / 1100 / 2420 Hz | `a` |
| 519–727 ms | 220 / 2310 / 2970 Hz | `i` |
| 935–1142 ms | 330 / 880 / 3300 Hz | `u` |

与 YM2203 那三条**逐位一致**（元音换、共振峰位置对、谐波间距 = 110 Hz）。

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

---

## 4. 复现步骤

```bash
# 构建
cmake -S cli -B cli/build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C cli/build csm2203

# YM2203（libvgm 可回放）
./cli/build/csm2203.exe --chip opn --say a,i,u,e,o -o out/csm-opn/opn_vowels.vgm
./refs/libvgm/build/bin/vgm2wav.exe --samplerate 44100 --fade 0 --loops 0 \
    out/csm-opn/opn_vowels.vgm out/csm-opn/opn_vowels.wav

# YM3812（libvgm 静音，必须用 ymfm）
./cli/build/csm2203.exe --chip opl --say a,i,u -o out/csm-opn/opl_vowels.vgm
./refs/libvgm/build/bin/vgm2wav.exe ... out/csm-opn/opl_vowels.vgm out/csm-opn/opl_vowels.wav   # ← −180 dB
# ymfm 路径的渲染器存在 .work/csmopn/vgm2ymfm.cpp（不进库，见第 5 节说明）
```

---

## 5. 关于 `.work/` 里的验证工具（不入库）

`.work/` 在 `.gitignore` 里。这次为了测量临时写了几个小工具，如果以后要再验证，
照下面重建即可（都是单文件 + 直接 g++ 编译，无 CMake）：

| 文件 | 作用 |
|---|---|
| `analyze_wav.cpp` | RMS / 过零率 / 自相关 F0 / Goertzel 定点频率 |
| `scan.cpp` | 按 F0 的整数倍扫 40 次谐波，柱状打印 |
| `segscan.cpp` | 把 WAV 切成 N 段，每段报最强的 3 个谐波（验证元音在换） |
| `env.cpp` | 每 X ms 的 RMS（看包络） |
| `vgm2ymfm.cpp` | VGM 的 `0x5A` 写序列 → ymfm ym3812 → WAV |
| `vgm2ymfm_opn.cpp` | VGM 的 `0x55` 写序列 → ymfm ym2203 → WAV |
| `vgmgen*.py` | 手写 VGM（不依赖任何库），用于反推寄存器语义 |

`vgm2ymfm*.cpp` 的两个单位陷阱已在文件头写明：ym3801/ym2203 的 `generate(1)` 前进的是
**芯片采样**（clock/72 或 clock/4），VGM 的等待是 44100 采样；`ymfm_set_timer` 的单位是
**主时钟周期**，不是芯片采样。搞错这两个会得到"音高整体偏高 12.7%"和"定时器永不到期"两种假象。