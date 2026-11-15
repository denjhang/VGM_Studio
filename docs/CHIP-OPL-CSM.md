# OPL / OPL2 / OPL3 的 CSM 模式（Composite Sinusoidal Modeling）

> 2026-11-16。本文回答一个问题：**CSM 寄存器到底是干什么的，为什么游戏里从来见不到。**
> 结论先行：
> 1. **YMF262（OPL3）根本没有 CSM**，`0x08` 的 bit7 是死位。
> 2. CSM 是"用 Timer A 溢出当硬件 key 信号"，本质是**硬件驱动的硬同步（oscillator sync）**，附带一个"所有通道同相位起音"的能力。
> 3. 没人用不是因为它没用，而是因为**它占用范围太大**（OPL2 上是全片 9 通道，OPN 上是专用 ch3）且**替代品更好**。

---

## 1. 代码证据：OPL3 上没有 CSM

### 1.1 数据手册的差异清单

`refs/grauw/libvgm/emu/cores/ymf262.c:50-53`，文件头单独列了"datasheet 里明确写出的 OPL2/OPL3 差异"，其中一条：

```
differences between OPL2 and OPL3 shown in datasheets:
- YMF262 does not support CSM mode
```

### 1.2 寄存器 `0x08` 只取了 bit6

`ymf262.c:1718`：

```c
case 0x08:  /* x,NTS,x,x, x,x,x,x */
    chip->nts = v;
break;
```

整个字节塞进 `nts`，但全文件只有**一处**读它 —— `ymf262.c:1932-1937`：

```c
/* the info below is actually opposite to what is stated in the Manuals (verifed on real YMF262) */
/* if notesel == 0 -> lsb of kcode is bit 10 (MSB) of fnum  */
/* if notesel == 1 -> lsb of kcode is bit 9 (MSB-1) of fnum */
if (chip->nts&0x40)
    CH->kcode |= (CH->block_fnum&0x100)>>8; /* notesel == 1 */
else
    CH->kcode |= (CH->block_fnum&0x200)>>9; /* notesel == 0 */
```

只有 **bit6 = NTS（Note Select）** 被使用，**bit7 = CSM 写进去后无人读取**。

### 1.3 Timer A 溢出回调没有通道动作

对比同仓库的 OPL2 实现 `refs/grauw/libvgm/emu/cores/fmopl.c:1930-1950`：

```c
static UINT8 OPLTimerOver(FM_OPL *OPL,UINT8 c)
{
    if( c ) { OPL_STATUS_SET(OPL,0x20); }   /* Timer B */
    else
    {   /* Timer A */
        OPL_STATUS_SET(OPL,0x40);
        /* CSM mode key,TL controll */
        if( OPL->mode & 0x80 )
        {   /* CSM mode total level latch and auto key on */
            if(OPL->UpdateHandler) OPL->UpdateHandler(OPL->UpdateParam);
            for(ch=0; ch<9; ch++)
                CSMKeyControll( &OPL->P_CH[ch] );
        }
    }
    return OPL->status>>7;
}
```

而 YMF262 的对应函数 `ymf262.c:2394-2410`：

```c
static UINT8 OPL3TimerOver(OPL3 *chip,UINT8 c)
{
    if( c ) { OPL3_STATUS_SET(chip,0x20); }
    else    { OPL3_STATUS_SET(chip,0x40); }
    /* reload timer */
    return chip->status>>7;
}
```

**只有置状态位，没有任何 key 动作。**

### 1.4 硅片级模型也只取 bit6

Nuked-OPL3 是从真实芯片逆向出来的逐周期模型，`refs/grauw/libvgm/emu/cores/nukedopl3.c:1347`：

```c
case 0x08:
    chip->nts = (v >> 6) & 0x01;
    break;
```

bit7 被直接丢弃。

### 1.5 ymfm（Furnace 用的、基于 die shot 的模型）一致

`refs/furnace/src/engine/platform/sound/ymfm/ymfm_opl.h:214`：

```cpp
uint32_t csm() const { return IsOpl3Plus ? 0 : byte(0x08, 7, 1); }
```

模板参数决定了 OPL3 恒返回 0，只有 OPL2 才去读 bit7。引擎侧 `ymfm_fm.ipp:1549-1555` 的触发逻辑因此对 OPL3 永远不成立：

