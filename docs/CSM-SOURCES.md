# CSM 实机资料汇编（论坛原文存档）

> 2026-11-16 存档。用户在讨论 CSM 时贴进来的五份社区原文，**按主题完整保留**，只删掉了页面导航、广告、MSX 电台播放列表这类与内容无关的 UI 噪声。
> 这些资料是**实机测试**（不是模拟器推断），与 `CHIP-OPL-CSM.md` 的源码结论互补：源码告诉你"模拟器怎么实现"，这里告诉你"真芯片怎么表现"。**两者冲突时以这里的实机测试为准。**
> 由这批资料提炼出的技术修正，见 `CHIP-OPL-CSM.md` 第 8 节。

**来源清单**

| # | 站点 | 标题 | 作者/年份 | 价值 |
|---|---|---|---|---|
| 1 | SpritesMind | Undocumented YM2612 register $2C | Oerg866，2012 | ★★ 未公开测试寄存器 `$2C` bit5：PCM 音量与平滑声像 |
| 2 | MSX.org | undocumented call on CX5M gives short speech in japanese | panzerboy / Jipe，2010 | ★★ 真实存在的 CSM 语音产品（YM2151 + `CALL SAY`） |
| 3 | DefleMask | YM2612 多频模式和 CSM 模式 | marcb0t 等，2013–2016 | ★ tracker 侧实现诉求与测试 ROM 线索 |
| 4 | SpritesMind | YM2612 CSM 文档（Nemesis 实机测试） | Nemesis，2008 | ★★★ **最有价值**，CSM 完整行为规格 |
| 5 | SpritesMind | YM2612 CSM 模式 - 语音合成 | walker7 等，2012 | ★ 共振峰思路、Bad Apple 出处、CX5M 线索 |
| 6 | ChipMusic.org | Sega speech synthesis CSM 音效 | Aly James，2013 | ★★ 可下载的 CSM 测试 ROM + 语音样例音频 |

---

## 1. SpritesMind — Undocumented YM2612 register $2C（Oerg866，2012-04-15）

原文 URL（未核）：`http://gendev.spritesmind.net/forum/viewtopic.php?t=1118`

### 背景

2008 年作者在做一个 Sonic 1 hack（"Sonic 1 Oergomized"），把 Columns III 的音乐移植到 Sonic 1 的声音驱动里。在真机上测试时，PCM 采样变得极响，整首歌其他部分都听不见。当时社区都说"PCM 通道的音量不可控"，所以这个现象被认为是 bug，被搁置了近四年。

2012 年跟 MarkeyJester 聊起，翻出旧 ROM 在 MD1、MD2、NoMad 三台机器上复现成功，于是开始逆向。MarkeyJester 定位到 **YM2612 寄存器 `$2C` 的 bit5**。

### 关键发现（作者原文摘要）

```asm
        move.b #$2C, ($A04000)
        move.b #$20, ($A04001) ; Set bit 5 (this is the relevant bit)
```

设置 bit5 后：

- **PCM 音量被抬到 FM TL 0**（而不是原本的 FM TL 16）。据作者所知无法用别的位改变这一点，"只有这一位能做到"。
- **FM 被静音**（作者验证方式：向 DAC 寄存器 `$2A` 持续写 `$80`，同时以约半秒间隔对所有通道的算子 key off 再 key on、并给所有 FM 通道载入很响的音色 —— 听不到 FM）。
- **PCM 声像会被 FM 通道的 L/R 位拖动**，而且是平滑拖动。

### 排除了哪些因素（逐条实测）

| 因素 | 结论 |
|---|---|
| FM 波形 | **无关**。载入任何音色都一样。 |
| FM Total Level | **无关** |
| FM Key on | **无关**。所有 key on 位为 0、甚至完全不载入音色，照样生效 |
| FM 频率 / 滑音 | **无关** |
| 逐个打开算子的 key on 位 | 无效（"Bupkis, it still sounds the same"） |
| DAC 关闭 | **PCM 仍然出声**（作者惊呼 "PCM output still works when DAC is turned off but $2C is turned on (!!)"） |

**唯一有影响的是：有多少个 FM 通道那一侧的 L/R 位被置 1。**

### 具体是哪些通道（原文）

