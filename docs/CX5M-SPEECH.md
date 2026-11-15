# CX5M 的日语语音合成（YRM-104 + SFG-01/05，YM2151 CSM）

> 2026-11-16。**这是 CSM 在真实商业软件里被用过的直接证据**，也是目前唯一能找到完整"怎么用"文档的 CSM 应用。
> 本文只记录**已拿到的资料和方法**，不做逆向（下一阶段再做）。
> 资料来源：`https://cx5m.file-hunter.com/speech.htm`（原 `cx5m.net` 的镜像，站点至今在线）。

> **关于 "YRW"**：用户提到"网页上那个直接产生日语的方法（用 YRW 的）"。已把站点全部 7 个页面（`speech.htm`/`software.htm`/`home`/`hardware`/`blog`/`links`/`midislav`）grep 过一遍，**型号只出现 `YRM` 系列（101/102/103/104/105/301–306/501/502/506），没有任何 `YRW`**。
> 站上唯一有日语语音文档的就是 **YRM-104 FM Music Macro**（`speech.htm` 全部内容），本文按它整理。如果 `YRW` 是另一件货（Yamaha 的语音模块型号），那它不在这批资料里，需要另找来源。

---

## 1. 硬件前提

| 件 | 说明 |
|---|---|
| **SFG-01** 或 **SFG-05** | FM 音乐模块，插在 CX5M 的模块槽。**这就是 YM2151（OPM）** —— 所以 CSM 是 OPM 的全片触发（见 `CHIP-OPL-CSM.md` §2.3） |
| **YRM-104** | FM Music Macro 卡（软件载体，含语音合成例程） |
| 主机 | 任意 MSX（Jipe 原话："work on all MSX"），CX5M 不是必需的 |

SFG-05 的 ROM 是 32K，映射 `&h0–&h7FFF`，从 MSX-BASIC 用 `CALL MUSIC` 进入。
SFG-01 的 ROM 是 64K。
**ROM 映像起始地址**（`software` 页原话）：

> All ROM images start at 4000h except for the SFG-05 cartridge (which starts at 0000h)

这条对后面反编译很关键 —— YRM 系列的卡带 ROM 载入地址是 `4000h`，但 SFG-05 是 `0000h`。

---

## 2. 用法（原文完整保留）

出处标注：**YRM-104 FM Music macro speech synthesis (Japanese language)**，Published by **MSX Club België/Nederland Nr. 39**。

### 2.1 两条 BASIC 命令

```basic
CALL INIT
```

初始化语音合成。之后才能用 SAY。

```basic
CALL SAY(1,<string>)
```

第一个参数固定写 `1`（原文只给了 `1`，语义未说明）。

### 2.2 字符串里的控制参数

在音素串之外，可以插入以下单字母参数控制整句的读法：

| 参数 | 含义 | 范围 |
|---|---|---|
| `V` | 音量 | 1–8 |
| `P` | 音高 | 1–24 |
| `S` | 速度 | 1–8 |
| `>` | 升调 | — |
| `<` | 降调 | — |

### 2.3 音素组合表（★ 原文表格，逐格核对过）

行是辅音，列是元音/韵尾 `A E I O U N Q X`。`+` = 该组合可用。

| | A | E | I | O | U | N | Q | X |
|---|---|---|---|---|---|---|---|---|
| **A** | + | + | + | + | + | + | + | + |
| **B** | + | + | + | + | + | | | |
| **C** | | | + | | + | | | |
| **D** | + | + | + | + | + | | | |
| **E** | + | + | + | + | + | + | + | + |
| **F** | + | + | + | + | + | | | |
| **G** | + | + | + | + | + | | | |
| **H** | + | + | + | + | + | | | |
| **I** | + | + | + | + | + | + | + | + |
| **J** | + | + | + | + | + | | | |
| **K** | + | + | + | + | + | | | |
| **L** | + | + | + | + | + | | | |
| **M** | + | + | + | + | + | | | |
| **N** | + | + | + | + | + | + | + | + |
| **O** | + | + | + | + | + | + | + | + |
| **P** | + | + | + | + | + | | | |
| **Q** | + | + | + | + | + | | | |
| **R** | + | + | + | + | + | | | |
| **S** | + | + | + | + | + | | | |
| **T** | + | + | + | + | + | | | |
| **U** | + | + | + | + | + | + | + | + |
| **V** | + | + | + | + | + | | | |
| **W** | + | + | + | + | + | | | |
| **X** | + | + | + | + | + | + | + | + |
| **Y** | + | + | + | + | + | | | |
| **Z** | + | + | + | + | + | | | |

读法：

