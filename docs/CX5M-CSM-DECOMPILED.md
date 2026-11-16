# CX5M 语音的 CSM 实现：Ghidra 反编译结果

> 2026-11-16。**反编译记录，分三阶段**：
> - 阶段一/二（§1–§3）：Ghidra 12.1 + Z80 模块，只 seed 卡带头，反编译 YRM104 / SFG05 / SFG01。
> - 阶段三（§4）：改成 **先全 image 线性扫描再建函数**，YRM104 从 154 个函数涨到 1290、SFG05 从 396 涨到 1624，把音素参数表、`CALL SAY` 参数语义、RAM 跳板机制全部挖出来。
>
> 上一阶段（资料与方法）见 `CX5M-SPEECH.md`。本文只写**已从二进制里读出来的事实**，推断部分明确标注置信度与"仍未确定"。

---

## 1. 工具链（★ 先看这段，避免重踩）

### 1.1 结论：Ghidra 能用，但必须显式指定 loader

本机可用：
- Ghidra `D:\Program Files\ghidra_12.1_PUBLIC_20260513\ghidra_12.1_PUBLIC`（自带 `Ghidra/Processors/Z80`，语言 ID `z80:LE:16:default`）
- JDK 26：`D:\Program Files\Eclipse Adoptium\jdk-26.0.1.8-hotspot`
  （**PATH 里的 JAVA_HOME 是 jdk1.6，给老模拟器用的，Ghidra 用不了**）

**关键坑**：裸 `.rom` 没有文件头，Ghidra 默认 `No load spec found` 直接拒绝导入。必须四个参数一起给：

```bash
-import <rom> -processor z80:LE:16:default -loader BinaryLoader -loader-baseAddr 0x4000
```

**第二个坑**：光导入还不够。Ghidra 的 auto-analysis 对裸二进制什么都找不到，`functionCount = 0`，每个反编译结果都是三行空壳。必须自己提供根节点。

> ⚠️ **本节是阶段二的旧做法（事后 import 再手工 seed），只找到 154/396 个函数。阶段三已经改成 `-preScript` + 全量线性扫描，见 §4.1 —— 应优先用那套。** 这里保留是为了记录踩坑过程。

### 1.2 已写好的工具（在 `cli/tools/msxrom/`）

| 文件 | 用途 |
|---|---|
| `msxrom.sh` | 包装 analyzeHeadless，自动挑 JDK 21+；`import`/`seed`/`dec`/`script` 四个命令 |
| `MsxCart.java` | 阶段二的定点 seed（读卡带头 `AB` + INIT/STATEMENT/DEVICE） |
| `SeedCart.java` | **★ 阶段三用这个**。`-preScript` 跑，卡带头 + 自动找 BASIC token 表，共 40 个根 |
| `SweepAll.java` | 全 image 线性反汇编 + 收集 CALL/JP/JR 目标建函数 |
| `DumpAll.java` | 一次导出全部函数的伪 C + `_index.txt` + `_edges.txt` |
| `Unclaimed.java` | 未被任何函数占用的内存区 + 引用者（找数据表） |
| `DataRefs.java` | 调用闭包内的 16 位指针立即数 |
| `DumpRange.java` | 按地址范围导出反汇编（含归属函数与引用） |
| `DecompAt.java` | 按地址反编译，输出 `.c` + `.asm`，头部带 callers/callees |
| `Callers.java` / `ProgInfo.java` / `FindStr.java` / `DumpPtrs.java` | 从 ghidra-headless 技能拷来，通用 |

用法（阶段三的推荐用法，先看 §4.1）：

```bash
export PROJECT_DIR='C:\Users\Administrator\AppData\Local\Temp\ghidra_cx5m'
# 1) 导入 + preScript 种子 + auto-analysis + 线性扫荡
bash cli/tools/msxrom/msxrom.sh seed cx5m refs/cx5m-csm/rom/YRM104.rom 0x4000
bash cli/tools/msxrom/msxrom.sh script cx5m YRM104.rom SweepAll.java
# 2) 全量导出 / 找数据表 / 定点反编译
bash cli/tools/msxrom/msxrom.sh script cx5m YRM104.rom DumpAll.java ./out/cx5m/YRM104_full
bash cli/tools/msxrom/msxrom.sh script cx5m YRM104.rom Unclaimed.java out/unclaimed.txt 0x40
bash cli/tools/msxrom/msxrom.sh script cx5m YRM104.rom DumpRange.java out/range.txt 8150 81e8
bash cli/tools/msxrom/msxrom.sh dec    cx5m YRM104.rom ./out 0x4022:init
```

### 1.3 基址（实测自卡带头）

| ROM | 大小 | `AB` 头? | INIT | STATEMENT | DEVICE | 载入基址 |
|---|---|---|---|---|---|---|
| `YRM104.rom` | 32768 | 是 | `4022` | `413D` | `4274` | **4000h** |
| `SFG05.rom` | 32768 | 否（字节是 `16 00`） | — | — | — | **0000h**（按站上说明） |
| `SFG01.ROM` | 65536 | 是 | `00A8` | `2EA7` | — | **0000h** |
| `YRM101/102/103/105/502` | 16384 | 是 | 各自 4xxx | — | — | 4000h |
| `YRM301` | 32768 | 是 | `0000` | `4021` | — | 4000h |
| `YRM305`, `YRM-306`, `TWE-01` | — | 否（全 `FF`） | — | — | — | 待定 |

`YRM104` 是唯一同时有 INIT + STATEMENT + DEVICE 三个入口的，说明它是完整的扩展 BIOS 式卡带（所以才注册了 `CALL SAY` / `CALL INIT` 这两个 BASIC 扩展语句）。

---

## 2. 关键结论：CALL SAY 的 CSM 实现分两层

**CX5M 上 CSM 不是 YRM-104 自己写的，而是 SFG-01/05 固件提供的服务。**

- `YRM104.rom` 里所有 `LD A,$14`（YM2151 的 CSM 寄存器号）的写操作，最终都是**通过 BIOS 入口转给 SFG 固件**做的。
- 真正的 CSM 开关、Timer A 装载、timer 中断处理，全在 **SFG05.rom（YM2151 固件）** 里。

### 2.1 YRM104 侧：只负责取参数、调 BIOS

YRM104 里 `LD A,0x14` 一共 **6 处**（不是早期记的 6 处"寄存器写入口"，而是 6 处"把 0x14 交给别人写"）：

| 地址 | 字节 | 形式 |
|---|---|---|
| `0x44FC` | `3E 14 / 32 F0 3F / 3E 30 / 32 F1 3F / 79 / C9` | 写自己的 RAM 暂存 |
| `0x4507` | `3E 27 / 32 F0 3F / 3E 30 / 32 F1 3F` | 写 `$27`（不是 0x14，紧跟在前一处之后） |
| `0x5186` | `3E 14 / CD 9C 00 / C9` | `CALL 0x009C` |
| `0x52C7` | `3E 14 / CD 93 00 / C9` | `CALL 0x0093` |
| `0x5D78` | `3E 14 / CD 9C 00 / F1 / FD 77 19 / C9` | `CALL 0x009C` 后记状态 |
| `0x5DC0` | `3E 14 / CD 9C 00 / C9` | `CALL 0x009C` |
| `0x6656` | `3E 14 / C3 47 60` | `JP 0x6047` |

（`0x4507` 与 `0x65F8` 早期被误列为 `LD A,$14` 站点；后者实际是 `LD A,0x0A`。）**没有一处在 YRM104 里直接产生 I/O 写** —— 全部转发给 BIOS 调用或 JP 到别处。

> ⚠️ **阶段三更正**：本文件早期版本说 `$27` 是"YM2151 的定时器控制寄存器"，**这是错的** —— `$27` 带 CSM/定时器位是 **YM2612** 的定义，YM2151 没有这个功能。对照 `ym2151.c:1049-1058`，`$20..$2F` 是"通道 ×4 组参数"，`$27 & 0x18 = 0x00` 落在 **RL/FB/CON（通道 7）**。所以 `$30 = 0011 0000` 按位读是 `panL=0, panR=0, FB=6, CON=0`，即**通道 7 左右都不输出、反馈 6、算法 0**（置信：位域确定，动机未验证）。

其余 4 处（`0x5186`, `0x52C7`, `0x5D78`, `0x65F8`）反编译后都是**单行 stub**：

```c
void sub_5186(void) { func_0x009c(0x14); }   // 调 BIOS 0x009C，参数 = 寄存器号 0x14
void sub_52c7(void) { func_0x0093(0x14); }   // 调 BIOS 0x0093
void sub_5d78(short p){ func_0x009c(0x14); *(char*)(p+0x19) = ...; }
```

实测 `0x5D78` 的字节是 `3E 14 / CD 9C 00 / F1 / FD 77 19 / C9`，即 `LD A,0x14 → CALL 0x009C → POP AF → LD (IY+0x19),A`，确实是"写寄存器 0x14 然后记状态"。

**`$0093` / `$009C` 是 MSX BIOS 的跨 slot 调用入口**（不是 YRM104 自己的跳转表，见 §4.2）。YRM104 只把寄存器号塞进 `A`，具体写什么值由 SFG 固件决定。

### 2.2 SFG05 侧：跳转表 + 真正的 CSM 开关

`SFG05.rom`（基址 0）从 `0x0093` 开始是一条 **JP 跳转表**，每 3 字节一格：

| 槽位 | 桩地址 | 目标 | YRM104 里调用它的是 |
|---|---|---|---|
| 0 | `0093` | `2B19` | `sub_52c7` |
| 1 | `0096` | `2B4A` | — |
| 2 | `0099` | `2B86` | — |
| 3 | `009C` | `2BA3` | `sub_5186`, `sub_5d78` |
| 4 | `009F` | `2D10` | — |
| 5 | `00A2` | `0130` | — |
| 6 | `00A5` | `2E93` | — |
| 7 | `00A8` | `29A2` | — |
| 8 | `00AB` | `2993` | — |
| 9 | `00AE` | `0136` | — |
| 10 | `00B1` | `2BDC` | — |
| 11 | `00B4` | `22DE` | — |
| 12 | `00B7` | `2982` | — |
| 13 | `00BA` | `014A` | — |
| 14 | `00BD` | `0639` | — |
| 15 | `00C0` | `065D` | — |

（另：`0x80` 起是标识块 `MCHFM0` + 版本 `08 00 10 02 01 00`，之后 `0x90` 起又从 `C3 9F 29` 开始另一组 JP 表，是第二套入口。）

### 2.3 ★ CSM 真正被打开的地方

SFG05 里 **`$14` 寄存器的所有写入点**（`LD C,0x14` 共 **7 处**，逐字节确认）：

| 地址 | 前一两条指令 | 写入 `$14` 的值 | 作用 |
|---|---|---|---|
| `1E2C` | `3E 9F` | **`0x9F`** | CSM 开 + Timer A load/start |
| `1E60` | `3E AF` | **`0xAF`** | CSM 开 + Timer B load/start |
| `1EFE` | `3E BF` | **`0xBF`** | CSM 开 + A/B 同时 load/start |
| `1F27` | `DD 7E 1E / F6 33` | `(IX+0x1E) \| 0x33` | 中断里恢复（§4.6） |
| `2B0F` | `77 / F6 33` | `(f979+0x1E) \| 0x33` | `sub_2b00` 的另一条路径 |
| `2D3A` | `F6 23` | `（原值）\| 0x23` | 不开 CSM，只启定时器 |
| `2D54` | `F6 13` | `（原值）\| 0x13` | 同上，另一组 |

**位解码**（对照 `ym2151.c`）：

```
0x9F = 1001 1111 : bit7 CSM=1, bit4 (清TA标志)=1, bit3(TA IRQ)=1, bit2(TB IRQ)=1, bit1(TB load)=1, bit0(TA load)=1
0xAF = 1010 1111 : bit7 CSM=1, bit5(清TB标志)=1, 其余同上
0xBF = 1011 1111 : bit7 CSM=1, bit5|4 都清, 其余同上
0x33 = 0011 0011 : bit7 CSM=0, bit4/5 清标志, 无 load  → 关 CSM/停表
```

**`0x9F / 0xAF / 0xBF` 这三个常数就是"CSM 开"的三种形态**（分别对应只跑 TA、只跑 TB、两个都跑）。

### 2.4 CSM 开之前的准备（`sub_1e5e`，SFG05@`0x1E5E`）

阶段二的 Ghidra 伪 C 因为被从中间切断（真实函数入口是 `0x1E5E`，但 Ghidra 把 `0x1E2A` 当成了前一个函数），伪 C 里出现了 `sub_2c6(0xaf,0x14)` 这种两参数调用 —— 实际 `sub_2c6` 只有一个参数（值在 A，寄存器号在 C）。**以下是逐字节重读的正确版本**：

```
1E5E: 3E AF        LD   A,0xAF
1E60: 0E 14        LD   C,0x14
1E62: CD C6 02     CALL 0x02C6      ; $14 = 0xAF（CSM 开 + Timer B load/start）
1E65: FD 7E 08     LD   A,(IY+8)    ; 状态字节
1E68: 07           RLCA
1E69: 30 0F        JR   NC,0x1E7A
1E6B: 07           RLCA
1E6C: D8           RET  C
1E6D: CD 5B 1F     CALL 0x1F5B
1E70: 3A AD F9     LD   A,(F9AD)    ; Timer B 周期
1E73: 37           SCF
1E74: 1F           RRA              ; 右移一位带进位
1E75: 0E 12        LD   C,0x12
1E77: CD C6 02     CALL 0x02C6      ; $12 = Timer B 周期
1E7A: CD 33 1F     CALL 0x1F33
1E7D: FD 36 09 80  LD   (IY+9),0x80  ; 标记"已装载"
1E81: 2A AE F9     LD   HL,(F9AE)    ; Timer A 周期（16 位）
1E84: 7C           LD   A,H
1E85: 0E 10        LD   C,0x10
1E87: CD C6 02     CALL 0x02C6      ; $10 = Timer A 高 8 位
1E8A: 7D           LD   A,L
1E8B: 0C           INC  C           ; C = 0x11
1E8C: C3 C6 02     JP   0x02C6      ; $11 = Timer A 低 2 位（尾部跳转）
```

**顺序**：`$14=0xAF`（开 CSM + 启 Timer B）→ `$12`（Timer B 周期）→ `$10`（Timer A 高位）→ `$11`（Timer A 低位）。

对照 §4.5 的 `sub_2f19`：那边是**中断里重装**（时序与这里不同，写的是 `$10`/`$11` 但从 `(IX+1)` 取），这里是**首次启动**（从 `(F9AE)` 取）。两处都是 10 位 Timer A，验证一致。

**Timer A 周期 = CSM 重触发率 = 声带基频**。

### 2.5 Timer A 中断处理（SFG05@`2EE4`）

反编译结果 `out/cx5m/SFG05/002ee4_x2EE4.c` 的关键几行：

```c
if ((DAT_ram_3ff1 & 3) != 0) {                       // 上次写入留下的定时器标志
  DAT_ram_3ff0 = 0x14;
  bVar1 = *(byte*)(_DAT_ram_f979 + 0x1e) | 0x33;      // 通道结构体 offset 0x1E 里的预存值 | 0x33
  bVar2 = (DAT_ram_3ff1 & 1);                        // TA 标志
  bVar3 = (DAT_ram_3ff1 & 3) >> 1;                   // TB 标志
  DAT_ram_3ff1 = bVar1;
  if (bVar2) func_0x2f19(...);                       // → 重装 Timer A（见下）
  if (bVar3 & 1) func_0x2f41();                      // → 重装 Timer B
}
```

它把 `(IX+0x1E) | 0x33` 写回 `$14`。**`0x33` = CSM 关 + 清两个标志 + 不 load**，所以 `(IX+0x1E)` 里那位 **bit7 就是 CSM 的开关**。这也解释了 §2.3 里那两处 `(IX+1E) | 0x33` / `(HL+F) | 0x33`。

### 2.6 Timer 重装（SFG05@`2F1B` / `2F41`，从字节码直读）

`2F1B` 起（这段 Ghidra 判成了无函数，直接读字节）：