> When Bit 5 of YM Register $2C is set to 1, Panning gets affected by the L/R part of the L/R/AMS/FMS reg of these channels:
>
> - `$B4` in Bank 1 for Channel FM1
> - `$B5` in Bank 1 for Channel FM2
> - `$B6` in Bank 1 for Channel FM3
> - `$B4` in Bank 2 for Channel FM4
> - `$B6` in Bank 2 for Channel FM6

**FM5 被排除在外**（"it gets affected by every FM channel *except* FM5, meaning FM1,2,3,4 and FM6"）。只需要写这几个寄存器本身，不需要 key on、不需要载入音色。

### 音量对比

- `$2C` 全 FM 通道关闭时，PCM 比普通 `$2B` DAC 模式**响约 4 倍**。
- `$2C` 与 FM6 开关状态之间还有音量差异（作者附图说明）。

### 讨论里的补充

- **Eke**：猜测 `$2B` 是"通道 6 开 DAC"，`$2C` 是"全部通道进 DAC 模式"；提出 `$2C` 可能是把通道 6 的 14 位输出直接拉满（`xxxxxxxx111111`），所以和 TL 无关。作者回应：不是绑在 FM6 上，所有通道等权影响（除 FM5）。
- **Chilly Willy**：猜测 FM 仍在正常工作，只是输出被 DAC 顶掉；建议设 `$2C` 后 key on 一个音色、等一会再关 `$2C`，看包络是否已经走到 sustain/release 来验证。**此实验在帖中未看到结果。**
- **Nemesis**：`$21` 是 FM 测试寄存器（高 6 位有已知功能，低 2 位未知），`$2C` 是 **DAC 测试寄存器**，推测 bit7/6 也可能有功能，可用于更精确地测 YM2612 的 DAC。
- **GManiac** 给出 `$21` 的实测：
  - bit3 停相位发生器（所有算子相位冻结，改 TL 仍能看到输出变化）；
  - bit4 只保留算子 4（即使在 ALG 7 下），输出出现 -256 的强制跳变；
  - bit5 让所有算子按各自 TL 输出最大幅度（不改 TL 也不改算法）。
- **Nemesis** 补充 `$21` 的 bit6/bit7：可从状态寄存器读出算子单元的 14 位内部输出，**这是他那批 YM2612 测试的关键工具**。bit7 选高/低 6 位，bit6 使能输出。
- **HardWareMan** 给出另一份 `$21` 解读（bit5 只走 attack 可能还有 decay、bit4 反相 DAC 数据极响、bit3 静音、bit2 定时器快 24 倍、bit1/0 无效），与 GManiac 的结论**有冲突**，帖中未裁决。

### 试听与 ROM（链接未核，大概率已死）

- `http://www.mdscene.net/~pvt/MDsmoothpanning.mp3`
- `http://www.mdscene.net/~pvt/bestpanning.mp3`（26KHz + 超平滑声像）

---

## 2. MSX.org — CX5M 的隐藏语音调用（panzerboy / Jipe，2010-09）

原文 URL：`https://www.msx.org/forum/msx-talk/software/undocumented-call-on-cx5m-gives-short-speech-in-japanese`

**这是 CSM 在真实产品里被用过的直接证据。**

提问者（panzerboy）在 CX5M 上乱试数字时，撞到一个"用女性日语声音说一小段话"的调用，问这是 MSX 彩蛋还是 CX5M 特有。

回答（Jipe）：需要 **SFG01 / SFG05** 模块 + **Music Macro 卡**，在所有 MSX 上都能跑。

出处：**YRM-104 FM Music macro speech synthesis (Japanese language)**，载于 MSX Club België/Nederland Nr. 39。

命令：

```
CALL INIT
初始化语音合成。之后用：
CALL SAY(1,<string>;)
```

字符串里除音素外可带控制参数：

| 参数 | 含义 |
|---|---|
| `V` | 音量 1–8 |
| `P` | 音高 1–24 |
| `S` | 速度 1–8 |
| `>` | 升调 |
| `<` | 降调 |

音素表（行=辅音，列=元音 `A E I O U N Q X`），原文以 `+` 标注哪些组合可用：`B C D F G H J K L M P Q R S T V W Y Z` 各能接若干元音，`A E I O U N X` 自身单独成音。另有 `CHA CHI CHO CHU`。

例句：

```
CALL SAY(1,"V8P3S8,<HAS8>ROO")
```

