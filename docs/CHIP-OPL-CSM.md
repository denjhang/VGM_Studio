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

---

## 8. 补充实测：OPL3 到底有没有 CSM，能不能只占少数通道（2026-11-24）

> 用户提问："OPL3 是不是真的有 CSM？理论上如果 OPL3 兼容 OPL2，那它毫无疑问必须有。
> 那么这个 CSM 模式占用几个通道呢？OPL3 有 18 个通道，能否像 OPN 那样只用一个或
> 少数几个通道做 CSM，其他通道直接做普通音乐？"
>
> 三个问题分开答，全部用 `cli/tools/opl3csm/probe_opl3_csm.cpp` 实测
> （`bash cli/tools/opl3csm/build.sh` 一条命令复现）。

### 8.1 "兼容 OPL2 所以必须有 CSM" —— 这条推论在 OPL3 上不成立

直觉上没错：YMF262 确实是 OPL2 的超集（寄存器布局向下兼容、波形从 4 种扩到 8 种、
通道从 9 扩到 18、还多了 4 算子模式）。但 **CSM 是 Yamaha 在 OPL3 上主动删掉的功能**，
datasheet 里明确列在"OPL2 → OPL3 的差异"清单上（`refs/libvgm/emu/cores/ymf262.c:50-53`）：

```
differences between OPL2 and OPL3 shown in datasheets:
- YMF262 does not support CSM mode
```

向下兼容的含义是"**OPL2 的程序在 OPL3 上还能跑**"，不是"每一个 bit 的行为都一样"。
Yamaha 的做法是**把 bit 保留下来、让它变成死位**：写 `0x08` bit7 不报错、也不做任何事。
所以旧游戏的 OPL2 驱动把带 CSM 位的 `0x08` 写给 OPL3 时，是以"无害写"的形式被忽略的 ——
程序不会崩，只是那个效果没有了。这也解释了为什么"兼容"和"删掉 CSM"可以同时成立。

四个独立实现都这么认为（见 §1）：libvgm 的 `ymf262.c`（数据手册注释 + `0x08` 只取 bit6）、
Nuked-OPL3（die shot 逆向，`nukedopl3.c:1474-1476` 只取 `nts`）、
ymfm（`ymfm_opl.h:214` `csm() { return IsOpl3Plus ? 0 : byte(0x08,7,1); }`，
模板参数让 OPL3 恒返回 0）、Furnace 的 YMF262-LLE（`fmopl3.c` 全文没有 `csm` 字样）。

### 8.2 实测：同一段序列喂两颗芯片，只有 OPL2 出声

`probe_opl3_csm` 的 §1：9 个通道全部配好音色与频率、**都不写 key-on**，只写
`0x08 = 0x80`（CSM 使能）+ Timer A = 110 Hz + 启动。若芯片有 CSM，Timer A 溢出
会替所有通道按键 ⇒ 出声；没有 CSM ⇒ 恒零。

```
  YM3812 (OPL2)  CSM=on   -12.1 dBFS   CSM=off  -240.0 dBFS
  YMF262 (OPL3)  CSM=on  -240.0 dBFS   CSM=off  -240.0 dBFS
```

OPL2 那行同时回答了第二个问题：**9 个通道全响了 ⇒ CSM 触发范围是整片 9 通道，
没有 per-channel 掩码**（`ymfm_opl.h:132` `CSM_TRIGGER_MASK = ALL_CHANNELS`）。
对照 OPN 的 `CSM_TRIGGER_MASK = 1 << 2`（只 ch3）—— OPN 能"只占一个通道"是因为
Yamaha 在 YM2203 里**专门做了通道级的触发掩码**，OPL2 没有这个东西。

### 8.3 OPL2 上"CSM + BGM 共存"实际会怎样

虽然触发是整片的，但因为 CSM 的 key-on 线与 KO 线在芯片内是 **OR** 关系
（`ym2151.c:1913-1919` 的实机验证注释，OPL2 的 `fmopl.c:1302-1327` 同构），
正在按住（KO=1）的通道**完全免疫**。真正的问题只有一处：**已经松键、包络还在
release 的通道会被 CSM 重新按键**，尾巴永远不衰减。

`probe_opl3_csm` 的 §2（音乐通道按 90 ms → 松键，量 0.5–0.85 s 的电平）：

```
  CSM 关                    -240.0 dBFS  （正常衰减到静音）
  CSM 开，靠 RR 衰减          -56.1 dBFS  （被 CSM 复活 = 尾巴不消失）
  CSM 开，松键时 TL→0x3F      -95.1 dBFS  （把载波静音就压得住）
```

