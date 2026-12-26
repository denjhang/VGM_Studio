# VGM Studio 文档索引

[Project log](PROJECT-LOG.md) · [Hand-tuned YM2413 patches](OPLL-PATCH-PAIRS.md)

当前入口有[本地 Web 工作台](WEB-STUDIO.md)、[专辑候选与验证](ALBUM-TUNING.md)和 [Furnace 原生引擎](../furnace-host/README.md)。下方保留早期设计与调试文档。

> 2026-11-11。所有文档都是**分开的独立文件**，改哪一块只动那个文件。

## 必读顺序

| # | 文件 | 内容 |
|---|---|---|
| 1 | [`GOAL.md`](GOAL.md) | **目标 + 步骤**：数据流全图、结构化五规则、三件事、跨芯片等价性分析 |
| 2 | [`CLI.md`](CLI.md) | **命令行设计（当前主线）**：7 个程序、完整链路、映射表格式、预设鼓声、实现顺序 |
| 3 | [`ARCHITECTURE.md`](ARCHITECTURE.md) | **架构**：四个角色的分工、四条数据流、分块规则、代码落点、引擎边界 |
| 4 | [`DATA-MODEL.md`](DATA-MODEL.md) | **JSON schema**（权威定义）：采样数时间轴、按音符分块、完整性不变量 |
| 5 | [`DESIGN.md`](DESIGN.md) | **界面设计**：布局、交互、音色编辑器、转换面板、可搬的代码 |
| 6 | [`RULES.md`](RULES.md) | 硬约束 D1–D5 / E1–E5 + 禁止 F1–F15 |
| 7 | [`MILESTONES.md`](MILESTONES.md) | 验收标准（每条都可实测） |
| 8 | [`CHIP-YM2151.md`](CHIP-YM2151.md) | **YM2151 语义表**（三方交叉验证，已定稿）：key-on、KC/KF、ALG 载波 |
| 9 | [`VOICE-MAPPING.md`](VOICE-MAPPING.md) | **乐器指纹 + OPLL 15 个 ROM 音色表 + 最近邻匹配 + 音量 4:1 台阶换算**（vgm-conv/ym-voice 实证 + 本机实测） |
| 10 | [`IMPLEMENTATION-CLI.md`](IMPLEMENTATION-CLI.md) | **CLI 实施记录**：`cli/` 工程结构、影子设备接法、实测结果、7 个坑、json2mid 音高验证 |
| 11 | [`PITCH-CONVERSION.md`](PITCH-CONVERSION.md) | **★ 音高转换权威汇总**：YM2151/YM2413 在 5 个参考实现里的全部公式（带行号）+ 物理真值推导 + 4 个已修 bug |
| 12 | [`VOICE-FUI.md`](VOICE-FUI.md) | **★ 音色文件与宏**：`.fui` 命名规则、FM/MA 块布局、22 条宏、**宏速率不在 fui 里**、宏展开实测 |
| 13 | [`INSTRUMENT-LIBRARY.md`](INSTRUMENT-LIBRARY.md) | **★ 本地乐器库**：标签缩写对照、参数/指纹/影子三条判据的区别、源→目标映射表、38 个乐器的完整参数（由 `fuitool lib` 生成）、**跨曲目复用（`--library`）与批量转换实测** |
| 14 | [`OPLL-PATCH-PAIRS.md`](OPLL-PATCH-PAIRS.md) | **★ OPLL patch 双帧语料**：`33 Oily Way/ins/` 里 85 个手工穷举的「首帧 patch × 次帧 patch」组合、覆盖矩阵（73/210）、家族分组、两个命名异常、怎么拿它挑音色 |
| 15 | [`CHIP-OPL-CSM.md`](CHIP-OPL-CSM.md) | **OPL/OPL2/OPL3 的 CSM 模式**：YMF262 根本没有 CSM（bit7 死位，4 个独立实现佐证）；CSM = Timer A 驱动的硬同步；各芯片触发范围表；为什么游戏不用；**末尾附 MD 版 Bad Apple（68000.web.fc2.com）的 Wayback 考古记录 —— 三个 zip 全部失传，含逐条 CDX 证据**；★ **§8（2026-11-24 补充实测）**：回答"OPL3 兼容 OPL2 为什么没有 CSM"（向下兼容 = 旧程序能跑，不是每个 bit 行为一致；Yamaha 让该位无害地失效）；★ 实测 YM3812 CSM=on 出声 −12.1 dBFS / YMF262 恒 −240 dBFS，且 **OPL2 的 CSM 触发全部 9 通道、无 per-channel 掩码**（对照 OPN 的 `1<<2`）；★ **OPL2 与 BGM 共存的真正代价**：正在按住的通道免疫，但"松键后还在 release"的会被 CSM 复活（−56 dB 尾巴消失不了），只能改成"松键 + TL→0x3F"（压到 −95 dB）；★ **OPL3 用软件逐通道重触发**（每 1/F0 秒 key-off→key-on）完全等价于硬件 CSM：4 通道语音的 F0 谐波绝对能量被拉到完全相同的 −41.7 dB，音乐通道受影响 < 2.2 dB（最响的 0.02 dB），与硬件 CSM 的谐波向量相关 0.89 ⇒ **三芯片里唯一能做到 OPN ch3 那样"语音+音乐共存"的 OPL 方案**；复现 `bash cli/tools/opl3csm/build.sh`；★ **§9（2026-11-24 落地）**：**OPL1（YM3526）有 CSM 且与 OPL2 逐字节等价**（同一段序列两颗芯片都是 −12.1 dBFS、整片 9 通道）；OPL3 软件 CSM 做成 `txt2vgm --chip opl3` 的完整实现 —— `0x105`（NEW 模式）必须最先写（否则 bank 1 写被屏蔽到 bank 0，BGM 静默）；重触发必须跨过一个生成采样（gap=1/2/4 都给 +31.7/+31.9/+31.9 dB，同采样内 off→on 是净 ON = −23.8 dB）；静音不能靠 TL（0x3F 仍有 −47 dBFS 且 RR=0 时包络不衰减）而清 0xC0 bit4 做数字静音（−240 dBFS）；产物 `out/speech/v5/opl3/` 12 条全 PASS，`python cli/tools/opl3csm/opl3check.py` 量出栅格优势 +7.3…+11.3 dB、语音共振峰在加 BGM 后只动 +0.2…+1.2 dB、停顿段音乐 −47.3…−27.7 dBFS |
| 16 | [`CSM-SOURCES.md`](CSM-SOURCES.md) | **★ CSM 实机资料汇编（论坛原文存档）**：Nemesis 的 YM2612 CSM 完整规格（`$27` 模式表、AR 必须 \$1F、TL/RR 是唯一包络参数、Timer A 公式）、YM2612 未公开寄存器 `$2C`、DefleMask/ChipMusic 的 tracker 与测试 ROM 线索 |
| 17 | [`CX5M-SPEECH.md`](CX5M-SPEECH.md) | **★ CX5M 日语语音（`CALL SAY`）**：唯一有完整用法的 CSM 商业应用；YM2151+SFG-01/05+YRM-104；音素组合表、全部 ROM 已落盘 `refs/cx5m-csm/`、初步反编译定位点 |
| 18 | [`WAV-TO-OPL.md`](WAV-TO-OPL.md) | **★ WAV → OPL3**：wavemml 的 M88 线，**2 个通道（4 算子）就能还原语音**；★ 通道数定稿：**4 通道两头不讨好，独奏用 2ch、复音用 9ch**（钢琴 2ch 0.418/爆音0、4ch 0.398/爆音5、9ch 0.389/爆音4）；三个独立噪声缺陷与修法（TL 硬跳→smoothstep+错开切换、水流声→谐波折叠+TL 死区、吹泡泡→pmax 限上升）；音量锚点峰值→p95 |
| 19 | [`CX5M-CSM-DECOMPILED.md`](CX5M-CSM-DECOMPILED.md) | **★ CX5M CSM 实现反编译结果（三阶段）**：Ghidra 工具链（`cli/tools/msxrom/`）；**阶段三改为全 image 线性扫荡，YRM104 154→1290、SFG05 396→1624 个函数**；★ **音素参数表已完整挖出并导出 CSV**（7 张 char→block 表 / 143 字符 / 110 数据块 / 1287 个 8 字节帧 / 4 列索引映射）；★ **音高链已闭合**：帧字节 4-7 经 `0x896F`→`0x89EF` 两级表直通 YM2151 KC，`semitone = floor((3v+2)/4)`，4 个单位 = 3 个半音、全表跨 95 个半音，附 `verify_pitch_tables.py` 断言脚本；★ **交付链已闭合**：YRM104 `0x50EF` 取语音指针 → `LD A,0x28 / CALL $009C` → SFG05 `0x1EAA`，两侧 10 字节记录格式完全对齐（周期 + 4×TL + 4×KC），附 `verify_speech_handoff.py`；★ **CSM 语义已用 libvgm + ymfm 双仿真器交叉验证**（触发条件/全片范围/相位清零/`$14` 各 bit/load 位不重装，全部带行号，见 §4.13），并据此确认"每帧写 `$14=0x9F` 只是应答中断而非重装"；★ **一次 CSM 帧实际只写 8 个寄存器**：OP0 的 TL（`0x60-0x63`）+ KC（`0x28-0x2B`），即 4 个通道；★ **SFG05 是四张首尾相接的分派表**（`$0093` 40 项 / `$0096` 8 项 / `$009C` 48 项 / `$00B1` 4 项），语音只走 `$009C` 的 `A=0x28`，`$0093` 里一个语音函数都没有；`CALL SAY(n,…)` 的 n 校验为 1..8；附 `verify_csm_semantics.py`（仿真器源码 + ROM 字节双向断言）与 `verify_rate_accumulator.py`（变速分支 + 频率推算）；**属性字节低 4 位 = 音素时长**（§4.11(g)）：`0x87C6` 做 `0x10×v` 算术乘法且 `E197` 在中段抵消，`v≥2` 时记录总数恒为 `16v`（v=2→32 条、v=15→240 条），不查表；bit5 全 ROM 零命中、bit7 未被使用；**`CALL SAY` 的 n = 声部槽不是 YM2151 通道**（§4.11(i)）；**覆盖率：YRM104 16/1290、SFG05 14/1624 个函数即含全部 CSM 路径**（§4.11(m)）；★ **Timer B 那 2 字节单元流已闭合**（§4.11(j)）：它是「音素头」——每音素一条、排在 10 字节记录之前，内容为整句统一的帧间隔（`0x814F` 8 档 seed → 4.0..10.3 ms / 97..250 Hz）加末段标志；`0x1E8F` 的 ISR 里 Timer A 先跑、Timer B 后跑（不是二选一），`(IY+8)` 是 2 位门控（`0x00/0x40` 不取、`0x80` 取、`0xC0` 直接 RET）；Timer A 处理器 `0x1E2A` 是**消费者**，只在 `(IY+9)` bit7 置位时写 4×TL+4×KC —— 这就是帧率与 F0 两个时间尺度解耦的实现，并更正了旧表「10 字节单元由 Timer A 中断消费」的错误；★ **`0x2039` 的 9×9 XOR 已证否为语音数学**（§4.11(k)）：它是端口 `0x3FF2` 上 8×8 扫描矩阵的边沿检测（`0x219B` 用 `RRC C` 逐列选通 80/40/…/01、读回反相；`0x2039` 逐字节算 `old&~new` 与 `new&~old` 两张位图，恒不相交、并集为 XOR），`0x2133` 按 72 个位槽 `RLCA` 遍历每个置位调 `0x2144`；SFG01 有同一段四份拷贝（带空操作 `JR Z,+0`）；`$0096 A=2` 在 YRM104 里零调用者。★ **属性字节 bit5/bit7 也已收尾**（§4.11(l)）：bit7 是死位（四个读取点掩码 `0F/10/40/70` 全不含 `0x80`，`AND 0x20` 全 ROM 零命中），bit5 不是死位而是**第三种语调走向**——`+0x400` 起、细步进为负，即「先抬再降」的拱形（0x00 稳态收 seed / 0x10 降 / 0x20 拱 / 0x40 升，bit4 优先级最高，有效掩码 0x7F）；至此 CSM 骨架、语调、时长、交付、芯片语义、音素内部时序全部闭合，无残余 ⚠️ 项；附 `verify_tail_nibble.py` / `verify_speech_prep.py` / `verify_say_arg.py` / `verify_timerb_units.py` / `verify_matrix_diff.py` / `verify_attr_bits.py` |
| 20 | [`WAV-TO-CHIPS.md`](WAV-TO-CHIPS.md) | **★ WAV → OPL3 / OPM / OPN 三颗芯片**：一套分析 + 每芯片一个后端文件（`cli/tools/wav2vgm/chips/*.c`）；三颗芯片都有加法模式（OPL3 CNT / OPM CON=7 / OPN ALG=7），所以 B 层算法全共用，只差 VGM 命令、时钟字段、音高编码、初始化、算子数；★ **音高两个只有实测才发现的坑**（vgm2wav 立体声未去交织 → 测值恰好一半；OPN 必须 `0xA4` 先于 `0xA0`，否则锁存器用上一帧 block）；五素材 × 六配置形态度矩阵，结论：独奏用少组、语音演讲用多组、OPM≈OPN 同组等价、OPN 天花板是 3 通道 12 组 |
| 21 | [`CX5M-CSM-VGM-OUTPUT.md`](CX5M-CSM-VGM-OUTPUT.md) | **★ 把反编译结果变成能播的语音**：`cli/src/cli/csm2vgm.cpp`（ROM 音素表 → YM2151 CSM VGM + 应然值 CSV，不手抄任何表）与 `cli/src/cli/wavcheck.cpp`（自写 RIFF 解析 + 自写 FFT 的 WAV 有效性自检）；★ **新增/确认的事实**：帧 8 字节 → 4×TL + 4×KC 的完整解码式；记录数 `16v` 与 あいうえお 的 `v=1..5` 对应 17/32/48/64/80 条；★ **RR 必须取 0**（ROM `0x1195` 的 D1L/RR=0x0F 会让每个 F0 周期内衰完、共振峰全消失，`--d1l-rr` 保留对照）；★ **自检的三条方法论坑**：不能用"最大自相关峰"估 F0（B5 的 415 Hz 共振峰比 119 Hz 基频还强，盲估得 400 Hz）、整段自相关会被音素内部的语调漂移抹平（要用 8 周期窗口）、"找谱峰落在 f_kc"是错的判据（谱是 F0 梳状谐波，共振峰是包络隆起，判据应为带内峰值 vs 全带中位数 ≥6 dB）；★ **KC→Hz 的音梯从 C# 起步**（实测 `0x4A`=440 Hz；按 C 起步的旧公式每个音低一个半音）；实测 P=6/S=5/V=8 与 P=1/S=1、P=24/S=8、P=12/S=4、含静音块的 `B6,B1,B0,B1` 五组全部 PASS，周期 obs/exp 逐位吻合；`vgm2json`+`json2vgm` 往返字节相同 |
| 22 | [`CX5M-CSM-ENGINE-CHOICE.md`](CX5M-CSM-ENGINE-CHOICE.md) | **★ 要不要接开源音素合成引擎、能不能直接说中文/英文**（选型 + 实测预算 + 诚实结论）：★ **CSM 键控全部 8 个通道**（逐通道实测电平一致、质心随 KC 单调上升），YRM104 只用 4 路是产品取舍；★ **KF 在 CSM 下失效**（CSM 关时 `frac/64` 半音正常，CSM 开时每个 F0 周期清零相位 ⇒ 共振峰只能落在 KC 半音网格，步长 2.8%、误差 ±24 音分）；★ **噪声通道不受 CSM 影响**（两种状态 −18.2 dBFS 完全相同），周期档 `0x1E` 质心 9.2 kHz / 平坦度 0.544，够做 /s ʃ f h/；Timer A 24 档共 2301 音分、平均 100 音分/档 ⇒ 声调是最准的一项；**选型：espeak-ng（GPL-3.0）走外部进程拿音素/声调/时长 + MIT 的 Klatt 表拿共振峰数值**，SAM 形态最合但无许可证不能用；附 `phoneme2csm` 架构与 M1–M6 里程碑；**最终判定：能听懂但不"正常"** —— 元音/声调准、擦音粗、鼻音与爆破音明显含糊 |
| 23 | [`ESPEAK-CSM-PIPELINE.md`](ESPEAK-CSM-PIPELINE.md) | **★ 三语语音已跑通（中/英/日）**：`cli/src/cli/{espeak_data.h,espk_dump.cpp,phoneme2csm.cpp}` + `cli/tools/say3.sh`；六条示例（你好世界 / 中文语音合成 / hello world / synthetic speech from a chip / こんにちは / これはテストです）**全部 `wavcheck` PASS**，同时 ROM 路线五组回归仍 PASS；★ **读的是 espeak-ng 已编译的 phontab/phonindex/phondata**（不是 phsource 脚本，省掉两套解析器）；★ **四个坑**：includes 是 **1-based**（`en/cmn/ja` 的 `2` 意为"再并 #1 base1"，h/w/j/r/l 全在 base1）、音素程序里有 `call`（`en` 的 `l` 的 FMT 在被调过程里）、**FMT 是共振峰帧而 WAV 是录好的采样**（指令高 4 位 11 vs 12；s/S/f/t/k/p 全是 WAV，按 SPECT_SEQ 读会得到 7195 Hz 假共振峰 ⇒ 改用 ch7 噪声近似）、**帧步长由首帧 FRFLAG_KLATT 决定 44 或 64 字节**（按 44 走会把第 2 帧之后读错）；★ **`Tone()` 编译后只存 min/max，升降方向丢了**（`compiledata.c:1384`）⇒ 直接解析赵元任五度名（55/35/214/51），三声用三点折线；★ **低于 F0 的共振峰必须抬到 1.25·F0**（en 的 /t/ F1=116 Hz 比 F0 低，否则整段 −39 dBFS）；★ TL 基数 24→8（`fheight` 典型值 30~60，不是 255）；★ `wavcheck` 四处扩展：CSV 新增第 24 列 `noise`、噪声段不判周期/共振峰、FFT 窗长按段长自适应（固定 4096 在短段上一个窗都放不下 ⇒ 全 0 假失败）、自相关窗 8→4→2.5 周期递降；★ 许可证：espeak-ng（GPL-3.0）只当**外部进程**调用 + 只读它的**数据文件**，一行代码没链；★ **2026-11-16 三处口径修正**（用户指出"噪声盖住共振峰、字字连读、没有 ADSR"）：① **噪声 TL 是线性刻度不是 dB**（`ym2151.c:1143` `op->tl=(v&0x7f)<<3` + `:1465` `noiseout=(env^0x3ff)*2`，实测 TL 0→−18.3 / 64→−24.3 / 96→−30.3 / 127→−62.9 dBFS，全 127 档只有 44 dB；原来按 0.7526 dB/单位算，−19 dBFS 只需 TL≈4 ⇒ 满幅噪声）；② **`frame.rms` 就是 ADSR**（`synthesize.c:397` "set a new RMS just adjust the formant amplitudes by the appropriate ratio"，x=sqrt_tab[new*64/old]），按本音素 rms 峰值归一化加到 TL 上，帧间线性插值（`wavegen.c:753` 每 64 样本推进）；③ **停顿全被扔掉了**（`if (t.type==0) continue`），现按 `synthesize.c:1224 DoPause(p->prepause)` + `setlengths.c:420-520` 的 prepause 表重建（擦音 15 / 塞音 48-60 / 浊塞接元音 40 / 流鼻 12 ms），`std_length×2` 给停顿音素时长，`std_length==0` 的不兜底；★ 另外发现 **清擦音/塞音在 espeak 里只播 WAV 不播 FMT**（`synthesize.c:1276` 只有 `DoSample3`），照 FmtAddr 取帧会把 /ts/ 读成嗡嗡元音；★ 新增 `--txt`：中英日**混写**按书写系统切段、每段用自己的声库（假名→ja、汉字→cmn、拉丁→主声库），混写实测 unmatched=0 且全 PASS |；★ **2026-11-16 无噪声辅音定案**：先用 `--cons fb`（ch4..ch7 四路算子自反馈混沌）试过，听感被否（"凭空多出叽叽叫"）—— 复查 ROM 后确认 **CX5M 语音路径从不写 `0x20+ch`、不写噪声、不写 `0x7F`**，辅音就是"同一批 ch0..ch3 载波整体调轻 + KC 拉开 + 逐帧滑进元音"（证据见 [`CX5M-CONSONANT-RECIPE.md`](CX5M-CONSONANT-RECIPE.md)，来自 `out/cx5m/phonemes_frames.csv` 与 `out/cx5m/SFG05_full/*.c`）；据此实现 `--cons csm`：四路 KC 取那条 WAV 谱的 e10…e90 对数四等分、TL 取四段 1/3 倍频程能量比（`WaveBand::center/band`）、尾 40% 线性滑向下一段第一帧的共振峰；响度用四路功率和公式对齐（`RMS = −7.4 + 10·log10(Σ10^(−0.7526·TL_k/10))`，33 个辅音段与噪声版中位差 **−0.46 dB**）；CSV 第 25 列改名 `aux`；`wavcheck` 里 `aux>0` 的段**照常判周期与共振峰**（激励方式与元音相同），并跳过被谱倾斜压到比最响通道低 40 dB 以上的通道；七条示例 × 两模式全 PASS，ROM 路线五组回归 PASS；命令：`bash cli/tools/say3.sh csm|noise`、`say3.sh intro csm`；★ **fb 的代码与参数已全部删除**（`--cons fb` 现在报错并指向 csm）；★ **2026-11-18 听感验收通过**：`noise` 与 `csm` 两版都可用，双路并行保留、不再调音，产物先按版本再按模式分目录：`out/speech/{v1,v2}/{noise,csm}/`（`v1`=旧版五度折线音高/帧长之和、`v2`=本版 espeak 端口），四个目录里文件名完全相同，可直接 A/B
| 24 | [`CX5M-CONSONANT-RECIPE.md`](CX5M-CONSONANT-RECIPE.md) | **★ CX5M 的辅音到底怎么发**：直接从 `out/cx5m/phonemes_frames.csv`（109 块 / 1287 帧）与 `out/cx5m/SFG05_full/*.c`（Ghidra 全量伪 C，1626 个函数）取证，**不手工看 hex**；结论：语音路径只写 `0x60..0x63` + `0x28..0x2B` + `0x10..0x14`，**从不写 `0x20+ch`（无 FB/ALG）、不写 `0x0F`、不写 `0x7F`** ⇒ 辅音不是「加一路噪声」，而是同一批四路 CSM 载波**整体调轻 + KC 拉开 + 逐帧滑进元音**；给出 `/ta/` `/sa/` `/chi/` `/ha/` `/na/` 的逐帧 TL/KC 轨迹与按行归纳的配方（か行 2 帧 / さ行 7 帧 / た行 1 帧 / は行 5 帧 / な行 0 帧），并据此否掉四路自反馈混沌方案 |
| 25 | [`ESPEAK-INTONATION-PORT.md`](ESPEAK-INTONATION-PORT.md) | **★ 从 espeak 搬语调与时长**（2026-11-18）：过去丢掉的三样东西全部按源码端口 —— ① **音高不是半音数，而是 0..255 的 pitch 单位**（`SetPitch2()`：`(290816+2052·p)/4096` ⇒ 71…199 Hz）；② **普通话四个声调只占 76…99 Hz（4.6 个半音）**，方向在 `Tone()` 的 128 点包络里（`phsource/envelope/p_214` 等），编译后的 `pitch1/pitch2` 只剩 min/max；③ **`CalcPitches_Tone` 的四处变调**（`214+214→35`、`51+51→53`、轻声跟随前字、句末 stresslevel=6/7）；④ **en 用 `intonations` 数据文件、ja 用硬编 `tone_head_table`**（搞反会让日语陈述句变成升调）；⑤ **`CalcLengths` 四层乘法**（`length_mods` 表 × `len_speeds` × `stress_lengths` × 从句末延长，175 wpm 时 `len_speeds={87,80,78}`）；⑥ **擦音时长来自 WAV 块长度**而不是写死 90 ms（`DoSample2: std_length = wav_length`）；⑦ **三档停顿系数**与 `-x` 换行 = 从句边界；实测说话区间从"比 espeak 长 30~100%"收到"差 5~40%"（你好世界 1.21→0.84 s vs espeak 0.96；これはテストです 2.00→0.96 s vs 1.13）；旧版产物保留在 `out/speech/v1/`、新版在 `out/speech/v2/`，文件名相同可直接 A/B；顺带修掉 `/s/` 四路 KC 全撞 4.19 kHz 上限（改保比例压缩）与 `wavcheck` 三处假失败（2 记录段、`--cons csm` 滑音段的相关门槛、−48 dBFS 以下的段不判差异）；★ 产物按版本/模式分目录 `out/speech/{v1,v2}/{noise,csm}/`（v1=旧版、v2=本版，四个目录文件名相同可直接 A/B），v1 源码不复制入仓（`cli/tools/build_v1.sh` 用 `git show 43e3221` 现取现编），`cli/tools/ab_speech.sh` 出四组合对照表 |
| 26 | [`TXT2VGM.md`](TXT2VGM.md) | **★ 完整的文本→VGM 语音合成器（v3）**：`cli/src/cli/txt2vgm.cpp` 一个进程跑完 文本→音素→VGM→WAV→自检，**不再 fork espeak-ng.exe / 不写临时 .bat**；★ **声音角色**：`--voice cmn+f3` 直接读 espeak 的 voice 文件（`lang/*` + `voices/!v/*`，pitch/formant/stressAmp/intonation/tunes 全套照搬），105 个变体可选，数字写法 `+1..+5`=男 `+11..+15`=女；★ **`--speed`（80..450 wpm，端口 `SetSpeed()` 的 len_speeds/wav/pause 三档）与 `--wordgap`（1 单位 = 7 ms，`phonemelist.c:476`）、`--pitch`/`--range`**；★ 停顿时长与语调类型从 `espeak_TextToPhonemesWithTerminator()` 的 terminator 位域直接读，不再回原文猜标点；★ `--check` 与 `wavcheck` 共用 `SpeechCheck.cpp`，`--wav` 走 libvgm 的 `PlayerA` 内存渲染；★ 自检三处量测极限修正（峰值挑"最接近期望周期的强峰"、≤3 记录段只查能量、周期容差分档）与生成侧一处下限（`DoSpect2` 的 `samplerate/70`，否则 anika 的元音会掉到 2 ms）；★ **许可证口径变化**：从"外部进程"变成静态链接 ⇒ `txt2vgm.exe` 整体 GPL-3.0；`cli/tools/say4.sh` 出 38 条 v3 演示（含 voices/speed/wordgap 三组专项），全 PASS；★ **v7（2026-11-24）新增 `--chip opm\|opn\|opl`**（§5.5）：同一句文本可分别出 YM2151 / YM2203 / YM3812 的 VGM，非 OPM 芯片自动关噪声、YM2203 通道数钉 4；**YM2151 路径逐字节不变**（`out/speech/v3/recommended/ch8/` 当锚点，`cli/tools/say5.sh` 逐条 `cmp`）；产物 `out/speech/v4/{opm,opn,opl}/` 各 6 条（中/英/日各 2 句）全 PASS |
| 27 | [`CSM-OPN-OPL.md`](CSM-OPN-OPL.md) | **★ 把 CSM 推广到 OPN / OPL 系（完整实现，非探针）**：`cli/src/cli/csm2203.cpp`（`--chip opn\|opl`，`--wav/--check/--render/--crosscheck`）+ `cli/third_party/ymfm`（BSD-3，从 Furnace 原样复制）+ `cli/src/cli/YmfmRender.cpp`（进程内 VGM→PCM）+ 回归 `cli/tools/csm-opn-check.sh`。★ **YM2203 完全可用**：CSM = `0x27` bit6-7==`10` + bit0（load Timer A），只占 ch3 ⇒ **唯一能「语音 + BGM 共存」的方案**（ch1 叠 440 Hz 实测语音谱峰不动）；★ **ch3 特殊模式的算子排列不是 0/1/2/3 而是 1/0/2/3**（`fmopn.c:2387-2390` 与 `SLOT1..4=0,2,1,3` 两次置换叠加），写错则音高对、共振峰乱；`SL3.fn_h` 是共享暂存 ⇒ 必须高字节紧接低字节；Timer A = `72*(1024-TA)/clock`；★ **共振峰被 F0 的谐波网格量化**（CSM 本质是硬同步）：不吸附旁瓣 −22 dB，吸附后 −49 dB，故默认 `--snap`；★ **YM3812 真机能用，但两条软件路径都断**：libvgm 的 `fmopl.c` 里 `T[0]` 只被赋值、从不递减（所有 `timer_handler` 调用被注释）⇒ 回放恒 −180 dBFS；ymfm 能触发（`CSM_TRIGGER_MASK = ALL_CHANNELS`，全片 9 通道）但**必须 AR=15 且 KSR=1**（`eg_rate` 要 ≥62，KSR=0 只到 60 ⇒ 瞬时起音不成立 ⇒ 恒零），这条任何文档都没有；★ **双核交叉验证做成回归**：`--crosscheck` 把 ymfm 与 libvgm 逐段最强谐波比对（五个元音窗口 `[7,10,22] [2,21,27] [3,8,20] [5,17,23] [5,8,22]` 完全一致），并把「OPL2 在 libvgm 下必须静音」写成断言——libvgm 哪天修好定时器，回归会失败提醒改文档；★ 两芯片 TL 基准不同（opn=6 / opl=2）源于 ym3812 的 `roundtrip_fp()`（YM3014 DAC 量化）；★ 三芯片对比：正弦条数 OPM 8 / OPN 4 / OPL 9，占用范围 OPM 整片 / OPN 只 ch3 / OPL 整片；★ **§3.6 句子级语音**：`txt2vgm --chip opm\|opn\|opl` 已接两条新路径（同一份 espeak 前端 + 同一份 `SpeechCheck`），Opm 路径保证逐字节不变；OPL 的两个必修点 = **Timer A 每条记录重装且周期取 `NA+1`**（周期相等会被"停表"写取消溢出，整句静音）与 **6 位 TL 必须比例压缩 `tl*63/127`**（截断 `&0x3F` 反而更响、夹紧 `min(tl,63)` 让 `/h/` 静音）；非 OPM 加 `+3 dB` 辅音补偿；产物 `out/speech/v4/` 18 条全 PASS，回归 `cli/tools/say5.sh`；★ **§3.7 哪些核真支持 OPL CSM**（ymfm / Nuked-OPL2-Lite / YM3812-LLE / Nuked OPL3 ✅，libvgm ❌）；★ **§3.8 `vgm2wav_ymfm`** 三芯片统一自带播放器（YM2203/YM3812 的 WAV 与 `txt2vgm --wav` md5 相同；YM2151 是 2 路输出，折叠要**相加**不要平均，否则掉 6 dB）；★ **§3.9 发布包** `bash cli/tools/make_release.sh` → `out/release/CSM-speech-v4/`（15 MB，逐条查静音） |
| 28 | [`RELEASE.md`](RELEASE.md) | **★ 三芯片发布包**：一条命令 `bash cli/tools/make_release.sh` 出 `out/release/CSM-speech-v4/`（exe + 运行时 DLL + 三芯片 × 6 句 VGM/CSV/WAV + 两份回归脚本 + 包内 README/LICENSE-NOTES）；★ **动机就一句话：很多播放器不支持 OPL 的 CSM** —— libvgm 的 `fmopl.c` 里 OPL Timer A 只被赋值、从不递减（`timer_handler` 调用全注释）⇒ YM3812 回放恒 −180 dBFS，基于 libvgm 的播放器都是一个症状；能放的是 ymfm / Nuked-OPL2-Lite / YM3812-LLE / Nuked OPL3；★ 包内自带 `vgm2wav_ymfm.exe`（纯 BSD，无外部依赖，三芯片通用）；★ 脚本逐条量 WAV 峰值，任意一条 ≤ −60 dBFS 即失败退出；★ 许可边界：`vgm2wav_ymfm` 是 BSD，`txt2vgm`/`csm2203` 因静态链接 espeak-ng 是 GPL-3.0 |