> 注：因为是为日语设计的，拼英语发音会很怪。

**为什么这条重要**：CX5M 用的正是 **YM2151（OPM）**，而 OPM 的 CSM 是**全片触发**（见 `CHIP-OPL-CSM.md` §2.3）。所以这条路径必然是"独占整颗芯片做语音"，与音乐不能共存 —— 正好印证了"商业游戏不用它是因为占用太大"。

---

## 3. DefleMask 论坛 — YM2612 多频模式和 CSM 模式（marcb0t 等，2013–2016）

原文 URL（未核）：DefleMask forum › General › "YM2612 multi-frequency mode and CSM mode"

### 2013-01-07 marcb0t → Delek

请求在 DefleMask 里实现 ch3 多频模式（当时已有实现但无效果参数）和 **CSM ch3 控制**。称 CSM 是"未公开的特殊模式，真机能跑，Yamaha 没告诉 Sega"，由 SpritesMind 的 **Nemesis** 通过逆向和反复实机测试发现。理解：**CSM 是共振峰合成控制器**，可以像老式电脑语音程序那样做音素。

### 2013-01-08 Delek 回复

> 我会研究一下这些隐藏模式是如何运作的，它们都需要更新内部的 DefleMask 模拟器……这些属性非常冷门，使用并不广泛，所以需要一些时间（**优先级较低，因为难度大且用户需求少**）。

### 2013-01-08 marcb0t：Shiru 的内核已支持

指 `fm2612.cpp`（VGM Music Maker 的 YM2612 内核），文件底部有 CSM 注释：

```cpp
/* CSM mode: if CSM key on has occured, CSM key off need to be sent       */
/* only if timer A hasn't overflowed again (i.e. CSM key on didn't occur) */
OPN->SL3.key_csm <<= 1;

/* CSM mode key on state still disabled */
/* CSM mode key off (verified by Nemesis on real hardware) */
FM_KEYOFF_CSM(cch[2],SLOT1);
FM_KEYOFF_CSM(cch[2],SLOT2);
FM_KEYOFF_CSM(cch[2],SLOT3);
FM_KEYOFF_CSM(cch[2],SLOT4);
OPN->SL3.key_csm = 0;
```

> 这段与 `refs/grauw/libvgm/emu/cores/fmopn.c` 的实现相同（`SL3.key_csm` 门控），是同一份 MAME 血统代码。

### 2013-01-25 jrlepage：多频参数建议

建议效果器 `18xy`：`x` = 0 关闭 / 1 影响算子 2 / 2 算子 3 / 3 算子 4；`y` = 相对算子 1 的半音偏移。

### 2013-01-31 marcb0t：更细的参数建议

`M1`–`M4` 分别控制四个算子的频率，`M140` 为同音同八度，上下每单位半音；`M101` 开启多频、`M111` 起调反馈。**并建议给 ch3 一个可展开的"每算子音符输入框"视图。**

### 2013-01-31 marcb0t：CSM 参数建议

`CSxx`：`01` 开启模式，更大的值改变 Timer A 速度从而改变元音。作者的猜测（**后被 Nemesis 的规格修正**）：

> 我的理解是，MD 硬件中的定时器 A 会以固定的速度不断地开启和关闭，然后你可以用定时器 A 产生的元音来输入音符。随着定时器速度的加快，你应该会听到更像"EEEEEEEEEE"的声音，而速度越慢，声音就会从"AAAAA"逐渐减弱到"OOOOOO"。

### 2013-02-03 起：模拟器支持情况

- **Genesis Plus GX（Wii）**："提高了 YM2612 核心的通用精度（SSG-EG、**CSM 模式**等）（基于 Nemesis 最近在真实硬件上的测试）"
- **Regen v0.95**："已添加正确的 CSM 模式支持。再次感谢 Nemesis。"

### 2016-09-15 B00daW：可用的调试方法（★ 实用）

1. **Aly James 做了个 CSM 工具**，含说明：`http://chipmusic.org/forums/post/169688/#p169688`
2. **Exodus 模拟器**能模拟 YM2612 寄存器 `$27` 的 CSM 和特殊模式
3. 载入 Aly James 提供的测试 ROM
4. `Debug > Mega Drive > YM2612`，选 Channel 3 单选按钮
5. **CSM 的正确模式是 `#2`，即 `$27` 的最高位为 1**。CSM 模式会随 F-num 与 Timer A 的值改变