```cpp
// if timer A fired in CSM mode, trigger CSM on all relevant channels
if (tnum == 0 && m_regs.csm())
    for (uint32_t chnum = 0; chnum < CHANNELS; chnum++)
        if (bitfield(RegisterType::CSM_TRIGGER_MASK, chnum))
            m_channel[chnum]->keyonoff(0xf, KEYON_CSM, chnum);
```

### 1.6 对本项目的实际操作结论

- OPL3 路径**不需要**实现 CSM。VGM 里出现的带 bit7 的 `0x08` 写入，是从 OPL2 驱动照搬来的无害写，直接忽略。
- OPL3 的 `0x08` 只需处理 bit6（NTS）。它只影响 kcode 最低位的来源（fnum bit10 vs bit9），**只影响包络键控速率 KSR 的取整，不影响音高**。
- 如果以后做 OPL2 路径，则需要处理 CSM 的**全片 9 通道重触发**，不能当死位。

---

## 2. CSM 到底做什么

### 2.1 机制：Timer A 溢出 = 硬件 key 信号

`fmopl.c:1917-1927` 的核心动作：

```c
INLINE void CSMKeyControll(OPL_CH *CH)
{
    FM_KEYON (&CH->SLOT[SLOT1], 4);
    FM_KEYON (&CH->SLOT[SLOT2], 4);

    /* The key off should happen exactly one sample later - not implemented correctly yet */

    FM_KEYOFF(&CH->SLOT[SLOT1], ~4);
    FM_KEYOFF(&CH->SLOT[SLOT2], ~4);
}
```

`FM_KEYON/OFF`（`fmopl.c:1302-1327`）的语义是：

```c
INLINE void FM_KEYON(OPL_SLOT *SLOT, UINT32 key_set)
{
    if( !SLOT->key )
    {
        SLOT->Cnt = 0;          /* 相位累加器清零 */
        SLOT->state = EG_ATT;   /* 包络从 Attack 重启 */
    }
    SLOT->key |= key_set;
}
```

所以每一次 Timer A 溢出，**9 个通道 × 2 个算子 = 18 个算子的相位被清零、包络从 attack 重新起跳**。key 位用的是 bit2（值 4），与普通 key-on（bit0 = 1）、节奏（bit1 = 2）分开，互不干扰。

`SLOT->key` 是一个**位掩码**，不是布尔量：三种来源（普通 key-on bit0 / 节奏 bit1 / CSM bit2）OR 在一起，任何一个为真都算"按住"。

### 2.2 因此它等价于"由定时器驱动的硬同步"

普通 FM 里，各算子的相位关系由各自的 fnum 自由决定。CSM 在固定的时间栅格上把它们全部打回零点，效果就是**振荡器硬同步**——Furnace 术语表把它归为 "oscillator sync"（`refs/furnace/doc/1-intro/glossary.md:39`），名字来自 Yamaha 的 "Composite Sinusoidal Modeling"。

按 Timer A 的频率高低，用途完全不同：

| Timer A 周期 | 听感 | 常见叫法 |
|---|---|---|
| 与音符同频（~100 Hz 级，跟着音高走） | 硬同步 lead：亮、带齿、谐波被栅格强制对齐 | sync lead / VOSIM 类 |
| 十几 Hz ~ 几十 Hz | 自动重触发 / 顿音 / 颤音，不用 CPU 写寄存器 | auto-retrigger |
| 极快（Timer A = 1023，接近每采样触发） | **听不出 CSM**，等同于持续音 | 见 §2.4 边界 |
| 语音基频量级（100~200 Hz），各算子 fnum 放在共振峰位置 | 含糊元音、"说话" | formant / speech |

最后一行就是 "Composite Sinusoidal" 这名字的来源：把 18 个正弦算子当作共振峰堆叠，用定时器模拟声带振动频率。它等价于**正弦波加法合成的 VOSIM 简化版**，而不是严格的 LPC 语音编码——硬件只提供"共同重触发"这一件事，共振峰参数全靠写寄存器。

### 2.3 各芯片的 CSM 触发范围（关键差异）