```
2F1B: 21 A6 F9        LD HL,F9A6
2F1E: 34              INC (HL)
2F1F: 3E 10           LD A,10h
2F21: 32 F0 3F        LD (3FF0),A      ; 寄存器号 = 0x10 (Timer A 高 6 位)
2F24: DD 7E 01        LD A,(IX+01)     ; 通道结构体 +1
2F27: 32 F1 3F        LD (3FF1),A      ; 写 Timer A 高字节
2F2A: 3E 11           LD A,11h
2F2C: 32 F0 3F        LD (3FF0),A      ; 寄存器号 = 0x11 (Timer A 低 2 位)
2F2F: DD 7E 01        LD A,(IX+01)
2F32: 0F              RRCA
2F33: 0F              RRCA
2F34: E6 03           AND 03h
2F36: 32 F1 3F        LD (3FF1),A      ; Timer A 低 2 位
```

`2F41` 起（Timer B 重装）：

```
2F41: 21 A7 F9        LD HL,F9A7
2F44: 34              INC (HL)
2F45: 3E 12           LD A,12h
2F47: 32 F0 3F        LD (3FF0),A      ; 寄存器号 = 0x12 (Timer B)
2F4A: DD 7E 03        LD A,(IX+03)
2F4D: 37 / 1F         SCF / RRA        ; 循环右移一位（带进位）
2F4F: 32 F1 3F        LD (3FF1),A
```

**这是完整的 Timer A/B 装载逻辑**：周期值存在通道结构体 `+1`（TA，10 位）和 `+3`（TB，8 位）里，每次中断后重新写入并 restart。

### 2.7 写寄存器的两个统一原语（SFG05）

```c
// 0x02C6 —— 写"带完好的寄存器号"（值在 A，寄存器号在 C 的变体在下面）
void sub_2c6(undefined1 param_1) {
  disableMaskableInterrupts();
  DAT_ram_3ff0 = param_1;             // 地址口
  DAT_ram_3ff1 = (char)(in_AF >> 8);  // 数据口 = A
}

// 0x02D3 —— 写"寄存器号 + 数据"两参数形式
undefined1 sub_2d3(undefined1 param_1, undefined2 param_2) {
  disableMaskableInterrupts();
  DAT_ram_3ff0 = (undefined1)param_2;  // 寄存器号
  DAT_ram_3ff1 = param_1;              // 数据
  FUN_ram_2c43(param_2);               // 写后处理（更新阴影状态）
}
```

**注意**：`0x3FF0/0x3FF1` 不是内存 —— 芯片的寄存器写入口就映射在这个地址（SFG05 是 `0x0000` 起的固件，`3FF0` 在它自己的地址空间里；这个地址与 YRM104 里看到的 `3FF0` 是**两套不同的映射**，因为两张卡在不同 slot）。

> ✅ **已确认（见 §4.7）**：二者是两套不同映射。YRM104 的 `3FF0/3FF1` 是**普通 RAM 单元**（暂存寄存器号/值，再交给 `$0093`/`$009C` BIOS 调用去执行），不是 I/O 口；SFG05 的 `3FF0/3FF1` 才是 **YM2151 的地址口/数据口**（`sub_2c6`：写 `(3FF0)=寄存器号`，写 `(3FF1)=数据`）。数值巧合相同，语义完全不同。

---

## 3. CSM 语音的参数化（从上面能推出来的部分）

> ⚠️ 本节是**第二阶段**（只 seed 卡带头时）的推断。其中"所有共振峰参数由 YRM104 在 CALL SAY 之前写好"这一句被阶段三推翻：真实的参数流是 YRM104 解析音素表后逐帧写进寄存器，见 §4.8。本节保留作对比，不要直接引用结论。

综合 §2.4–2.6，CX5M 的 `CALL SAY` 走的是这条链：

```
BASIC "CALL SAY(1,...)"
  → YRM104 解析字符串，把 V/P/S 换算成参数
  → 调 BIOS $009C / $0093（solt 内跳转，落到 SFG05 的跳转表）
  → SFG05 sub_1e5e: $14 = 0xAF（CSM 开），$12 = Timer B 周期，$11/$10 = Timer A 周期
  → Timer A 每次溢出 → 硬件自动 key-on+key-off 全部 32 算子（CSM）
  → Timer A 中断（SFG05 @2EE4）里重新装载周期 → 形成下一帧
```

**关键点：所有共振峰参数（KC/KF = 频率、TL = 幅度）由 YRM104 在 CALL SAY 之前写好**；SFG05 只负责"以 Timer A 的频率持续重触发"，并把周期存在通道结构体 `+1`（TA）/`+3`（TB）里每帧重装。

这与 Nemesis 2008 年那份实机规格（见 `CSM-SOURCES.md` §4）完全吻合：
- CSM 下 **AR 必须是 `$1F`**（key-on/off 同时发生，只有 AR=∞ 才出波形）
- **TL 和 RR 是唯一有效的包络参数**
- Timer A 周期 = 重触发率 = 基频

---

## 4. 阶段三：全量扫荡（2026-11-16 补做）

上一节里点名的三个「还没挖出来」，本轮全部解决。关键是换掉反编译策略：**不再逐点 seed，而是先把整个 image 线性扫描一遍再建函数**。

### 4.1 工具链的两处修正（★ 都是必须的）

第一阶段的流程是 `import` → 跑 `MsxCart.java` 手工 seed，结果 YRM104 只找到 154 个函数、SFG05 只有 396 个，`0x6dd2..0x71f9` 这类 1KB 以上的真代码区被当成纯数据 —— 因为 BASIC 卡带的入口是靠**数据驱动分派表**到达的，递归下降永远走不到。

现在的正确姿势（`msxrom.sh` 新增两个命令 + 两个脚本）：

| 步骤 | 命令 | 作用 |
|---|---|---|
| 1 | `msxrom.sh seed <proj> <rom> <base> [额外地址…]` | 以 **`-preScript`** 方式跑 `SeedCart.java`，在 auto-analysis **之前**建好根节点 |
| 2 | `msxrom.sh script … SweepAll.java` | 全 image 线性反汇编 + 收集所有直接 CALL/JP/JR 目标并建函数 |
| 3 | `msxrom.sh script … DumpAll.java <outDir>` | 一次性导出所有函数的伪 C + `_index.txt` + `_edges.txt` |
| 4 | `msxrom.sh script … Unclaimed.java <out> 0x40` | 列出所有**不属于任何函数**的内存区，附大小、十六进制预览、以及谁引用它 |
| 5 | `msxrom.sh script … DataRefs.java <out> <depth> <addr>…` | 从若干种子出发走调用闭包，只报 16 位指针立即数落在函数体外的地址 |

`SeedCart.java` 除了读卡带头，还会**自己找出 BASIC 扩展 token 表**并逐条 seed：格式是 `<大写命令名> 00 <addr16 LE>`，`YRM-104` 里从 `0x416D` 起共 38 条，`INIT/INST/TRAC/CLDV/SELV/PHRA/ERAS/PLAY/STOP/MODI/TUNE/TEMP/WAIT/REPO/PATT/RHYT/SELP/USER/RSTO/LFO/TIME/TSTO/SOUN/INMK/SAY/EVEN/ON/MCKS/STAN/STAR/SYNC/LOOK/CANC/RCAN/TRAN/MCKR/VLIS/LENG`。这一步把 1 个根变成 40 个根。

**扫荡结果**：

| ROM | 函数数（seed 前 → 扫荡后） | 说明 |
|---|---|---|
| `YRM104.rom` | 154 → **1290** | 线性扫出 12258 条新指令、1320 个跳转目标 |
| `SFG05.rom` | 396 → **1624** | 线性扫出 13785 条新指令、1681 个跳转目标 |

未归属内存区从 28 块（含 16708 字节的 `0x7EBC..0xBFFF`）压到 15 块，最大的只剩 397 字节。

### 4.2 YRM104 → SFG05 的真实调用机制：**RAM 跳板 + RST 向量**

第一阶段误以为 YRM104 直接 `CALL 0x0093 / 0x009C`。实际读字节后是两套完全不同的机制：

**(a) `$0093 / $009C` 是 MSX BIOS 的合法入口**（跨 slot 调用 / 寄存器写），YRM104 用它们访问 SFG 固件里注册的扩展槽位，参数走 `A`（功能号）+ `C`（YRM104 自己算出来的值），**不经过 0x3FF0**。

**(b) `0x7DDB..0x7EBC` 是一张 26 条的跳板表**（每格 8 字节）：

```
7DD5: DD E5         PUSH IX
7DD7: DD 21 lo hi   LD IX,<目标>
7DDB: 18 rel        JR 0x7E51
...
7E51: DD 22 94 E2   LD (0xE294),IX     ; 把目标写进 RAM 向量
7E55: DD E1         POP  IX
7E57: C3 EF E5      JP  0xE5EF         ; ← 跳到 RAM 里的桩
```

`0xE5EF` 是运行时被填进去的 RAM 代码（YRM104 里只有这一处 `EF E5` 字面量，就是这条跳转）。YRM104 侧所有"调 SFG 固件功能"的调用都收敛到 `0xE5EF`。

**26 个目标的完整清单**（已在 `out/cx5m/YRM104/007ddb*` 里逐个建函数反编译）：

```
2e9a 2ef3 3193 31e6 4055 4067 406f 4295 4666 475a 4769 4c64 517a
521c 521f 5ea4 631b 632b 6331 6678 67d0 6e6b 6e86 728b 728c 729b
```

其中与语音直接相关的四个：`0x521C`（写参数缓冲区）、`0x4C64`（送参）、`0x67D0`（推进/取值）、`0x475A`（读回状态）。

### 4.3 SFG05 侧：`RST 0` 分派表才是主入口

SFG05 的 `0x2B14` 是 RST0 目标，它做的事情是：

```
2B14: 79         LD   A,C            ; C = 功能号
2B15: 32 9B F9   LD   (F99B),A
2B18: DF         RST  3
2B19: FE 28      CP   0x28
2B1B: D2 19 00   JP   NC,0x0019     ; 越界 → BASIC 报错
2B1E: 67         LD   H,A
2B1F: CD 7D 2C   CALL 0x2C7D
2B22: F5         PUSH AF
2B23: 3A 9A F9   LD   A,(F99A)
2B26: E6 28      AND  0x28
2B28: 20 1D      JR   NZ,…
2B2A: 7C         LD   A,H
2B2B: 21 9A F9   LD   HL,F99A
2B2E: CB DE      SET  3,(HL)
2B30: D5         PUSH DE
2B31: 87         ADD  A,A          ; 功能号 ×2
2B32: 21 A1 28   LD   HL,0x28A1    ; ← 分派表基址
2B35: 5F         LD   E,A
2B36: C7         RST  0
2B37: EB         EX   DE,HL
2B38: D1         POP  DE
2B39: CD 72 29   CALL 0x2972      ; ← 间接跳转（HL 指向的表项）
```

**★ 这里有个必须更正的地方**：`0x28A1` 起不是"一张 104 项表"，而是**四张独立表，共用同一段连续内存，每张表由不同的 BIOS 向量入口使用、而且边界检查的长度各不相同**：

| BIOS 向量 | 分派函数 | 边界检查 | 表基址 | 项数 | 表结束 |
|---|---|---|---|---|---|
| `$0093` | `0x2B19` | `CP 0x28` | `0x28A1` | 40 | `0x28F1` |
| `$0096` | `0x2B4A` | `CP 0x08` | `0x28F1` | 8 | `0x2901` |
| `$009C` | `0x2BA3` | `CP 0x30` | `0x2901` | 48 | `0x2961` |
| `$00B1` | `0x2BDC` | `CP 0x08` | `0x2961` | 4 | `0x2969` |

四张表首尾相接、没有空洞（`0x28A1 → 0x28F1 → 0x2901 → 0x2961 → 0x2969`），所以按"一张 104 项表"去读也能读到全部指针，但**功能号的含义完全对不上** —— 同一个 `0x2951` 在 `$0093` 下是第 88 项，而实际语音入口是通过 `$009C` 的 `A = 0x28` 到 `0x2901 + 0x28×2 = 0x2951` 打到的。地址巧合，语义不同。

`0x2971` 是统一的"未实现"桩（只有一条 `RST 3`）。四张表的非空项：

| 表 | 有实现的功能号 |
|---|---|
| `$0093` / `0x28A1` | `00 01 02 03 04 05 08 09 0A 0B 0C 0D 0E 10 11 12 13 14 18 19 1A 1B 1D 1E 20 21` |
| `$0096` / `0x28F1` | `00 01 02` → `0x1F75 / 0x1FEA / 0x2196`（语音准备组） |
| `$009C` / `0x2901` | `00 02 03 04 05 08 09 0A 0B 0C 0D 0E 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 28` |
| `$00B1` / `0x2961` | `00 01 02 03` → `0x310E / 0x3106 / 0x311E / 0x2DBB` |

**语音相关的三项正好分布在三张表里**：`$009C`/`0x28` → `0x1EAA`（主入口）、`$0096`/`0x00..0x02` → `0x1F75 / 0x1FEA / 0x2196`（准备），而 `$0093` 那张 40 项的表里**一个语音函数都没有**。这解释了第一阶段"为什么在 `$0093` 里找不到语音"。

`0x1EAA` 的地址 `0x2901 + 0x28×2 = 0x2951`，与"104 项表的第 88 项"是同一个字节，但走的是 `$009C` 通道 —— 我第一阶段靠"CSM 常数反查"得到的 `sub_1eaa` 依然是同一个函数，只是发现它的理由写错了。

### 4.4 语音的完整参数闭环（`sub_1eaa`，逐字节）

```
1EAA: DD 2A 79 F9    LD IX,(F979)      ; IX = 通道结构体数组基址
1EAE: FD 2A 83 F9    LD IY,(F983)      ; IY = 音色/参数区基址
1EB2: DD 73 AB F9    LD (F9AB),DE      ; 保存调用者传入的 DE
1EB6: DD CB 13 F6    SET 6,(IX+0x13)
1EBA: CD E4 02       CALL 0x02E4       ; 清寄存器 0x10/0x20/0x40..
1EBD: 3E 7F          LD A,0x7F
1EBF: 01 60 20       LD BC,0x2060     ; B=0x20 → 32 个算子, C=0x60 → 从寄存器 0x60 (TL) 开始
1EC2: CD C6 02       CALL 0x02C6       ; 写 (C) = A
1EC5: 0C             INC C
1EC6: 10 FA          DJNZ 0x1EC2       ; → 32 个算子的 TL 全部 = 0x7F（静音）
1EC8: AF             XOR A
1EC9: 01 08 08       LD BC,0x0808     ; B=8 → 8 个通道, C=0x08 → 从寄存器 0x08 (KEY ON) 开始
1ECC: CD C6 02       CALL 0x02C6
1ECF: 3C             INC A
1ED0: 10 FA          DJNZ 0x1ECC       ; → 8 个通道的 key-on 字节清零
1ED2: CD AA 2C       CALL 0x2CAA       ; 停中断 / 进入 IM1
1ED5: FD 36 08 80    LD (IY+0x08),0x80 ; ← 语音复位标志
1ED9: DD 6E 30       LD L,(IX+0x30)   ; 保存原中断向量…
1EDC: DD 66 31       LD H,(IX+0x31)
1EDF: E5             PUSH HL
1EE0: 21 8F 1E       LD HL,0x1E8F     ; ← 新中断向量 = sub_1E8F
1EE3: DD 75 30       LD (IX+0x30),L
1EE6: DD 74 31       LD (IX+0x31),H
1EE9: 3A 9B F9       LD A,(F99B)
1EEC: F5             PUSH AF
1EED: 0E 00          LD C,0
1EEF: CD 14 2B       CALL 0x2B14
1EF2: ED 73 A9 F9    LD (F9A9),SP
1EF6: CD 5E 1E       CALL 0x1E5E      ; ← 写 $14=0xAF + $12(Timer B)
1EF9: CD 2A 1E       CALL 0x1E2A      ; ← 写 $14=0x9F + $10/$11(Timer A)
1EFC: 3E BF          LD A,0xBF
1EFE: 0E 14          LD C,0x14
1F00: CD C6 02       CALL 0x02C6      ; $14 = 0xBF（CSM 开 + 清两个标志 + A/B 都启动）
1F03: FB             EI
1F04: 18 FE          JR 0x1F04        ; ← 死循环，等 Timer A 中断推动
```