补充线索：**YM2608（OPNA）手册**（Nemesis 的日文翻译 PDF）第 36 页有 ch3 CSM 文档，位值不同但生成行为相同。Exodus 音频核心开源。

### 2016-09-15 marcb0t 回帖

> 哎呀……我太喜欢这种挖坟贴了！……那时候我可是对 CSM 模式和 Sega Genesis 音效芯片的研究狂。要是 DefleMask 以后能用上 CSM 就好了。

### 2017-09-04 dj.tuBIG/MaliceX

问：**是否也可能支持 YM2151 的 CH1 CSM 模式？**（帖中无答复）

---

## 4. SpritesMind — YM2612 CSM 文档（Nemesis，2008-06-29）★ 最有价值

原文 URL（未核）：SpritesMind › "New documentation: an authoritative reference on the YM2612" 第 6 页

### 4.1 `$27` 模式位完整表（原文）

```
----------------------
|Mode| Behaviour     |
|----|---------------|
| 00 | Normal        |
| 01 | Special       |
| 10 | Special + CSM |
| 11 | Special       |
----------------------
```

- `00` = 正常，与其他通道相同。
- `01` = 特殊模式（每算子独立频率/八度）。
- `10` = **特殊模式 + CSM**。
- `11` = 特殊模式（**CSM 无效**）。

> **CSM 激活时特殊模式始终同时激活。CSM 仅在模式位为 `10` 时生效，`11` 时无效。**

### 4.2 启用条件（原文）

> 为了使 CSM 模式生效，必须**加载定时器 A**。换句话说，寄存器 `$27` 的第 0 位必须设置为 1。其他任何与定时器相关的标志，包括复位位和使能位，以及定时器 B 的状态，均不会对 CSM 模式产生任何影响。只要通道 3 模式和定时器 A 加载标志保持不变，更改这些设置也不会影响 CSM 模式的运行。

### 4.3 CSM 做什么（原文）

> 正确启用后，每次定时器 A 超时时，都会按以下顺序执行以下两个步骤：
> 1. 向通道 3 中的所有操作员发送按键开启信号；
> 2. 向通道 3 中的所有操作员发送按键关闭信号。
>
> 换句话说，在定时器 A 超时的瞬间，按键开启信号会立即触发，随后按键关闭信号也会立即触发。

**触发时机**：只在 Timer A 溢出时评估，不在 load 时评估；运行中改 CSM 位立即生效（下一次溢出按新状态走）。

### 4.4 ★ 关键推论：AR 必须是 \$1F（或 \$1E）

> 由于在 CSM 模式下，按键的开启和关闭同时发生，因此只有当音量初始值大于 0 时才能产生声音。这意味着 CSM 模式下 **Attack Rate 的唯一支持值是 `$1F`**，文档中将其描述为"无穷大"，表示通道的音量初始值由 TL 指定。测试表明，**设置为 `$1E` 也有效**，并且在此情况下产生的输出与 `$1F` 相同（可能在所有情况下都相同，需要进一步测试）。**所有其他 AR 设置都无法产生任何波形**，因为它们的初始音量为 0。
>
> 由于 AR 值只能为无穷大，并且按键关闭会立即发生，因此 **TL 和 RR 是控制 CSM 模式下包络的两个参数。DR、SR 和 SL 将不起作用。**

### 4.5 ★ CSM 与手动 key-on 的交互（原文）

> CSM 模式**不会触发"真正的"按键开启或关闭事件**。定时器 A 到期不会关闭已通过写入寄存器 `$28` 手动开启的运算符。对于任何已通过写入寄存器 `$28` 手动发送按键开启事件的运算符，CSM 模式**无法**触发按键开启或关闭，直到该运算符通过写入寄存器 `$28` 手动关闭为止。
>
> 换句话说，**CSM 模式仅影响当前处于关闭状态的运算符**。如果您手动开启通道 3 中的所有运算符，然后启用 CSM 模式，则在您发送手动关闭事件之前，CSM 模式不会生效。如果您从未发送手动关闭事件，即使运算符的输出衰减至 0，CSM 模式也永远不会生效。

> 这与 `ym2151.c:1913` 的注释是同一件事的两面：CSM keyon 线在芯片内部与 KO 线 OR，所以只有"普通 keyon 关闭"的算子才会被 CSM 推动。

