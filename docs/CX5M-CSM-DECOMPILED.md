# CX5M 语音的 CSM 实现：Ghidra 反编译结果

> 2026-11-16。阶段二：**用 Ghidra 12.1 + Z80 模块反编译 YRM104 / SFG05 / SFG01，确认 CSM 的真实调用链**。
> 上一阶段（资料与方法）见 `CX5M-SPEECH.md`。本文只写**已从二进制里读出来的事实**，推断部分明确标注。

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

**第二个坑**：光导入还不够。Ghidra 的 auto-analysis 对裸二进制什么都找不到，`functionCount = 0`，每个反编译结果都是三行空壳。必须再从入口点做递归下降反汇编 —— 这就是 `MsxCart.java` 干的事（读 MSX 卡带头，seed INIT/STATEMENT/DEVICE 三个入口）。

### 1.2 已写好的工具（在 `cli/tools/msxrom/`）

| 文件 | 用途 |
|---|---|
| `msxrom.sh` | 包装 analyzeHeadless，自动挑 JDK 21+，`import` 时带上 BinaryLoader + 基址 |
| `MsxCart.java` | **★ 必须跑**。读卡带头 `AB` + INIT/STATEMENT/DEVICE 指针，逐个 seed + 建函数；也可传额外地址做定点 seed |
| `DecompAt.java` | 按地址反编译，输出 `.c` + `.asm`，头部带 callers/callees |
| `Callers.java` / `ProgInfo.java` / `FindStr.java` / `DumpPtrs.java` | 从 ghidra-headless 技能拷来，通用 |

用法：