**`0x1F04` 的 `JR $` 就是重点**：CSM 打开之后 CPU 什么都不干，全靠 Timer A 中断（`sub_1E8F → 0x1E2A/0x1E5E`）逐帧推进。这就是"硬件驱动的语音"。

### 4.5 Timer A/B 的完整装载逻辑（逐字节）

§2.6 已经按字节读对了这一段；这里补上 `sub_2f19` 的函数边界（§2.6 里 Ghidra 当时判成"无函数"），并把结构体偏移的语义说清楚：

```
2F19: 21 A6 F9     LD   HL,F9A6
2F1C: 34           INC  (HL)          ; 帧计数
2F1D: 3E 10        LD   A,0x10        ; 寄存器 0x10 = Timer A 高 8 位
2F1F: 32 F0 3F     LD   (3FF0),A
2F22: DD 7E 01     LD   A,(IX+0x01)   ; 结构体 +1 = Timer A 周期低 8 位
2F25: 32 F1 3F     LD   (3FF1),A
2F28: 3E 11        LD   A,0x11        ; 寄存器 0x11 = Timer A 低 2 位
2F2A: 32 F0 3F     LD   (3FF0),A
2F2D: DD 7E 01     LD   A,(IX+0x01)
2F30: 0F           RRCA
2F31: 0F           RRCA
2F32: E6 03        AND  0x03
2F34: 32 F1 3F     LD   (3FF1),A
2F37: 0E F8        LD   C,0xF8
2F39: DD CB 2A 46  BIT  0,(IX+0x2A)
2F3D: C4 75 2E     CALL NZ,0x2E75
2F40: C9           RET

2F41: 21 A7 F9     LD   HL,F9A7        ; Timer B 重装
2F44: 34           INC  (HL)
2F45: 3E 12        LD   A,0x12        ; 寄存器 0x12 = Timer B
2F47: 32 F0 3F     LD   (3FF0),A
2F4A: DD 7E 03     LD   A,(IX+0x03)
2F4D: 37           SCF
2F4E: 1F           RRA               ; 右移一位带置进位
2F4F: 32 F1 3F     LD   (3FF1),A
2F52: 0E F8        LD   C,0xF8
2F54: DD CB 2A 4E  BIT  1,(IX+0x2A)
2F58: C4 75 2E     CALL NZ,0x2E75
2F5B: C9           RET
```

**所以 Timer A 是 10 位、分散在两个寄存器里**：`+1` 的低 8 位写 `$10`，`+1` 的 bit2-3 写 `$11` 的低 2 位 —— 这正是 YM2151 `$10`/`$11` 的官方定义。结构体 `+1` = Timer A 周期、`+3` = Timer B 周期，每帧由中断重新装填。`(IX+0x2A)` 的 bit0/bit1 是"这个定时器要不要往事件队列里压 `0xF8`"的标志。

### 4.6 H.TIMI 处理器的真实入口是 `0x2EE3`，不是 `0x2EF3`

第一阶段把 `sub_2ef3` 当成了中断处理函数，实际它是**从中间切进去的**（`0x2EE3` 起才是函数头）：

```
2EDB: 3A A5 F9    LD   A,(F9A5)
2EDE: F6 10       OR   0x10
2EE0: 32 F6 3F    LD   (3FF6),A
2EE3: F5          PUSH AF          ← 真正的 H.TIMI 入口
2EE4: E5          PUSH HL
2EE5: D5          PUSH DE
2EE6: C5          PUSH BC
2EE7: DD E5       PUSH IX
2EE9: FD E5       PUSH IY
2EEB: DD 2A 79 F9  LD   IX,(F979)
2EEF: 3A F1 3F    LD   A,(3FF1)     ; ← 读 YM2151 状态字节（0x3FF1 = 状态口）
2EF2: E6 03       AND  0x03
2EF4: CA 0F 2F    JP   Z,0x2F0F    ; 没请求 → 走栈/光标等杂事
2EF7: 47          LD   B,A
2EF8: 3E 14       LD   A,0x14
2EFA: 32 F0 3F    LD   (3FF0),A
2EFD: DD 7E 1E    LD   A,(IX+0x1E)
2F00: F6 33       OR   0x33
2F02: 32 F1 3F    LD   (3FF1),A     ; $14 = (IX+0x1E) | 0x33
2F05: CB 38       SRL  B
2F07: DC 19 2F    CALL C,0x2F19    ; TA 标志 → 重装 Timer A
2F0A: CB 38       SRL  B
2F0C: DC 41 2F    CALL C,0x2F41    ; TB 标志 → 重装 Timer B
2F0F: DB 99       IN   A,(0x99)
2F11: 07          RLCA
2F12: DC 5C 2F    CALL C,0x2F5C
2F15: FB          EI
2F16: C3 61 2F    JP   0x2F61
```

**这里有一个关键事实**：`$14 = (IX+0x1E) | 0x33` —— 也就是每次 Timer A 溢出后的中断里，`(IX+0x1E)` 的 bit7 会被原样写回 `$14` 的 bit7。**`(IX+0x1E)` 的 bit7 就是 CSM 的总开关**，它由 `sub_2b00` 写入：

```c
void sub_2b00(byte param_1) {           /* 0x2B00 */
  byte b = (param_1 & 3) << 2;
  *(byte *)(_DAT_ram_f979 + 0x1e) = b;  /* 只写 bit2-3，bit7 保持 */
  sub_2c6(b | 0x33, 0x14);              /* b|0x33 → CSM 位为 0，即先关 */
}
```

`sub_2b00` 只改 Timer 启动位（bit2-3 对应 TB/TA），**不动 bit7**，所以 CSM 是谁打开的仍然是 `0x1E2A` 的 `$14 = 0x9F` / `0x1E5E` 的 `$14 = 0xAF`。两者不矛盾：`0x9F/AF` 是"打开并装表"，中断里的 `(IX+0x1E)|0x33` 是"保持 CSM 状态、清标志、不重装"。

### 4.7 `$3FF0 / $3FF1` 的真实映射（第二阶段遗留问题，已确认）

第一阶段担心 YRM104 的 `0x3FF0` 和 SFG05 的 `0x3FF0` 是两套不同映射。**确认是两套，各自的语义也不同**：

- **YRM104 的 `0x3FF0/0x3FF1`**：不是 I/O 口，是**普通的 RAM 字节单元**，只是被 `0x44FC` 写成 `3E 30 / 32 F1 3F` 这种形式。它的作用是把"要写 YM2151 的寄存器号/值"暂存下来，再交给 `$0093`/`$009C` 的 BIOS 调用去实际执行。**YRM104 从不直接摸 `3FF0` 这个 I/O 地址**。
- **SFG05 的 `0x3FF0/0x3FF1`**：是 **YM2151 的地址口/数据口**，`sub_2c6` 的字节是 `DI / LD A,C / LD (3FF0),A / POP AF / LD (3FF1),A / RET`，即"先把寄存器号（C）写地址口，再把数据（A）写数据口"，并且**关中断**防止 CSM 帧被打断。

SFG05 的 ROM 在 `0x3FF0` 处确实是数据（`FF 40 FF FD FD 00 05 FF…`），因为那是 ROM 里不可能被写的字节 —— 写 `0x3FF0` 走的是 I/O 空间，跟 ROM 内容无关。

### 4.8 ★ 音素参数表：7 张 char→block 表 + 8 字节帧记录

**这就是第一阶段说"没找到"的那张表**，它由三部分组成，全部在 YRM104 里：

#### (a) 字符 → 数据块指针：按字符编码分段选择

入口是 `0x8157`（被 `0x80F5` / `0x85C6` 调用）。它先按 bit7 分流，再按高半字节选表：

```
815A: E6 80        AND  0x80
815C: CA 9A 81     JP   Z,0x819A     ; bit7 = 0 → 低半区
815F: 3A 8A E1     LD   A,(E18A)     ; 当前字符
8162: E6 F0        AND  0xF0
8164: FE E0        CP   0xE0
8166: CA 82 81     JP   Z,0x8182     ; 0xE0/0xF0 组
8169: FE F0        CP   0xF0
816B: CA 82 81     JP   Z,0x8182     ; 0xF0 组（与 0xE0 同一张表）
816E: FE A0        CP   0xA0
8170: CA 8E 81     JP   Z,0x818E     ; 0xAA 组
8173: CD F0 81     CALL 0x81F0     ; 特殊音素前置处理
8176: 3A 8A E1     LD   A,(E18A)
8179: 0E B0        LD   C,0xB0      ; ← 字符基址 0xB0
817B: 91           SUB  C
817C: 21 5C 82     LD   HL,0x825C    ; ← 表基址
817F: C3 DB 81     JP   0x81DB
...
81DB: 16 00        LD   D,0
81DD: CB 27        SLA  A           ; 索引 ×2
81DF: 30 02        JR   NC,0x81E3
81E1: 16 01        LD   D,1
81E3: 5F           LD   E,A
81E4: 13           INC  DE          ; DE = 索引×2 + 1
81E5: 19           ADD  HL,DE
81E6: 56           LD   D,(HL)      ; 取高字节
81E7: 2B           DEC  HL
81E8: 5E           LD   E,(HL)      ; 取低字节
81E9: FD 73 00     LD   (IY+0),E
81EC: FD 72 01     LD   (IY+1),D    ; ← 块指针存进调用者的 IY
81EF: C9           RET
```

七张表全部实测有效（每个 16 位值都落在 `0x4000..0xBFFF`）：

| 表地址 | 字符基址 | 条目数 | 覆盖 |
|---|---|---|---|
| `0x825C` | `0xB0` | 48 | 半角片假名主体（`ｰ` 及 `ｱ` 起） |
| `0x82C2` | `0xE0` | 31 | 高半字节 E/F 组 |
| `0x8300` | `0xAA` | 6 | `ｪ`–`ｯ` |
| `0x830C` | `0x36` | 38 | ASCII 数字到大写字母 |
| `0x8358` | `0x66` | 10 | 小写字母段 |
| `0x836C` | `0x7A` | 5 | 小写尾部 |
| `0x8376` | `0x2A` | 5 | `* + , - .` |

合计 **143 个有效字符**，指向 **110 个独立数据块**（`0xB391` 被 30 个字符共用，是最大的共享块）。这与 `CX5M-SPEECH.md` §2.3 那张组合表（148 个 `+`）数量级吻合 —— 差的 5 个应该是表里没列全的半角标点。

#### (b) 每个块 = 一串 8 字节帧

解码器在 `0x848E..0x8546`，逐字节读出来是：

```
848E: 3A 97 E1     LD   A,(E197)   ; 帧号
8491: 5F           LD   E,A
8492: 21 E0 E2     LD   HL,0xE2E0  ; ← 8 条并行参数流，每条间隔 0x20（32 帧上限）
8495: FD 7E 00     LD   A,(IY+0)   ; 帧字节 0
8498: E6 7F        AND  0x7F
849A: C6 02        ADD  A,2
849C: 32 9E E1     LD   (E19E),A
849F: E6 80        AND  0x80
84A1: 28 04        JR   Z,0x84A7
84A3: 3E 7F        LD   A,0x7F    ; 溢出 → 夹到 0x7F
84A5: 18 03        JR   0x84AA
84A7: 3A 9E E1     LD   A,(E19E)
84AA: E6 7F        AND  0x7F
84AC: CD 8B 85     CALL 0x858B    ; A=A+C，溢出夹 0x7F；再减 (E19A)（0 或 4），下溢夹 0
84AF: 19           ADD  HL,DE
84B0: 77           LD   (HL),A    ; stream[0][帧号]
…
84B6: 32 9D E1     LD   (E19D),A
84BA: 21 00 E3     LD   HL,0xE300  ; stream[1]（帧字节 1）
…
84D6: 21 20 E3     LD   HL,0xE320  ; stream[2]（帧字节 2，CP 0x7F 是"跳过"哨兵）
…
84F6: 21 40 E3     LD   HL,0xE340  ; stream[3]（帧字节 3，同样 0x7F = 跳过）
…
8516: 21 60 E3     LD   HL,0xE360  ; stream[4]（帧字节 4，走 0x894F 的 128 字节映射）
8524: 21 80 E3     LD   HL,0xE380  ; stream[5]
8530: 21 A0 E3     LD   HL,0xE3A0  ; stream[6]
853C: 21 C0 E3     LD   HL,0xE3C0  ; stream[7]
8548: EB           EX   DE,HL
8549: 16 00        LD   D,0
854B: 1E 08        LD   E,8
854D: FD 19        ADD  IY,DE     ; IY += 8 → 下一帧
854F: EB           EX   DE,HL
8550: 3A 97 E1     LD   A,(E197)
8553: 3C           INC  A
8554: 32 97 E1     LD   (E197),A
8557: 78           LD   A,B
8558: E6 07        AND  7           ; 每 8 帧一个循环边界
…
8563: C3 88 84     JP   0x8488
```

**注意缓冲布局**：8 条流，每条间隔 `0x20` = 32 字节，索引就是帧号。所以这是**转置存储** —— 一块音素的 N 帧被摊成 8 条各 N 长的参数轨，而不是每帧一个结构体。32 字节上限也解释了为什么实测最长块只有 21 帧。

**所以一帧 = 8 字节**，8 条流写成 `E2E0/E300/E320/E340/E360/E380/E3A0/E3C0 + 帧号`。逐字节实测的解码规则：

| 字节 | 精确处理 | 推断含义 | 置信 |
|---|---|---|---|
| 0 | `v=(b&0x7F)+2`；若加法溢出 → `0x7F`；`AND 0x7F`；经 `0x858B`（`+C` 夹 0x7F，再 `-(0xE19A)` 夹 0）；bit7 单独存进 `E19D` | 流 0（TL 类） | 中 |
| 1 | `v=b+2`；溢出 → `0x7F`；经 `0x858B` | 流 1（TL 类） | 中 |
| 2 | `b==0x7F` → 直接用 `0x7F`；否则 `v=b-4` 若下溢则 0；经 `0x858B` | 流 2（TL 类，偏向负） | 中 |
| 3 | `b==0x7F` → 直接用 `0x7F`；否则 `v=b-8` 若下溢则 0；经 `0x858B` | 流 3（TL 类，偏向负） | 中 |
| 4 | bit7 屏蔽后查 `0x894F` 的 128 字节表（`E894…`） | 流 4（频率/音高类） | 中 |
| 5 | 直接查 `0x894F` | 同上 | 中 |
| 6 | 直接查 `0x894F` | 同上 | 中 |
| 7 | 直接查 `0x894F` | 同上 | 中 |

`0x858B` 的三步是每条 TL 流共用的：`A += C`（C = `0xE199`，由 `0x8023` 从 `E185` 算出的**整体音量档位** `4 + 4×(8−E185)`），溢出夹 `0x7F`；再 `A -= (0xE19A)`（`0xE19A` 是 0 或 4，由块首 `(0xE1E1 + C − 1)` 的 bit6 决定，即**浊音/清音**），下溢夹 0。

字节 4-7 走的映射表 `0x896F` 是 **128 字节、严格单调不减**（`0D 0E 0F 0F 10 11 12…6C`），把 7 位输入压到 `0D..6C` 的档位。紧随其后的 `0x89EF`（`0E 00 01 02 04 05 06 08…`）**不是另一条并行路径，而是同一条链的第二级**：第一级 `0x896F` 的输出当索引，第二级 `0x89EF` 输出合法 KC 字节。两张表的闭式公式与复合结果见 §4.10。

**注意 `0x7F` 在字节 2/3 里不是"跳过"而是"置满"** —— 它跳过 `SUB` 直接进 `0x858B`。真正的"无操作"是 TL 值落在 0（`0x858B` 下溢夹 0）。

#### SAY 输入流的 4 字节头

`0x8023` 先把 `(E178)` 指向的**输入字节流**（即 `CALL SAY` 字符串被解析后的形式）拆出 4 字节头，再逐字符查表：