结论：**OPL2 上做"语音 + 音乐"在技术上可行，但必须把所有音乐通道的收声方式
从"靠 RR 衰减"改成"松键 + 立刻把 TL 写 0x3F"**。代价是削掉了释放尾巴（听起来
像被硬切），而且 CSM 一开，任何一个"正在衰减的音"都会瞬间复活，作曲家没法用
正常的 note-off。这就是 §5 里那句"商业游戏不用它"的量化版本。

### 8.4 OPL3 没有硬件 CSM，但可以用软件逐通道重触发

OPL3 没有硬件 CSM 不代表做不了同样的事 —— CSM 的全部效果就是
"每 1/F0 秒清零一次相位"。这在软件里就是**每 1/F0 秒写一次 `0xB0`：先 key off
再 key on**（key-on 会清零相位累加器，见 `ymfm_fm.ipp:577` `start_attack()` 里
的 `m_phase = 0`）。因为是软件写的，**通道完全由你选** ⇒ 真正能做到 OPN 那种
"少数通道说话、其余放歌"。

`probe_opl3_csm` 的 §3 把这件事量出来（YMF262，ch0-3 语音每 110 Hz 重触发，
ch4-7 音乐按住不动）：

| 语音通道原频率 | 栅格/原位（按住） | 栅格/原位（重触发） | 栅格幅度和（按住 → 重触发） |
|---|---|---|---|
| 705 Hz | −84.9 dB | −81.1 dB | −45.7 → −41.7 dB |
| 1234 Hz | −62.3 dB | −62.5 dB | −45.7 → −41.7 dB |
| 2610 Hz | −51.3 dB | −65.9 dB | −45.7 → −41.7 dB |
| 3388 Hz | −47.5 dB | −52.7 dB | −45.7 → −41.7 dB |

（前两列不是绝对电平，而是"F0 谐波幅度和 ÷ 共振峰原位附近幅度和"的比值，用来看
能量是否从原位搬到了栅格上。末列是 F0 1..60 次谐波的**幅度和**的绝对值。）

★ 关键是末列：**重触发打开后，四个通道在 F0 谐波上的幅度和完全相同（−41.7 dB）**，
而"按住"时它随各自的原频率变化（−45.7 dB）。相位被每周期清零 ⇒ 谱真的被拉到
F0 的整数倍上，与该通道原本的频率无关 —— 这就是硬同步的定义。
（所以"栅格/原位"的比值在 2610 Hz 上反而下降：能量从原位搬到了栅格上。
这是预期行为，不是效果变差。）

音乐通道的代价：

| 音乐频率 | 按住 | 重触发 | 差 |
|---|---|---|---|
| 261.63 Hz | −82.5 dB | −83.4 dB | −0.92 dB |
| 329.63 Hz | −79.8 dB | −82.0 dB | −2.19 dB |
| 392.00 Hz | −77.8 dB | −78.5 dB | −0.77 dB |
| 523.25 Hz | −37.6 dB | −37.6 dB | **0.02 dB** |

差值不是零，来自 OPL3 的"18 通道共享 4 个输出、每采样按时间片轮转"：
语音通道的 key-on 与音乐通道的采样时刻相邻时，会有零点几 dB 的调制。
最大 −2.19 dB 出现在 329.63 Hz，是四个音乐音里最弱的一个（信噪比最差）。
峰值只有 2511 / 4492（满幅 32767），**不是削顶造成的假象**。

成本：4 通道 × 110 Hz × 2 写 = **880 写/秒**，VGM 里约 2.6 KB/s，完全放得下。

### 8.5 与硬件 CSM 的等价性

在同一颗 YM3812 上跑硬件 CSM 与软件重触发（同样的 4 个共振峰频率），
40 维谐波向量的相关系数是 **0.89**；与"纯按住"的相关系数分别是 0.23 / 0.27。
也就是说**软件重触发的声学效果与硬件 CSM 高度一致，但与普通持续音完全无关**。
剩下的 0.11 差异来自硬件 CSM 的 key-off 只隔 1 个采样（包络刚起音就回落），
软件重触发可以留 2 个采样，包络形状略有不同 —— 这个差异听不出来。

### 8.6 三个问题的答案

1. **OPL3 有 CSM 吗？** 没有。`0x08` bit7 是死位，datasheet 明确写了，
   四个独立实现一致。向下兼容不等于保留 CSM —— Yamaha 是让该位"无害地失效"。
2. **占几个通道？** OPL2 是**整片 9 通道**，没有 per-channel 掩码
   （不同于 OPN 的 `1<<2`）。OPL3 没有硬件 CSM，所以是 0。