- 元音行（`A E I O U`）和 `N X` 有全部 8 列 → 可以单独成音、也能接韵尾。
- 辅音只有前 5 列（`A E I O U`）→ 辅音必须接元音。
- `C` 只有 `CI` / `CU` 两格 —— 日语里 `か行` 的 `chi` 和 `tsu` 是特殊拍，其余 `ca/ce/co` 不合法。
- `N`、`Q`、`X` 三个韵尾列只对元音行和 `N/X` 行开放。日语三百六十度意义上：`N` = 拨音「ん」，`Q` = 促音（っ，停顿），`X` 推测是长音或无声化元音（**推断，原文没解释**）。

### 2.4 额外的三字组合

原文：

> In addition to these combinations above it's also possible to combine the following three letters: **CHA CHI CHO CHU**

注意只列了 `CHA CHI CHO CHU` 四个（原文说 "three letters" 指的是三个字母拼一个音，不是三个词）。

### 2.5 例句

```basic
CALL SAY(1,"V8P3S8,<HAS8>ROO")
```

拆解：`V8` 音量 8；`P3` 音高 3；`S8` 速度 8；逗号分隔；`<` 降调；`HA`；`S8`（这里的 S8 是速度 8 还是 `SA` 拼错/简写**存疑**，原文照抄）；`>` 升调；`ROO`（`RO` + 长音 `O`）。

原文自评：

> Since the speech synthesis is aimed at the Japanese language it can be difficult getting the right pronouncation.

**所以这是日语专用，拼英语会很怪。**

---

## 3. 这套东西跟 CSM 的关系（推断，待反编译验证）

CX5M 的 FM 单元是 **YM2151/OPM**。OPM 没有 `CALL SAY` 这种东西的硬件支持，唯一的语音相关硬件特性就是 **CSM（寄存器 `0x14` bit7）**，即"Timer A 每次溢出就把全部 32 个算子的相位清零、包络重启"。

因此合理的实现路径是：

1. `CALL INIT` 初始化：算子频率表、包络参数（按 Nemesis 的实机结论，CSM 下 **AR 必须是 `$1F`，TL 和 RR 是唯一有效的包络参数**）。
2. 每个音素 = 一组 4~8 个共振峰的 (KC/KF, TL) 参数表。
3. `CALL SAY` 按 `S`（速度）决定 Timer A 的周期（= 音节/浊音脉冲率），按 `P`（音高）设置基频，按 `V` 设置 TL 偏移。
4. 逐帧把音素参数写进 CSM 对应的通道组。

**以上是结构推断，不是实测。**`CALL INIT`/`CALL SAY` 的真实入口地址、参数格式、音素表在 ROM 里的位置，都要靠反编译 YRM-104 的 ROM 才能确认 —— 这正是下一步的工作。

值得注意的一点：OPM 的 CSM 是**全片 32 个算子一起重触发**（`ym2151.c` 里循环 `oper[0]`..`oper[31]`），所以 `CALL SAY` 一旦运行，整颗 OPM 就不能同时播音乐了。这和"CX5M 上语音是独占功能"的形态吻合。

---

## 4. 已落盘的资料

### 4.1 目录

```
refs/cx5m-csm/
├── pages/          站点页面（原样保存，SHIFT_JIS）
│   ├── speech.htm      ★ CALL SAY 文档页
│   ├── software.htm    ★ ROM 下载索引 + 起始地址说明
│   ├── home.html
│   ├── hardware.html
│   ├── blog.html
│   ├── links.html
│   └── midislav.html
└── rom/            全部 ROM（.zip 原始 + 解出的 .rom）
```

> 站点域名：`cx5m.file-hunter.com`（旧 `cx5m.net` 的镜像）。页面是 SHIFT_JIS，直接 `cat` 会乱码，要用 `iconv -f SHIFT_JIS -t UTF-8`。

### 4.2 ROM 清单（全部下载成功并校验）