```
80A6: DD 2A 78 E1  LD   IX,(E178)     ; IX = 输入流读指针
80AA: FD 21 8E E1  LD   IY,0xE18E
80AE: DD 7E 00     LD   A,(IX+0)
80B1: CD 1D 81     CALL 0x811D      ; 头字节0 → 查表 0x812A（值 0x9A..0xE5）→ 写 E18F
80B6: FD 21 83 E1  LD   IY,0xE183
80BA: DD 7E 01     LD   A,(IX+1)
80BD: CD 42 81     CALL 0x8142      ; 头字节1 → 查表 0x814F（8 项 0xB8..0xE4）→ 写 E183
80C2: FD 21 85 E1  LD   IY,0xE185
80C6: DD 7E 02     LD   A,(IX+2)
80C9: FD 77 00     LD   (IY+0),A     ; 头字节2 → E185 = 音量档
80CC: DD 23        INC  IX
80CE: FD 21 7F E1  LD   IY,0xE17F
80D2: DD 7E 03     LD   A,(IX+3)
80D5: FD 77 00     LD   (IY+0),A     ; 头字节3 → E17F = 音素个数
```

两个查表函数形状完全相同（`LD HL,<表> / LD D,0 / LD E,A / DEC DE / ADD HL,DE / LD A,(HL) / LD (IY+off),A / RET`），即"用 1 基索引查表"。`0x812A` 的表是 24 个递增字节 `9A A0 A5 AA AF B3 B8 BC C0 C3 C7 CA CD D0 D2 D5 D7 DA DC DE E0 E1 E3 E5`（index 1..24），`0x814F` 的表只有 8 项 `B8 C0 C8 D0 D8 DC E0 E4`（4 的倍数）。两张都是 **Timer 装载值的量化档位**：前者决定 Timer A（嗓音 F0，137..518 Hz），后者决定 Timer B（音素段速率），详见 §4.11(f)。

之后的循环（`0x80EE`）把每个字符交给 `0x8157` 查表，块指针依次写进 `0xE201` 起的数组。

**`E185` 就是文档里的 `V1..V8` 音量参数**，`0x8061` 把它换算成 TL 偏置存进 `E199`：

```
8064: 3A 85 E1     LD   A,(E185)
8067: 47           LD   B,A
8068: 3E 08        LD   A,8
806A: 90           SUB  B           ; A = 8 - V
806B: FE 00        CP   0
806D: 28 07        JR   Z,0x8076    ; V=8 → A=0
806F: 47           LD   B,A
8070: 3E 04        LD   A,4
8072: C6 04        ADD  A,4        ; 循环累加
8074: 10 FC        DJNZ 0x8072
8076: 32 99 E1     LD   (E199),A    ; E199 = V==8 ? 0 : 4 + 4*(8-V)
```

`E199` 在 `0x858B` 里作为 `+C` 加进每条 TL 流，**V 越大偏置越小 → TL 越小 → 越响**，与"V=音量 1..8"完全一致。`V=1` 时偏置 32、`V=8` 时 0。

#### 一条完整的处理链

```
0x8023  读输入流 4 字节头 → 0x80A6 展开成状态
0x8061  逐字符: 0x8157 查表拿到块指针 → 存进 0xE201 数组
0x83E9  遍历字符: 若字符 == (E17F)（当前目标音素）则置 E19C=0x80（"到点了"）
0x848E  按 8 字节帧解码，写进 8 条参数流
0x85A2  把参数流 flush 出去（累加 → 写寄存器）
0x87C6  推进到下一个音素
```

块的字节序列本身**没有头**：`0x8157` 返回的指针直接就是第一帧。块长不是显式字段 —— `0x848E` 用 `E197` 存帧号、用 `B` 当倒计数（`0x8557` 的 `LD A,B / AND 7`），出口在 `0x8566`。`B` 由 `0x8468` 初始化：普通音素 `B=0`，走"静音块 `0xB391`"那条路径时 `B=4`。

`0x8468` 里还有一个重要的分叉：

```
8477: FD 7E 04     LD   A,(IY+0x4)    ; 块的第 5 个字节（帧 0 的字节 4）
847A: E6 80        AND  0x80
847C: 28 0A        JR   Z,0x8488      ; bit7=0 → 用原块
847E: FD 21 91 B3  LD   IY,0xB391      ; bit7=1 → 换成静音块
8482: 06 04        LD   B,4
```

**帧 0 字节 4 的 bit7 就是"这个音素在当前位置不发声"的标记** —— 命中时整块被 `0xB391` 替换。实测 109 个块里有 **26 个**的帧 0 字节 4 置了 bit7（正好等于全表里字节 4 bit7 置位次数 26）—— 也就是说 26 个音素块只在特定上下文里发声。

**1287 帧的实测分布**（`out/cx5m/phonemes_frames.csv`，全部数字由脚本统计）：字节 0 的低 7 位取值范围是 `00..7F` 全覆盖，bit7 只在 111 帧里置位；字节 4 的 bit7 只在 26 帧里置位；字节 6 有 19 个不同取值，字节 7 只有 9 个取值（`00 72 74 75 76 78 79 7A 7E`）—— 这种"末端字节几乎不动、前面字节密集变化"的模式是**参数还没到寄存器之前的中间量**，不是最终寄存器值。

#### (c) 导出

`cli/tools/msxrom/dump_phonemes.py` 把三部分全部读成 CSV（不手抄，靠偏移）：

```
out/cx5m/phonemes_chars.csv    143 行：table, selector, index, char_hex, char_sjis, block
out/cx5m/phonemes_frames.csv  1287 行：block, frame, bytes, f0..f7（含 flag/跳过标记）
out/cx5m/phonemes_map.csv       64 行：index, value（0x896F 的前 64 项）
```

脚本自带两项校验：ROM 的 SHA-256（`7dcbb7ba…f136ba`）和 `0x896F` 表的前 18 字节比对，ROM 换版本会立刻报 MISMATCH。

### 4.9 `CALL SAY(1,…)` 的第一个参数（第二阶段遗留问题，部分解决）

`tok_SAY` 的字节在 `0x69A5`：

```
69A5: DD 21 08 E0  LD   IX,0xE008   ; IX = 参数控制块
69A9: CD A4 5E     CALL 0x5EA4      ; 取 BASIC 参数
69AC: CD 08 6C     CALL 0x6C08      ; (空函数)
69AF: 0E 00        LD   C,0
69B1: 28 29        JR   Z,0x69DC   ; 没给参数 → 走 0x69DC
69B3: CD 13 E6     CALL 0xE613      ; ← 求值 BASIC 表达式
69B6: 28 FE        JR   Z,0x69B6   ; 等求值完成（结果标志在 F 里）
69B8: 2C           INC  L           ; ← 结果在 L
69B9: 0E 00        LD   C,0
69BB: 28 0C        JR   Z,0x69C9
69BD: CD 43 7E     CALL 0x7E43      ; 类型检查
69C0: B7           OR   A
69C1: 28 27        JR   Z,0x69EA   ; 值为 0 → 走"关闭"分支
69C3: FE 09        CP   0x9         ; ← 上限 9（不含）
69C5: 30 29        JR   NC,0x69F0  ; ≥ 9 → 报错分支
69C7: 3D           DEC  A           ; ← A = 参数 - 1
69C8: 4F           LD   C,A
69C9: DD 71 00     LD   (IX+0),C    ; ← 存进控制块 +0
69CC: DD 36 01 00  LD   (IX+1),0
69D0: CD AB 60     CALL 0x60AB
69D3: 38 0E        JR   C,0x69E3
69D5: 3E 0A        LD   A,10         ; ← 命令字 0x0A
69D7: 06 04        LD   B,4
69D9: C3 F0 68     JP   0x68F0
…
69EA: 32 97 E2     LD   (E297),A    ; 参数 = 0 → E297 = 0
69ED: C3 D5 63     JP   0x63D5
69F0: 18 A2        JR   0x6994
69F2: 3E 80        LD   A,0x80
69F4: 32 97 E2     LD   (E297),A    ; 参数 ≥ 9 → E297 = 0x80
69F7: 18 F4        JR   0x69ED
```

**结论（按证据强度分层）**：

- **确定**：第一个参数被校验为 **1..8**（`CP 0x9 / JR NC` 越界报错），`DEC A` 后即 `0..7`，存进控制块 `0xE008`（`IX+0`）。传 `0` 走 `0x69EA` 的"关闭"分支（`E297 = 0`），传 ≥9 走 `0x69F0`（`E297 = 0x80`，报错态）。
- **较可信**：这 8 个值对应 YM2151 的 8 个旋律通道（1-based）。文档只给 `1` 是因为示例只用通道 1。
- **不确定**：它是否同时兼作"音色/声部选择"。`0xE008` 在后续阶段被 `0x6997` 复用成命令字节（写 `0x20`/`0x21` 表示"停止"），所以这个字节是**控制块的首字节**，语义随阶段变化；把它一律读成"通道号"会过度解读。

`0x6997` 之后 `JP 0x60EE` 写 `0x1E` 这个命令字，与 `0x28A1` 分派表的 `0x1E` 号功能对得上，说明这部分是"通过 RST0 表调用固件功能"。

### 4.10 ★ 音高链闭合：两条表是**串联**的，帧字节 4-7 直通 KC

§4.11 里挂着的第 1、2、5 三个问题（原编号）是同一个问题，答案在下面这一条链上。

#### (a) 两张表不是两条并行路径

§4.8 结尾说 `0x896F` 和 `0x89EF` 是"两张 128 字节表，各被一条路径使用"。逐字节读完 `0x894F`/`0x895F`/`0x88BD` 之后，结论是**串联**：

```
帧字节(7 bit) --0x894F--> T1[0x896F] --0x895F--> T2[0x89EF] --> KC 字节
```

- `0x894F`（用 T1）的 5 个调用点：`0x851E / 0x852A / 0x8536 / 0x8542`（帧解码器写流 4-7）+ `0x8787`（flush 路径）。
- `0x895F`（用 T2）的调用点**只有 4 个，全在 `0x88BD` 里**：`0x88E2 / 0x88ED / 0x88F8 / 0x8903`，每次紧接着就是

```
88e2: CD 5F 89    CALL 0x895F
88e5: FD 77 06    LD   (IY+6),A     ; 流4 → 记录 +6
...
8903: CD 5F 89    CALL 0x895F
8906: FD 77 09    LD   (IY+9),A     ; 流7 → 记录 +9
```

也就是说 `0x895F` 的责任很单一：**把已经过 T1 的 7 位值再压成合法的 KC 字节**，然后直接落进 `0xE1AD` 那条 10 字节记录的第 6-9 字节。没有第三条路径，§4.10-2 关掉。

#### (b) 两张表都是闭式公式（可脚本验证）

```
T1[0x896F][i] = 0x0D + floor((3*i + 2) / 4)           i = 0..127   范围 0x0D..0x6C
T2[0x89EF][i] = 0x0E                                   i = 0
              = (oct << 4) | NOTE[(i-1) % 12]          i = 1..127
                oct  = clamp((i-1)//12 - 1, 0, 7)
                NOTE = [00 01 02 04 05 06 08 09 0A 0C 0D 0E]   ← KC 低 4 位的合法音名码
```

`NOTE` 就是 `docs/CHIP-YM2151.md` §2.2 那张 KC 低 4 位表 —— **T2 的第 1..127 项是一个不重复、不越界的 KC 音高阶梯**（8 个八度 × 12 半音，超出 8 度就夹在 `0x7E`）。T2[0] 单独是 `0x0E`（最高音），是"表头哨兵"。

两条都是纯 ASCII 表，没有一个 16 位指针 —— 这就是为什么 `Unclaimed.java` 当时报它是"未归属数据"而 `DumpRange` 会把它当代码反汇编。

#### (c) 复合结果：4 个帧单位 = 3 个半音，0..127 跨 95 个半音

把两层代入，音高退化成一个初等式子：

```python
semitone(frame) = (3 * frame + 2) // 4        # 0..95
KC(frame)       = ((semitone//12) << 4) | NOTE[semitone % 12]
```

| 帧字节 | T1 索引 | KC | 八度/音名 | 半音 |
|---|---|---|---|---|
| 0 | 0x0D | 0x00 | oct0 C | 0 |
| 1 | 0x0E | 0x01 | oct0 C# | 1 |
| 4 | 0x10 | 0x04 | oct0 E | 3 |
| 16 | 0x19 | 0x10 | oct1 C | 12 |
| 32 | 0x25 | 0x20 | oct2 C | 24 |
| 64 | 0x3D | 0x40 | oct4 C | 48 |
| 96 | 0x55 | 0x60 | oct6 C | 72 |
| 112 | 0x61 | 0x70 | oct7 C | 84 |
| 127 | 0x6C | 0x7E | oct7 B | 95 |

**所以"音高"就在帧字节 4-7 里，单位是 3/4 半音**（4 个帧单位整好 3 个半音）。§4.10-1 和 §4.10-5 同时关掉。

这也解释了为什么 §4.8 的统计里"字节 4-7 密集变化" —— 它是 pitch 曲线，不是音量曲线。反过来流 0-3 才是 TL。

#### (d) 副产物：`0x89AB..0x89EF` 是 T1 的重复副本

`0x89EF` 紧前面的 68 字节（`0x89AB..0x89EE`）逐字节等于 `T1[60..127]`。这解释了 Ghidra 为什么把那一段反汇编成 `LD A,(0x3C3B)` / `LD B,B` 之类的垃圾指令 —— 它是数据，而且**和 T1 尾部重复**。写解析器时要按 `T1` 的地址算，不要被这个副本骗到。

#### (e) SFG05 侧：CSM 帧真正写的是 **4 个 TL + 4 个 KC**

§4.10-3 问的 `BC = 0x0460 / 0x0428` 两个循环，逐字节读是：

```
1e40: 2A 83 F9    LD   HL,(0xF983)    ; HL = 8 字节参数块指针
1e43: 01 60 04    LD   BC,0x0460      ; B = 4 个, C = 寄存器 0x60 起
1e46: 7E          LD   A,(HL)
1e47: 23          INC  HL
1e48: CD C6 02    CALL 0x02C6         ; 写 (C) = A
1e4b: 0C          INC  C
1e4c: 10 F8       DJNZ 0x1E46         ; → 0x60,0x61,0x62,0x63

1e4e: 01 28 04    LD   BC,0x0428      ; B = 4 个, C = 寄存器 0x28 起
1e51: 7E          LD   A,(HL)
1e52: 23          INC  HL
1e53: CD C6 02    CALL 0x02C6
1e56: 0C          INC  C
1e57: 10 F8       DJNZ 0x1E51         ; → 0x28,0x29,0x2A,0x2B
```

按 YM2151 的 `0x60 + op*8 + ch` 与 `0x28 + ch` 展开：

| 循环 | 寄存器 | 含义 |
|---|---|---|
| 第一组 | `0x60 0x61 0x62 0x63` | **OP0 的 TL，通道 0-3**（音量） |
| 第二组 | `0x28 0x29 0x2A 0x2B` | **KC，通道 0-3**（音高） |

所以"4 个算子"这个早期猜测是错的：**是 4 个通道 × 两组寄存器**，一个 CSM 帧 = 4 路 TL + 4 路 KC。这正好对上 YRM104 侧"每帧 8 条流"（流 0-3 = TL，流 4-7 = pitch）。

门控条件：`LD A,(IY+0x8) / AND 0xC0 / CP 0xC0 → JP Z,0x1F06`（= 退出语音），否则 `BIT 7,(IY+0x9)` 为 1 才写这 8 个寄存器 —— `(IY+0x9)` 的 bit7 由 `0x1E7A` 在装完 Timer A 后置位，即"本帧参数已就绪"的锁存位。

#### (f) SFG05 侧的帧流是变长单元

顺带把 `0x1F33` / `0x1F5B` 读清楚了，帧流不是定长：

| 单元 | 长度 | 消费时机 | 内容 |
|---|---|---|---|
| Timer B 单元 | 2 字节 | Timer B 溢出（`0x1E5E`） | byte0 bit7 → `(IY+8)` bit6；byte1 → Timer B 周期 `(F9AD)`，写时右移一位 |
| Timer A 单元 | 10 字节 | **同一个 Timer B 溢出**（`0x1E7A`，不是 Timer A） | byte0-1 → Timer A 周期（16 位，低 10 位有效）写 `$10`/`$11`；byte2-9 → 8 字节参数块（4 TL + 4 KC） |