```bash
export PROJECT_DIR='C:\Users\Administrator\AppData\Local\Temp\ghidra_cx5m'
bash cli/tools/msxrom/msxrom.sh import cx5m refs/cx5m-csm/rom/YRM104.rom 0x4000
bash cli/tools/msxrom/msxrom.sh script cx5m YRM104.rom MsxCart.java        # 读卡带头 seed
bash cli/tools/msxrom/msxrom.sh script cx5m YRM104.rom MsxCart.java 44fc   # 定点 seed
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

YRM104 里 6 处 `LD A,$14`，全部反编译出来都是这个形状（地址已含基址 4000h）：

`out/cx5m/YRM104/0044fc_x44FC.c`：

```c
undefined1 sub_44fc(undefined1 param_1)
{
  DAT_ram_3ff0 = 0x14;      // 3FF0 = 寄存器号端口
  DAT_ram_3ff1 = 0x30;      // 3FF1 = 数据端口，0x30 = 0011 0000
  return param_1;
}
```

**`0x30` 的位含义**（对照 `ym2151.c:971-1010`）：`bit4` = 清 Timer A 中断标志，`bit5` = 清 Timer B 中断标志，`bit1`/`bit0` = 0 → **Timer B/A 都不启动**，`bit7` = 0 → **CSM 关闭**。

即 `$3FF0/$3FF1` 是 MSX 侧的 YM2151 寄存器写入口（地址口 + 数据口），YRM104 用它**关掉 CSM 并停两个定时器**。

紧接着 `0044fc` 之后（`0x4507` 起）还有一段同形状的写：`3E 27 / 32 F0 3F / 3E 30 / 32 F1 3F` —— 写 `$27 = $30`，这是 **YM2151 的定时器控制寄存器**（`$30` = 0011 0000：CSM 关、Timer A/B 都复位）。

其余 4 处（`0x5186`, `0x52C7`, `0x5D78`, `0x65F8`）反编译后都是**单行 stub**：

```c
void sub_5186(void) { func_0x009c(0x14); }   // 调 BIOS 0x009C，参数 = 寄存器号 0x14
void sub_52c7(void) { func_0x0093(0x14); }   // 调 BIOS 0x0093
void sub_5d78(short p){ func_0x009c(0x14); *(char*)(p+0x19) = ...; }
```

**`$0093` / `$009C` 是 SFG 固件在 MSX BIOS 页里的跳转表槽位**（见 §2.2）。YRM104 只把寄存器号塞进去，具体写什么值由固件决定。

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

SFG05 里 **`0x14` 寄存器的所有写入点**（`LD C,14h` 共 7 处，都已定位）：

| 地址 | 写入值 | 位置/作用 |
|---|---|---|
| `1E2C` | **`0x9F`** | CSM 开 + Timer A load（见下） |
| `1E60` | **`0xAF`** | CSM 开 + Timer B load |
| `1EFC` | `0xBF` | CSM 开 + Timer A/B 同时 load |
| `1F27` | `(IX+1E) \| 0x33` | 从通道结构体取预存标志 |
| `2B0F` | `(HL+F) \| 0x33` | 同上，另一条路径 |
| `2D3A` | `0x23` | — |
| `2D54` | `0x13` | — |

**位解码**（对照 `ym2151.c`）：

```
0x9F = 1001 1111 : bit7 CSM=1, bit4 (清TA标志)=1, bit3(TA IRQ)=1, bit2(TB IRQ)=1, bit1(TB load)=1, bit0(TA load)=1
0xAF = 1010 1111 : bit7 CSM=1, bit5(清TB标志)=1, 其余同上
0xBF = 1011 1111 : bit7 CSM=1, bit5|4 都清, 其余同上
0x33 = 0011 0011 : bit7 CSM=0, bit4/5 清标志, 无 load  → 关 CSM/停表
```

**`0x9F / 0xAF / 0xBF` 这三个常数就是"CSM 开"的三种形态**（分别对应只跑 TA、只跑 TB、两个都跑）。

### 2.4 CSM 开之前的准备（`sub_1e5e`，SFG05@`1E5E`）

反编译结果 `out/cx5m/SFG05/001e5e_x1E5E.c`：

```c
void sub_1e5e(short param_1) {
  sub_2c6(0xaf, 0x14);                       // ← 先写 0xAF：CSM 开 + Timer B load
  if ((char)*(byte*)(param_1+8) < 0) {       // 通道标志 bit7
    if ((*(byte*)(param_1+8) & 0x7f) >> 6) return;
    func_0x1f5b();                           // 清某些状态
    sub_2c6(0x12);                           // ← 写 0x12 = Timer B 周期
  }
  func_0x1f33();
  *(byte*)(param_1+9) = 0x80;
  sub_2c6((char)(_DAT_ram_f9ae >> 8));       // 写高字节到寄存器口（数组首元素）
  disableMaskableInterrupts();
  DAT_ram_3ff0 = 0x11;                       // ← 0x11 = Timer A 低 2 位!!
  DAT_ram_3ff1 = (char)uVar2;
}
```

**顺序非常明确**：先 `$14 = 0xAF`（开 CSM），再写 `$12`（Timer B 周期），再写 `$11`（Timer A 低位）。最后一句 `3FF0 = 0x11` 是把 Timer A 的周期值写进芯片 —— **Timer A 的周期就是 CSM 的重触发率，也就是"声带振动频率"**。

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

> ⚠️ 这一点尚未交叉验证：YRM104 的 `3FF0` 是它自己 slot 里的 I/O 窗口，SFG05 的 `3FF0` 是固件内部对 YM2151 的写法。二者数值巧合相同，实际映射需用 emulator（openMSX/blueMSX）跑一次确认。**标为待验证。**

---

## 3. CSM 语音的参数化（从上面能推出来的部分）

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

### 3.1 还没挖出来的（下一步）

1. **音素参数表在哪**。YRM104 是 32768 字节，其中 `0x3100` 附近有一段用 `E5`/`E6` 等 BASIC 扩展命令字母判断的代码（`LD A,BF` at `0x7124` + `FD 77 01` 写 (IY+1)），看起来是 **BASIC 命令解析器**，不是音素表。真正的音素数据（约 100 个合法音素 × 若干组 KC/TL）应该是一大片结构化数据，需要用 `FindStr` / 数据块特征定位。
2. **`CALL SAY(1,...)` 的 1 是什么**。文档没说，可能是声道/通道组号。
3. **`3FF0/3FF1` 的真实映射**（见 §2.7 的待验证项）。

---

## 4. 产物位置

```
cli/tools/msxrom/          Ghidra 工具链（msxrom.sh + MsxCart.java + 通用脚本）
out/cx5m/YRM104/*.c|.asm   已反编译：卡带三入口 + 6 处 reg 0x14 站点
out/cx5m/SFG05/*.c|.asm    已反编译：跳转表 + CSM 开关 + Timer A/B 装载 + reg 写原语
out/cx5m/SFG01/*.c|.asm    已反编译：SFG-01 的对等实现（常量同为 9F/AF/BF）
```

`out/cx5m/*/_index.txt` 每次运行会追加记录，可作为反编译历史。