### 4.6 只作用于通道 3

明确："CSM 模式是**仅适用于通道 3** 的特殊操作模式"。另在讨论中（Shiru）确认：**第二个 bank（ch4–ch6）没有 `$27` 以下的寄存器，因此 ch6 没有特殊模式，也就没有 CSM。**

### 4.7 测试 ROM 与音频（链接未核）

- ROM：`http://nemesis.hacking-cult.org/MegaDrive/YM2612/csmmode.bin`
- 源码：`http://nemesis.hacking-cult.org/MegaDrive/YM2612/csmmode.asm`
- 96KHz 录音（PAL MD1600）：`http://nemesis.hacking-cult.org/MegaDrive/YM2612/csmmode.wav`
- 内容：**用 CSM 生成渐弱、重复的 A6 音调**。
- 当时（2008）**没有任何 MD 模拟器支持 CSM**：不支持时该 ROM 只会静音。MAME/MESS 虽有实现但按源码注释是错的；HazeMD 只出一个持续音。

### 4.8 讨论中的其他实机结论

**Chilly Willy 提出的用法模型**（正好是语音合成的操作循环）：

> CSM 是为语音合成设计的，所以你可以这样做：
> 1. 设置所有 ch3 算子的频率以匹配你的共振峰。
> 2. 设置 TIMER A 并启用 CSM。
> 3. 循环：等待 TIMER A 溢出 → 把 TIMER A 设成音素的周期 → 设置下一个音素的共振峰算子 → 跳回循环。

> 这样能保证音素时序正确，同时允许你**提前**设置下一个音素。很多音素对时长非常敏感。
> 这类语音合成通常会有一张包含共振峰中心频率和音素长度的表。

**Nemesis 的补充：频率改动立即生效**

> 我刚刚测试过，频率更改会立即生效。如果您更改某个运算符的频率，则无论输出波形的当前位置或包络发生器的状态如何，新的频率都会立即用于下一个采样。
>
> 即使无法预先设置频率，也不会改变每个频率的有效时长，只会在每次定时器 A 溢出后频率更新之前引入一些轻微的延迟……**如果包络的衰减阶段非常明显，则这种现象最为显著，因为每次新按键的初始"起音"将使用前一个音素的频率。** 如果每次按键几乎没有衰减（听起来这很可能是它的预期用途），那么除了每个操作符接收频率变化之间存在的微小偏移之外，不会有任何明显的效果。

**Chilly Willy 的推断**：音素持续时间以 YM2612 时钟或 Z80 计都很长，不存在"来不及写算子"的情况。街机系统里可能把 INT 线接到 CPU，让 Timer A 产生中断，在中断处理里改 3–4 个算子。

**TmEE**：CSM 在 MD2（PAL VA1）上正常工作；音调上有差异，因为他用的 TL 太低（"低于 8 的值不应该使用"）。

### 4.9 ★ 定时器周期公式（Nemesis 实机验证）

```
Timer A period in microseconds:

TimerA = 144 * (1024 - NA) / M
   NA:     0~1023
   M:      Master clock (MHz)

Example, clock = 7.61 MHz
   TimerA(MAX) = 144 * (1024 - 0)    / 7.61 = 19376.61 us
   TimerA(MIN) = 144 * (1024 - 1023) / 7.61 =    18.92 us


Timer B period in microseconds:

TimerB = (144*16) * (256 - NB) / M
   NB:     0~255
   M:      Master clock (MHz)

Example, clock = 7.61 MHz
   TimerB(MAX) = (144*16) * (256 - 0)   / 7.61 = 77506.44 us
   TimerB(MIN) = (144*16) * (256 - 255) / 7.61 =   302.76 us
```

> 注意：**YM2612 的定时器周期是 YM2608 手册所述的一半**（即 YM2612 倒计时时间是 YM2608 的两倍）。

### 4.10 定时器重载行为（Nemesis 实测）

会重载的三种情况：

1. 计数器下溢时；
2. **load 位从 0 变 1 时**（即从停止变为运行；**不是**从上次停下的位置继续）。

不会重载的情况：

1. load 位已为 1 且再次写 `$27` 把 load 置 1；
2. 改复位位或使能位；
3. 修改定时器计数器寄存器自身。

> Eke 补充：至少模拟器没正确实现这点（"每次计时器加载值改变时，计数器都会重新加载"），应不影响任何游戏。