| 文件 | 大小 | 说明 | 起始地址 |
|---|---|---|---|
| `YRM104.rom` | 32768 | **★ Music Macro = CALL SAY 的载体** | 4000h |
| `SFG05.rom` | 32768 | **★ FM 单元（YM2151）ROM** | **0000h** |
| `SFG01.ROM` | 65536 | FM 单元 ROM（SFG-01 版） | 0000h |
| `YRM101.rom` | 16384 | FM Music Composer | 4000h |
| `YRM102.rom` | 16384 | FM Voicing Program（`CALL FMV`） | 4000h |
| `YRM103.rom` | 16384 | DX7 Voicing Program | 4000h |
| `YRM105.ROM` | 16384 | DX-9 Editor | 4000h |
| `YRM301.rom` | 32768 | MIDI Recorder（`CALL MR`） | 4000h |
| `YRM302.ROM` | 32768 | RX Editor（`CALL RX`） | 4000h |
| `YRM303.ROM` | 49152 | MIDI Macro & Monitor | 4000h |
| `YRM304.ROM` | 32768 | TX-7 Voice Editor | 4000h |
| `YRM305.ROM` | 32768 | DX21 Editor | 4000h |
| `YRM-306.ROM` | 65536 | DX-7-II/FD Editor | 4000h |
| `YRM501.ROM` | 32768 | FM Music Composer II（`_FMC`） | 4000h |
| `YRM502.ROM` | 16384 | FM Voicing Program II（`CALL FMV`） | 4000h |
| `YRM506.ROM` | 32768 | FB-01 Voicing Program | 4000h |
| `CMP-01.ROM` | 49152 | CMP-01 工具（`download.file-hunter.com`） | — |
| `DMS1.ROM` / `DMS2.rom` | 16384 / 32768 | DMS 音序器（Carolyn Eng） | — |
| `CMW-31.rom` | 16384 | Keyboard Chord Master | — |
| `GAR-01.rom` | 32768 | Graphic Artist | — |
| `TWE-01.rom` | 49017 | Word Processor / Teleword Enhancer | — |
| `UGA-02.rom` / `UPA-01.rom` | 16384 | 需要专用硬件的图形/Playcard 程序 | — |

**下载注意**：`/rom/*.zip` 直链可直接取；`CMP-01.zip` 在 `download.file-hunter.com`，**必须带 `Referer` 和普通 UA**，否则返回 405：

```bash
curl -L -H "Referer: https://cx5m.file-hunter.com/software/" -A "Mozilla/5.0" \
  -o CMP-01.zip "https://download.file-hunter.com/Technical/CX5M/CMP-01.zip"
```

### 4.3 初步静态扫描（只统计，未反编译）

扫全部 ROM 的 opcode 特征：

- 直接端口 `OUT ($7C)` / `OUT ($7D)`（YM2151 的地址/数据口）**几乎为零** —— 说明 CX5M 的 ROM 不是直接打端口，而是通过 **MSX BIOS 的 `CALL` 入口**（`0x9C`/`0x93` 之类）间接操作 FM 单元。这一点很关键：**`CALL SAY` 的实现很可能也调 BIOS 的 FM 例程**，而不是自己写端口。
- `LD A,$14`（YM2151 CSM/timer 寄存器号）在各 ROM 里出现 1–16 次。**YRM104 有 6 处**，SFG05 有 4 处，SFG01 有 16 处。这些位置已定位，是第一优先反编译点。

YRM104 里 6 处 `3E 14` 的偏移（文件内偏移，载入基址 4000h）：

```
0x004FC  4F 3E 14 32 F0 3F 3E 30 32 F1 3F 79 C9     ← 写 $3FF0=$14, $3FF1=$30 后返回
0x01186  3E 09 CD 9C 00  06 0C  3E 14 CD 9C 00 C9    ← 连续调 $009C
0x012C7  4F 3E 14 CD 93 00 C9                        ← 调 $0093
0x01D78  DD 46 01 3E 14 CD 9C 00 F1 FD 77 19 C9
0x01DC0  DD 46 01 3E 14 CD 9C 00 C9
0x02656  3E 0B CD FC 65  3E 14 C3 47 60
```

`$009C` / `$0093` 是 MSX BIOS 里 FM 单元相关的工作区跳转表入口（需在 SFG05/SFG01 的 ROM 里对应找真实实现）。`$3FF0/$3FF1` 是 MSX 的 `BDOS`/hook 用地址，那段 `32 F0 3F` 明显是**改写钩子**（把某个 `CALL` 指向自己），与"注册 `CALL SAY`/`CALL INIT` 扩展语句"的动作完全吻合。

---

## 5. 下一步（未做）

1. 反编译 `YRM104.rom`（载入基址 `4000h`），从 `0x004FC` 与 `0x01186` 两处 `LD A,$14` 入手，找出 `CALL INIT` / `CALL SAY` 的钩子注册点。
2. 在 `SFG05.rom`（基址 `0000h`）里找 `$009C` / `$0093` 的真实实现，确认写 `0x14` 时 bit7 是怎么置的、Timer A 值怎么算。
3. 找音素参数表：日语音素数量有限（表里 30×8 的合法格子约 100 个），搜索"成组出现的 (KC, KF, TL) 三元组"应该能定位。
4. 拿到参数表后，就能反推 OPM CSM 语音的真实参数化方式 —— 这比任何论坛描述都可靠。