| 芯片 | 寄存器 | 触发范围 | 寄存器掩码 |
|---|---|---|---|
| YM3812 / YM3526（OPL/OPL2） | `0x08` bit7 | **全片 9 通道** | `CSM_TRIGGER_MASK = ALL_CHANNELS`（`ymfm_opl.h:132`） |
| YM2413（OPLL） | 无 | 不支持 | `CSM_TRIGGER_MASK = 0`（`ymfm_opl.h:341`） |
| YMF262（OPL3） | `0x08` bit7 | **不支持** | 见 §1 |
| YM2151（OPM） | `0x14` bit7 | **全片 8 通道 / 32 算子** | `ymfm_opm.h:119` |
| YM2203/2608/2610/2612（OPN 系） | `0x27` bit6-7 = `10` | **仅通道 3（扩展通道）** | `ymfm_opn.h:198` |

- OPL2 / OPM 的 `csm_req` 会遍历**所有**算子。`ym2151.c:1922-1943` 的注释原文：CSM 的 keyon 线与 KO 线在芯片内部 OR，因此**只有普通 key-on 位为 0 时才有效**。
- OPN 系的 CSM 是 ch3 的 special mode 之一，一旦启用 ch3 就不能再当普通旋律通道用（`fmopn.c:775-812`、`OPT` 宏里的 `SL3.key_csm` 门控）。

### 2.4 一个重要的边界行为

`ym2151.c:1913-1920` 记录了实机验证过的怪现象：

```
/* CSM is calculated *after* the phase generator calculations (verified on real chip)
* CSM keyon line seems to be ORed with the KO line inside of the chip.
* The result is that it only works when KO (register 0x08) is off, ie. 0
*
* Interesting effect is that when timer A is set to 1023, the KEY ON happens
* on every sample, so there is no KEY OFF at all - the result is that
* the sound played is the same as after normal KEY ON.
*/
```

也就是说：Timer A 设到最大值时，key-on 每个采样都发生，key-off 永远轮不到 —— CSM 等于没开。想听到效果，Timer A 必须**慢于采样率**。

### 2.5 已知实现缺陷（各模拟器共有）

`fmopl.c:1923` 的注释：

```c
/* The key off should happen exactly one sample later - not implemented correctly yet */
```

真实芯片上 key-off 比 key-on 晚一个采样，模拟器里是同一步内完成的。MAME / DOSBox / libvgm 的 `fmopl` 都有这个注释（同一份代码的衍生）。对音色有影响（包络实际只走了 1 个采样的 attack），一般可以忽略。

---

## 3. 为什么商业游戏几乎不用

1. **触发范围太大。** OPL2/OPM 是全片重触发，一旦启用，正在响的所有通道音头都会被拽回零点。它要求整颗芯片专门服务这个效果，而装进声卡的 OPL2/OPL3 通道全被 BGM 占满。
2. **能单通道用的地方太贵。** OPN 系的 CSM 只作用于 ch3，但代价是牺牲 1/6 的通道，而且 ch3 此后不能正常当旋律声部。对当年的游戏驱动来说不值得。
3. **替代品更好更简单。** 同样的"自动重触发"效果，游戏驱动用定时器中断写 key-on 寄存器就能做，能精确控制到单个通道。CSM 唯一的独有价值是**18 个算子相位在硬件级严格同步**（软件写 key-on 会因为写入延迟产生错位），而这只有做共振峰合成时才用得上。
4. **文档缺失 → 没人敢用。** Yamaha 的数据手册对 CSM 只有一句"用于语音合成"，没有编程模型。业界公认（AdLib 编程指南）"有更好的语音合成方法"。
5. **OPL3 直接删掉了。** 从上面 §1 的四个独立实现看，Yamaha 在 YMF262 上把这块硬件去掉了，Nuked 的 die shot 模型也没有它对任何逻辑的影响。

主要使用者是：FM 合成爱好者、Furnace 这类 tracker 的作者、以及自制 demo / 语音合成实验。

---

## 4. 与 libvgm 的播放路径有关的一条实测结论

libvgm 的 `fmopl.c` / `ymf262.c` 都提供了 `*_timer_over()` 入口，但**上层 player 从不调用**：