### 4.11 其他（同帖，非 CSM）

- `$29`（YM2608 的中断控制标志）在 YM2612 上**不存在**。
- `$2D/$2E/$2F`（预分频器）在 YM2612 上**不存在**。
- YM2612 中断线（MD 未连接）的完整行为：溢出时**先检查状态位**，只有状态位未置位才产生 INT；INT 保持到写复位位或再次溢出；中断处理程序退出前**必须写复位位**。
- 状态寄存器：YM2608 手册说锁存 `$FF` 读芯片 ID，**YM2612 上不适用**，任何地址读都返回普通状态。

---

## 5. SpritesMind — YM2612 CSM 模式 / 语音合成（walker7 等，2012-08）

原文 URL（未核）：`http://gendev.spritesmind.net/forum/viewtopic.php?t=1231`

### walker7 的开帖方案

> 一种方法是使用共振峰合成。首先，确保通道 3 和 6 处于 CSM 模式（YM2612 寄存器 `$27` 设置为 `%10xxxxxx`），然后为每个通道中的每个运算符设置一个共振峰。我认为这还需要用到定时器 A。
>
> 可以参考元音及其共振峰列表。例如元音 "u" 的共振峰为 f1 = 320 Hz 和 f2 = 800 Hz。

**（帖中立刻被纠正：ch6 没有 4 频模式，也没有 CSM —— TmEE："频道6没有4频模式。"）**

### 各楼回应

- **Stef**：想试，好奇为什么没游戏用，"也许是因为音质太差、难以理解"。
- **huge**：**"可能只是文档写得太烂了。"**
- **sega16**：★ 直接给出 Bad Apple 出处 ——

  > 一位日本女孩把它和一段被过誉的视频一起使用。`http://68000.web.fc2.com/bad_apple.html`
  > 即使听起来很糟糕/很假，但我认为它对那种邪恶机器人统治世界你必须拯救世界的游戏，或者几乎任何与机器人有关的游戏都很有用。

- **mamizu**：Bad Apple 视频中链接的网站之一提供了 **PC-8801 上 OPN/OPNA 的 CSM 编程信息**，还链接到 NND 上一个演示"在 88pro 波表合成器上通过 MIDI 实现正弦波合成"的视频。
- **Charles MacDonald**：值得研究 **Yamaha CX5M（MSX）的 BASIC ROM**，它支持一条用 **YM2151 的 CSM** 的语音命令。是 Z80 代码，应该不难弄清这些命令与 YM2151 编程的关联，"假设它们有一些相似之处，我们或许可以从中推断出 YM2612 CSM 的工作原理"。指向 MSX.org 那个帖子（本文档第 2 节）。

---

## 6. ChipMusic.org — Sega speech synthesis CSM 音效（Aly James，2013-05）

原文 URL：`http://chipmusic.org/forums/topic/…`（B00daW 引用的直达帖：`http://chipmusic.org/forums/post/169688/#p169688`）

### boomlinde 的压缩思路

> 我做了一些编码实验，非常适合这种音频模式 —— **将样本压缩成 M 微秒窗口内最显著的 N 个正弦分量**。然后你只需要对分频点的数量及其振幅进行编码。对于 25 Hz 的 4 个分量，你大概可以将其降到 **800 bps**。
> 对于语音合成，你可以使用预滤波器来严格限制频谱，但我不太确定哪种方法能产生最佳的语音合成整体效果。

> 这段与 Stack Overflow 上 Raffzahn 的"正弦波合成"说法同源，但更精确：**窗口长度 = Timer A 周期**，每窗口存 N 个频率 + 幅度。

### Aly James 的回应

> 100Hz–5000Hz 的频率范围应该足以进行语音分析。我需要类似的功能来制作一个适用于 FMDrive 的工具：
> `Wav 人声样本 >> FFT 分析 >> 共振峰频率 + 振幅 >> MIDI`
> 语音中的 4 个主要共振峰 >> FRQ 到运算符 F 值 >> MIDI 音高或 MIDI 音符
> 频谱功率的 4 个级别 >> Db 到运算符 TL >> MIDI 音量或 TL(cc)
> 这些应该输出 OP4、3、2 和 1 的 4 个 midi 文件。