> ⚠️ 上一版把 10 字节单元的消费时机写成"Timer A 溢出"，**是错的**（更正见 §4.11(j)）。`0x1E7A` 是 `0x1E5E` 里的跳转落点，两个单元都在 Timer B 那次中断里取出；Timer A 的中断处理 `0x1E2A` 只负责把暂存好的参数块写进芯片，**它是消费者不是生产者**。

`0x1F33` 里 `AND 0x7F` 说明参数块每字节只有 7 位有效；`0x1F4F` 的 `BIT 7,C` 把 Timer A 单元 byte0 的 bit7 转成 `(IY+8)` bit7（续播标志）。

#### (g) 验证脚本

新增 `cli/tools/msxrom/verify_pitch_tables.py`，把 (b)(c) 两条公式写成断言，并校验 ROM 的 SHA-256：

```
$ python cli/tools/msxrom/verify_pitch_tables.py
T1 0x896F: 0x0D + floor((3i+2)/4)  ->  OK
     monotonic=True  range=0x0D..0x6C
T2 0x89EF: KC ladder                ->  OK
     all outputs are legal KC bytes: True
span: 95 semitones over 127 frame units (4 units = 3 semitones)
RESULT: ALL ASSERTIONS PASS
```

---

### 4.11 ★ 交付链闭合：`0xE1AD` 记录怎么到芯片（原第 6 号未解项）

上一轮停在"记录填好了，但谁送出去没接完"。现在接完了，**答案是：不需要再往上游找 —— YRM104 的 `0x50EF` 就是这个出口，而且它就在同一个 bank 里。**

#### (a) 完整调用链（每一跳都是实测字节）

```
YRM104 0x50EF   LD A,C / CALL 0x4BE4           ; 按通道号取该通道的语音描述块
        0x50FD  LD L,(IY+0x09)
        0x5100  LD H,(IY+0x0A)                 ; HL = 描述块里的"语音数据指针"
        0x5103  JP 0x514F
YRM104 0x514F   PUSH HL                        ; ← 把语音指针存栈
        0x5150  LD B,0x0C / LD C,0x2E
        0x5154  LD A,0x15 / CALL 0x009C        ; BIOS $009C 功能 0x15
        0x5159  CALL 0x516E                    ; 相关配置
        0x515C  POP DE                         ; ← DE = 语音数据指针
        0x515D  LD A,0x28 / CALL 0x009C        ; ★ BIOS $009C 功能 0x28
SFG05   0x009C  C3 A3 2B                       ; 页 0 向量 → JP 0x2BA3
        0x2BA3  FE 30 / JP NC,0x0019           ; A < 0x30 才合法
                LD HL,0x2901                   ; 表基址
                CALL 0x2972                    ; 间接跳转
        0x2901 + 0x28×2 = 0x2951 → 0x1EAA      ; ★ 语音主入口
SFG05   0x1EB2  ED 53 AB F9                    ; LD (0xF9AB),DE  ← 指针落到这里
        0x1E2A/0x1E5E 逐帧消费
```

**这就是第一阶段怎么都接不上的那一跳**：YRM104 不是把记录塞进某个缓冲区等别人来取，而是**直接把指针当参数，调 BIOS `$009C` 的功能 `0x28`**，由 SFG05 固件自己按 10 字节一帧去读。

#### (b) 两侧的记录格式完全对齐

YRM104 建出来的 `0xE1AD` 记录和 SFG05 消费的单元是同一个布局：

| 偏移 | YRM104 侧（`0x88BD` 写入） | SFG05 侧（`0x1F33` 读取） |
|---|---|---|
| +0..+1 | `0x8B53` / `0x8B13` 从 RAM 累加器 `0xE181` 算出的 Timer A 索引（见 (c)） | `LD E,(HL) / INC HL / LD D,(HL)` → 写 `$10`/`$11` |
| +2..+5 | 四条 TL 流经 `0x858B` 后写入 | `$60..$63`（OP0 的 TL，通道 0-3） |
| +6..+9 | 四条 pitch 流经 `0x895F`（T2）压成 KC | `$28..$2B`（KC，通道 0-3） |

`0x1F33` 的末尾是 `LD (0xF9AB),HL`，指针一次前进 **10 字节** —— 与 YRM104 的 10 字节记录严格对齐。这不是巧合，是同一份格式定义的两个实现。

#### (c) 周期字节的来源：RAM 累加器 `0xE181`（★ 更正上一版）

上一版写"周期 = 采样块指针 >> 7，落在 75–84 Hz"。**这个结论错了，我搞错了 `0xE181` 是什么。**

`0x8B53` / `0x8B13` 两个分支都把 `(0xE181)` 当被移位的对象。追这个变量的生命周期：

| 地址 | 操作 | 效果 |
|---|---|---|
| `0x8050` | `LD (0xE18E),0` / `0xE18F` 待填 | 低字节清 0 |
| `0x80A6` → `0x811D` | 用 SAY 头字节 0 查表 `0x812A` → 写 `(0xE18F)` | **高字节 = 起始音高档**（§4.11(f)） |
| `0x8081` | `HL := (0xE18E) ; LD (0xE181),HL` | 初值 = seed |
| `0x8A9E` | `LD DE,0x0400` / `0x8AA5` `E181 += 0x400` | +1024（≈ +16 index 单位） |
| `0x8AC1` | `LD DE,0xFC00` / `0x8AC8` `E181 += 0xFC00` | −1024 |
| `0x8ADF`/`0x8AF7`/`0x8B42` | 细步进 `±0x40` / `+0x100`，回存 `(0xE181)` | 逐记录漂移 |

`0xE181` 的全部写点都在周期构造器内部，没有一处从 7 张 char→block 表里取值。**它是一个以 seed 为基准、按音素属性升降的 16 位"音高域"累加器**，不是 ROM 数据指针。修正上一版"初值 0 / `0xE18E` 恒 0"的说法 —— 那是只看了低字节。

两个分支的索引公式也不同（这才是对的）：

```
分支 A（0x8B53，音素属性 (E19E)&0x70 == 0）:
    8B5E: 19        ADD HL,DE      ; DE = (E18E) = seed，恒定
    8B5F: CB 1C     RR  H
    8B61: CB 1D     RR  L          ; (HL+seed) >> 1
    8B67: CB 3D ×6  SRL L          ; index = (H<<2) | (L>>6)
    => Timer A index = ((0xE181 + seed) >> 1) >> 6 = (0xE181 + seed) >> 7

分支 B（0x8B13 / 0x8B0F，0x8AFF/0x8ADC 进来，E190 = 1 或 2）:
    8B0F: 3A A4 E1  LD A,(0xE1A4) ; L = 上一轮的进位低字节（累加）
    8B13: 19        ADD HL,DE     ; DE = ±0x40 或 +0x100 的细步进
    8B18: CB 3D ×6  SRL L         ; 无 RR H/RR L
    => Timer A index = (HL >> 6)，其中 HL 由 E1A4 逐轮累加
```

索引落到 `$10`/`$11` 后由芯片换算出帧周期：`period_ticks = 1024 − index`，每 tick 64 个主时钟（ymfm 的 `OPERATORS(32) × prescale(2)`，libvgm 的 `tim_A_tab = 64 × (1024 − i)`，两者一致）。

| Timer A 索引 | period ticks | 周期 | 重触发率 |
|---|---|---|---|
| 0 | 1024 | 18.31 ms | 54.6 Hz |
| 256 | 768 | 13.73 ms | 72.8 Hz |
| 512 | 512 | 9.15 ms | 109.2 Hz |
| 616（`seed=9A`） | 408 | 7.30 ms | 137.1 Hz |
| 916（`seed=E5`） | 108 | 1.93 ms | 517.9 Hz |

**★ 这条累加器控制的是声门脉冲率，也就是嗓音的基频 F0**，而 §4.10 里帧字节 4-7 经 T1→T2 给出的是四个通道的 KC，即**共振峰频率**。两者不是"帧率 vs 音高"的关系，而是**同一套 CSM 语音的两个声学维度**：

- 4 个通道各跑一个共振峰（KC 决定峰位，TL 决定峰强）→ 决定"a/i/u/e/o"这类**音色**
- Timer A 每溢出一次就把 4 个通道的相位全部清零（§4.13 已用两个仿真器确认）→ 这个周期就是**声带振动的基频**

`seed` 表跨 137..518 Hz，正好是女声/童声的 F0 音域 —— 这不是巧合，是 SAY 头字节 0 选"整句语调高低"的实现。上一版写"`0xE181` 控制帧率不是音高"，只说对了机制（Timer A 周期）而说错了声学含义（那就是音高，是 F0；KC 那边是共振峰而不是"音符音高"）。

#### (d) 顺带修正：SFG05 有四张分派表，不是一张

见 §4.3 更新后的表。`$0093` 是 40 项、`$0096` 是 8 项、`$009C` 是 48 项、`$00B1` 是 4 项，首尾相接。**语音只走 `$009C`**（主入口 `A=0x28`）和 `$0096`（准备组 `A=0x00..0x02`），`$0093` 里一个语音函数都没有。

#### (e) 验证脚本

`cli/tools/msxrom/verify_speech_handoff.py` 把 (a)(b) 两段写成字节断言（含两个 ROM 的读入与 YRM104 的 SHA-256 校验），本机 `RESULT: ALL ASSERTIONS PASS`。

`cli/tools/msxrom/verify_csm_semantics.py` 用 `refs/libvgm` 与 `refs/furnace/.../ymfm` 的源码校验原理侧，再用 ROM 字节校验实现侧，两边对不上就 FAIL。它同时守住 (c) 的更正：断言 `0xE181` 只有 6 个写点、`0xE18E` 只被写一次且为 0、两个分支的移位序列确实是 7 位 / 6 位。

#### (f) ★ 变速策略读完了：`0xE181` 是"音高域变速器"，不是计数器

上一版把它写成"跨帧持续累加的 16 位计数器，每帧 ±0x400"，只对了一半。完整的读法如下（`verify_rate_accumulator.py` 全部逐字节断言）。

**先纠正三个变量名**（这一版之前都理解错了）：

| 变量 | 真正的含义 | 证据 |
|---|---|---|
| `0xE196` | **音素序号 n**（1..`(E17F)`），不是"通道号" | `0x83E9` 先 `LD C,1`，`0x8463` 每次 `INC C`，`0x8460` 与 `(E17F)` 比较才停；`(E17F)` = SAY 头字节 3 = 音素个数 |
| `0xE197` | **本音素已解码的帧数**（0 起，每个 8 字节帧 +1） | `0x846E` 清零，`0x8550` 每帧 `INC` |
| `0xE1E0 + n` | **第 n 个音素的属性字节**，由 `0x8157` 存进 `0xE1E1 + n - 1` | `0x8157` 是 char→block 查表函数；`0x8A7C` 用 `LD HL,0xE1E1 / DEC HL / ADD HL,DE` 反算 |

`0xE18E` 也不是"恒为 0"：它的**高字节**是 SAY 头字节 0 经表 `0x812A` 查出的**起始音高档**，低字节恒 0。所以 `(E18E)` = `seed << 8`，`seed ∈ {9A,A0,...,E5}`。

**索引与周期的真实关系**：

```
index  = 累加器 >> 6            (10 位，$10 = index>>2，$11 = index&3)
period = (1024 - index) × 64 个主时钟
rate   = 3579545 / period
```

`seed=9A` → index 616 → 408 ticks → **137 Hz**；`seed=E5` → index 916 → 108 ticks → **518 Hz**。24 级表正好铺满 **137..518 Hz**，这就是 YRM104 用 SAY 头字节 0 选"整体语调高低"的手段。

**四条走向（`0x8A6F` 按属性字节 `(E19E)` 的 bits4-6 选择）**：

| 条件 | 累加器动作 | 每条记录的细步进 | `(E190)` | 走向 |
|---|---|---|---|---|
| `ctl & 0x70 == 0`（bits4-6 全 0） | 不动，走 `0x8B53` 稳态分支 | 无（每帧按 `(acc+seed)>>1` 逐次折半收敛） | 不使用 | 回基准 |
| `bit4 = 1` | `acc -= 0x400` 后 `0x8ADC` | `DE = -0x40`，即每 2 条记录 **−1** 个 index 单位 | **2** | 降 |
| `bit4 = 0, bit5 = 1, bit6 = 0` | `acc += 0x400` 后 `0x8ADC` | `DE = -0x40`，每 2 条记录 **−1** | **2** | **先抬再降（拱）** |
| `bit4 = 0, bit6 = 1` | `acc += 0x400` 后 `0x8AED` | 末音素 `DE = +0x100`（每记录 **+4**），否则 `DE = +0x40`（每记录 **+1**） | **1** | 升 |

注意四条走向的**起始粗调只有两档**（`±0x400`，`0x8A9E`/`0x8AC1` 的两个 `LD DE`），区分走向靠的是**细步进的符号**：`bit4` 是"降档 + 向下漂"，`bit6` 是"升档 + 向上漂"，而 `bit5` 落在两者之间 —— 起点跟着"升"走（`+0x400`），细步进却跟着"降"走（`-0x40`），所以整体是一个先抬起来再往回掉的拱形。`bit4` 优先级最高：只要它置位，bit5/bit6 都不再影响走向。上一版把 `bit5` 那行写成"`bit4=0, bit6=0`"，虽然条件上等价（因为 `ctl&0x70==0` 已被稳态分支吃掉），但**没点出它就是 bit5**，也就漏掉了"拱形"这个语义；详见 §4.11(l)。

**`0x8B53` 的稳态分支不是"不变"**：它每写一条记录就做一次 `(acc + seed) >> 1`（`ADD HL,DE / RR H / RR L`，`DE = (E18E)` 恒定），也就是**指数收敛到 seed**。

```
从 0x0000 出发、seed=0x9A00、8 条记录（index → 实际帧率）：
  308 → 462 → 539 → 577 → 596 → 606 → 611 → 612（末条写进终止符）
  78 → 100 → 115 → 125 → 131 → 134 → 135 → 136 Hz
从 0xC000 出发、seed=0x9A00、6 条记录：
  692 → 654 → 635 → 625 → 620
  169 → 151 → 144 → 140 → 138 Hz（从上往下收）
从 0x9A00 出发（正好等于 seed）：
  137 Hz 恒定
```

所以"稳态"其实是**每条记录把当前值向目标拉近一半**。音素开头如果累加器偏离 seed（上一个音素的调速结果），这个分支会把它快速拉回本音素的基准值 —— 这就是"每个音素有自己的基准语调"的实现方式。

**变长记录数的来源**：`0x8468`/`0x8566` 在解码完所有帧后，`(E197) += 3`（`0x8575`）或 `+= 7`（`0x857C`，末音素），然后 `0x8A6F` 就按这个数字**恰好发这么多条记录**。所以一个音素的 CSM 帧数 = 8 字节帧数 + 3 或 +7。多出来的这 3/7 条记录用 `0x8B13` 的细步进继续漂移 —— 这是**音素尾部的过渡段**。

**SFG05 侧的接收**：`0x1F33` 把 word0 存到 `(F9AE)`，`0x1E7A` 写 `$10 = H`、`$11 = L`；低字节 bit7 由 `0x1F4F` 解读为"本块结束"（`SET 7,(IY+8)`），芯片侧只取低 2 位，所以 bit7 不影响周期。

**收敛值是多少**：没有单一收敛值。三个分支是**音素级别的指令**，不是反馈回路 —— 每个音素按自己的属性字节决定升/降/回中，所以整句是"逐音素设定的语调包络"。这也解释了为什么 `0xE181` 必须在音素边界重新 seed（`0x8A90` 的 `if n==1`）而不是每帧重算。

#### (g) ★ 属性字节低 4 位 = 音素总长（原第 10 号未解项）

上一版只知道"低 4 位控制尾部追加几条记录"，并怀疑它是索引某张时长表。**读完 `0x87C6`（块结束发射器）后确认：它不查表，直接做 `0x10 × v` 的乘法，而且低 4 位决定的是该音素的记录总数，不是"追加量"。**