- `refs/libvgm/emu/cores/oplintf.c:222,294,325` 的 `set_timer_handler` 全部被注释掉；
- `refs/libvgm/player/` 里没有任何 `timer_over` 调用点；
- `ymf262.c` 里所有 `attotime` / `timer_handler` 相关行都是注释掉的（`ymf262.c:1703-1714`、`2405`）；
- 甚至 `T[0]/T[1]` 只在写寄存器时被赋值（`ymf262.c:1683,1686`），**没有递减、没有溢出判断**。

含义：**用 libvgm 回放 VGM 时，CSM 永远不会被触发**，Timer A/B 状态位也永远不会置起。如果将来要验证 OPL2 的 CSM 效果，libvgm 不是可用的验证路径，得用 Furnace 的 ymfm 路径（它真的实现了 `ymfm_set_timer` 并在 `engine_timer_expired` 里触发 CSM）或 MAME。

---

## 5. 外部资料摘要（用户提供，仅存档观点）

两处社区讨论，价值在于"确认了没人用"这件事，技术细节以上面的源码为准：

**Stack Overflow / Retrocomputing `What does the OPL2 composite sine mode do?`**（2022）

- 三个答案的共识：CSM = "Timer A 溢出时同时触发所有通道的 key on，让所有正弦以确定的相位关系起音"。
- 用途定位为语音合成：3~6 个正弦模拟共振峰。
- 编程步骤（提问者总结）：先关掉所有通道 → 加载音高/包络参数 → 把 Timer A 设到接近溢出的值 → 通道被触发；Timer A 周期即重触发率，不需要重触发就停掉定时器。
- 提问者（fuz）当时说"文档没写 CSM 用哪些通道"，**这一点本文件的 §2.3 已用源码回答：OPL2 是全片 9 通道**。
- 一条回答（gui finger）主张 CSM 更接近 **VOSIM** 而不是加法合成：关键在于"每个载波的包络长度约等于 Timer A 的一个周期，于是在每个定时器周期内逐渐衰减，产生声门脉冲（glottal pulse）"，然后再被重触发。这与 §2.2 表格里的判断一致。

**VOGONS `Does anyone know what OPL2's "composite sine mode" is...`**（2014，14 帖）

- 主流看法：设计意图是语音合成，用正弦波加法重建语音频谱（FFT/LPC 分析 → 取峰值 → 每个峰放一个正弦）。
- 有人指出 OPL3 删掉 CSM 的原因：**需要预处理采样，且回放质量差**；同时认为 OPL 上做数字音频播放，PWM 模式比 CSM 更好。
- 第 14 帖（Roxor, 2020）读了 MAME 源码后得出"作用于**所有**通道"的结论，与本文件 §1/§2.3 的源码结论一致：

```cpp
void CSMKeyControll()
{
    SLOT[SLOT1].KEYON(4);
    SLOT[SLOT2].KEYON(4);
    /* The key off should happen exactly one sample later - not implemented correctly yet */
    SLOT[SLOT1].KEYOFF(~4);
    SLOT[SLOT2].KEYOFF(~4);
}
```

- 提到 QuestStudios 论坛有一个用 MIDI + CSM 做"唱歌"效果的演示帖（视频已失效，未能核实）。

---

## 6. 一句话总结

**CSM = 用 Timer A 当硬件节拍器，强制所有算子同相位重触发。** 它的独有价值是硬件级相位同步（做硬同步音色与共振峰语音），代价是占掉整片通道（OPL2/OPM）或专用通道（OPN），再加上零文档，所以商业游戏一律不用；OPL3 干脆把这功能从硅片上去掉了。

---

## 7. 考古：MD 版 Bad Apple 的 CSM 语音实现（`68000.web.fc2.com`）

用户提供线索：`http://68000.web.fc2.com/bad_apple.html`（"Future Driver" / MtChocolate）里那个 MD 版 Bad Apple 用了 CSM 做语音。2026-11-16 用 Wayback 做了完整考古，**结论：三个压缩包的原始文件都没能拿到，档案里不存在可用的二进制**。过程和证据全部记在下面，避免以后重复劳动。

### 7.1 站点与页面仍然活着

- 存档页 `https://web.archive.org/web/20171119201045/http://68000.web.fc2.com/bad_apple.html` 正常返回，SHIFT_JIS 编码。
- **原站至今在线**：直接抓 `http://68000.web.fc2.com/bad_apple.html` 返回 HTTP 200，3933 字节，内容与 2017 年存档一致（下载链接在这十年里一次都没改过）。