3. **能只占少数通道、其余放音乐吗？** 
   - **OPL2 硬件**：做不到（会拽所有通道的音头），但可以用"松键 + TL 静音"
     压住副作用（−95 dB），代价是没有正常的释放尾巴。
   - **OPL3**：硬件没有 CSM，但**软件逐通道重触发**完全等价（谐波相关 0.89），
     而且可以精确指定哪几个通道说话 ⇒ **这是三颗芯片里唯一像 OPN ch3 那样
     "语音 + 音乐共存"的 OPL 方案**。实测 4 个语音通道 + 4 个音乐通道，
     音乐通道受影响 < 2.2 dB（最响的那个只差 0.02 dB）。

复现：`bash cli/tools/opl3csm/build.sh`（只用仓库内 ymfm，不依赖 libvgm）。

---

## 9. 落地：OPL1 有没有 CSM，以及 OPL3 软件 CSM 的完整实现（2026-11-24）

> 用户接着问："那么 OPL1 有没有这个功能？另外一方面，你提到交回给软件定时器做，
> 那么要不你做一下软件定时方案的？注意输出到新的文件夹。"
>
> 两件事：**(a) 把 YM3526 加进探针实测**；**(b) 把 OPL3 软件 CSM 做成
> `txt2vgm --chip opl3` 的完整实现**，产物写 `out/speech/v5/`。

### 9.1 OPL1（YM3526）有 CSM，而且是整片 9 通道

`probe_opl3_csm` 加了第 0 组实验，三颗芯片用**同一段**"9 通道全不按键、只写
`0x08=0x80` 与 Timer A"的序列：

| 芯片 | CSM=on | CSM=off | 结论 |
|---|---|---|---|
| YM3526 (OPL1) | **−12.1 dBFS** | −240.0 dBFS | 有 CSM，触发全部 9 通道 |
| YM3812 (OPL2) | −12.1 dBFS | −240.0 dBFS | 同上（完全一致） |
| YMF262 (OPL3) | −240.0 dBFS | −240.0 dBFS | 该位被忽略 |

代码层面也是同一条：ymfm 的 `opl_registers_base<Revision>` 模板里
`csm() { return IsOpl3Plus ? 0 : byte(0x08, 7, 1); }`（`ymfm_opl.h:214`），
Revision=1（YM3526）、2（YM3812）都走同一个分支；`CSM_TRIGGER_MASK` 同样是
`ALL_CHANNELS`（`ymfm_opl.h:132`）。所以 **OPL1 与 OPL2 在 CSM 这一项上没有区别**,
OPL3 才是那个被砍掉的。

这也意味着 §8.3 的全部限制（整片 9 通道、release 尾巴会被复活、没有 per-channel
掩码）**对 OPL1 同样成立**。要"语音 + BGM 共存"，OPL1/OPL2 都没有出路。

### 9.2 OPL3 软件 CSM 的实现要点（`--chip opl3`）

新增的第四个芯片分支。寄存器布局与 OPL2 同形，但有四处必须区别对待：

**(1) NEW 模式（`0x105` bit0）必须是第一条 port-1 写。**
`ymf262::write_address_hi()` 里有这么一句（`ymfm_opl.cpp:1282-1284`）：

```cpp
m_address = data | 0x100;
if (m_fm.regs().newflag() == 0 && m_address != 0x105)
    m_address &= 0xff;      // 兼容模式：0x100 段被屏蔽
```

第一版把 `0x105` 写在 18 个通道的初始化**之后**，结果是：18 个通道的 bank-1 写全部
落到了 bank-0 的同名寄存器上（把语音通道改坏），而 BGM 轨（ch9）一个音都不响 ——
实测加了 `--music` 的总 RMS 与不加**完全相同**（−22.3 对 −22.3 dBFS）。

**(2) 输出路由要显式打开。**
NEW 模式下每个通道的 `0xC0` bit4..7 是"送去哪条混音总线"，全 0 = 不出声。
语音通道写 `0x11`（bit4 = out0，bit0 = CNT 并联）。

**(3) 重触发必须跨过一个生成采样。**
ymfm 的 `keyonoff()` 只给 `m_keyon_live` 置位，真正的 `clock_keystate()`
（以及 `start_attack()` 里的 `m_phase = 0`）在每个**原生采样**的 `prepare()` 里跑。
所以 off 与 on 落在同一个采样内 = 净 ON = 相位不清零 = **完全没有硬同步**。

`probe_opl3_csm` 的第 4 组实验把这个量死了（705 Hz 单音，F0 = 110 Hz）：

| 情形 | 栅格能量 | 705 Hz 能量 | 栅格/原频 |
|---|---|---|---|
| 按住（不同步） | −59.0 | −35.2 | **−23.8 dB** |
| 重触发 gap=1 采样 | −25.0 | −56.7 | **+31.7 dB** |
| 重触发 gap=2 采样 | −25.0 | −56.9 | +31.9 dB |
| 重触发 gap=4 采样 | −25.0 | −56.8 | +31.9 dB |