先理清两个并行的数组（`0x80EE` 的循环建立）：

| 数组 | 地址 | 元素 | 内容 |
|---|---|---|---|
| 块指针 | `0xE201 + 2i` | 2 字节 | `0x8157` 查表得到的 8 字节帧块地址 |
| 属性字节 | `0xE1E1 + i` | 1 字节 | `0x8157` 的第二个返回值 |

`0x8A7C` 用 `LD HL,0xE1E1 / DEC HL / ADD HL,DE (DE=n)` 读到的 `0xE1E0+n` 就是属性数组的第 n 项 —— 索引 1-based，与音素序号 n 对齐。

**`0x87C6` 的分段**（`0x86DD` → `0x8738` → `0x87C6`，唯一调用链）：

```
B = (E197) - 4      ; 末音素改成 -8      [0x87C6，E197 = 已解码帧数]
... B 条记录，源 = 0x88AD（裸 2 字节拷贝）
v = (0xE1E0+n) & 0x0F
  v == 0:  mid = 2                                        [0x8860]
  v == 1:  mid = 10                                       [0x8825 LD B,0x0A]
  v >= 2:  mid = 0x10 × v - (E197)                        [0x8829..0x8831]
           （0x882C 是 ADD A,0x10 / DJNZ 0x882C，循环 v 次）
... mid 条记录，源 = 0x8920 + 0x88BD（4×TL + 4×KC 全量填入）
B = 4（末音素 8）                                         [0x8883]
... B 条记录，源 = 0x88AD
```

**关键恒等式**：`v ≥ 2` 时

```
总数 = (E197 - 4) + (0x10·v - E197) + 4 = 0x10·v = 16v
```

`E197` 在整个式子里**完全抵消**。所以 **`v` 就是这个音素要响多少条 CSM 记录（frame 数）**：`v=2 → 32 条`，`v=15 → 240 条`，与块的字节数无关。块的 8 字节帧只是"内容"，`v` 才是"时长" —— 这就是为什么同一个字符配不同 `v` 能读出不同长度。

| v | 记录数 | @137 Hz | @518 Hz |
|---|---|---|---|
| 0 | `E197 + 2`（不定） | — | — |
| 1 | `E197 + 10`（不定） | — | — |
| 2 | 32 | 233 ms | 62 ms |
| 4 | 64 | 467 ms | 124 ms |
| 8 | 128 | 934 ms | 247 ms |
| 15 | 240 | 1751 ms | 463 ms |

`v=0` 和 `v=1` 是特例，不满足恒等式，会跟随块自身的帧数 —— 看起来是"用块长度定长"的默认档。

**`0x8920` 是"单元解码器"**，解释为什么这个长度以 2 条记录为一单元：`LD A,(HL) / ADD A,C`（C=1）后检查 `BIT 2,A`，若置位则 `AND 3` 并让下一个字节 +1 —— 也就是**把 2 位计数提升成进位**，一个单元 = 2 条记录。所以 `0x10×v` 里的 16 是个"16 个单元对"的整数，不是任意常数。

**8 位回绕边界**：`0x10×v - E197` 是 8 位运算，`E197 > 0x10×v` 会下溢。实际最长的块是 21 帧（`out/cx5m/phonemes_frames.csv` 实测），而最小的 `v≥2` 给出 32 的上限，所以**真实数据永远碰不到这个边界**。`verify_tail_nibble.py` 把这一点也写成断言。

**结论：低 4 位不是"追加帧数"，它就是音素时长（以 2 条记录为单位，16 条/单位 × v）。** 上一版猜的"每 16 帧一档"方向对了，但误以为是查表，且误以为是"追加"。

#### (h) ★ 语音准备组 `$0096 A=0/1/2` 的位域语义（原第 7 号未解项）

`$0096` 只有三个实现了的槽位：

| A | 目标 | 内部调用者 | YRM104 调用点 |
|---|---|---|---|
| 0x00 | `0x1F75` | `0x2A96`（`$009C A=0x08` 里） | `0x4C74` / `0x4D12` 等 4 处 |
| 0x01 | `0x1FEA` | **无** | 同上，与 A=0 成对 |
| 0x02 | `0x2196` | **无** | 无 |
| 0x03..0x07 | `0x2971` | — | 未实现桩 |

`0x1FEA` 和 `0x2196` 在 SFG05 里**一个调用者都没有** —— 它们只能从 YRM104 经 BIOS 向量进来，而 YRM104 只发 A=0 和 A=1、且永远成对（`A=0` 后紧跟 `A=1`）。

**`0x1F75` 真正做的事**（逐字节）：

```
1F75: CALL 0x2C4A          ; 保存 AF'（中断安全的现场保护）
1F78: PUSH AF / PUSH DE / PUSH BC
1F7B: IX = (0xF979)        ; 持久通道结构体
1F7F: A = (IX+0x21); BIT 7 ; 旧值 bit7 置位 -> CALL 0x1FD8
1F87: BIT 0,(IX+0x20)      ; 旧值 bit0 置位 -> CALL 0x1FDF
1F90: (IX+0x21) = B        ; 调用方传入
1F97: (IX+0x20) = C
1F9A: (IX+0x22) = D
1F9D: 清零 (0xF97F) 起 0x20 字节的帧缓冲（LDIR，源=目标+1）
1FAA: 再判一次 +0x21 / +0x20，再调那两个 helper
1FB9: B = (IX+0x24); AND 0xC0
1FC1: B &= 0x3F; 按 +0x20 的 bit0 选 SET 7 / SET 6
1FD0: (IX+0x24) = B
1FD3: POP AF; CALL 0x2C65  ; 恢复
```

注意 `0x1F7F` 和 `0x1FAA` 是**同一段逻辑写了两遍**，中间隔着帧缓冲清零 —— 第一次读的是"上一次会话"的状态（用来收尾），第二次读的是"本次刚写入"的状态（用来起头）。这是先 teardown 再 setup 的写法。

**字段定名**：

| 字段 | 写入方 | 语义 | 证据 |
|---|---|---|---|
| `+0x20` bit0 | 调用方的 C | **会话打开锁存**：置位则调 `0x1FDF` 做寄存器初始化 | `0x1F87` / `0x1FB2` 的 `BIT 0` |
| `+0x21` bit7 | 调用方的 B | **声部已挂载**；低 3 位是参数（`0x1FD8` 的 `AND 7`） | `0x1F82` / `0x1FAD` 的 `BIT 7`，`0x1FD8` 的 `E6 07` |
| `+0x21` bits0-2 | 同上 | 传给 `$0093` 的功能号 | `0x1FD8`：`AND 7 / LD B,A / LD A,1 / RST 08` |
| `+0x22` | 调用方的 D | **原样透传的一个字节**，`0x2153` 直接 `LD E,(IX+0x22)` 拿它写寄存器 | 无任何位运算 |
| `+0x24` bit7/6 | 本函数改写 | **不是输入，是输出**：按 `+0x20` bit0 选 `SET 7` 或 `SET 6`，低 6 位清零 | `0x1FC1..0x1FD0` |
| `+0x23` | helper `0x21BF`/`0x21E4` | bit7 = 使能，bits0-6 = 代码；`0x21E4` 用 `AND 0x80 / OR C / AND 0xBF` 保留 bit7 只换低 7 位 | `0x21BF` / `0x21E4` |

**两个 helper 的副作用**：
- `0x1FD8`：`A &= 7` → B，`A = 1`，`RST 0x08`。`RST 08` 是 `JP 0x2B19`，即 `$0093` 分派器 —— 所以它是"用 `+0x21` 的低 3 位调一个 `$0093` 功能"。
- `0x1FDF`：`C = 0` → `CALL 0x21BF`，再 `C = 0x0E` → `CALL 0x21E4`。这两个都写 `+0x23`，即**用两个不同代码做两次通道级寄存器设定**。

**YRM104 侧怎么填这三个值**：`0x2A87`（`$009C A=0x08` 的处理函数）里 `LD B,0 / LD C,0 / LD D,0x80` 然后 `CALL 0x1F75` —— 也就是说 B=0（不挂载）、C=0（不打开）、D=0x80（透传字节）。而 `0x4CFD`/`0x4D0A` 那对 `$0096` 调用用的是另一组值。**这些值来自 YRM104 的语音控制块，不是 SFG05 内部推导的** —— 这就是为什么它们必须是参数而不是常量。

`verify_speech_prep.py` 把上面全部写成字节断言，含两个 ROM 的 SHA-256 与 `$0096` 表的完整内容。

#### (i) ★ `CALL SAY(n,…)` 的 n 是什么（原第 4 号未解项）

结论：**n 选的是 8 个"声部槽"之一，不是 YM2151 通道。** 上一版说"只有间接证据"，其实证据链已经完整，只是没注意到值在中途就改了用途。

```
69A5: IX = 0xE008              ; SAY 控制块
69BD: 解析出数字 -> CP 9 / JR NC 拒绝   ; 只接受 1..8
69C7: DEC A / LD C,A / LD (IX+0),C      ; RAM 里存的是 0..7
...
4BBF: CP 8 / JP NC 拒绝                 ; 同一个 0..7 域
4BC4: RLCA / AND 0xFE                   ; slot*2，8 项 word 表的字节偏移
4BC7: LD HL,0x4BD1 / CALL 0x42CE        ; 表里取 LE16
4BCD: POP HL / PUSH DE / POP IY         ; 返回记录指针
4BE4: BIT 6,(IY+0) / RET NZ             ; 记录的"占用中"标志
```

`0x4BD1` 那张表是 8 项、步长 2 字节的 LE16 指针（`E46C E479 E486 E493 E4A0 E4AD E4BA E4C7`），每项指向一条 **0x0D 字节的语音描述记录**。所以 n 的语义是"第几个并发声部"，取出来的是那一声部当前挂的语音。

**为什么不能说它是 YM2151 通道**：YM2151 的 `$28..$2F` 在 YRM104 里从未作为寄存器地址出现。YRM104 里唯一带 `0x28` 的地方是 `0x515F` 的 `LD A,0x28 / CALL $009C`，那是 **BIOS 功能号**（`$009C` 表的第 0x28 项，跳 `0x1EAA`）。真正的 `$28..$2B` 写入只发生在 SFG05 的 `0x1E4E`（`LD BC,0x0428` 循环），而 CSM 是全片触发 4 个通道，根本没有"选通道"这回事（§4.13）。

**还有第二个选择器 `(0xE564)`**：这是独立的一个字节，`0x50DA` 把它拆成高 nibble（`0x20` / `0x30` 两个类别，跳到不同处理函数）和低 nibble（槽号），`0x4BBF` 对低 nibble 做同样的 `CP 8` 校验。所以系统里有"8 个声部槽 × 2 个类别"的二维索引，而 `CALL SAY` 的 n 只落在槽这一维。`0x535E` 还有个 2 位域版本（`(0xEC13) & 3`），是另一条路径的简化。

`verify_say_arg.py` 把这条链和下一节的覆盖率统计写成断言。

#### (j) ★ Timer B 那条 2 字节单元流：它是"音素头"，不是音节内事件

原第 11 号未解项。结论先说：**那 2 字节不是音素内部的什么事件边界，而是"一个音素的帧头"** —— 每个音素恰好一条，位置在该音素的 10 字节记录之前，内容是"本音素的帧间隔（Timer B 周期）+ 是否整句结束"。所以它既不携带共振峰滑动信息，也不影响念对哪个音素，只决定**音素内部帧推进的快慢**。`verify_timerb_units.py` 全部逐字节断言。

**(1) 一个中断里跑两个处理器，Timer A 先**

```
1E8F: F5 C5 D5 E5        PUSH AF/BC/DE/HL
1E93: DB 99              IN A,(0x99)      ; 读一次端口丢弃
1E95: 3A F1 3F           LD A,(3FF1)      ; 芯片状态
1E98: 0F DC 2A 1E        RRCA / CALL C,0x1E2A    ; bit0 = Timer A
1E9C: 3A F1 3F E6 02     LD A,(3FF1) / AND 2
1EA1: C4 5E 1E           CALL NZ,0x1E5E          ; bit1 = Timer B
```

所以**不是"二选一"**：`$14` 里 bit2/bit3 都开着（`0x9F`/`0xAF` 都带），一次中断两个处理器都进去，顺序固定 A → B。上一版把两个单元分别挂到两个定时器上，是因为没注意这两个 `CALL` 在同一个 ISR 里。

**(2) `(IY+8)` 是 2 位门控，不是模式字**

全 ROM 只有 4 处碰它（`verify_timerb_units.py` 用字节搜索证明唯一性）：

| 位置 | 动作 | 含义 |
|---|---|---|
| `0x1ED5` | `LD (IY+8),0x80` | 语音启动时置 bit7（"还没结束"） |
| `0x1F4F` | `BIT 7,C` → `SET 7,(IY+8)` | 10 字节单元的 byte0 bit7 ⇒ 本单元是音素末帧 |
| `0x1F53` | `RES 7,(IY+8)` | 每次取 2 字节单元前先清 bit7 |
| `0x1F68` | `BIT 7,byte0` → `SET 6,(IY+8)` | 2 字节单元的 byte0 bit7 ⇒ 整句结束标记 |

读它的只有两处：`0x1E65`（Timer B 处理器）和 `0x1E31`（Timer A 处理器的退出判据）。

**(3) Timer B 处理器的三分支**

```
1E5E: 3E AF 0E 14 CD C6 02     $14 = 0xAF（CSM 开 + 应答 TB + 两个 IRQ 都开 + A/B 都 load）
1E65: FD 7E 08  07 30 0F       A=(IY+8); RLCA; JR NC,0x1E7A    ; bit7=0 → 不取 2 字节
1E6B: 07 D8                     RLCA; RET C                    ; bit6=1 → 整句已结束，什么都不取
1E6D: CD 5B 1F                  CALL 0x1F5B                    ; 取 2 字节单元
1E70: 3A AD F9 37 1F 0E 12
1E77: CD C6 02                  $12 = (F9AD >> 1) | 0x80        ; 用新周期
1E7A: CD 33 1F                  CALL 0x1F33                    ; 取 10 字节单元
1E7D: FD 36 09 80               (IY+9) = 0x80                  ; "本帧参数已就绪"
1E81: 2A AE F9 ...              $10/$11 = (F9AE)               ; 装 Timer A
```

| `(IY+8)` | 行为 |
|---|---|
| `bit7=0`（`0x00`/`0x40`） | **不取** 2 字节单元，直接去 `0x1E7A` 取 10 字节 —— 音素内部帧 |
| `bit7=1, bit6=0`（`0x80`） | 先取 2 字节（新 Timer B 周期），再取 10 字节 —— **音素第一帧** |
| `bit7=1, bit6=1`（`0xC0`） | `RET`，两个单元都不取 —— 整句结束，流冻结 |

`0x1E69` 的 `JR NC` 偏移是 `0x0F`，落在 `0x1E6B+0x0F = 0x1E7A`（脚本里算了这个和，不是猜的）。

**(4) 2 字节单元的内容与量纲**

```
1F5B: FD 36 08 00     (IY+8) = 0
1F5F: 2A AB F9         HL = 流指针 (0xF9AB)
1F62: 7E 23           A = byte0, 指针 +1
1F64: E6 80 28 04     if (byte0 & 0x80) SET 6,(IY+8)
1F6B: 7E 23 32 AD F9   byte1 → (0xF9AD)
1F6F: 22 AB F9        流指针写回（共 +2）
1F73: C9
```

byte1 经 `0x1E70` 的 `SCF / RRA` 变成 `(byte1 >> 1) | 0x80` 写进 `$12`。libvgm 的 `$12` 是 8 位索引（`ym2151.c:969` `timer_B_index = v`），周期 = `1024 × (256 − index)` 主时钟（`ym2151.c:673`）。强制 bit7 = 1 + 右移丢掉最低位 ⇒ index ∈ `0x80..0xFF` ⇒ 周期 ∈ **0.29..36.6 ms**。

YRM104 侧的种子表 `0x814F` 只有 8 项、都是 4 的倍数，实测周期：