页面自述的规格（原文对照）：

| 项目 | 值 |
|---|---|
| 音声 | FM + PSG か DPCM（最大 48KHz 1bit） |
| フレームレート | 30fps，interlace |
| 解像度 | 128×110 〜 256×220 |
| 色数 | 7 阶调灰阶 |
| 压缩率 | 约 16% |

注意"FM + PSG か DPCM"这句：**声音是二选一的**，DPCM 分支才能在 MD 上放真语音；FM 分支才是 CSM。所以"用了 CSM"很可能是指某个版本/选项的 FM 音轨（比如那段人声）而不是整首。

### 7.2 页面上的三个下载链接

```html
<LI><A HREF="http://hotfile.com/dl/130776084/c73493f/apple_0.07.zip.html">apple_0.07.zip</A></LI>
<LI><A HREF="http://hotfile.com/dl/104968503/2304311/apple_0.06_.zip.html">apple_0.06.zip</A></LI>
<LI><A HREF="http://hotfile.com/dl/101939650/efe270d/apple_pack_0.05.zip.html">apple_pack_0.05.zip</A> (Version 0.05以前の詰め合わせ)</LI>
```

全部指向 **hotfile.com**。hotfile 是 2013 年被美国政府关停的网盘，这是拿不到文件的根本原因。

### 7.3 CDX 全量反查结果（逐条）

`hotfile.com/dl/130776084/*`：

```
http://hotfile.com/dl/130776084/c73493f/apple_0.07.zip        20130803085159  404  text/html   3648
http://hotfile.com/dl/130776084/c73493f/apple_0.07.zip.html   20121112071105  404  text/html   3977
http://hotfile.com/dl/130776084/c73493f/apple_0.07.zip.html   20121113114542  404  text/html   3976
http://hotfile.com/dl/130776084/c73493f/apple_0.07.zip.html   20130406223245  404  text/html   4121
http://hotfile.com/dl/130776084/c73493f/apple_0.07.zip.html   20130413205245   -   warc/revisit  547
（2019 之后全是 301 跳转到 hotfile 关停页）
```

`hotfile.com/dl/104968503/*`：

```
http://hotfile.com/dl/104968503/2304311/apple_0.06_.zip.html 20131112043523  200  text/html   6990   ← 唯一 200
（其余为 301）
```

`hotfile.com/dl/101939650/*`：

```
http://hotfile.com:80/dl/101939650/efe270d/apple_pack_0.05.zip.html  20191021120728  301
http://hotfile.com/dl/101939650/efe270d/apple_pack_0.05.zip.html     20201022000233  301
（共 6 条，全部 301，从来没有 200）
```

**关键判读：**

- 三个文件**从来没有以 `application/zip` 被存档过**，CDX 里一条 zip mimetype 都没有。Wayback 只存了 hotfile 的"下载等待页"（HTML）。
- apple_0.06 那条 200 是 6990 字节的**下载页 HTML**，不是 zip。页面自述文件大小 "1.3 MB"。
- apple_0.07 的所有快照都是 404 —— 连等待页都没抓到。
- apple_pack_0.05 一条 200 都没有。

### 7.4 下载页为什么也拿不到文件

0.06 的等待页 `https://web.archive.org/web/20131112043523id_/http://hotfile.com/dl/104968503/2304311/apple_0.06_.zip.html` 解出的表单：

```html
<form style="margin:0;padding:0;" action="/dl/104968503/2304311/apple_0.06_.zip.html" method=post name=f>
<input type=hidden name=action    value=capt>
<input type=hidden name=tm        value=1384230925>
<input type=hidden name=tmhash    value=641b41aa7c862d55310c15bd61ce6a3aa3fa0535>
<input type=hidden name=wait      value=15>
<input type=hidden name=waithash  value=fb31842d4966543c2ea1051e84467e5d91129ed9>
<input type=hidden name=upidhash  value=f5dd941dd8124d06e9da610f3a12f09aeea891dc>
```

这是 hotfile 的"等待 15 秒 + reCAPTCHA + 一次性 tmhash"流程。真链接要在 POST 通过验证后才生成，且带时间戳与会话绑定。**2013 年的表单 token 早已过期，服务端也不存在**，无法重放。这就是"等待页拿不到文件"的机制性原因。