> 这就是把 CSM 当"4 声道加法合成器"用的完整工具链构想：**4 个算子 = 4 个共振峰**，频率进 F-num，幅度进 TL。

### ★ 可下载的测试 ROM（原文说明）

```
FMDrive VSTi development test mode.
Runs on real MD1 and Regen emulator.
Use at your own risk.

Using 2 operators on CH3: OP2 > OP4.
ROM starts in normal mode until button C is pressed
(then it will be in CSM or special mode until ROM reset).
At startup a key on CH3 is set and basic registers are set.

Controls: on PAD 1
(PAD 2 also has a control for OP2's TL... can't remember which one ^^)
-------------------------------------------------------------------------------------
START : key on/off (OP2 + OP4)

A : Press sets OP2's AR to 1F, press again sets OP2's AR to 00.
    So if you want OP2 modulating OP4 keep it pressed.

B : Key on OP2, key off OP4.

C : Press = CSM mode (timer A speed auto on/off)
    Press again = special mode (independently set frequency via right)

Left  : algorithm 0 -> 7, then wraps
Right : OP2's FRQ changes (changes block, down, then wraps)
Down  : OP4's FRQ changes (changes block, down then wraps)
Up    : timer A period (down then loops)
```

下载：`http://www.alyjameslab.com/tutorials/FM...test03.bin`

> 注意 ROM 说明里 `C` 键"按一次 CSM（timer A 速度自动开关），再按一次 special 模式" —— 说明**这两个模式是互斥切换的**，与 Nemesis 的 `$27` 表格（`10` = special+CSM 同时开）一致：CSM 必然伴随 special。

### ★ 语音样例音频（原帖链接）

| 文件 | 内容 |
|---|---|
| `http://www.alyjameslab.com/tutorials/MSX_CSM.wav` | **MSX 游戏 Zeilard 里的 CSM 语音样本**（真实商业软件用法！） |
| `http://www.alyjameslab.com/tutorials/FMDrive_CSM.wav` | FMDrive VSTi 里的 CSM 随机语音 |
| `http://www.alyjameslab.com/tutorials/hellocsm.wav` | **用快速衰减说 "HELLO"**（先快放再放慢） |

原文评述：

> 在这两个例子中，**正弦波伪影都很明显，因为包络发生器上没有衰减**。
> 现在让我们快速衰减，这样结尾处的瑕疵就不那么明显了。

> 这条与 Nemesis 的"TL 和 RR 是 CSM 下仅有的两个包络参数"完全吻合：**不衰减 → 每周期方波般突变的相位 → 明显正弦伪影；用 RR 快速衰减 → 声门脉冲形状 → 像人声。**

Cubase 截图说明：自动化轨道（算子频率）与频谱图的能量变化形状相似 —— "不同频率的正弦波叠加起来，就形成了我们所说的声带共振峰"。

---

## 7. 这批资料带来的技术修正（要点）

1. **CSM 下 key-on 与 key-off 是同一瞬间**，所以 **AR 必须是 `$1F`（或 `$1E`）**，其他 AR 完全不出声。**TL 和 RR 是唯一有效的包络参数**，DR/SR/SL 无效。
2. **CSM 只影响"当前处于关闭状态"的算子**。手动 key-on 过的算子必须先手动 key-off，CSM 才接管。
3. **`$27` 只有 `10` 是 CSM，`11` 不是**；且必须同时置 **bit0（Timer A load）**，与其他定时器标志无关。
4. **只有 ch3 有 CSM**，ch6 没有特殊模式也没有 CSM（第二 bank 无 `$27`）。
5. **Timer A 公式**：`TimerA(us) = 144*(1024-NA)/M`（7.61MHz 下范围 18.92 ~ 19376.61 us），且 **YM2612 是 YM2608 手册所述周期的一半**。
6. **频率改动立即生效**，不会等下一次 key-on；因此用"提前写下一个音素"的流水线是安全的，但衰减明显时首个采样会用旧频率。
7. **真实产品确实用过 CSM**：MSX 的 `CALL SAY`（YM2151，CX5M + SFG01/05 + Music Macro 卡，YRM-104）和 **MSX 游戏 Zeilard** 的语音样本。
8. **`$2C` 是另一个独立的未公开寄存器**（DAC 测试寄存器），bit5 做 PCM 平滑声像 + 提亮，与 CSM 无关，但同属"MD 未公开特性"。