## 产物目录

所有生成物在 `out/`，按 **游戏 / 曲目** 分类（`out/<游戏名>/<曲目名>/`）。
目录结构、每个文件是什么、哪一版是当前版，全部写在 [`out/README.md`](../out/README.md)：
`.vgm`（原版 + 转换版）、`.fui`、`.fur` 入库；`.json` 单个 3–8 MB，不入库。

## 参考库档案（一库一文件）

### 核心三件套

| 文件 | 库 | 结论 |
|---|---|---|
| [`reference/0x808.md`](reference/0x808.md) | averagenative/0x808 | **★ 壳**。MIT，本机可编（一处链接待修） |
| [`reference/libvgm.md`](reference/libvgm.md) | valleybell/libvgm | **★ 解析与回放引擎**。已编出 3 个 `.a` |
| [`reference/furnace.md`](reference/furnace.md) | tildearrow/furnace | **★ 输出引擎**（只链 engine 层）+ 寄存器字典 + `.fui` 音色格式 |

### 音符分块与音高换算（决定显示准确性）

| 文件 | 库 | 结论 |
|---|---|---|
| [`reference/vgm2mid-valleybell.md`](reference/vgm2mid-valleybell.md) | Valley Bell vgm2mid（VB6，9.5k 行） | **★★ 最权威的音符分块参考**。含 YM2151，9+ 芯片一张表 |
| [`reference/_pitch-valleybell.md`](reference/_pitch-valleybell.md) | 同上（专项） | **★★ 音高代码逐行摘录**：KC 查表、KF/64、Hz→Note、弯音拆分、无漂移时间换算 |
| [`reference/_pitch-denjhang-mdplayer-modizer.md`](reference/_pitch-denjhang-mdplayer-modizer.md) | Denjhang + MDPlayer + modizer | **★★ 三家音高对照**：key-on 判定、KC 查表、KF 是否计入、YM2413 公式 |
| [`reference/_pitch-vgmconv.md`](reference/_pitch-vgmconv.md) | vgm-conv + ym-voice | **★★ 频率↔KC/KF/fnum 全部公式**，含 octaveOffset 与时钟换算 |
| [`reference/_pitch-furnace.md`](reference/_pitch-furnace.md) | Furnace（反向） | **★★ 音符→寄存器**：hScale/KC、KF 1/64、OPLL fnum/block，正好与解析互逆 |
| [`reference/Denjhang.md`](reference/Denjhang.md) | Denjhang Music Player v16 | **○ 唯一完整的"VGM→ImGui 界面"实现**，同栈 |
| [`reference/MDPlayer.md`](reference/MDPlayer.md) | MDPlayer form/KB | ○ 交叉验证：key-on/KC 查表/ALG 掩码与本项目一致 |
| [`reference/modizer.md`](reference/modizer.md) | yoyofr/modizer | ○ 音符合并判据的实战来源 |