### 7.5 原站自己的 `/bin/` 目录也空了

2011 年的快照（`20110128081028`）显示早期版本是**站内直链**：

```html
<li><a href="bin/apple_0.05.zip">apple_0.05.zip</a></li>
<a href="bin/apple_0.04.zip">apple_0.04.zip</a><br>
<a href="bin/apple_0.03.zip">apple_0.03.zip</a><br>
<a href="bin/apple_0.02.zip">apple_0.02.zip</a><br>
<a href="bin/apple_0.01.zip">apple_0.01.zip</a><br>
<a href="bin/apple_0.00.zip">apple_0.00.zip</a><br>
```

但 CDX 对 `68000.web.fc2.com/bin/` 做 prefix 全查，apple 相关只有一条：

```
http://68000.web.fc2.com/bin/apple_0.05.zip  20190302112244  302  text/html  538
```

实际抓这条 302，`location` 是 `https://error.fc2.com/web/404.html` —— 说明 2019 年 FC2 那边文件已经删了，Wayback 存下的是跳转。0.00–0.04 连 302 记录都没有。**站内早期版本同样全部失传。**

（同目录下别的文件倒是齐的，可作为对照：`bin/sram_0.12.zip` 984KB、`bin/Pringles.zip` 67KB、`bin/vdrive.zip` —— 都是 `application/zip` 200，能下。说明问题出在 apple 系列被单独删掉，不是整个 /bin/ 没存。）

### 7.6 其他可能的来源，都查过

| 途径 | 结果 |
|---|---|
| archive.org 藏品搜索 `"bad apple" AND megadrive` | 4 条，全是无关（Atari 2600 版、Pouet 条目、GF64 合集索引） |
| archive.org 藏品搜索 `"apple_0.07"` | 18 条，全是无关（新闻、GitHub 镜像） |
| `hotfile.com/getfile/*` 直链 | 无 CDX 记录 |
| 原站 live 抓取 | 页面在，链接仍指向已死的 hotfile |
| 2011–2025 全 74 个 `bad_apple.html` 快照 | 下载区内容自 2012 年起从未变化，全部指向同三个 hotfile |

### 7.7 结论与后续可试的方向

**当前状态：拿不到。** 不是技术手段不够，是档案里确实没有这些二进制 —— 作者把 0.06 之后的版本全部交给了 hotfile（一个已经关停的网盘），而 Wayback 只抓到了它的等待页。

如果要继续找，唯一还有希望的方向（本次未做，因为不确定能否成功）：

1. **NicoVideo `sm15708149`**（页面上那个演示视频）—— 投稿者评论区/描述栏有时会贴新镜像。
2. **`http://ofuda.cc/`** —— 原站首页底部友链，可能是作者的新站，有可能重新托管。
3. **Twitter `@MtChocolate`** —— 原站首页直接挂了作者推特，是最可能拿到文件的活人渠道。
4. MD 自制软件社区（SpritesMind / SEGA-16 / 国内 MD 汉化圈）里搜 `apple_0.07` 或 "Bad Apple MD MtChocolate"，有可能有人当年存过。

### 7.8 复现命令

```bash
# 本机代理端口是 7890（skill 文档里写的 7892 在本机不通）
PROXY="-k -x http://127.0.0.1:7890"

# 页面本身
curl -s $PROXY -L "https://web.archive.org/web/20171119201045/http://68000.web.fc2.com/bad_apple.html"

# 全站 URL 清单
curl -s $PROXY "http://web.archive.org/cdx/search/cdx?url=68000.web.fc2.com*&output=text&collapse=urlkey&fl=original,timestamp,statuscode,mimetype,length&limit=5000"

# 单个文件的所有快照
curl -s $PROXY "http://web.archive.org/cdx/search/cdx?url=hotfile.com/dl/130776084/*&output=text&fl=original,timestamp,statuscode,mimetype,length"

# 下原始字节（id_ 后缀，必须）
curl -s $PROXY -L "https://web.archive.org/web/20131112043523id_/http://hotfile.com/dl/104968503/2304311/apple_0.06_.zip.html"
```

抓下来的现场文件留在 `.work/csm-crawl/`（`cdx_domain.txt` 339 行全站清单、`hotfile006.html` 等待页、`live.html` 现在的原站页）。