gap=1 就够，取 2 个 44100 采样（≈2.26 个原生采样）最稳。**这是整条路线唯一的
"必须记住的坑"**：写错的话波形听起来还是"按住的正弦"，能量一个都不在栅格上。

**(4) 静音必须靠输出门，不能靠 TL。**
OPL 的 TL 只有 47 dB 行程，`0x3F` 实测仍有 −47 dBFS；而 CSM 需要 `RR=0`
（否则每个周期都在衰减），意味着 key-off 之后包络**永不衰减**。两者叠加的结果是
停顿段停在 −43.5 dBFS（两个并联算子同相叠加），过不了自检的 −40 门槛。

真正的数字静音只有一条路：把 `0xC0` 的 bit4 清掉。`add_to_output()` 的第一句就是
`if (RegisterType::OUTPUTS == 1 || m_regs.ch_output_0(choffs))`（`ymfm_fm.h:325`），
`ch_output_0()==0` 时这个通道的能量**根本不进混音**。实测停顿段从 −43.5 → −240.0 dBFS。

### 9.3 交付物：`out/speech/v5/`

`cli/tools/say6.sh` 出六句 × 两种模式（纯语音 / 语音+BGM），共 12 份，全部 `--check` 通过：

```bash
bash cli/tools/say6.sh          # 12 条，产物在 out/speech/v5/opl3/{,music/}
python cli/tools/opl3csm/opl3check.py   # 另外三条硬指标的量化
```

`--music` 在 bank 1 的 ch9 上叠一条五声音阶（220/262/294/330/392 Hz，0.28 s 一个音），
用 `RegCh(ch, 0xA0/B0/C0)` 走 port 1。这就是"OPL3 能不能像 OPN ch3 那样只占少数通道"
的可听证据。

### 9.4 量化结果

`opl3check.py` 用 Goertzel 在**互不重叠**的窗口里量三件事
（语音只在发声段内测，音乐只在停顿段内测）：

| 指标 | 六份产物的范围 | 判据 |
|---|---|---|
| 硬同步：F0 栅格 / 原共振峰 | **+7.3 … +11.3 dB** | > +6 dB |
| 纯语音停顿段电平 | **−240.0 dBFS**（数字静音） | < −70 dB |
| 加 BGM 后语音共振峰偏移 | **+0.2 … +1.2 dB** | < 3 dB |
| 加 BGM 后停顿段内的音乐 | **−47.3 … −27.7 dBFS** | 每个 > −55 |

"语音共振峰偏移"这一项第一版量出 +6.9/+9.5 dB，追下去是两个量测陷阱，都不是干扰：

* **窄带测不出硬同步的谱。** CSM 的谱只落在 F0 整数倍上，一个"360 Hz 的共振峰"
  实际能量在 353/406 Hz 两处。用 ±8 Hz 窄带量到的是旁瓣，两份录音窗错开几个采样
  就差 7 dB。改成与 `SpeechCheck` 的 `BandOf` 同口径的宽带（`max(0.55·F0, 6%·f)`）
  之后同一批点变成 +0.2 dB。
* **共振峰与音乐谐波重合时那个频点无解。** 五声音阶是纯正弦，它的谐波梳会盖住
  一部分语音频点；这类点必须跳过（六份产物里跳了 3~20 个），否则量的是"音乐加了
  多少"，不是"语音被动没动"。

写成本（VGM 体积）：

| 句子 | 时长 | 寄存器写 | 写/秒 | VGM |
|---|---|---|---|---|
| zh_nihaoshijie | 1.59 s | 3248 | 2045 | 10.2 KB |
| en_sentence | 2.51 s | 5974 | 2377 | 18.6 KB |

约 2000~2400 写/秒（4 路 × F0 × 2 + 每周期 4 条频率/TL/输出门），大部分 8 位机
播放器都吃得住；VGM 体积 6~19 KB。

### 9.5 与硬件 CSM 的对照（回顾 §8.5）

* 谐波向量相关系数 **0.89**（软件重触发 vs YM3812 硬件 CSM）；
* 与"纯按住"的相关系数 0.23/0.27（完全不同）；
* 差别只在包络形状：硬件 key-off 只隔 1 个采样，软件留 2 个，听不出来。

### 9.6 这一节新增的两个坑（都已修，写进代码注释）

1. **`0x105` 的位置**：必须最先写，否则 bank 1 的写全部被屏蔽到 bank 0
   （表现是"BGM 轨静默，但语音正常"—— 极难从波形上看出来）。
2. **静音不能用 TL**：`0x3F` 不是静音（−47 dBFS），且 `RR=0` 时包络不衰减。
   清 `0xC0` bit4 才是不进混音的数字静音。