| seed | `$12` | 帧间隔 | 帧率 |
|---|---|---|---|
| `0xB8` | `0xDC` | 10.30 ms | 97 Hz |
| `0xC0` | `0xE0` | 9.15 ms | 109 Hz |
| `0xC8` | `0xE4` | 8.01 ms | 125 Hz |
| `0xD0` | `0xE8` | 6.87 ms | 146 Hz |
| `0xD8` | `0xEC` | 5.72 ms | 175 Hz |
| `0xDC` | `0xEE` | 5.15 ms | 194 Hz |
| `0xE0` | `0xF0` | 4.58 ms | 219 Hz |
| `0xE4` | `0xF2` | 4.00 ms | 250 Hz |

这 8 档是**整句统一的**（由 SAY 头字节 1 经 `0x8142` 查表选定，`0x80B1`/`0x80B6` 两个包装器分别把头字节 0 和头字节 1 接到 `0x812A`（F0）和 `0x814F`（Timer B）），不是逐音素变化。所以"2 字节单元每个音素一条"只是**重发同一个值**，作用是让整句里每个音素都重新锚定一次帧率 —— 这也解释了为什么 `0x1F5B` 每次都要先清 `(IY+8)`：它同时承担"这里是新音素的第一帧"这个信号。

**(5) 谁产生这 2 字节（YRM104 侧）**

```
83EB: 3A 83 E1   LD A,(0xE183)   ; Timer B seed
83EE: 67         LD H,A
83EF: 2E 00      LD L,0          ; L = 0（非末音素）
83F8..: 3E 80 32 9C E1           ; (0xE19C)=0x80  当 (E196)==(E17F)
8408..: 3E 80 32 9B E1           ; (0xE19B)=0x80  当 (0xE198)==(0xE17E)
840D: 85 6F      ADD A,L / LD L,A ; 这两个条件任一成立 ⇒ L |= 0x80
840F: DD 2A 8B E1 / DD 75 00 / DD 23 / DD 74 00 / DD 23 / DD 22 8B E1
```

即 byte0 = `0x00` 或 `0x80`，byte1 = `(0xE183)`。因为这段在 `0x83E9..0x8464` 的**逐音素循环顶部**，所以一个音素恰好一条头记录。

**(6) Timer A 处理器是纯消费者**

```
1E2A: 3E 9F 0E 14 CD C6 02   $14 = 0x9F     ; 应答 TA，不动 TB
1E31: FD 7E 08 E6 C0 FE C0 CA 06 1F          ; 0xC0 ⇒ 去 0x1F06 收尾
1E3B: FD CB 09 7E C8          BIT 7,(IY+9) / RET Z   ; 没暂存就不碰芯片
1E40: (0xF983)+0..3 → $60..$63 (4×TL)
1E4E: (0xF983)+4..7 → $28..$2B (4×KC)
1E59: FD 36 09 00             (IY+9) = 0     ; 清暂存标志
```

这就是**两个时间尺度**的实现：Timer B 决定"帧率"（每帧取一次新参数块），Timer A 决定"声门率"（每次溢出让 4 个通道相位归零）。两者解耦，所以帧率（97..250 Hz）和 F0（137..518 Hz）能各自独立。

**(7) 一个音素的流长度**

```
音素字节数 = 2 + 10 × 帧数
```

帧数由属性字节低 4 位定（§4.11(g)），最少 1 帧 ⇒ 12 字节。21 帧的音素 = 212 字节，与 `dump_phonemes.py` 导出的 `phonemes_frames.csv` 里最大块 21 帧一致。

---

#### (k) ★ `0x2039` 那段 9×9 XOR 不是声学量：它是"扫描键盘的边沿检测"

原第 13 号未解项，问的是"那 9 个字节代表什么声学量"。答案是**不是声学量**：它是**端口 `0x3FF2` 上的 8×8 扫描矩阵**，XOR 那段的输出是"这一轮由 1 变 0 的位"和"由 0 变 1 的位"两张位图。`verify_matrix_diff.py` 全部逐字节断言 + 5000 组随机输入的反推验证。

**(1) 缓冲区布局**（`0xF97F`，0x100 字节，基址在 `0x2A26` 由 `LD (0xF97F),HL` 定下）

| 偏移 | 长度 | 内容 |
|---|---|---|
| `+0x00..+0x08` | 9 | 本轮从端口 `0x3FF2` 读到的 9 字节 |
| `+0x09..+0x11` | 9 | 上一轮的快照 → 被改写成**由 1 变 0** 的位图 |
| `+0x12..+0x1A` | 9 | **由 0 变 1** 的位图 |
| `+0x1B..+0x1D` | 3 | 3 字节载荷（端口第 5/6/7 列），第 3 字节被 `AND 0x60` 裁过 |
| `+0x1E..+0x20` | 3 | 上一轮的载荷副本 |

**(2) 那 9 字节是扫出来的，不是参数**

```
219B: 01 80 08           LD BC,0x0880      ; B=8 列，C=0x80 起始掩码
219E: 79 32 F2 3F        LD A,C / LD (0x3FF2),A   ; 选列
21A2: CD B8 21           CALL 0x21B8       ; 延时（0x21B8 只是两次 CALL/RET）
21A5: 3A F2 3F           LD A,(0x3FF2)     ; 读回该列 8 行
21A8: EE FF              XOR 0xFF          ; 反相：按下 = 1
21AA: 77 23              LD (HL),A / INC HL
21AC: CB 09              RRC C             ; 掩码 80→40→20→…→01
21AE: 10 EE              DJNZ 0x219E
21B0: 0F E6 40 77 2B CB BE   ; 第 9 字节 = 末次读取的 bit6，并 RES 7 清掉第 8 字节的空位
```

`C` 每轮 `RRC`：`80 40 20 10 08 04 02 01` —— **8 列 × 8 行 = 64 位**，加上第 9 字节的一个标志位，正好装进 9 字节。全 ROM 对 `0x3FF2` 只有这一处写（`0x219F`）和一处理（`0x21A5`），没有别的使用者。

**(3) XOR 段做的是边沿检测**

```
2039: LD HL,(0xF97F)          ; HL = new
203C: LD IX,(0xF97F) / +9     ; IX = new+9  (旧页)
2045: LD IY,(0xF97F) / +0x12  ; IY = new+0x12 (另一页)
204E: XOR A / PUSH AF         ; 变化累加器 = 0
2050: B = 9
2052: 7E 5F EE FF 57          ; D = ~new
2057: 7B DD AE 00 4F          ; C = new ^ old
205C: (POP AF) B1 F5          ; acc |= C
205F: 79 A2 DD 77 00          ; (IX) = C & ~new   → 由 1 变 0
2064: 79 A3 FD 77 00          ; (IY) = C & new    → 由 0 变 1
2069: INC HL / INC IX / INC IY ; DJNZ
```

用 5000 组随机 9 字节输入逐项验证过：`turn_off = old & ~new`、`turn_on = new & ~old`，两张位图**恒不相交**，并集恰为 `new ^ old`，累加器为 `OR(new ^ old)`（**两轮完全相同时恒为 0**）。这不是"压缩"或"矩阵运算"，就是逐位求差。

**(4) 消费者按位遍历 72 个槽**

```
2072: JR Z,0x208C             ; acc == 0（没有任何位变化）就整个跳过
2074: HL = buf+9,  D = 0x5F   ; 由 1 变 0 的那张
207D: CALL 0x2133
2080: HL = buf+0x12, D = 0xDF ; 由 0 变 1 的那张
2089: CALL 0x2133

2133: C = 9
2135: A = (HL) / INC HL
2137: B = 8
2139: RLCA                    ; MSB 先
213A: CALL C,0x2144           ; 该位为 1 才动作
213D: DEC D                   ; 动作码 0x5F→0x10 / 0xDF→0x90
213E: DJNZ 0x2139
2140: DEC C / JR NZ 0x2135
```

所以每张 72 个位槽，每个置位触发一次 `0x2144`，`D` 既是"当前位序号"也带高位区隔两张表（`0x5F..0x10` vs `0xDF..0x90`，各 72 步）。`0x1654` 开头 `BIT 7,D / RET Z` 就是靠这个高位把"由 1 变 0"那轮在某些条件下整轮跳过。

**(5) 3 字节载荷是另一组，不参与 9×9**

`0x2012` 的门控（`BIT 0,(IX+0x20)` = 会话已打开）分支里，`+0x1B..+0x1D` 从端口字节 5/6/7 重新装填，第 3 个 `AND 0x60`；`0x20A7` 用 `new ^ previous` 再 `AND new` 判"有没有新置位"，有才进 `0x20BA` 的 MSB 扫描（`B` 从 `0x17` 起，`0x2182` 的 20 项 0/1 表做选择）。这条链最多 24 个槽，和 9 字节的 72 槽是两条独立路径。

**(6) 为什么可以确定它不是语音数学**

- `0x3FF2` 是**端口**不是 RAM：全 ROM 只有 `0x219B` 一处触碰它，且模式是"写掩码 → 延时 → 读回 → 反相"，任何内部数据都不需要这样做。
- 输出直接落在 `(IX)`/`(IY)` 的**位图**上（值只能是 `C & ~new` 或 `C & new`），不是可累加的数值。
- 两份固件都有这段：SFG01 在 `0x138C/0x538C/0x938C/0xD38C`（四份拷贝，对应四个 slot），**一字不差，只是带一条 `28 00`（`JR Z,+0`）的空操作**；SFG05 把空操作换成 `OR C` 累加器。
- 它走的是 `$0096 A=1`，和语音准备组 `A=0` 共用同一个 `0x1F75` 绑定出来的会话状态，但**不产出任何进 `0xE1AD` 记录的字节**（10 字节记录的来源是 `0x1F33`，与这里无关）。

**结论**：这段是 CX5M 键盘/面板扫描的按下沿与释放沿派发，与 CSM 发声链路无关。YRM104 侧对应的调用点就在 `0x4D22` 那 5 行（`LD DE,0xE540 / LD A,2 / CALL $0096 / B=9 / D=0x5F / HL=0xE540 / C=8 ...`），而它在整个 YRM104 里**没有任何 CALL/JP 指向**（`0x4D22` 那行本身是 `C9`，`0x4D23` 才是入口），所以这条 A=2 路径在本 ROM 里根本进不去 —— 这与 §4.11(h) 已记的"`$0096` A=2 从未被调用"完全一致。

---

#### (l) ★ 属性字节 bit5 / bit7 收尾：bit7 是死的，bit5 是"第三种滑音"

原第 12 号未解项。上一版说"bit5 单独置位时行为等同于两者都不置"，**这句是错的**。`verify_attr_bits.py` 把四个读取点和 256 个取值全部枚举后，结论是：

**四个读取点、四个掩码**（`0xE1E1` 起属属性数组，全 ROM 只有 `0x80E7` 一处写游标、`0x8102` 一处写值、四个读取点）：

| 读取点 | 掩码 | 用途 |
|---|---|---|
| `0x8421` → `0x842B` | `AND 0x40` | bit6：本音素"升" |
| `0x8817` → `0x8819` | `AND 0x0F` | 低 4 位：音素时长（§4.11(g)） |
| `0x8A85` | `AND 0x70` | 粗判：bits4-6 全 0 → 留在稳态分支 |
| `0x8A8B` | `AND 0x10` | bit4：本音素"降" |
| `0x8B3A` | `AND 0x40`（读缓存 `0xE19E`） | bit6 的第二次判断（决定要不要保存累加器） |

**没有任何读取点用 `0x80` 或 `0x20` 掩这个字节**，`AND 0x20` 在整个 YRM104 里**零命中**。所以：

- **bit7 完全无用**。形式化验证过：对 256 个取值逐个翻转 bit7，四个特征（粗判 / bit4 / bit6 / 时长）全部不变。它是"预留位"或被砍掉的功能。
- **bit5 有用，但只在 `AND 0x70` 这个粗判里**。它的效果是**把值从稳态分支赶出去**，进入 `0x8ADC`：

| ctl（bits4-6） | 走哪条 | 累加器 | 细步进 |
|---|---|---|---|
| `0x00` | `0x8ACE` → `0x8B53` | 不动 | 折半收敛回 seed |
| `0x10`（bit4） | `0x8AB3` → `0x8ADC` | `−0x400` | 每 2 条记录 −1 单位 |
| `0x20`（bit5） | 同上（`0x8AC1` 的 `DE=0xFC00` 不经过） | **`+0x400`** | 每 2 条记录 −1 单位 |
| `0x30`（bit4+5） | `0x8AB3` → `0x8ADC` | `−0x400` | 每 2 条记录 −1 单位 |
| `0x40`（bit6） | `0x8AED` | `+0x400` | 每记录 +1 单位（末音素 +4） |
| `0x50`/`0x70` | `0x8AB3` → `0x8ADC` | `−0x400` | 降，bit6 被 bit4 压住 |
| `0x60`（bit5+6） | `0x8AED` | `+0x400` | 升 |

所以三位的语义是**三种语调走向**：

- `bit4` = 从基准**降**下去（`−0x400` 起，继续降）
- `bit5` = 从基准**先抬再降**（`+0x400` 起，但细步进是负的）—— 一个"拱形"
- `bit6` = 从基准**升**上去（`+0x400` 起，细步进为正）
- 三位全 0 = 不动，折半收敛回 seed
- `bit4` 优先级最高：只要 bit4 置位，无论 bit5/bit6 怎样都走 `0x8ADC` 的降档（起点 `−0x400`）

**动手验证**：`verify_attr_bits.py` 把 `branch(0x00) ≠ branch(0x20)`、`branch(0x10)` 与 `branch(0x20)` 共用细步进但起点差 `0x800`、以及"只有 ctl=0 才留在稳态分支"都写成断言。有效位掩码是 **`0x7F`**（bit7 从未被读）。

这一条不影响播放（`verify_rate_accumulator.py` 早就把三条分支的数值算对了），但它把"这段代码在做什么"从"三个分支"补成"三种语调走向"，是最后一块命名。

---

#### (m) ★ 离"完整理解整个 CSM"还有多远

用调用图算出来的覆盖率（`verify_say_arg.py` 每次重算）：

| ROM | CSM 路径函数 | 全 ROM 函数 | 占比 |
|---|---|---|---|
| YRM104 | 16 | 1290 | **1.2 %** |
| SFG05 | 14 | 1624 | **0.9 %** |

YRM104 那 16 个：`42CE 43D4 4489 4BBF 4BE4 4C6D 4CFD 50EF 514F 516E 518C 5EA4 69A5 6C08 8023 BAFD`。
SFG05 那 14 个：`02C6 02D3 02E4 1E2A 1E5E 1EAA 1F06 1F22 1F5B 2B14 2C43 2CAA 2CE1 310E`。

**注意这个百分比不能理解成"还有 98.8% 没搞明白"。** 两个 ROM 里绝大部分函数是 BASIC 解释器（`tok_*` 那一片）、磁盘/文件系统、以及 YRM104 自己的音序器，跟语音没有关系。CSM 的**全部**执行路径就在这 30 个函数里。

按"能不能写出等价实现"来算，完成度大致是：