### 跨芯片转换

| 文件 | 库 | 结论 |
|---|---|---|
| [`reference/vgm-conv.md`](reference/vgm-conv.md) | digital-sound-antiques/vgm-conv | **○ 4-op→2-op 音色映射范本**（无 OPM→OPLL） |
| [`reference/vgmtransmute.md`](reference/vgmtransmute.md) | grauw/vgmtransmute | △ OPNA→OPNB 寄存器重映射（BSD-2，1.3k 行） |
| [`reference/vgm2mid-wonderswan.md`](reference/vgm2mid-wonderswan.md) | vgm2mid_ws_175 | △ 仅 WonderSwan；可取"无 key-on 芯片"判定法 |

### UI 与时间模型

| 文件 | 库 | 结论 |
|---|---|---|
| [`reference/libmidi.md`](reference/libmidi.md) | opencodewin/libmidi | ○ UI 控件最容易搬（横向事件卷轴 58 行，MIT） |
| [`reference/Gridline.md`](reference/Gridline.md) | lolitemaultes/Gridline | ○ 唯一实现"不量化"的时间模型 |
| [`reference/nanotracker.md`](reference/nanotracker.md) | savannah-i-g/nanotracker | △ 最小钢琴卷帘范本；本机需 MSVC |

### 不用

| 文件 | 库 | 结论 |
|---|---|---|
| [`reference/FamiStudio.md`](reference/FamiStudio.md) | BleuBleu/FamiStudio | × **无 YM2151**，只读状态机形状 |
| [`reference/tks.md`](reference/tks.md) | bsp2/tks（Synergy） | × 自研 tkui，无 ImGui |

## 历史

| 文件 | 说明 |
|---|---|
| [`_recovered/DESIGN_v1_recovered.md`](_recovered/DESIGN_v1_recovered.md) | 2026-11-11 首版设计全文（675 行）留档 |

## 第三方参考源码（只读，不进构建）

| 目录 | 内容 | 许可 |
|---|---|---|
| [`_vendor/ym-voice-0.3.2/`](_vendor/ym-voice-0.3.2/) | `ym-voice` 0.3.2 完整 dist（OPM/OPN/OPL/OPLL 音色编解码 + 15 个 ROM 表 + 最近邻匹配） | ISC |