| 环节 | 状态 | 证据 |
|---|---|---|
| 进入语音（`CALL SAY(n, …)` 的参数校验、槽选择） | ✅ 闭合 | §4.11(i)，`verify_say_arg.py` |
| 文本 → 音素块（7 张 char→block 表，143 字符 / 110 块） | ✅ 闭合 | §4.8，`dump_phonemes.py` 导出 CSV |
| 8 字节帧 → 8 条参数流（4×TL + 4×pitch） | ✅ 闭合 | §4.8(b)、§4.10(e) |
| 帧字节 4-7 → KC（T1→T2 两级，闭式公式） | ✅ 闭合 | §4.10(a)-(c)，`verify_pitch_tables.py` |
| 音素时长（属性字节低 4 位 = 16v 条记录） | ✅ 闭合 | §4.11(g)，`verify_tail_nibble.py` |
| 语调升降（`0xE181` 四路走向：稳态收 seed / 降 / 拱 / 升；seed 表 137..518 Hz） | ✅ 闭合 | §4.11(f)、§4.11(l)，`verify_rate_accumulator.py` |
| 记录交付（10 字节块 → BIOS `$009C` A=0x28 → SFG05） | ✅ 闭合 | §4.11(a)-(b)，`verify_speech_handoff.py` |
| 语音准备位域（`$0096` A=0/1/2，`+0x20/+0x21/+0x22/+0x24`） | ✅ 基本闭合（字段语义已定名，取值来源在 YRM104 的语音控制块里，那是数据不是代码） | §4.11(h)，`verify_speech_prep.py` |
| CSM 硬件语义（触发条件/范围/相位/包络/定时器） | ✅ 闭合，双仿真器交叉验证 | §4.13，`verify_csm_semantics.py` |
| **SFG05 内部的音素时序（Timer B 那条 2 字节单元流）** | ✅ 闭合 | §4.11(j)，`verify_timerb_units.py` |
| **`(0xE1E0+n)` 属性字节 bit5 / bit7** | ✅ 闭合：bit7 死、bit5 = "先抬再降"的第三种走向 | §4.11(l)，`verify_attr_bits.py` |
| **`0x1FEA` / `0x2196` 两个 `$0096` 槽位的完整语义** | ✅ 闭合（且证明与语音无关） | §4.11(k)，`verify_matrix_diff.py` |

所以：**要写出一个能发声、能念出正确音素和语调的等价实现，需要的知识已经齐了。** 上表里已经没有 ⚠️ 项。

两条原本的"边角"都不是知识缺口，而是**顺手证否**：

- `0x2039` 那段 9×9 XOR 是**扫描键盘的边沿检测**（端口 `0x3FF2` 的 8×8 矩阵，输出"按下"和"释放"两张位图），不是声学量；YRM104 侧那条 `$0096 A=2` 通路**没有任何 CALL/JP 指向**，本 ROM 里根本进不去。见 §4.11(k)。
- 属性字节 bit7 是**死位**（四个读取点的掩码 `0F/10/40/70` 全都不含 `0x80`），bit5 则补出**第三种语调走向**（`+0x400` 起、细步进为负 = "先抬再降"的拱形）。见 §4.11(l)。

换句话说：**CSM 的骨架、语调、时长、交付、芯片语义、音素内部时序，全部 100% 闭合；没有任何"还不知道在算什么"的字节。**

---

### 4.12 原未解清单（已全部结清）

> 本节从 13 条待查变成 0 条：13 条全部改成 ~~删除线~~ 并附结论与验证脚本。清单结清不等于「没有别的未知」——只是这一轮列出的问题都答完了。

1. ~~帧字节 4-7 落地到哪个寄存器~~ → **已解，见 §4.10**：是 KC，经 T1→T2 两级映射。
2. ~~`0x89EF` 那张表服务于哪条路径~~ → **已解，见 §4.10**：它不是另一条路径，是 T1 的下游，调用点只有 `0x88BD` 的 4 处。
3. ~~`0x1E2A` 里 `BC = 0x0460` / `0x0428` 的循环~~ → **已解，见 §4.10(e)**：写 OP0 的 TL（通道 0-3）和 KC（通道 0-3）。
4. ~~`CALL SAY` 第一个参数是否兼作通道选择~~ → **已解，见 §4.11(i)**：它选的是 **8 个"声部槽"里的一个（0..7）**，不是 YM2151 的通道。值经 `0x69C7` 减一变 0..7 存进 `(0xE008)`，再由 `0x4BBF` 的 `RLCA / AND 0xFE / base 0x4BD1` 变成 `0x4BD1` 那张 8 项 LE16 表的下标，取出的是**语音描述记录指针**。整条链上这个值从不写进 `$28..$2F`；YRM104 里唯一出现 `0x28` 的地方 `0x515F` 是 **BIOS 功能号**（`LD A,0x28 / CALL $009C`），不是寄存器地址。另有 `(0xE564)` 是独立的第二个选择器（高 nibble = 类别 0x20/0x30，低 nibble = 槽号，`0x4BBF` 同样 `CP 8` 校验）。
5. ~~音素块的"音高"在哪里~~ → **已解，见 §4.10**：帧字节 4-7，3/4 半音一个单位。
6. ~~`0xE1AD` 那 10 字节记录最终由谁送到芯片~~ → **已解，见 §4.11**：YRM104 `0x50EF` 取指针 → `LD A,0x28 / CALL 0x009C` → SFG05 `0x1EAA`。
7. ~~`0x1F75` / `0x1FEA` / `0x2196` 这一组"语音准备"里 `(IX+0x20)`/`(IX+0x21)`/`(IX+0x24)` 的位域语义~~ → **已解，见 §4.11(h)**：`+0x20` bit0 = 会话打开锁存、`+0x21` bit7 = 声部已挂载（低 3 位是参数）、`+0x22` 是调用方原样传入的字节（`0x2153` 直接读它去写寄存器）、`+0x24` 的高 2 位只在改写时选 `SET 6` 还是 `SET 7`。`0x1FEA`/`0x2196` 在 SFG05 内部**没有任何调用者**，是从 YRM104 经 `$0096` 进来的纯表项。
8. ~~`0x1E2A` 的 `$14 = 0x9F` 与 `0x1E5E` 的 `$14 = 0xAF` 谁在真正驱动 CSM~~ → **已解，见 §4.13，两个仿真器独立确认**：`0x9F` 的 bit4 = 清 Timer A 中断标志，不是"重装 Timer A"。两个核心都用 `if (!tim_A)` / `if (enable && !m_timer_running[tnum])` 守卫，**对已运行的定时器写 load 位不会重新装表**。所以每帧写 `$14=0x9F` 只是应答中断，周期由 `$10`/`$11` 单独决定。
9. ~~帧率 `0xE181` 累加器最终收敛到哪个值、何时加减~~ → **已解，见 §4.11(f)**。结论：它不是一个"会收敛的计数器"，而是**逐音素的升/降/回中指令**。`(E196)` 是音素序号不是通道号，`(E197)` 是本音素已解码帧数，属性字节在 `0xE1E0+n`；`(E18E)` 的高字节是 SAY 头字节 0 查 `0x812A` 得到的起始 F0 档（137..518 Hz）。四条走向（详见 §4.11(l) 对 bit5 的补正）：`ctl&0x70==0` 走折半收敛回 seed，`bit4` 降 −0x400 后每 2 条 −1 单位，`bit5`（单独置位）从 +0x400 起但细步进为负（"先抬再降"的拱形），`bit6` 升 +0x400 后每记录 +1（末音素 +4）单位，bit4 优先级最高；`(E190)` 只决定"几条记录共用一个细步进"。`verify_rate_accumulator.py` 逐字节断言。
10. ~~`(E1E0+n)` 属性字节低 4 位的语义~~ → **已解，见 §4.11(g)**：不是"追加帧数"也不是查表，就是**音素时长**。`0x87C6` 做 `0x10 × v` 的算术乘法，且 `E197` 在中段被抵消，所以 `v ≥ 2` 时该音素的记录总数恒等于 `16v`，与块帧数无关（v=2→32 条、v=15→240 条）。v=0/1 是"跟随块长度"的特例。
11. ~~Timer B 那条 2 字节单元流的时序语义~~ → **已解，见 §4.11(j)**：这 2 字节是**音素头**，每个音素恰好一条、排在该音素的 10 字节记录之前，内容是"整句统一的帧间隔 + 末段标志"。`0x1E8F` 的 ISR 里 Timer A（bit0）先跑、Timer B（bit1）后跑，**不是二选一**；`(IY+8)` 是 2 位门控（bit7 = 上一 10 字节单元是音素末帧、bit6 = 跟进的 2 字节单元也标记结束），`bit7=0` 不取 2 字节、`bit7=1/bit6=0` 取、`0xC0` 直接 `RET`。Timer A 处理器 `0x1E2A` 是**消费者**：只在 `(IY+9)` bit7 置位时把暂存的 4×TL + 4×KC 写进芯片 — 这正是"帧率"与"F0"两个时间尺度解耦的实现。10 字节单元的消费时机也一并更正（是 Timer B 中断，不是 Timer A）。`verify_timerb_units.py` 逐字节断言。
12. ~~`(E1E0+n)` 属性字节的 bit5 / bit7 到底有没有用~~ → **已解，见 §4.11(l)**。bit7 **完全没用**（形式化验证：256 个取值逐个翻转 bit7，粗判/bit4/bit6/时长四个特征全不变；四个读取点的掩码是 `0F/10/40/70`，`AND 0x20` 全 ROM 零命中）。bit5 **有用**：它把值赶出稳态分支进 `0x8ADC`，但起点是 `+0x400`（`0x8A9E` 的 `DE=0x0400`）而不是 bit4 的 `−0x400`（`0x8AC1` 的 `DE=0xFC00`），细步进同为每 2 条 −1 单位 —— 也就是"先抬再降"的拱形。所以三位是三种走向：bit4 降、bit5 拱、bit6 升；bit4 优先级最高（置位后 bit5/bit6 都被压住）。**这也修正了上一版"bit5 单独置位等同全 0"的说法。** 有效掩码 `0x7F`。
13. ~~`0x1FEA`（`$0096` A=1）里 `0x2039` 那段 9×9 字节矩阵 XOR 运算的物理含义~~ → **已解，见 §4.11(k)**：**不是声学量**，是端口 `0x3FF2` 上 8×8 扫描矩阵的**边沿检测**。`0x219B` 用 `RRC C` 逐列选通（掩码 `80 40 20 10 08 04 02 01`）、读回、`XOR 0xFF` 反相，8 列 × 8 行 = 64 位 + 1 个标志位塞进 9 字节；`0x2039` 逐字节算 `old & ~new`（释放位图，写回 `+9..+0x11`）和 `new & ~old`（按下位图，写 `+0x12..+0x1A`），两者恒不相交、并集恰为 XOR，累加器 `OR(new^old)` 两轮相同时为 0。`0x2133` 按 9×8=72 个位槽 `RLCA` 遍历、每个置位调一次 `0x2144`，`D` 从 `0x5F`/`0xDF` 递减既当位序号又当表选择（`0x1654` 的 `BIT 7,D / RET Z` 靠它跳过释放那轮）。SFG01 有同一段（四份拷贝，带一条空操作 `JR Z,+0`）。另外 `$0096 A=2`（`0x2196` = `EX DE,HL` + `0x219B` + `RST 0x18`）在 YRM104 里**零调用者**。`verify_matrix_diff.py` 逐字节 + 5000 组随机输入反推。

---

### 4.13 用仿真器源码校正过的 CSM 语义（本轮新增，全部有行号）

这一节不来自 ROM，来自 `refs/libvgm/emu/cores/ym2151.c` 与 `refs/furnace/src/engine/platform/sound/ymfm/`（Furnace 内置的 ymfm）。两个实现互相独立，结论一致：

| 事实 | libvgm | ymfm |
|---|---|---|
| CSM 只在 **Timer A 溢出**时触发（Timer B 不触发） | `ym2151.c:1988` `if (PSG->tim_A)` … `:2000` | `ymfm_fm.ipp:1550` `if (tnum == 0 && m_regs.csm())` |
| 开关是 **`$14` bit7** | `:2000` `irq_enable & 0x80` | `ymfm_opm.h:185` `byte(0x14,7,1)` |
| 触发范围是 **全片 8 通道 / 32 算子**，无通道选择 | `:1925` 循环 `i = 32` | `ymfm_opm.h:119` `CSM_TRIGGER_MASK = ALL_CHANNELS` |
| 每次触发做 **key-on 然后 key-off**（`csm_req` 2→1→0） | `:1922-1946` | `keyonoff(0xf, KEYON_CSM)` 后再 `clock_keystate(0)` |
| key-on 会 **清零相位累加器**（这是 CSM 的听感本质） | `:691` `op->phase = 0` | `ymfm_fm.ipp:577` `m_phase = 0` |
| **普通 key-on（`$08`）必须为 0**，否则 CSM 不生效 | `:1915` 注释明说 | `:436` `if (!(m_keyon_live & (1<<KEYON_NORMAL)))` |
| 写 load 位 **不会重装已运行的定时器** | `:1007` `if (!chip->tim_A)` | `ymfm_fm.ipp:1513` `if (enable && !m_timer_running[tnum])` |
| 周期 = `(1024 − index)` × 64 时钟 | `:668` `64*(1024-i)` | `:1516` `(1024 - timer_a_value())` × 32 × prescale 2 |

**这套语义直接解释了 SFG05 的三处写法**：

1. `0x1EC8` 在开 CSM 前把 `$08..$0F` 全部写 0（`XOR A / LD BC,0x0808 / ... DJNZ`，A 从 0 递增到 7，opmask 恒 0）—— 就是满足"KO 必须为 0"这条前置条件。
2. `0x1EBF` 先把 32 个算子的 TL 全置 `0x7F`（静音）—— CSM 是全片触发，不先把没用的通道压掉就会一起响。
3. 每帧写 `$14=0x9F` 只是应答 Timer A 中断，周期其实来自 `$10`/`$11`；所以 `0x1E2A` 不需要碰 `$14` 的 bit7/bit4 以外的东西，也解释了为什么 `0x9F` 在函数头而 `$10`/`$11` 在完全另一个函数（`0x1E7A`）里。

---

## 5. 产物位置

```
cli/tools/msxrom/
  msxrom.sh              import / seed / dec / script 四个命令
  SeedCart.java          ★ -preScript 种子：卡带头 + BASIC token 表
  SweepAll.java          ★ 全 image 线性扫描 + 建函数
  DumpAll.java           ★ 全部函数导出 C + _index.txt + _edges.txt
  Unclaimed.java         ★ 未被任何函数占用的内存区（找数据表）
  DataRefs.java          调用闭包内的 16 位指针立即数（找数据引用）
  DumpRange.java         按地址范围导出反汇编 + 归属 + 引用
  dump_phonemes.py       ★ 音素表 → CSV，带 SHA-256 与表内容校验
  verify_pitch_tables.py ★ 两条 128 字节音高表的闭式公式断言
  verify_speech_handoff.py ★ YRM104→SFG05 交付链的字节断言
  verify_csm_semantics.py  ★ 两个仿真器源码 × ROM 字节的 CSM 语义交叉校验
  verify_rate_accumulator.py ★ 0xE181 变速策略的字节断言 + 频率推算表
  verify_tail_nibble.py  ★ 属性字节低 4 位的时长公式（16v）与 bit5/bit7 未使用
  verify_speech_prep.py  ★ $0096 A=0/1/2 语音准备组的位域定名 + 表内容
  verify_say_arg.py      ★ CALL SAY 的 n = 声部槽（不是 YM2151 通道）+ 覆盖率统计
  verify_timerb_units.py ★ Timer B 2 字节单元流：ISR 双处理器、`(IY+8)` 门控、帧率表、流长度
  verify_matrix_diff.py  ★ 0x2039 的 9×9 XOR = 端口 0x3FF2 扫描矩阵的按下/释放位图（含 5000 组随机反推）
  verify_attr_bits.py    ★ 属性字节 bit7 死、bit5 = 拱形走向；有效掩码 0x7F
  DecompAt/Callers/ProgInfo/FindStr/DumpPtrs   通用

out/cx5m/YRM104/*.c|.asm        卡带三入口 + 6 处 reg 0x14 站点（第一阶段样本）
out/cx5m/YRM104_full/*.c        1290 个函数全量
out/cx5m/YRM104_*.txt           定点反汇编：跳板表、SAY 循环、音素解码器、映射表
out/cx5m/SFG05/*.c              第一阶段样本 + CSM 核心
out/cx5m/SFG05_full/*.c         1624 个函数全量
out/cx5m/SFG05_csm/*.c          CSM/Timer/语音主入口（人工命名）
out/cx5m/SFG05_unclaimed.txt    SFG05 未归属内存区清单
out/cx5m/YRM104_unclaimed2.txt  YRM104 扫荡后的未归属区
out/cx5m/YRM104_datarefs*.txt   数据引用
out/cx5m/phonemes_*.csv         ★ 音素表导出（143 字符 / 1287 帧 / 64 映射）
```

`_index.txt` 每次运行追加，`_edges.txt` 是调用图边表。全量扫荡后的 `_index.txt` 有 1290 / 1624 行，可直接当函数清单用。
